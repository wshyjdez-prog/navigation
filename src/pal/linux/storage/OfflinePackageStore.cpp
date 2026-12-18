#include "PackageBackend.h"
#include "OfflinePackageStore.h"

#include "OfflinePackage.h"
#include "PackageUpdate.h"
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
        for (const contracts::OfflinePackageInfo& info :
             OfflinePackage::scanPackageRoot(root, source, problems)) {
            if (packages.contains(info.id)) {
                if (source == contracts::PackageSource::Installed) {
                    // 用户安装包始终优先于同名 bundled 包。
                    packages.insert(info.id, info);
                } else {
                    const contracts::OfflinePackageInfo existing = packages.value(info.id);
                    // 开发树与安装目录常同时存在同一份包；版本一致时静默去重，只有内容不同才提示。
                    if (existing.versionCode != info.versionCode ||
                        existing.version != info.version) {
                        if (problems) {
                            problems->append(
                                QStringLiteral("%1: 与已发现的包 '%2' 版本不同（%3 vs %4），忽略")
                                    .arg(info.rootPath, info.id, info.version, existing.version));
                        }
                    }
                }
                continue;
            }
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

    // 文件经 libarchive 写入暂存目录（DEC-20261201-1-offline-package-01）：
    // 逐文件按清单长度与 SHA-256 校验，并写入规范化 manifest.json。
    contracts::StorageError stageError;
    if (!stagePackageFiles(info, OfflinePackage::serializeManifest(info), staging,
                           callbacks, 5, 80, &stageError)) {
        cleanup();
        if (stageError.code == contracts::StorageErrorCode::Cancelled) {
            return failWith(contracts::StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
        }
        if (error) *error = stageError;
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

QString OfflinePackageStore::downloadCacheDirectory(const QString& packageId) const {
    return paths_.cacheRoot + QStringLiteral("/downloads/") + packageId;
}

bool OfflinePackageStore::planUpdate(const contracts::PackageSourceReader& source,
                                     const QString& packageId,
                                     const contracts::PackageUpdateOptions& options,
                                     contracts::PackageUpdatePlan* plan,
                                     contracts::StorageError* error) const {
    if (error) error->clear();
    if (!plan) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("输出参数为空"));
    }
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    contracts::OfflinePackageInfo candidate;
    if (!source.packageInfo(packageId, &candidate, error)) return false;
    if (candidate.id != packageId) {
        return fail(error, contracts::StorageErrorCode::CorruptData,
                    QStringLiteral("来源返回的包 ID '%1' 与请求 '%2' 不一致")
                        .arg(candidate.id, packageId),
                    packageId);
    }
    contracts::OfflinePackageInfo installed;
    const bool hasInstalled = findPackage(packageId, &installed, nullptr);
    *plan = buildPackageUpdatePlan(hasInstalled ? &installed : nullptr, candidate, options);
    plan->installedReadOnly =
        hasInstalled && installed.source == contracts::PackageSource::Bundled;
    return true;
}

bool OfflinePackageStore::updateFromSource(const contracts::PackageSourceReader& source,
                                           const QString& packageId,
                                           const contracts::PackageUpdateOptions& options,
                                           const contracts::StorageCallbacks& callbacks,
                                           contracts::PackageUpdatePlan* plan,
                                           contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutationMutex_);
    auto failWith = [&](contracts::StorageErrorCode code, const QString& message,
                        const QString& path) { return fail(error, code, message, path); };

    if (!paths_.isValid()) {
        return failWith(contracts::StorageErrorCode::InvalidArgument,
                        QStringLiteral("StoragePaths 未初始化"), QString());
    }
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return failWith(contracts::StorageErrorCode::InvalidArgument,
                        QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    contracts::OfflinePackageInfo candidate;
    if (!source.packageInfo(packageId, &candidate, error)) return false;
    if (candidate.id != packageId) {
        return failWith(contracts::StorageErrorCode::CorruptData,
                        QStringLiteral("来源返回的包 ID '%1' 与请求 '%2' 不一致")
                            .arg(candidate.id, packageId),
                        packageId);
    }
    if (!ensureDirectory(paths_.userPackageRoot, error)) return false;

    contracts::OfflinePackageInfo installed;
    const bool hasInstalled = findPackage(packageId, &installed, nullptr);
    PackageUpdatePlan current =
        buildPackageUpdatePlan(hasInstalled ? &installed : nullptr, candidate, options);
    current.installedReadOnly =
        hasInstalled && installed.source == contracts::PackageSource::Bundled;
    if (plan) *plan = current;

    if (callbacks.progress) {
        callbacks.progress(2, QStringLiteral("检查更新：%1").arg(current.summary()));
    }
    if (current.action == contracts::PackageUpdateAction::UpToDate) {
        if (callbacks.progress) callbacks.progress(100, QStringLiteral("已是最新版本"));
        return true;
    }
    if (current.action == contracts::PackageUpdateAction::Blocked) {
        return failWith(contracts::StorageErrorCode::VersionConflict,
                        QStringLiteral("候选版本 %1 低于已安装版本 %2，且未允许降级")
                            .arg(current.availableVersion, current.installedVersion),
                        packageId);
    }
    if (callbacks.cancelled && callbacks.cancelled()) {
        return failWith(contracts::StorageErrorCode::Cancelled, QStringLiteral("更新已取消"),
                        packageId);
    }

    const QString target = installedPackageDirectory(packageId);
    const QString staging = paths_.userPackageRoot + QLatin1Char('/') + QLatin1Char('.') +
                            packageId + QStringLiteral(".staging-") + uniqueSuffix();
    if (!ensureDirectory(staging, error)) return false;
    auto cleanup = [&]() {
        contracts::StorageError ignored;
        removeTree(staging, &ignored);
    };

    // 只有本地确实有同名包、且允许复用时，才从旧目录复制未变化文件。
    const bool canReuse = options.reuseUnchangedFiles && hasInstalled && !installed.rootPath.isEmpty();
    const qint64 totalBytes = std::max<qint64>(candidate.totalBytes, 1);
    qint64 doneBytes = 0;
    bool cancelled = false;

    for (const contracts::OfflineFileInfo& file : candidate.files) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            cancelled = true;
            break;
        }
        const QString destination = staging + QLatin1Char('/') + file.path;
        const int from = 3 + static_cast<int>((92 * doneBytes) / totalBytes);
        const int to = 3 + static_cast<int>((92 * (doneBytes + file.bytes)) / totalBytes);

        bool reused = false;
        if (canReuse) {
            contracts::OfflineFileInfo local;
            if (packageFileEntry(installed, file.path, &local) && local.bytes == file.bytes &&
                local.sha256.compare(file.sha256, Qt::CaseInsensitive) == 0) {
                CopyFileRequest request;
                request.source = installed.rootPath + QLatin1Char('/') + file.path;
                request.destination = destination;
                request.label = file.path;
                request.expectedBytes = file.bytes;
                request.expectedSha256 = file.sha256;
                request.progressFrom = from;
                request.progressTo = to;
                contracts::StorageError copyError;
                if (copyFileHashed(request, callbacks, nullptr, nullptr, &copyError)) {
                    reused = true;
                } else if (copyError.code == contracts::StorageErrorCode::Cancelled) {
                    cancelled = true;
                    break;
                } else if (callbacks.log) {
                    // 本地副本损坏或被改动：退回从来源重新下载同一文件。
                    callbacks.log(QStringLiteral("本地文件不可复用，改为下载 %1（%2）")
                                      .arg(file.path, copyError.message));
                }
            }
        }
        if (!reused) {
            const QString partial = downloadCacheDirectory(packageId) + QLatin1Char('/') + file.path;
            contracts::StorageError receiveError;
            if (!receivePackageFile(source, packageId, file, partial, destination, callbacks, from,
                                    to, &receiveError)) {
                cleanup();
                if (receiveError.code == contracts::StorageErrorCode::Cancelled) {
                    return failWith(contracts::StorageErrorCode::Cancelled,
                                    QStringLiteral("更新已取消（部分文件保留供续传）"), file.path);
                }
                if (error) *error = receiveError;
                return false;
            }
        }
        doneBytes += file.bytes;
    }
    if (cancelled) {
        cleanup();
        return failWith(contracts::StorageErrorCode::Cancelled,
                        QStringLiteral("更新已取消（部分文件保留供续传）"), packageId);
    }

    if (callbacks.progress) callbacks.progress(96, QStringLiteral("写入清单"));
    if (!writeFileAtomic(staging + QStringLiteral("/manifest.json"),
                         OfflinePackage::serializeManifest(candidate), error)) {
        cleanup();
        return false;
    }
    if (options.verifyAfterUpdate) {
        contracts::OfflinePackageInfo staged = candidate;
        staged.rootPath = staging;
        staged.manifestPath = staging + QStringLiteral("/manifest.json");
        QStringList problems;
        contracts::StorageError verifyError;
        if (!verifyDirectory(staged, &problems, callbacks, &verifyError, 96, 99) ||
            !problems.isEmpty()) {
            cleanup();
            if (!verifyError.isOk()) {
                if (error) *error = verifyError;
                return false;
            }
            return failWith(contracts::StorageErrorCode::CorruptData,
                            QStringLiteral("更新后校验失败: %1")
                                .arg(problems.join(QStringLiteral("; "))),
                            staging);
        }
    }
    if (callbacks.progress) callbacks.progress(99, QStringLiteral("发布离线包"));
    const QFileInfo targetInfo(target);
    if (!publishDirectory(staging, target, targetInfo.exists() || targetInfo.isSymLink(), error)) {
        return false;
    }
    // 发布成功后该包的下载缓存已无用途。
    {
        contracts::StorageError ignored;
        removeTree(downloadCacheDirectory(packageId), &ignored);
    }
    if (callbacks.progress) callbacks.progress(100, QStringLiteral("离线包已更新"));
    if (callbacks.log) {
        callbacks.log(QStringLiteral("%1（来源 %2）").arg(current.summary(), source.describe()));
    }
    return true;
}

bool OfflinePackageStore::clearDownloadCache(const QString& packageId,
                                             contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutationMutex_);
    QString reason;
    if (!OfflinePackage::isSafePackageId(packageId, &reason)) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("包 ID 不合法: %1").arg(reason), packageId);
    }
    return removeTree(downloadCacheDirectory(packageId), error);
}

} // namespace p1::storage
