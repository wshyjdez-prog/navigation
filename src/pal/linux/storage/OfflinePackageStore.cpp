#include "OfflinePackageStore.h"

#include "OfflinePackage.h"
#include "StorageIo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileInfoList>
#include <QMap>

#include <algorithm>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

constexpr qint64 kMaxReadResourceBytes = 512LL * 1024 * 1024;

Qt::CaseSensitivity pathCaseSensitivity() {
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

bool fail(contracts::StorageError* error, contracts::StorageErrorCode code, const QString& message,
          const QString& path = QString()) {
    if (error) *error = contracts::makeStorageError(code, message, path);
    return false;
}

bool packageFileEntry(const contracts::OfflinePackageInfo& info, const QString& relativePath,
                      contracts::OfflineFileInfo* out) {
    for (const contracts::OfflineFileInfo& file : info.files) {
        if (file.path == relativePath) {
            if (out) *out = file;
            return true;
        }
    }
    return false;
}

} // namespace

OfflinePackageStore::OfflinePackageStore(contracts::StoragePaths paths) : paths_(std::move(paths)) {}

QString OfflinePackageStore::installedPackageDirectory(const QString& packageId) const {
    return paths_.userPackageRoot + QLatin1Char('/') + packageId;
}

QVector<contracts::OfflinePackageInfo> OfflinePackageStore::listPackages(
    QStringList* problems, contracts::StorageError* error) const {
    if (error) error->clear();
    if (problems) problems->clear();
    if (!paths_.isValid()) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("StoragePaths 未初始化"));
        return {};
    }

    QMap<QString, contracts::OfflinePackageInfo> packages;
    auto scan = [&](const QString& root, contracts::PackageSource source) {
        const QDir directory(root);
        if (!directory.exists()) return;
        const QFileInfoList entries =
            directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo& entry : entries) {
            if (entry.fileName().startsWith(QLatin1Char('.'))) continue;
            if (entry.isSymLink()) {
                if (problems) {
                    problems->append(QStringLiteral("%1: 符号链接目录不作为离线包")
                                         .arg(entry.absoluteFilePath()));
                }
                continue;
            }
            contracts::OfflinePackageInfo info;
            contracts::StorageError readError;
            if (!OfflinePackage::readManifest(entry.absoluteFilePath(), &info, &readError)) {
                if (problems) {
                    problems->append(QStringLiteral("%1: %2")
                                         .arg(entry.absoluteFilePath(), readError.message));
                }
                continue;
            }
            if (entry.fileName() != info.id) {
                if (problems) {
                    problems->append(QStringLiteral("%1: 目录名与包 ID '%2' 不一致")
                                         .arg(entry.absoluteFilePath(), info.id));
                }
                continue;
            }
            if (packages.contains(info.id)) {
                if (source == contracts::PackageSource::Installed) {
                    info.source = source;
                    packages.insert(info.id, info);
                } else {
                    const contracts::OfflinePackageInfo existing = packages.value(info.id);
                    // 开发树与安装目录常同时存在同一份包；版本一致时静默去重，只有内容不同才提示。
                    if (existing.versionCode != info.versionCode ||
                        existing.version != info.version) {
                        if (problems) {
                            problems->append(
                                QStringLiteral("%1: 与已发现的包 '%2' 版本不同（%3 vs %4），忽略")
                                    .arg(entry.absoluteFilePath(), info.id, info.version,
                                         existing.version));
                        }
                    }
                }
                continue;
            }
            info.source = source;
            packages.insert(info.id, info);
        }
    };
    // 先扫描用户安装目录，再扫描 bundled；同名安装包覆盖 bundled 包。
    scan(paths_.userPackageRoot, contracts::PackageSource::Installed);
    for (const QString& root : paths_.bundledPackageRoots) {
        scan(root, contracts::PackageSource::Bundled);
    }

    QVector<contracts::OfflinePackageInfo> result;
    result.reserve(packages.size());
    for (const contracts::OfflinePackageInfo& info : packages) result.append(info);
    return result;
}

bool OfflinePackageStore::findPackage(const QString& packageId, contracts::OfflinePackageInfo* info,
                                      contracts::StorageError* error) const {
    if (!info) return fail(error, contracts::StorageErrorCode::InvalidArgument, QStringLiteral("输出参数为空"));
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    const QString installed = installedPackageDirectory(packageId);
    if (QFileInfo(installed).isDir()) {
        if (!OfflinePackage::readManifest(installed, info, error)) return false;
        info->source = contracts::PackageSource::Installed;
        return true;
    }
    for (const QString& root : paths_.bundledPackageRoots) {
        const QString directory = root + QLatin1Char('/') + packageId;
        if (QFileInfo(directory).isDir()) {
            if (!OfflinePackage::readManifest(directory, info, error)) return false;
            info->source = contracts::PackageSource::Bundled;
            return true;
        }
    }
    return fail(error, contracts::StorageErrorCode::NotFound,
                QStringLiteral("离线包不存在"), packageId);
}

bool OfflinePackageStore::packageInfo(const QString& packageId, contracts::OfflinePackageInfo* info,
                                      contracts::StorageError* error) const {
    if (error) error->clear();
    return findPackage(packageId, info, error);
}

QString OfflinePackageStore::resourcePath(const QString& packageId, const QString& relativePath,
                                          contracts::StorageError* error) const {
    if (error) error->clear();
    contracts::OfflinePackageInfo info;
    if (!findPackage(packageId, &info, error)) return QString();
    if (!isSafeRelativePath(relativePath)) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("资源相对路径不合法"), relativePath);
        return QString();
    }
    contracts::OfflineFileInfo entry;
    if (!packageFileEntry(info, relativePath, &entry)) {
        fail(error, contracts::StorageErrorCode::NotFound,
             QStringLiteral("资源不在包清单中"), relativePath);
        return QString();
    }
    const QString path = info.rootPath + QLatin1Char('/') + relativePath;
    if (!isPathInsideLexical(info.rootPath, path)) {
        fail(error, contracts::StorageErrorCode::InvalidArgument,
             QStringLiteral("资源路径越出包目录"), path);
        return QString();
    }
    const QFileInfo file(path);
    if (!file.exists() || !file.isFile() || file.isSymLink()) {
        fail(error, contracts::StorageErrorCode::CorruptData,
             QStringLiteral("资源文件不存在、不是普通文件或为符号链接"), path);
        return QString();
    }
    if (!isPathInsideCanonical(info.rootPath, path)) {
        fail(error, contracts::StorageErrorCode::CorruptData,
             QStringLiteral("资源真实路径越出包目录"), path);
        return QString();
    }
    if (file.size() != entry.bytes) {
        fail(error, contracts::StorageErrorCode::CorruptData,
             QStringLiteral("资源长度 %1 与清单 %2 不一致").arg(file.size()).arg(entry.bytes), path);
        return QString();
    }
    return file.absoluteFilePath();
}

bool OfflinePackageStore::readResource(const QString& packageId, const QString& relativePath,
                                       QByteArray* bytes, contracts::StorageError* error) const {
    if (error) error->clear();
    if (!bytes) return fail(error, contracts::StorageErrorCode::InvalidArgument, QStringLiteral("输出缓冲区为空"));
    bytes->clear();
    contracts::OfflinePackageInfo info;
    if (!findPackage(packageId, &info, error)) return false;
    contracts::OfflineFileInfo entry;
    if (!packageFileEntry(info, relativePath, &entry)) {
        return fail(error, contracts::StorageErrorCode::NotFound,
                    QStringLiteral("资源不在包清单中"), relativePath);
    }
    if (entry.bytes > kMaxReadResourceBytes) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("资源 %1 字节过大，请改用 resourcePath() 流式消费").arg(entry.bytes),
                    relativePath);
    }
    const QString path = resourcePath(packageId, relativePath, error);
    if (path.isEmpty()) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(error, contracts::StorageErrorCode::IoError,
                    QStringLiteral("无法打开资源: %1").arg(file.errorString()), path);
    }
    *bytes = file.readAll();
    if (bytes->size() != entry.bytes || file.error() != QFileDevice::NoError) {
        return fail(error, contracts::StorageErrorCode::IoError,
                    QStringLiteral("读取资源失败或长度不一致: %1").arg(file.errorString()), path);
    }
    return true;
}

bool OfflinePackageStore::installPackage(const QString& sourceDirectory,
                                         const contracts::PackageInstallOptions& options,
                                         const contracts::StorageCallbacks& callbacks,
                                         contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutationMutex_);
    auto failWith = [&](contracts::StorageErrorCode code, const QString& message,
                        const QString& path) {
        return fail(error, code, message, path);
    };

    const QFileInfo sourceInfo(sourceDirectory);
    if (!sourceInfo.exists() || !sourceInfo.isDir() || sourceInfo.isSymLink()) {
        return failWith(contracts::StorageErrorCode::NotFound,
                        QStringLiteral("源包目录不存在或不是普通目录"), sourceDirectory);
    }
    contracts::OfflinePackageInfo info;
    if (!OfflinePackage::readManifest(sourceDirectory, &info, error)) return false;
    const QString target = installedPackageDirectory(info.id);
    const QFileInfo targetInfo(target);
    const QString sourceReal = QDir::cleanPath(sourceInfo.canonicalFilePath());
    const QString targetReal = targetInfo.exists()
                                  ? QDir::cleanPath(targetInfo.canonicalFilePath())
                                  : QDir::cleanPath(targetInfo.absoluteFilePath());
    if (sourceReal.compare(targetReal, pathCaseSensitivity()) == 0) {
        return failWith(contracts::StorageErrorCode::InvalidArgument,
                        QStringLiteral("源包已位于安装目录，无需安装"), target);
    }
    if (targetInfo.exists() && !options.replaceExisting) {
        return failWith(contracts::StorageErrorCode::AlreadyExists,
                        QStringLiteral("同 ID 离线包已安装（需要覆盖选项）"), target);
    }

    // 复制前先确认每个清单条目都是源包内的普通文件且长度一致；
    // 哈希在复制时单遍校验，避免先完整读一遍再复制。
    for (const contracts::OfflineFileInfo& file : info.files) {
        const QString path = info.rootPath + QLatin1Char('/') + file.path;
        const QFileInfo entry(path);
        if (!entry.isFile() || entry.isSymLink() || !isPathInsideCanonical(info.rootPath, path)) {
            return failWith(contracts::StorageErrorCode::CorruptData,
                            QStringLiteral("源包文件缺失、为符号链接或越出包目录: %1").arg(file.path), path);
        }
        if (entry.size() != file.bytes) {
            return failWith(contracts::StorageErrorCode::CorruptData,
                            QStringLiteral("源包文件长度与清单不一致: %1").arg(file.path), path);
        }
    }
    if (!ensureDirectory(paths_.userPackageRoot, error)) return false;

    const QString staging = paths_.userPackageRoot + QLatin1Char('/') + QLatin1Char('.') +
                            info.id + QStringLiteral(".staging-") + uniqueSuffix();
    if (!ensureDirectory(staging, error)) return false;
    auto cleanup = [&]() {
        contracts::StorageError ignored;
        removeTree(staging, &ignored);
    };

    const int total = info.files.size();
    for (int index = 0; index < total; ++index) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            cleanup();
            return failWith(contracts::StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
        }
        const contracts::OfflineFileInfo& file = info.files.at(index);
        CopyFileRequest request;
        request.source = info.rootPath + QLatin1Char('/') + file.path;
        request.destination = staging + QLatin1Char('/') + file.path;
        request.label = file.path;
        request.expectedBytes = file.bytes;
        request.expectedSha256 = file.sha256;
        request.progressFrom = 5 + (75 * index) / total;
        request.progressTo = 5 + (75 * (index + 1)) / total;
        contracts::StorageError copyError;
        if (!copyFileHashed(request, callbacks, nullptr, nullptr, &copyError)) {
            cleanup();
            if (copyError.code == contracts::StorageErrorCode::Cancelled) {
                return failWith(contracts::StorageErrorCode::Cancelled, QStringLiteral("安装已取消"),
                                file.path);
            }
            if (error) *error = copyError;
            return false;
        }
    }
    if (callbacks.cancelled && callbacks.cancelled()) {
        cleanup();
        return failWith(contracts::StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
    }
    if (callbacks.progress) callbacks.progress(82, QStringLiteral("写入清单"));
    if (!writeFileAtomic(staging + QStringLiteral("/manifest.json"), OfflinePackage::serializeManifest(info),
                         error)) {
        cleanup();
        return false;
    }

    if (options.verifyAfterInstall) {
        contracts::OfflinePackageInfo staged = info;
        staged.rootPath = staging;
        staged.manifestPath = staging + QStringLiteral("/manifest.json");
        QStringList problems;
        contracts::StorageError verifyError;
        const bool verified = verifyDirectory(staged, &problems, callbacks, &verifyError, 80, 95);
        if (!verified || !problems.isEmpty()) {
            cleanup();
            if (!verifyError.isOk()) {
                if (error) *error = verifyError;
            } else {
                failWith(contracts::StorageErrorCode::CorruptData,
                         QStringLiteral("安装后校验失败: %1").arg(problems.join(QStringLiteral("; "))),
                         staging);
            }
            return false;
        }
    }
    if (callbacks.progress) callbacks.progress(95, QStringLiteral("发布离线包"));
    if (!publishDirectory(staging, target, options.replaceExisting, error)) return false;
    if (callbacks.progress) callbacks.progress(100, QStringLiteral("离线包已安装"));
    if (callbacks.log) {
        callbacks.log(QStringLiteral("已安装离线包 %1@%2（%3 个文件，%4 字节）")
                          .arg(info.id, info.version)
                          .arg(info.files.size())
                          .arg(info.totalBytes));
    }
    return true;
}

bool OfflinePackageStore::createPackage(const QString& sourcePath, const QString& outputDirectory,
                                        const contracts::PackageBuildSpec& spec,
                                        const contracts::StorageCallbacks& callbacks,
                                        bool replaceExisting, contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutationMutex_);
    return OfflinePackage::build(sourcePath, outputDirectory, spec, callbacks, replaceExisting, error);
}

bool OfflinePackageStore::removePackage(const QString& packageId, contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutationMutex_);
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    const QString target = installedPackageDirectory(packageId);
    const QFileInfo targetInfo(target);
    if (!targetInfo.exists()) {
        contracts::OfflinePackageInfo bundled;
        if (findPackage(packageId, &bundled, nullptr)) {
            return fail(error, contracts::StorageErrorCode::PermissionDenied,
                        QStringLiteral("随应用分发的离线包为只读，不能删除"), target);
        }
        return fail(error, contracts::StorageErrorCode::NotFound,
                    QStringLiteral("离线包未安装"), packageId);
    }
    if (targetInfo.isSymLink() || !targetInfo.isDir()) {
        return fail(error, contracts::StorageErrorCode::IoError,
                    QStringLiteral("安装目录不是普通目录，拒绝递归删除"), target);
    }
    const QString trash = paths_.userPackageRoot + QLatin1Char('/') + QLatin1Char('.') +
                          packageId + QStringLiteral(".trash-") + uniqueSuffix();
    if (!QDir().rename(target, trash)) {
        return fail(error, contracts::StorageErrorCode::IoError,
                    QStringLiteral("无法移动安装目录到回收路径"), target);
    }
    if (!removeTree(trash, error)) {
        return fail(error, contracts::StorageErrorCode::IoError,
                    QStringLiteral("离线包已隐藏但删除失败"), trash);
    }
    return true;
}

bool OfflinePackageStore::verifyPackage(const QString& packageId, QStringList* problems,
                                        const contracts::StorageCallbacks& callbacks,
                                        contracts::StorageError* error) const {
    if (error) error->clear();
    if (problems) problems->clear();
    contracts::OfflinePackageInfo info;
    if (!findPackage(packageId, &info, error)) return false;
    if (problems) problems->clear();
    if (!verifyDirectory(info, problems, callbacks, error, 0, 95)) return false;
    if (callbacks.progress) callbacks.progress(100, QStringLiteral("校验完成"));
    return problems == nullptr || problems->isEmpty();
}

bool OfflinePackageStore::verifyDirectory(const contracts::OfflinePackageInfo& info,
                                          QStringList* problems,
                                          const contracts::StorageCallbacks& callbacks,
                                          contracts::StorageError* error, int progressFrom,
                                          int progressTo) const {
    const int total = info.files.size();
    const int span = progressTo - progressFrom;
    for (int index = 0; index < total; ++index) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            return fail(error, contracts::StorageErrorCode::Cancelled, QStringLiteral("校验已取消"),
                        info.rootPath);
        }
        const contracts::OfflineFileInfo& file = info.files.at(index);
        const QString path = info.rootPath + QLatin1Char('/') + file.path;
        const int from = total == 0 ? progressFrom : progressFrom + (span * index) / total;
        const int to = total == 0 ? progressTo : progressFrom + (span * (index + 1)) / total;
        const QFileInfo entry(path);
        if (!entry.isFile() || entry.isSymLink() || !isPathInsideCanonical(info.rootPath, path)) {
            if (problems) {
                problems->append(QStringLiteral("%1: 缺失、为符号链接或越出包目录").arg(file.path));
            }
            continue;
        }
        if (entry.size() != file.bytes) {
            if (problems) {
                problems->append(QStringLiteral("%1: 长度 %2 与清单 %3 不一致")
                                     .arg(file.path)
                                     .arg(entry.size())
                                     .arg(file.bytes));
            }
            continue;
        }
        contracts::StorageError hashError;
        qint64 bytes = 0;
        const QString actual = sha256File(path, &bytes, callbacks, from, to, &hashError);
        if (actual.isEmpty()) {
            if (hashError.code == contracts::StorageErrorCode::Cancelled) {
                return fail(error, contracts::StorageErrorCode::Cancelled, QStringLiteral("校验已取消"),
                            path);
            }
            if (problems) {
                problems->append(QStringLiteral("%1: 无法读取（%2）").arg(file.path, hashError.message));
            }
            continue;
        }
        if (actual.compare(file.sha256, Qt::CaseInsensitive) != 0) {
            if (problems) {
                problems->append(QStringLiteral("%1: SHA-256 不一致").arg(file.path));
            }
        }
    }
    if (callbacks.progress) callbacks.progress(progressTo, QStringLiteral("校验完成"));
    return true;
}

} // namespace p1::storage
