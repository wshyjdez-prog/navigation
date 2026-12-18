#pragma once
// 存储 PAL 抽象契约（StorageAdapter，2 号主责）。
//
// 实现：p1::storage::LinuxStorageAdapter（src/pal/linux/storage/），
// 底层为 SQLite（用户偏好/收藏/历史等结构化本地数据）+ 本地文件系统
// （离线资源包，随应用安装或安装到用户数据目录）。
//
// ① 能力边界
//   - 离线包：列目录、读 manifest、按清单读取资源、返回本地文件路径、
//     从目录安装、校验、删除；包内容只读，不得由消费者修改。
//   - 离线包下载/更新：通过 PackageSourceReader（传输缝）读取 G7 来源的候选包，
//     版本比对后按“文件级增量”只传输新增/修改文件，未变化文件复用本地副本；
//     部分传输保留在 cache 中可续传，成功后原子发布并校验，失败保留旧版本。
//   - 用户数据：偏好、收藏、历史记录的增删改查，全部经 SQLite 事务。
//   - 不负责：地图解析、坐标转换、瓦片生成、UI；具体下载协议由 PackageSourceReader
//     的实现承担（G7/X07 协议确认后新增一个实现即可，调用方与本契约不变）。
//
// ② 线程与生命周期
//   - 适配器由创建者（通常为应用装配层）独占持有，open() 成功后使用，close() 后失效。
//   - 实例内部串行化 SQLite 访问，可被多个线程调用；安装/更新/校验/删除包会持有写锁，
//     不要在 GUI 线程执行大包安装或更新，应使用 AsyncStorageService（见
//     pal/linux/storage/AsyncStorageService.h）或自行在工作线程调用并回报进度。
//   - 读取接口与 removePackage()/updateFromSource() 不可并发：调用方负责在替换前停止读取。
//   - 所有返回的 QString 路径在包被删除或更新后失效；消费者不要长期缓存路径。
//
// ③ 完整性
//   - 安装/更新时按清单逐文件校验长度和 SHA-256，暂存目录成功后原子改名；
//   - 随应用分发的 bundled 包只读，removePackage() 对它们返回 PermissionDenied；
//   - 读取时只校验清单内的路径与长度，显式完整性复核调用 verifyPackage()。

#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

class QIODevice;

namespace p1::contracts {

// 离线包来源读取器：下载/更新的传输缝（G7/X07 接入点）。
// 当前实现为 LocalMirrorPackageSource（本地镜像目录或 file:// URL，完全离线可用）。
// 未来的 HTTP 下载器只需实现同一接口，OfflineStore::planUpdate()/updateFromSource()
// 与调用方代码无需改动。
class PackageSourceReader {
public:
    virtual ~PackageSourceReader() = default;

    // 面向日志的来源描述，例如 "local-mirror:/srv/p1-offline"。
    virtual QString describe() const = 0;
    // 来源中可用的候选包；损坏条目跳过并写入 problems。
    virtual QVector<OfflinePackageInfo> listPackages(QStringList* problems = nullptr,
                                                     StorageError* error = nullptr) const = 0;
    virtual bool packageInfo(const QString& packageId, OfflinePackageInfo* info,
                             StorageError* error = nullptr) const = 0;
    // 把包内文件从 offset 起顺序写入 destination，返回写入字节数，失败返回 -1。
    // 实现必须核对路径在自身清单内，并在每个数据块之间检查 callbacks.cancelled()。
    virtual qint64 readRange(const QString& packageId, const QString& relativePath, qint64 offset,
                             QIODevice* destination, const StorageCallbacks& callbacks,
                             int progressFrom, int progressTo, StorageError* error = nullptr) const = 0;
};

// 离线包读取、建包与安装接口。
class OfflineStore {
public:
    virtual ~OfflineStore() = default;

    // 扫描 bundled 与用户安装目录，按 ID 去重（安装包覆盖同名 bundled 包）。
    // 损坏条目跳过并写入 problems，不影响其他包；返回按 ID 升序。
    virtual QVector<OfflinePackageInfo> listPackages(QStringList* problems = nullptr,
                                                     StorageError* error = nullptr) const = 0;
    virtual bool packageInfo(const QString& packageId, OfflinePackageInfo* info,
                             StorageError* error = nullptr) const = 0;

    // 仅接受 manifest 中列出的相对路径；返回完整文件内容（适合小型元数据/POI）。
    virtual bool readResource(const QString& packageId, const QString& relativePath,
                              QByteArray* bytes, StorageError* error = nullptr) const = 0;
    // 返回已校验的本地绝对路径，供 OsmxParser/SQLite 等按文件消费（地图等大资源）。
    // 返回空字符串表示失败。
    virtual QString resourcePath(const QString& packageId, const QString& relativePath,
                                 StorageError* error = nullptr) const = 0;

    // 安装一个含 manifest.json 的目录。复制到 <userPackageRoot>/.<id>.staging-*，
    // 校验通过后原子改名；取消/失败/异常均清理暂存目录。
    virtual bool installPackage(const QString& sourceDirectory,
                                const PackageInstallOptions& options = PackageInstallOptions(),
                                const StorageCallbacks& callbacks = StorageCallbacks(),
                                StorageError* error = nullptr) = 0;
    // 从普通文件或目录生成可分发离线包（写入 outputDirectory，目录名建议与 id 一致）；
    // 生成后可直接交给 installPackage()，或放入 resources/offline 随应用分发。
    virtual bool createPackage(const QString& sourcePath, const QString& outputDirectory,
                               const PackageBuildSpec& spec,
                               const StorageCallbacks& callbacks = StorageCallbacks(),
                               bool replaceExisting = false,
                               StorageError* error = nullptr) = 0;
    // 只允许删除用户安装包；bundled 包返回 PermissionDenied。
    virtual bool removePackage(const QString& packageId, StorageError* error = nullptr) = 0;
    // 重新读取清单并逐文件核对长度与 SHA-256；problems 收集全部问题。
    virtual bool verifyPackage(const QString& packageId, QStringList* problems = nullptr,
                               const StorageCallbacks& callbacks = StorageCallbacks(),
                               StorageError* error = nullptr) const = 0;

    // --- 版本比对与增量更新（G7 离线包下载、存储、更新） ---

    // 只读检查：比较来源候选包与本地已安装包，生成增量更新计划，不传输任何数据。
    // 未安装 → Install；候选更新 → Update；版本相同但内容不同 → Reinstall；
    // 候选更旧 → Blocked（options.allowDowngrade 时改为 Downgrade）。
    virtual bool planUpdate(const PackageSourceReader& source, const QString& packageId,
                            const PackageUpdateOptions& options, PackageUpdatePlan* plan,
                            StorageError* error = nullptr) const = 0;

    // 下载并按增量计划安装/更新：
    //   1. 读取来源清单，生成 PackageUpdatePlan（写入 plan，可为 nullptr）；
    //   2. 未变化文件从本地已安装包复用，只从 source 传输新增/修改的文件；
    //   3. 未完成的部分文件保留在 <cacheRoot>/downloads/<id>/，下次调用自动续传；
    //   4. 暂存目录逐文件校验后原子发布，可选二次校验；失败/取消保留旧版本。
    // UpToDate 直接返回 true（不产生 IO）；Blocked 返回 VersionConflict。
    virtual bool updateFromSource(const PackageSourceReader& source, const QString& packageId,
                                  const PackageUpdateOptions& options,
                                  const StorageCallbacks& callbacks, PackageUpdatePlan* plan = nullptr,
                                  StorageError* error = nullptr) = 0;

    // 删除某个包的部分下载缓存（<cacheRoot>/downloads/<id>），用于用户取消或清理磁盘。
    virtual bool clearDownloadCache(const QString& packageId, StorageError* error = nullptr) = 0;
};

// SQLite 用户本地数据接口（偏好/收藏/历史）。
class UserStore {
public:
    virtual ~UserStore() = default;

    // 偏好：scope 用于隔离页面/模块，key 在 scope 内唯一；value 原样保存 UTF-8。
    // preferences() 的 scope 为空时返回全部 scope，按 scope/key 升序。
    virtual bool setPreference(const QString& scope, const QString& key, const QString& value,
                               StorageError* error = nullptr) = 0;
    // 查询成功时返回 true；found 表示是否存在，不存在时 value 置空。
    virtual bool preference(const QString& scope, const QString& key, QString* value,
                            bool* found = nullptr, StorageError* error = nullptr) const = 0;
    virtual QVector<PreferenceEntry> preferences(const QString& scope,
                                                 StorageError* error = nullptr) const = 0;
    virtual bool removePreference(const QString& scope, const QString& key,
                                  StorageError* error = nullptr) = 0;

    // 收藏：lat/lon 必须是有限 WGS84 值；name 非空。成功返回 ID，失败返回 -1。
    virtual qint64 addFavorite(const FavoritePlace& place, StorageError* error = nullptr) = 0;
    virtual bool updateFavorite(const FavoritePlace& place, StorageError* error = nullptr) = 0;
    virtual bool removeFavorite(qint64 id, StorageError* error = nullptr) = 0;
    virtual QVector<FavoritePlace> favorites(StorageError* error = nullptr) const = 0;
    // 按 ID 查询单条收藏；不存在时返回 false，error.code = NotFound。
    virtual bool favorite(qint64 id, FavoritePlace* place,
                          StorageError* error = nullptr) const = 0;

    // 历史：limit<=0 表示不限制；按 occurredAtMs 倒序、同刻按 id 倒序。
    virtual qint64 addHistory(const HistoryEntry& entry, StorageError* error = nullptr) = 0;
    virtual QVector<HistoryEntry> history(int limit = 100, StorageError* error = nullptr) const = 0;
    // 只保留最近 keep 条，返回删除行数；keep<=0 等价 clearHistory()。
    virtual int trimHistory(int keep, StorageError* error = nullptr) = 0;
    virtual bool clearHistory(StorageError* error = nullptr) = 0;
    // 删除单条历史记录（例如用户在历史列表里左滑删除）；不存在时 error.code = NotFound。
    virtual bool removeHistory(qint64 id, StorageError* error = nullptr) = 0;
};

class StorageAdapter {
public:
    virtual ~StorageAdapter() = default;

    // 创建目录、打开数据库并升级 schema；可重复调用，已打开时直接返回 true。
    virtual bool open(StorageError* error = nullptr) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    virtual const StoragePaths& paths() const = 0;
    virtual OfflineStore& offline() = 0;
    virtual const OfflineStore& offline() const = 0;
    virtual UserStore& user() = 0;
    virtual const UserStore& user() const = 0;

    // 最近一次 open() 失败的副本；open() 成功后清空。包/用户数据接口的错误通过
    // 各自的 StorageError* 返回，不写入这里。线程安全。
    virtual StorageError lastError() const = 0;
};

} // namespace p1::contracts
