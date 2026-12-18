#include "PackageUpdate.h"

#include "StorageIo.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QMap>

#include <algorithm>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

using contracts::PackageFileChange;
using contracts::PackageFileChangeKind;
using contracts::PackageUpdateAction;
using contracts::PackageVersionRelation;

// 把写入转发给真实文件、同时把字节喂给外部哈希状态的顺序写设备。
// 续传时前缀已单独哈希，因此这里必须复用同一个 QCryptographicHash 实例，
// 才能得到「前缀 + 新增」拼接后的完整文件摘要。
class HashingSink final : public QIODevice {
public:
    HashingSink(QIODevice* sink, QCryptographicHash* hash) : sink_(sink), hash_(hash) {}

    bool isSequential() const override { return true; }

protected:
    qint64 readData(char* data, qint64 maxSize) override {
        Q_UNUSED(data);
        Q_UNUSED(maxSize);
        return -1; // 只写设备
    }

    qint64 writeData(const char* data, qint64 maxSize) override {
        if (!sink_ || !hash_ || maxSize <= 0) return -1;
        qint64 written = 0;
        while (written < maxSize) {
            const qint64 n = sink_->write(data + written, maxSize - written);
            if (n <= 0) return written > 0 ? written : -1;
            written += n;
        }
        qint64 hashed = 0;
        while (hashed < maxSize) {
            const int step = static_cast<int>(std::min<qint64>(maxSize - hashed, 1 << 20));
            hash_->addData(data + hashed, step);
            hashed += step;
        }
        return written;
    }

private:
    QIODevice* sink_ = nullptr;
    QCryptographicHash* hash_ = nullptr;
};

} // namespace

PackageUpdatePlan buildPackageUpdatePlan(const OfflinePackageInfo* installed,
                                        const OfflinePackageInfo& candidate,
                                        const PackageUpdateOptions& options) {
    PackageUpdatePlan plan;
    plan.packageId = candidate.id;
    plan.availableVersion = candidate.version;
    plan.availableVersionCode = candidate.versionCode;
    if (installed != nullptr && !installed->files.isEmpty()) {
        plan.installed = true;
        plan.installedVersion = installed->version;
        plan.installedVersionCode = installed->versionCode;
    }

    QMap<QString, OfflineFileInfo> localFiles;
    if (plan.installed) {
        for (const OfflineFileInfo& file : installed->files) localFiles.insert(file.path, file);
    }
    QMap<QString, OfflineFileInfo> remoteFiles;
    for (const OfflineFileInfo& file : candidate.files) remoteFiles.insert(file.path, file);

    for (auto it = remoteFiles.constBegin(); it != remoteFiles.constEnd(); ++it) {
        const OfflineFileInfo& remote = it.value();
        const auto local = localFiles.constFind(it.key());
        PackageFileChange change;
        change.path = remote.path;
        if (local == localFiles.constEnd()) {
            change.kind = PackageFileChangeKind::Added;
            change.bytes = remote.bytes;
            change.sha256 = remote.sha256;
            ++plan.addedCount;
            plan.addedBytes += remote.bytes;
        } else if (local->bytes != remote.bytes ||
                   local->sha256.compare(remote.sha256, Qt::CaseInsensitive) != 0) {
            change.kind = PackageFileChangeKind::Modified;
            change.bytes = remote.bytes;
            change.sha256 = remote.sha256;
            ++plan.modifiedCount;
            plan.modifiedBytes += remote.bytes;
        } else {
            ++plan.unchangedCount;
            plan.unchangedBytes += remote.bytes;
            continue;
        }
        plan.changes.append(change);
    }
    for (auto it = localFiles.constBegin(); it != localFiles.constEnd(); ++it) {
        if (remoteFiles.contains(it.key())) continue;
        PackageFileChange change;
        change.path = it.key();
        change.kind = PackageFileChangeKind::Removed;
        plan.changes.append(change);
        ++plan.removedCount;
    }
    std::sort(plan.changes.begin(), plan.changes.end(),
              [](const PackageFileChange& left, const PackageFileChange& right) {
                  return left.path < right.path;
              });

    if (!plan.installed) {
        plan.action = PackageUpdateAction::Install;
        plan.relation = PackageVersionRelation::Invalid;
        return plan;
    }
    plan.relation = contracts::relatePackageVersions(plan.installedVersion,
                                                     plan.installedVersionCode,
                                                     plan.availableVersion,
                                                     plan.availableVersionCode);
    const bool contentDiffers = !plan.changes.isEmpty();
    switch (plan.relation) {
    case PackageVersionRelation::Newer:
        plan.action = PackageUpdateAction::Update;
        break;
    case PackageVersionRelation::Older:
        plan.action = options.allowDowngrade ? PackageUpdateAction::Downgrade
                                             : PackageUpdateAction::Blocked;
        break;
    case PackageVersionRelation::Same:
        plan.action = contentDiffers ? PackageUpdateAction::Reinstall
                                     : PackageUpdateAction::UpToDate;
        break;
    case PackageVersionRelation::Invalid:
        // 版本无法比较时只在内容确实不同才动手，避免无意义的重写。
        plan.action = contentDiffers ? PackageUpdateAction::Reinstall
                                     : PackageUpdateAction::UpToDate;
        break;
    }
    return plan;
}

bool receivePackageFile(const PackageSourceReader& source, const QString& packageId,
                        const OfflineFileInfo& entry, const QString& partialPath,
                        const QString& destination, const StorageCallbacks& callbacks,
                        int progressFrom, int progressTo, StorageError* error) {
    auto fail = [&](StorageErrorCode code, const QString& message, const QString& path) {
        if (error) *error = makeStorageError(code, message, path);
        return false;
    };
    QString reason;
    if (entry.path.isEmpty() || !isSafeRelativePath(entry.path, &reason)) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("包内路径不合法: %1").arg(reason), entry.path);
    }
    if (partialPath.isEmpty() || destination.isEmpty()) {
        return fail(StorageErrorCode::InvalidArgument, QStringLiteral("下载路径为空"), entry.path);
    }
    if (!ensureDirectory(QFileInfo(partialPath).absolutePath(), error)) return false;
    if (!ensureDirectory(QFileInfo(destination).absolutePath(), error)) return false;

    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 reused = 0;
    bool reusePartial = false;
    const QFileInfo partialInfo(partialPath);
    if (partialInfo.isFile() && !partialInfo.isSymLink() && partialInfo.size() <= entry.bytes) {
        reusePartial = true;
    }
    if (reusePartial) {
        QFile existing(partialPath);
        if (!existing.open(QIODevice::ReadOnly)) {
            reusePartial = false;
        } else {
            bool prefixBroken = false;
            while (true) {
                if (callbacks.cancelled && callbacks.cancelled()) {
                    existing.close();
                    // 部分文件保持不变，下次可继续续传。
                    return fail(StorageErrorCode::Cancelled, QStringLiteral("下载已取消"), entry.path);
                }
                const QByteArray chunk = existing.read(kStorageReadChunkBytes);
                if (chunk.isEmpty()) {
                    if (existing.error() != QFileDevice::NoError) prefixBroken = true;
                    break;
                }
                hash.addData(chunk);
                reused += chunk.size();
                if (reused > entry.bytes) {
                    prefixBroken = true;
                    break;
                }
            }
            existing.close();
            if (prefixBroken || reused != partialInfo.size()) reusePartial = false;
        }
    }
    if (!reusePartial) {
        QFile::remove(partialPath);
        hash.reset();
        reused = 0;
    }

    QFile partial(partialPath);
    const QIODevice::OpenMode mode =
        reused > 0 ? (QIODevice::WriteOnly | QIODevice::Append)
                   : (QIODevice::WriteOnly | QIODevice::Truncate);
    if (!partial.open(mode)) {
        return fail(StorageErrorCode::IoError,
                    QStringLiteral("无法打开下载缓存文件: %1").arg(partial.errorString()), partialPath);
    }
    if (reused < entry.bytes) {
        HashingSink sink(&partial, &hash);
        if (!sink.open(QIODevice::WriteOnly)) {
            partial.close();
            return fail(StorageErrorCode::IoError, QStringLiteral("无法初始化下载写入设备"),
                        partialPath);
        }
        StorageError streamError;
        const qint64 received = source.readRange(packageId, entry.path, reused, &sink, callbacks,
                                                 progressFrom, progressTo, &streamError);
        const bool flushed = partial.flush();
        partial.close();
        if (received < 0) {
            // 已写入的部分保留在缓存中，下次调用从这里续传。
            if (error) *error = streamError;
            return false;
        }
        if (!flushed) {
            return fail(StorageErrorCode::IoError, QStringLiteral("刷新下载缓存失败"), partialPath);
        }
        reused += received;
    } else if (callbacks.progress) {
        callbacks.progress(progressTo, QStringLiteral("复用已下载 %1").arg(entry.path));
    }

    if (callbacks.cancelled && callbacks.cancelled()) {
        return fail(StorageErrorCode::Cancelled, QStringLiteral("下载已取消"), entry.path);
    }
    const qint64 total = QFileInfo(partialPath).size();
    if (total != entry.bytes) {
        if (total > entry.bytes) {
            QFile::remove(partialPath);
            return fail(StorageErrorCode::CorruptData,
                        QStringLiteral("下载长度 %1 超过清单 %2").arg(total).arg(entry.bytes),
                        entry.path);
        }
        return fail(StorageErrorCode::IoError,
                    QStringLiteral("下载不完整: %1 / %2 字节").arg(total).arg(entry.bytes),
                    entry.path);
    }
    const QString actual = QString::fromLatin1(hash.result().toHex());
    if (!entry.sha256.isEmpty() && actual.compare(entry.sha256, Qt::CaseInsensitive) != 0) {
        // 内容不符，续传没有意义，直接丢弃部分文件。
        QFile::remove(partialPath);
        return fail(StorageErrorCode::CorruptData,
                    QStringLiteral("SHA-256 与清单不一致（清单 %1，实际 %2）")
                        .arg(entry.sha256, actual),
                    entry.path);
    }

    QFile::remove(destination);
    if (QDir().rename(partialPath, destination)) {
        if (callbacks.log) {
            callbacks.log(QStringLiteral("已接收 %1（%2 字节）").arg(entry.path).arg(total));
        }
        return true;
    }
    // 缓存与暂存目录不在同一文件系统时退回复制。
    CopyFileRequest request;
    request.source = partialPath;
    request.destination = destination;
    request.label = entry.path;
    request.expectedBytes = entry.bytes;
    request.expectedSha256 = entry.sha256;
    request.progressFrom = progressTo;
    request.progressTo = progressTo;
    StorageError copyError;
    if (!copyFileHashed(request, callbacks, nullptr, nullptr, &copyError)) {
        if (error) *error = copyError;
        return false;
    }
    QFile::remove(partialPath);
    return true;
}

} // namespace p1::storage
