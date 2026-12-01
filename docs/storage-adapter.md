# StorageAdapter 存储适配层（2 号）

状态：**本机开发环境预检通过，统一 Ubuntu 24.04 / Qt 6.4.2 复验未执行**（2026-12-01，Asia/Shanghai）。
负责人：2 号（数据导入、StorageAdapter、SQLite/本地文件、离线包、用户本地数据）。
代码入口：`src/pal/linux/storage/`，公共契约 `include/contracts/StorageAdapter.h`、`include/contracts/StorageTypes.h`。
CMake 目标：`p1_storage`（STATIC）、`p1-storage-cli`、`p1-storage-tests`（CTest 名 `storage-adapter`）。

本文只描述 StorageAdapter。语音、定位、导航状态机、偏航重算、模拟导航、地图渲染与页面均不在本模块范围内；G7/X07 的“下载/增量更新”协议仍未确认（见 `project.md` 第 5 节），本模块只实现随应用分发和本地安装/替换/校验，不声称完成 G7 协议。

## 1. 能力与边界

底层介质：

- **SQLite**：用户偏好、收藏地点、历史记录等结构化本地数据；单文件 `storage.db`，WAL、`busy_timeout=5000`、事务和 schema 版本迁移。
- **本地文件系统**：离线资源包（OSMX 路网、标准 OSM SQLite 缓存、POI/元数据等），按目录 + `manifest.json` 管理；随应用安装到 `share/p1-navigation/offline`，或安装到用户数据目录。

已实现：

| 能力 | 接口 |
| --- | --- |
| 打开/关闭适配器、schema 初始化 | `StorageAdapter::open()/close()/isOpen()` |
| 列离线包、读清单 | `OfflineStore::listPackages()/packageInfo()` |
| 读资源（内存或本地路径） | `OfflineStore::readResource()/resourcePath()` |
| 建包、安装、替换、删除、校验 | `OfflineStore::createPackage()`、`OfflinePackage::build()`、`installPackage()/removePackage()/verifyPackage()` |
| 偏好/收藏/历史 CRUD | `UserStore::setPreference()/preference()/preferences()/removePreference()`、`addFavorite()/updateFavorite()/removeFavorite()/favorites()`、`addHistory()/history()/trimHistory()/clearHistory()` |
| 诊断/建包/基准命令行 | `p1-storage-cli` |

明确不做：

- 不解析 OSM/OSMX 数据；消费者拿到 `resourcePath()` 后交给现有 `OsmxParser` 或标准 OSM 导入缓存读取。
- 不做 G7 的在线下载、断点续传、增量补丁和回滚协议；`manifest.json` 的 `version`/`versionCode`/`sha256` 已为后续协议保留字段。
- 不做瓦片缓存淘汰、加密、压缩或坐标转换。
- 不提供 UI；页面由 1 号在用户页中调用本契约。

## 2. 目录布局

运行期：

```text
<AppLocalDataLocation>/                    # Linux 默认 ~/.local/share/P1Linux/p1-navigation
├── storage.db                             # SQLite 用户数据（WAL 产生 -wal/-shm）
├── offline/                               # 用户安装的离线包（可写）
│   ├── <packageId>/                       # 已安装包（manifest.json + 文件）
│   ├── .<packageId>.staging-<uuid>/       # 安装暂存，成功后原子改名，列表不可见
│   ├── .<packageId>.backup-<uuid>/        # 覆盖安装的旧版本暂存，成功后删除
│   └── .<packageId>.trash-<uuid>/         # 删除暂存
└── imports/                               # 既有导入缓存（本模块不改动）

<prefix>/share/p1-navigation/offline/      # 随应用安装的只读 bundled 包
└── <packageId>/manifest.json + files
```

搜索顺序（`StoragePaths::resolve`）：

1. 环境变量 `P1_STORAGE_BUNDLED_DIR`（单目录，测试/便携覆盖）；
2. `<exe>/../share/p1-navigation/offline`（原生安装布局）；
3. `<exe>/offline`（便携/AppImage 布局）；
4. 编译期 `P1_STORAGE_DEV_OFFLINE_DIR`（开发树 `resources/offline`）；
5. 调用方追加的 `extraBundledRoots`。

用户安装包始终优先于同名 bundled 包；`listPackages()` 按 ID 去重。删除用户包后，同名 bundled 包会重新可见。

## 3. 离线包格式

一个包就是一个目录，唯一可信入口是 `manifest.json`：

```json
{
  "schema": "p1-offline-package/1",
  "id": "demo-basemap",
  "name": "示例离线底图",
  "version": "1.0.0",
  "versionCode": 10000,
  "format": "p1-json",
  "description": "P1 合成演示数据",
  "license": "CC0-1.0",
  "attribution": "P1 Linux 组（合成数据）",
  "createdAt": "2026-12-01T08:18:07.258Z",
  "bounds": {"minLat": 30.54, "minLon": 114.30, "maxLat": 30.55, "maxLon": 114.31},
  "files": [
    {
      "path": "data/roads.json",
      "bytes": 509,
      "sha256": "d993d5f3…",
      "role": "data",
      "mediaType": "application/json"
    }
  ]
}
```

| 字段 | 约束 |
| --- | --- |
| `schema` | 必须精确为 `p1-offline-package/1`，否则 `UnsupportedVersion` |
| `id` | `[A-Za-z0-9_-]{1,64}`，不得以点开头或使用 Windows 保留名；同时是目录名 |
| `version` | 1–64 字符，允许 `[A-Za-z0-9.+-_]`；`versionCode` 缺省由前三段数字推导（如 `1.2.3` → `10203`） |
| `format` | 资源格式提示，如 `osmx`、`osm-sqlite`、`p1-json`；1–32 字符 |
| `files[].path` | POSIX 相对路径；禁止绝对路径、`..`、反斜杠、盘符、控制字符、空段；不得是 `manifest.json` |
| `files[].bytes` | 非负整数，读取时与真实文件长度比对 |
| `files[].sha256` | 64 位十六进制，安装/校验时逐文件比对 |
| `files` | 1–4096 项；路径不得重复；总长度不得溢出 `qint64` |
| `bounds` | 可选；必须四项齐全且为合法 WGS84 范围 |

包内文件只读。消费者通过 `resourcePath()` 取得真实路径后自行打开（适合 OSMX/SQLite），或用 `readResource()` 读取小型 JSON/POI（单资源上限 512 MiB，超过请改用 `resourcePath()`）。

仓库内置示例：`resources/offline/demo-basemap/`，为**合成数据**，仅用于演示与自动测试，不是真实地图。

## 4. 读写与安装流程

### 4.1 读取

```cpp
#include "contracts/StorageAdapter.h"
#include "pal/linux/storage/LinuxStorageAdapter.h"

auto adapter = p1::storage::createLinuxStorageAdapter();
p1::contracts::StorageError error;
if (!adapter->open(&error)) { /* error.toString() */ }

QString path = adapter->offline().resourcePath("demo-basemap", "data/roads.json", &error);
QByteArray bytes;
adapter->offline().readResource("demo-basemap", "data/roads.json", &bytes, &error);
```

`resourcePath()` 会核对：路径在清单中、不是符号链接、真实路径仍在包目录内、长度与清单一致。哈希不在每次读取时重算；需要完整性复核时显式调用 `verifyPackage()`。

### 4.2 安装（含覆盖）

```cpp
p1::contracts::PackageInstallOptions options;
options.replaceExisting = true;      // 同 ID 已安装时先备份旧目录再原子替换
options.verifyAfterInstall = true;   // 复制后重新读取并校验哈希

p1::contracts::StorageCallbacks callbacks;
callbacks.progress = [](int percent, const QString& stage) { /* 0–100 */ };
callbacks.cancelled = [] { return false; };
adapter->offline().installPackage(packageDir, options, callbacks, &error);
```

流程：

1. 读取并严格校验源 `manifest.json`；确认每个条目都是源包内的普通文件、长度一致、真实路径不越界。
2. 在 `<userOffline>/.<id>.staging-<uuid>/` 中逐文件写入：由 libarchive `archive_write_disk` 落盘（`SECURE_NODOTDOT`/`SECURE_SYMLINKS`/`NO_OVERWRITE`，拒绝 `..`、经符号链接写入与覆盖），源文件单遍读取并计算 SHA-256 与清单比对，规范化 `manifest.json` 同样经 libarchive 写入；按字节回报进度并轮询取消（2026-12-01 起，`DEC-20261201-1-offline-package-01`，1 号授权修改，实现见 `src/pal/linux/storage/PackageBackend.cpp`）。
3. 写入规范化 `manifest.json`（使用已验证的内存模型，避免 TOCTOU）。
4. 可选地重新读取暂存目录做完整校验。
5. 目标已存在时：`replaceExisting=false` 返回 `AlreadyExists`；`true` 则把旧目录改名为隐藏备份，再把暂存目录原子改名为目标，最后删除备份；改名失败会回滚旧目录。
6. 取消、复制失败、校验失败、改名失败都会清理暂存；列表扫描忽略所有 `.` 开头的目录，因此不会看到半成品。

### 4.3 删除与校验

- `removePackage(id)` 只允许删除用户安装包；bundled 包返回 `PermissionDenied`。删除先把目录改名为 `.trash-*`，再递归删除。
- `verifyPackage(id)` 逐文件核对存在性、符号链接、长度和 SHA-256，返回问题列表；不会修改包。
- 多进程同时安装同一 ID 没有跨进程锁；建议由 1 号在应用层保证同一时刻只有一个安装任务。

## 5. 用户本地数据（SQLite）

`storage.db` 由 `PRAGMA user_version` 管理 schema，当前版本 1：

| 表 | 字段 | 说明 |
| --- | --- | --- |
| `preferences` | `scope, key, value, updated_at`，主键 `(scope,key)` | 页面/模块偏好；`INSERT OR REPLACE` 更新 |
| `favorites` | `id, name, address, lat, lon, note, created_at, updated_at` | 收藏地点；WGS84，按 `updated_at DESC` 返回 |
| `history` | `id, kind, label, has_position, lat, lon, payload, occurred_at` | 历史记录；位置可选，按时间倒序；`payload` 原样保存 |

- 时间统一 Unix 毫秒；未提供时写入当前时间。
- 坐标必须是有限 WGS84 值；名称/类别非空，文本有字节上限；SQL 全部预编译绑定。
- 所有公开方法内部用 `std::mutex` 串行化，可被多线程调用；写操作自动事务，失败回滚。
- schema 高于本程序支持版本时返回 `UnsupportedVersion`，不降级写入。
- `trimHistory(keep)` 只保留最近 `keep` 条；`keep<=0` 等价清空。

## 6. 建包与随应用分发

### 6.1 建包

```bash
# 目录源：递归复制普通文件（跳过隐藏文件、manifest.json、系统垃圾文件）
p1-storage-cli packages create \
  --source /path/to/dataset-dir \
  --output resources/offline/base-map \
  --id base-map --name "基础地图" --version 1.0.0 --format osmx \
  --license "ODbL-1.0" --attribution "© OpenStreetMap contributors"

# 单文件源：复制为 data/<原文件名>；test.osmx 可直接这样打包
p1-storage-cli packages create \
  --source /path/to/test.osmx \
  --output resources/offline/hubei-osmx \
  --id hubei-osmx --name "湖北路网" --version 1.0.0 --format osmx \
  --bounds 29.0,108.3,33.3,116.2
```

`packages create` 同样使用暂存目录 + 原子发布；`--replace` 覆盖已有输出。源文件哈希在复制单遍计算，清单最后写入。

库内调用（用户页面/下载器准备包时使用）：

```cpp
p1::contracts::PackageBuildSpec spec;
spec.id = "base-map";
spec.name = "基础地图";
spec.version = "1.0.0";
spec.format = "osmx";
adapter->offline().createPackage(sourcePath, outputDirectory, spec, callbacks,
                                 /*replaceExisting=*/false, &error);
adapter->offline().installPackage(outputDirectory, {}, callbacks, &error);
```

### 6.2 安装分发

`cmake --install` 会把整个 `resources/offline/` 安装到 `<prefix>/share/p1-navigation/offline/`。运行时 `<exe>/../share/p1-navigation/offline` 被自动搜索，无需配置环境变量。

```bash
cmake --install build --prefix /opt/p1-navigation
# /opt/p1-navigation/bin/p1-navigation
# /opt/p1-navigation/share/p1-navigation/offline/<id>/...
```

本机预检已用 `cmake --install` 验证：CLI、公共头、示例包均落到上述布局，安装后的 CLI 能从 `share` 找到 `demo-basemap`。

## 7. CMake 集成

根 `CMakeLists.txt` 已加入：

```cmake
add_subdirectory(src/pal/linux/storage)
```

模块目标：

- `p1_storage`：PUBLIC include `${repo}/src`、`${repo}/include`，PUBLIC `Qt6::Core`，PRIVATE `SQLite::SQLite3`；
- `p1-storage-cli`：安装到 `bin`；
- `p1-storage-tests`：仅在 `BUILD_TESTING` 下构建，CTest 名 `storage-adapter`。

依赖沿用项目已有的 `find_package(SQLite3 REQUIRED GLOBAL)` 与 `SQLite::SQLite3`，不新增 Qt SQL 模块或数据库插件依赖。2026-12-01 起安装暂存新增 libarchive（Ubuntu `libarchive-dev`，noble 3.7.2，BSD-2，经 pkg-config 导入 `PkgConfig::LIBARCHIVE`）；统一虚拟机需执行 `sudo apt install -y libarchive-dev`。Qt 侧只用 `Qt6::Core`，目标版本 6.4.2 的 API 均在 Qt 6.0 可用；未使用 Qt 6.5+ 接口。

消费方（1 号应用装配、3/5 号数据读取）在目标上执行 `target_link_libraries(<目标> PRIVATE p1_storage)` 后即可包含 `contracts/StorageAdapter.h` 与 `pal/linux/storage/LinuxStorageAdapter.h`。本模块不修改 `MainWindow`/页面/算法/渲染装配，避免越界。

## 8. 线程、所有权与错误

- `LinuxStorageAdapter` 由创建者（应用装配层）独占持有；`open()` 成功后使用，`close()` 后包/用户接口仍可调用，但会返回 `NotOpen` 或空结果。不要在读取期间 `close()`/删除包。
- SQLite 访问在 `UserDataStore` 内串行化；`open()`/`close()` 由适配器互斥保护。
- 安装/校验/删除包会持有写锁；安装大包应在工作线程执行，用 `StorageCallbacks::progress` 回报进度，`cancelled` 取消。
- 错误码见 `StorageErrorCode`：`NotFound`/`AlreadyExists`/`PermissionDenied`/`CorruptData`/`UnsupportedVersion`/`Busy`/`Cancelled` 等；`message` 含路径和原因，仅用于诊断。

## 9. 安全约定

- 包 ID 与包内相对路径在解析、安装、读取、删除前均校验，拒绝 `..`、绝对路径、盘符、控制字符和保留名。
- 安装前拒绝符号链接源文件；读取时同时做词法包含和 `canonicalFilePath` 包含检查，防止符号链接逃逸。
- 逐文件长度 + SHA-256 校验；清单 schema 版本不符直接拒绝。
- bundled 包只读；用户态包删除只走隐藏目录改名，避免留下半删状态。
- 不写入凭据、账号或私人轨迹；示例包为合成数据。

## 10. 验证结果

### 10.1 本机预检（2026-12-01）

环境：Windows 11 x86_64；Qt 6.11.0（MinGW 13.1.0）；CMake 3.30；SQLite 3.35.5（Qt 工具链自带）；Debug。**不是**统一 Ubuntu 验收环境，不能替代目标环境结果。

独立预检工程 `build-storage-precheck/`（`.gitignore` 已忽略 `/build*/`）：

- 配置、全量构建：退出码 0，`-Wall -Wextra -Wpedantic` 下 **0 warning**；另做 `Release + BUILD_TESTING=OFF` 构建，退出码 0、**0 warning**；
- `ctest -R storage-adapter`：**1/1 通过**，`p1-storage-tests` **20 passed / 0 failed / 0 skipped**（约 0.4 s）；
- `cmake --install --prefix <temp>`：CLI、公共头、`share/p1-navigation/offline/demo-basemap` 均安装成功；安装后的 CLI 能列出并校验 `demo-basemap`；
- CLI 冒烟：`info`、`packages list/verify/read/install`、`prefs set/get`、`favorites add`、`history add` 均退出码 0；
- 真实 `test.osmx`（49,356,479 B，SHA-256 `a9c4d90b…6467`）打包/校验/安装冒烟通过：`packages create` 0.77 s、`verify` 0.40 s、`install` 0.65 s（Windows 开发机、热缓存、单次，**非基准**）。大包未提交；只验证真实文件能被存储层打包并按清单读取，尚未与 `OsmxParser` 做消费联调；
- `p1-storage-cli bench --iterations 50`（开发机、1 MiB 资源，仅记录，不作验收对比）：

| 指标 | 样本 | 中位 | P95 |
| --- | --- | --- | --- |
| `listPackages` | 50 | 978 µs | 1325 µs |
| `resourcePath` | 50 | 2151 µs | 3143 µs |
| `readResource1MiB` | 25 | 3275 µs | 4178 µs |
| `setPreference` | 50 | 19 µs | 38 µs |
| `getPreference` | 50 | 4 µs | 5 µs |

测试覆盖：路径解析/目录创建、schema 与重开、偏好/收藏/历史 CRUD、多线程偏好写入、清单解析与 6 类非法输入、建包、安装/读取/删除、篡改源拒绝、取消清理、同 ID 覆盖、安装后篡改检测、未列资源拒绝、损坏清单跳过、bundled 只读、损坏 SQLite 拒绝。

### 10.2 统一 Ubuntu 24.04 / Qt 6.4.2（未执行）

当前宿主没有可用 Ubuntu 虚拟机/WSL/SSH 入口，Ubuntu 上的配置、构建、CTest 与桌面集成**未执行**，模块不能据此标“已完成”。恢复后执行：

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-13
cmake --build build -j1
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R storage-adapter --output-on-failure
./build/src/pal/linux/storage/p1-storage-cli info
./build/src/pal/linux/storage/p1-storage-cli packages verify demo-basemap
cmake --install build --prefix /tmp/p1-install
/tmp/p1-install/bin/p1-storage-cli info
```

已确认的潜在兼容点：仅用 Qt 6.0+ Core API；SQLite 用系统 `libsqlite3`；`QSaveFile`/`QDir::rename`/`QCryptographicHash` 为 Qt 5 起稳定接口。仍需在 Qt 6.4.2 实际编译确认 `QStringConverter` 等 CLI 头文件与编译器告警。

## 11. 未实现 / 后续

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| Ubuntu/Qt 6.4.2 构建与 CTest | 未验证 | 无可用虚拟机；恢复后按 10.2 执行 |
| 真实 `test.osmx` 打包/校验/安装 | 本机冒烟通过 | 49,356,479 B；Windows 单次 0.77/0.40/0.65 s，非基准；未与 `OsmxParser` 消费联调，大包未提交 |
| G7/X07 下载、增量更新、回滚协议 | 待外部确认 | 当前只做本地包格式与安装/替换；`version`/`versionCode`/`sha256` 可复用 |
| 应用内用户页面接入 | 由 1 号负责 | 偏好/收藏/历史接口已就绪，页面未接 |
| 导入缓存改用 StorageAdapter | 未开始 | 现有 `imports/` 布局保持不变，避免破坏既有导入回归 |
| 缓存淘汰/配额 | 未实现 | 不在本模块任务范围 |
| 多进程并发安装锁 | 未实现 | 建议应用层单实例或后续加锁文件 |
| Navit 对标 | 受阻（未测） | 见 `NAVIT-20261201-2-storage-adapter-01`；无统一 VM、无 Navit 基线 |

## 12. 文件清单

```text
include/contracts/StorageAdapter.h       # 抽象接口（OfflineStore/UserStore/StorageAdapter）
include/contracts/StorageTypes.h         # 值类型、错误码、回调、目录布局
src/pal/linux/storage/
├── CMakeLists.txt
├── StorageTypes.cpp
├── StorageIo.{h,cpp}              # 流式哈希/复制、原子写、路径安全
├── SqliteDatabase.{h,cpp}         # 连接/语句/事务/schema 版本/完整性
├── StoragePaths.{h,cpp}           # 目录布局与 bundled 搜索
├── OfflinePackage.{h,cpp}         # 清单解析/校验/序列化/建包
├── OfflinePackageStore.{h,cpp}    # 列包/读资源/安装/替换/删除/校验
├── UserDataStore.{h,cpp}          # SQLite 用户数据 CRUD
├── LinuxStorageAdapter.{h,cpp}    # 组合与生命周期
├── tools/StorageCli.cpp           # info/packages/prefs/favorites/history/bench
├── tests/StorageTests.cpp         # 18 个测试槽（另有 init/cleanup）
└── README.md                      # 模块速览

resources/offline/demo-basemap/    # 合成示例包（随 cmake --install 分发）
docs/benchmarks/navit/NAVIT-20261201-2-storage-adapter-01.md
```

## 13. 记录

- 本项目实现未新增关键算法方案抉择（存储格式/索引不属于 AGENTS 第 7 节列举的算法；未做缓存淘汰）。G7/X07 接口仍未确认，本模块不替代其协议。
- Navit 对标：`NAVIT-20261201-2-storage-adapter-01`（受阻/未测，附恢复步骤）。
- AI 记录：`ai_log.md` 对话 27；`project.md` 2026-12-01 记录。
