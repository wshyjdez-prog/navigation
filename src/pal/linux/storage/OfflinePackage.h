#pragma once
// 离线包清单（manifest.json）的解析、校验、序列化与建包。
// 格式：schema = "p1-offline-package/1"，目录布局：
//   <packageDir>/manifest.json
//   <packageDir>/<files[].path ...>
// 清单是包内唯一可信入口；路径、长度与 SHA-256 都必须通过校验。

#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace p1::storage {

using p1::contracts::OfflineFileInfo;
using p1::contracts::OfflinePackageInfo;
using p1::contracts::PackageBuildSpec;
using p1::contracts::PackageSource;
using p1::contracts::StorageCallbacks;
using p1::contracts::StorageError;
using p1::contracts::makeStorageError;

inline constexpr const char* kOfflinePackageSchema = "p1-offline-package/1";
inline constexpr int kOfflineManifestMaxBytes = 4 * 1024 * 1024;
inline constexpr int kOfflineMaxFiles = 4096;

class OfflinePackage {
public:
    OfflinePackage() = delete;

    static bool isSafePackageId(const QString& id, QString* reason = nullptr);
    static int versionCodeFromString(const QString& version);

    // 扫描 root 下的一级子目录：跳过隐藏目录与符号链接，解析 manifest.json，
    // 要求目录名与包 ID 一致；损坏条目写入 problems 并跳过，返回按目录名升序。
    // 已安装目录与 bundled/镜像目录共用这一套规则，保证列包语义一致。
    static QVector<OfflinePackageInfo> scanPackageRoot(const QString& root, PackageSource source,
                                                        QStringList* problems = nullptr);

    // 严格校验 schema/id/version/format/路径/长度/哈希/边界；未知字段忽略。
    static bool parseManifest(const QByteArray& json, OfflinePackageInfo* info, StorageError* error);
    // 读取 <packageDirectory>/manifest.json 并填充 rootPath/manifestPath。
    static bool readManifest(const QString& packageDirectory, OfflinePackageInfo* info,
                             StorageError* error);
    static QByteArray serializeManifest(const OfflinePackageInfo& info);

    // 从普通文件或目录创建一个可分发离线包：
    //   - 目录：递归复制全部普通文件（跳过 .git/.svn/.hg、manifest.json、系统垃圾文件）；
    //   - 文件：复制为 data/<原文件名>；
    //   - 全程流式计算 SHA-256，暂存目录成功后原子改名；replaceExisting=false 时目标已存在即失败。
    // 失败/取消时保留原目标目录（若存在）并清理暂存。
    static bool build(const QString& sourcePath, const QString& outputDirectory,
                      const PackageBuildSpec& spec, const StorageCallbacks& callbacks,
                      bool replaceExisting, StorageError* error);
};

} // namespace p1::storage
