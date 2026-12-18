#pragma once
// 离线包仓库：随应用安装的只读 bundled 包 + 用户数据目录下的已安装包。
// 包内容不可变；安装/替换通过暂存目录 + 原子改名发布。

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QString>
#include <QVector>

#include <mutex>

namespace p1::storage {

class OfflinePackageStore final : public p1::contracts::OfflineStore {
public:
    explicit OfflinePackageStore(p1::contracts::StoragePaths paths);

    QVector<p1::contracts::OfflinePackageInfo> listPackages(
        QStringList* problems = nullptr, p1::contracts::StorageError* error = nullptr) const override;
    bool packageInfo(const QString& packageId, p1::contracts::OfflinePackageInfo* info,
                     p1::contracts::StorageError* error = nullptr) const override;
    bool readResource(const QString& packageId, const QString& relativePath, QByteArray* bytes,
                      p1::contracts::StorageError* error = nullptr) const override;
    QString resourcePath(const QString& packageId, const QString& relativePath,
                         p1::contracts::StorageError* error = nullptr) const override;
    bool installPackage(const QString& sourceDirectory,
                        const p1::contracts::PackageInstallOptions& options,
                        const p1::contracts::StorageCallbacks& callbacks,
                        p1::contracts::StorageError* error = nullptr) override;
    bool createPackage(const QString& sourcePath, const QString& outputDirectory,
                       const p1::contracts::PackageBuildSpec& spec,
                       const p1::contracts::StorageCallbacks& callbacks, bool replaceExisting,
                       p1::contracts::StorageError* error = nullptr) override;
    bool removePackage(const QString& packageId, p1::contracts::StorageError* error = nullptr) override;
    bool verifyPackage(const QString& packageId, QStringList* problems,
                       const p1::contracts::StorageCallbacks& callbacks,
                       p1::contracts::StorageError* error = nullptr) const override;

    // --- 版本比对与增量更新（G7 离线包下载/存储/更新） ---
    bool planUpdate(const p1::contracts::PackageSourceReader& source, const QString& packageId,
                    const p1::contracts::PackageUpdateOptions& options,
                    p1::contracts::PackageUpdatePlan* plan,
                    p1::contracts::StorageError* error = nullptr) const override;
    bool updateFromSource(const p1::contracts::PackageSourceReader& source, const QString& packageId,
                          const p1::contracts::PackageUpdateOptions& options,
                          const p1::contracts::StorageCallbacks& callbacks,
                          p1::contracts::PackageUpdatePlan* plan = nullptr,
                          p1::contracts::StorageError* error = nullptr) override;
    bool clearDownloadCache(const QString& packageId,
                            p1::contracts::StorageError* error = nullptr) override;

    const p1::contracts::StoragePaths& paths() const { return paths_; }
    QString installedPackageDirectory(const QString& packageId) const;
    // 部分下载文件的缓存目录（<cacheRoot>/downloads/<id>）。
    QString downloadCacheDirectory(const QString& packageId) const;

private:
    bool findPackage(const QString& packageId, p1::contracts::OfflinePackageInfo* info,
                     p1::contracts::StorageError* error) const;
    bool verifyDirectory(const p1::contracts::OfflinePackageInfo& info, QStringList* problems,
                         const p1::contracts::StorageCallbacks& callbacks,
                         p1::contracts::StorageError* error, int progressFrom = 0,
                         int progressTo = 95) const;

    p1::contracts::StoragePaths paths_;
    mutable std::mutex mutationMutex_;
};

} // namespace p1::storage
