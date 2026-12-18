#pragma once
// 离线包版本比对、增量更新计划与文件接收（本模块内部实现，不属于公共契约）。
// 公共值类型（PackageUpdatePlan 等）定义在 include/contracts/StorageTypes.h。

#include "OfflinePackage.h"
#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QString>

namespace p1::storage {

using p1::contracts::OfflineFileInfo;
using p1::contracts::OfflinePackageInfo;
using p1::contracts::PackageSourceReader;
using p1::contracts::PackageUpdateOptions;
using p1::contracts::PackageUpdatePlan;
using p1::contracts::StorageCallbacks;
using p1::contracts::StorageError;

// 由本地已安装包（可为 nullptr）与候选包清单生成增量更新计划：
//   - 逐文件比对 path/bytes/sha256，得到 Added/Modified/Removed/Unchanged；
//   - 版本关系用 relatePackageVersions() 判定，再结合内容差异决定更新动作。
PackageUpdatePlan buildPackageUpdatePlan(const OfflinePackageInfo* installed,
                                         const OfflinePackageInfo& candidate,
                                         const PackageUpdateOptions& options);

// 从来源流式接收一个包内文件到 destination，支持断点续传：
//   - partialPath 已存在且长度不超过清单时，先复用其前缀（同时计算哈希），
//     再从该偏移向 source 续传；长度或哈希不符则丢弃重传；
//   - 收齐后核对长度与 SHA-256，成功则把 partialPath 移动到 destination；
//   - 失败/取消时保留 partialPath 供下次续传（长度溢出或哈希不符时删除）。
bool receivePackageFile(const PackageSourceReader& source, const QString& packageId,
                        const OfflineFileInfo& entry, const QString& partialPath,
                        const QString& destination, const StorageCallbacks& callbacks,
                        int progressFrom, int progressTo, StorageError* error);

} // namespace p1::storage
