#pragma once
// 存储 PAL 公共数据类型（2 号设计，1 号维护 include/contracts/）。
// 具体实现见 src/pal/linux/storage/（SQLite + 本地文件系统）。
//
// 约定：
//   - 坐标 WGS84 度，时间 Unix 毫秒（UTC），大小 qint64 字节；
//   - 包内路径一律使用 '/' 分隔的相对路径，禁止绝对路径、'..'、控制字符和符号链接；
//   - 错误码稳定，message 面向开发者且包含路径/原因，不作为程序判断依据。

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>
#include <functional>

namespace p1::contracts {

// 存储错误类别；消费方按 code 分支，不解析 message。
enum class StorageErrorCode : std::uint8_t {
    None = 0,
    NotOpen,             // 适配器尚未 open() 或已 close()
    InvalidArgument,     // 空 ID、越界坐标、非法相对路径等
    NotFound,            // 数据库记录/包/资源不存在
    AlreadyExists,       // 目标包已存在且未要求覆盖
    PermissionDenied,    // 只读包被要求删除、文件系统权限不足
    IoError,             // 打开/读取/写入/改名/删除失败
    DatabaseError,       // 其他 SQLite 错误
    CorruptData,         // 清单/哈希/长度/数据库完整性不符
    UnsupportedVersion,  // 清单 schema 或数据库 user_version 高于本程序
    Busy,                // SQLite 被其他连接占用，超时
    Cancelled            // 调用方通过 callbacks.cancelled() 取消
};

const char* toString(StorageErrorCode code);

struct StorageError {
    StorageErrorCode code = StorageErrorCode::None;
    QString message;
    QString path;

    bool isOk() const { return code == StorageErrorCode::None; }
    void clear() {
        code = StorageErrorCode::None;
        message.clear();
        path.clear();
    }
    // 面向日志的完整描述；不要把 message 当成稳定的接口字段。
    QString toString() const;
};

inline StorageError makeStorageError(StorageErrorCode code, const QString& message,
                                     const QString& path = QString()) {
    StorageError error;
    error.code = code;
    error.message = message;
    error.path = path;
    return error;
}

// 长耗时操作（安装/校验/建包）的进度、日志与取消回调。
// 回调在调用线程执行；cancelled 必须线程安全（GUI 侧通常轮询原子标志）。
// progress 为 0–100 的单调粗粒度百分比，stage 是可直接展示的中文短语。
struct StorageCallbacks {
    std::function<void(int percent, const QString& stage)> progress;
    std::function<void(const QString& message)> log;
    std::function<bool()> cancelled;
};

// 一个离线包内的文件条目；path 相对包根目录。
// | 字段      | 类型   | 单位 | 可选 | 说明                                   |
// | path      | QString | —   | 否   | POSIX 相对路径，如 data/roads.json     |
// | bytes     | qint64 | 字节 | 否   | 文件长度，读取时用于快速发现截断/篡改 |
// | sha256    | QString | —   | 否   | 小写十六进制 64 字符，安装与校验使用   |
// | role      | QString | —   | 是   | map/poi/metadata 等语义角色            |
// | mediaType | QString | —   | 是   | application/json 等 MIME 提示          |
struct OfflineFileInfo {
    QString path;
    qint64 bytes = 0;
    QString sha256;
    QString role;
    QString mediaType;
};

// 离线包的来源：随应用安装的只读包，或用户数据目录下的已安装包。
enum class PackageSource : std::uint8_t { Bundled = 0, Installed = 1 };

const char* toString(PackageSource source);

// 离线包描述（由 manifest.json 解析并补充运行时来源）。
// | 字段        | 类型             | 说明                                      |
// | id          | QString          | 稳定包 ID，也是目录名，[A-Za-z0-9_-]{1,64} |
// | version     | QString          | 展示/比较用版本字符串                     |
// | versionCode | int              | 单调递增整数，用于更新比较；缺省由版本推导 |
// | format      | QString          | osmx/osm-sqlite/p1-json 等资源格式        |
// | files       | QVector          | 包内文件清单，读取接口只接受清单内路径    |
// | source      | PackageSource    | 运行时来源，不写入 manifest               |
// | rootPath    | QString          | 包目录绝对路径                            |
struct OfflinePackageInfo {
    QString id;
    QString name;
    QString version;
    int versionCode = 0;
    QString format;
    QString description;
    QString license;
    QString attribution;
    QString createdAt; // ISO-8601 UTC
    bool hasBounds = false;
    double minLat = 0.0;
    double minLon = 0.0;
    double maxLat = 0.0;
    double maxLon = 0.0;
    qint64 totalBytes = 0;
    QVector<OfflineFileInfo> files;
    PackageSource source = PackageSource::Bundled;
    QString rootPath;
    QString manifestPath;
};

struct PackageInstallOptions {
    // 目标 ID 已存在时：false 返回 AlreadyExists；true 先备份旧目录再原子替换。
    bool replaceExisting = false;
    // 复制完成后重新读取校验哈希（默认 true）。大包可关闭以缩短安装时间。
    bool verifyAfterInstall = true;
};

// 建包参数：从普通文件/目录生成一个可分发离线包。
// versionCode<=0 时由 version 推导；bounds 可选但必须四项齐全。
struct PackageBuildSpec {
    QString id;
    QString name;
    QString version;
    int versionCode = 0;
    QString format;
    QString description;
    QString license;
    QString attribution;
    bool hasBounds = false;
    double minLat = 0.0;
    double minLon = 0.0;
    double maxLat = 0.0;
    double maxLon = 0.0;
};

// 用户偏好（SQLite preferences 表）。
struct PreferenceEntry {
    QString scope;
    QString key;
    QString value;
    qint64 updatedAtMs = 0;
};

// 收藏地点（SQLite favorites 表）。
struct FavoritePlace {
    qint64 id = 0; // 0 表示新增；成功后返回数据库 ID
    QString name;
    QString address;
    double lat = 0.0;
    double lon = 0.0;
    QString note;
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
};

// 历史记录（SQLite history 表）；位置可选，例如只记录搜索词。
struct HistoryEntry {
    qint64 id = 0;
    QString kind;  // route/search/place/view 等调用方定义类别
    QString label; // 展示文本
    bool hasPosition = false;
    double lat = 0.0;
    double lon = 0.0;
    QString payload; // 调用方自定义 JSON/文本，存储层不解释
    qint64 occurredAtMs = 0;
};

// 本地目录布局（值类型，可复制；不依赖 QObject）。
// 默认：dataRoot = AppLocalDataLocation，databaseFile = <dataRoot>/storage.db，
// userPackageRoot = <dataRoot>/offline，cacheRoot = CacheLocation/storage。
struct StoragePaths {
    QString dataRoot;
    QString databaseFile;
    QString userPackageRoot;
    QString cacheRoot;
    // 只读离线包搜索根，按优先级排列；用户安装包始终优先于 bundled 包。
    QStringList bundledPackageRoots;

    // dataRootOverride 为空时使用 QStandardPaths；extraBundledRoots 追加在默认搜索根之后。
    static StoragePaths resolve(const QString& dataRootOverride = QString(),
                                const QStringList& extraBundledRoots = QStringList());
    // 创建 dataRoot/userPackageRoot/cacheRoot；POSIX 下尽力收紧为 0700。
    bool ensureDirectories(StorageError* error = nullptr) const;
    bool isValid() const { return !dataRoot.isEmpty() && !databaseFile.isEmpty(); }
};

} // namespace p1::contracts

Q_DECLARE_METATYPE(p1::contracts::StorageErrorCode)
Q_DECLARE_METATYPE(p1::contracts::StorageError)
Q_DECLARE_METATYPE(p1::contracts::OfflinePackageInfo)
