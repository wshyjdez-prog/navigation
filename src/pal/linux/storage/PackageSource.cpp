#include "PackageSource.h"

#include "OfflinePackage.h"
#include "StorageIo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

bool fail(contracts::StorageError* error, contracts::StorageErrorCode code, const QString& message,
          const QString& path = QString()) {
    if (error) *error = contracts::makeStorageError(code, message, path);
    return false;
}

// 解析来源位置：本地路径或 file:// URL。返回空字符串表示不是本地来源。
QString localPathFromLocation(const QString& location, contracts::StorageError* error) {
    const QString trimmed = location.trimmed();
    if (trimmed.isEmpty()) {
        fail(error, contracts::StorageErrorCode::InvalidArgument, QStringLiteral("来源位置为空"));
        return QString();
    }
    const QUrl url(trimmed);
    if (url.isLocalFile()) {
        const QString path = url.toLocalFile();
        if (path.isEmpty()) {
            fail(error, contracts::StorageErrorCode::InvalidArgument,
                 QStringLiteral("file:// 来源没有本地路径"), trimmed);
        }
        return path;
    }
    const QString scheme = url.scheme();
    if (!scheme.isEmpty() && scheme.compare(QLatin1String("file"), Qt::CaseInsensitive) != 0 &&
        // Windows 盘符（"C:/..."）会被 QUrl 当成 scheme，需按本地路径处理。
        !(scheme.size() == 1 && trimmed.size() > 2 && (trimmed.at(1) == QLatin1Char(':') ||
                                                       trimmed.at(1) == QLatin1Char('|')))) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("暂不支持的网络来源 '%1'：G7/X07 下载协议未确认，"
                            "当前只支持本地离线仓库或 file:// URL")
                 .arg(scheme),
             trimmed);
        return QString();
    }
    return trimmed;
}

} // namespace

LocalMirrorPackageSource::LocalMirrorPackageSource(QString rootDirectory)
    : root_(QDir::cleanPath(QDir::fromNativeSeparators(std::move(rootDirectory)))) {}

std::shared_ptr<LocalMirrorPackageSource> LocalMirrorPackageSource::fromLocation(
    const QString& location, contracts::StorageError* error) {
    if (error) error->clear();
    const QString path = localPathFromLocation(location, error);
    if (path.isEmpty()) return nullptr;
    const QFileInfo info(path);
    if (!info.exists() || !info.isDir()) {
        fail(error, contracts::StorageErrorCode::NotFound,
             QStringLiteral("离线包来源目录不存在"), path);
        return nullptr;
    }
    return std::make_shared<LocalMirrorPackageSource>(info.canonicalFilePath().isEmpty()
                                                          ? info.absoluteFilePath()
                                                          : info.canonicalFilePath());
}

QString LocalMirrorPackageSource::describe() const {
    return QStringLiteral("local-mirror:%1").arg(root_);
}

QVector<contracts::OfflinePackageInfo> LocalMirrorPackageSource::listPackages(
    QStringList* problems, contracts::StorageError* error) const {
    if (error) error->clear();
    if (problems) problems->clear();
    QVector<contracts::OfflinePackageInfo> packages =
        OfflinePackage::scanPackageRoot(root_, contracts::PackageSource::Remote, problems);
    std::lock_guard<std::mutex> lock(mutex_);
    cache_.clear();
    for (const contracts::OfflinePackageInfo& info : packages) cache_.insert(info.id, info);
    return packages;
}

bool LocalMirrorPackageSource::packageInfo(const QString& packageId,
                                           contracts::OfflinePackageInfo* info,
                                           contracts::StorageError* error) const {
    if (error) error->clear();
    if (!info) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("输出参数为空"));
    }
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto cached = cache_.constFind(packageId);
        if (cached != cache_.constEnd()) {
            *info = cached.value();
            return true;
        }
    }
    const QString directory = root_ + QLatin1Char('/') + packageId;
    if (!QFileInfo(directory).isDir()) {
        return fail(error, contracts::StorageErrorCode::NotFound,
                    QStringLiteral("来源中没有该离线包"), directory);
    }
    contracts::StorageError readError;
    if (!OfflinePackage::readManifest(directory, info, &readError)) {
        if (error) *error = readError;
        return false;
    }
    info->source = contracts::PackageSource::Remote;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cache_.insert(packageId, *info);
    }
    return true;
}

qint64 LocalMirrorPackageSource::readRange(const QString& packageId, const QString& relativePath,
                                           qint64 offset, QIODevice* destination,
                                           const contracts::StorageCallbacks& callbacks,
                                           int progressFrom, int progressTo,
                                           contracts::StorageError* error) const {
    if (error) error->clear();
    if (!destination) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("输出设备为空"), relativePath);
        return -1;
    }
    contracts::OfflinePackageInfo info;
    if (!packageInfo(packageId, &info, error)) return -1;
    contracts::OfflineFileInfo entry;
    bool listed = false;
    for (const contracts::OfflineFileInfo& file : info.files) {
        if (file.path == relativePath) {
            entry = file;
            listed = true;
            break;
        }
    }
    if (!listed) {
        fail(error, contracts::StorageErrorCode::NotFound,
             QStringLiteral("资源不在来源包清单中"), relativePath);
        return -1;
    }
    if (offset < 0 || offset > entry.bytes) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("续传偏移 %1 超出文件长度 %2").arg(offset).arg(entry.bytes),
             relativePath);
        return -1;
    }
    const QString path = info.rootPath + QLatin1Char('/') + relativePath;
    if (!isPathInsideLexical(info.rootPath, path)) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("资源路径越出包目录"), path);
        return -1;
    }
    const QFileInfo fileInfo(path);
    if (!fileInfo.isFile() || fileInfo.isSymLink() || !isPathInsideCanonical(info.rootPath, path)) {
        fail(error, contracts::StorageErrorCode::CorruptData,
             QStringLiteral("来源资源不存在、不是普通文件或为符号链接"), path);
        return -1;
    }
    if (fileInfo.size() != entry.bytes) {
        fail(error, contracts::StorageErrorCode::CorruptData,
             QStringLiteral("来源文件长度 %1 与清单 %2 不一致").arg(fileInfo.size()).arg(entry.bytes),
             path);
        return -1;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        fail(error, contracts::StorageErrorCode::IoError,
             QStringLiteral("无法打开来源文件: %1").arg(file.errorString()), path);
        return -1;
    }
    if (offset > 0 && !file.seek(offset)) {
        fail(error, contracts::StorageErrorCode::IoError,
             QStringLiteral("无法定位到续传偏移 %1").arg(offset), path);
        return -1;
    }
    const int span = progressTo - progressFrom;
    qint64 written = 0;
    while (true) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            fail(error, contracts::StorageErrorCode::Cancelled, QStringLiteral("下载已取消"), path);
            return -1;
        }
        const qint64 remaining = entry.bytes - offset - written;
        if (remaining <= 0) break;
        const QByteArray chunk = file.read(std::min<qint64>(kStorageReadChunkBytes, remaining));
        if (chunk.isEmpty()) {
            if (file.error() != QFileDevice::NoError) {
                fail(error, contracts::StorageErrorCode::IoError,
                     QStringLiteral("读取来源文件失败: %1").arg(file.errorString()), path);
                return -1;
            }
            break; // 提前 EOF：由调用方的长度校验发现
        }
        qint64 chunkWritten = 0;
        while (chunkWritten < chunk.size()) {
            const qint64 n = destination->write(chunk.constData() + chunkWritten,
                                                chunk.size() - chunkWritten);
            if (n <= 0) {
                fail(error, contracts::StorageErrorCode::IoError,
                     QStringLiteral("写入下载目标失败"), path);
                return -1;
            }
            chunkWritten += n;
        }
        written += chunk.size();
        if (callbacks.progress && entry.bytes > 0) {
            const int percent = progressFrom + static_cast<int>(
                                                  (static_cast<qint64>(span) * (offset + written)) /
                                                  entry.bytes);
            callbacks.progress(std::clamp(percent, 0, 100),
                               QStringLiteral("下载 %1").arg(relativePath));
        }
    }
    if (callbacks.progress) {
        callbacks.progress(std::clamp(progressTo, 0, 100),
                           QStringLiteral("下载 %1").arg(relativePath));
    }
    return written;
}

} // namespace p1::storage
