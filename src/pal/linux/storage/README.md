# p1_storage / StorageAdapter（2 号）

SQLite + 本地文件系统存储适配层：离线资源包读取/安装/更新/校验/删除，以及用户偏好、收藏、历史记录持久化。完整说明、格式、验证结果和限制见 [docs/storage-adapter.md](../../../../docs/storage-adapter.md)。

## 快速开始

```cpp
#include "pal/linux/storage/LinuxStorageAdapter.h"

auto storage = p1::storage::createLinuxStorageAdapter();
p1::contracts::StorageError error;
if (!storage->open(&error)) return;

// 离线资源：返回已校验的本地路径，交给 OsmxParser / 标准 OSM 缓存读取。
QString path = storage->offline().resourcePath("demo-basemap", "data/roads.json", &error);

// 用户数据
storage->user().setPreference("map", "clarity", "高", &error);
QString value;
bool found = false;
storage->user().preference("map", "clarity", &value, &found, &error);
```

## 离线包更新（G7 传输缝）

```cpp
#include "pal/linux/storage/PackageSource.h"
#include "pal/linux/storage/AsyncStorageService.h"

// 本地离线仓库（目录或 file:// URL）；G7 协议确认后换成其实现即可。
auto source = p1::storage::LocalMirrorPackageSource::fromLocation("/srv/p1-offline", &error);

p1::storage::AsyncStorageService service(storage.get());
QObject::connect(&service, &p1::storage::AsyncStorageService::taskProgress,
                 page, [](qint64, int percent, const QString& stage) { /* 进度 */ });
QObject::connect(&service, &p1::storage::AsyncStorageService::taskFinished,
                 page, [](qint64, bool ok, const p1::contracts::StorageError& error) { /* 结果 */ });

const qint64 taskId = service.updateFromSource(source.get(), "hubei-osmx");
// 只传变化文件；未变化文件本地复用；可 service.cancel(taskId) 协作式取消。
```

## 命令行

```bash
p1-storage-cli info
p1-storage-cli packages list
p1-storage-cli packages verify demo-basemap
p1-storage-cli packages install resources/offline/demo-basemap --replace
p1-storage-cli packages available resources/offline           # 列出候选包
p1-storage-cli packages check resources/offline demo-basemap    # 只看增量计划
p1-storage-cli packages update resources/offline demo-basemap   # 增量更新
p1-storage-cli packages create --source ./test.osmx --output resources/offline/hubei-osmx \
    --id hubei-osmx --name "湖北路网" --version 1.0.0 --format osmx
p1-storage-cli bench --iterations 100
```

## 构建与测试

根工程已通过 `add_subdirectory(src/pal/linux/storage)` 装配：

```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=/usr/bin/g++-13
cmake --build build -j1
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R storage-adapter --output-on-failure
cmake --install build --prefix /tmp/p1-install   # 离线包安装到 share/p1-navigation/offline
```

依赖：Qt6::Core、系统 SQLite3（项目已有依赖）、libarchive（`sudo apt install -y libarchive-dev`，安装暂存，2026-12-01 起）；不新增 Qt SQL 插件、不使用 Qt Network。

## 目录

| 文件 | 作用 |
| --- | --- |
| `LinuxStorageAdapter.h/.cpp` | 组合 SQLite 与文件系统，生命周期 |
| `OfflinePackage.h/.cpp` | manifest 解析/校验/建包/目录扫描 |
| `OfflinePackageStore.h/.cpp` | 包扫描、读取、安装/替换、删除、校验、检查更新、增量更新 |
| `PackageUpdate.h/.cpp` | 清单差分、断点续传接收、边传边算 SHA-256 |
| `PackageSource.h/.cpp` | 本地镜像 / `file://` 离线仓库（G7 传输缝的当前实现） |
| `AsyncStorageService.h/.cpp` | 后台单线程任务队列 + Qt 排队信号（不阻塞 UI） |
| `UserDataStore.h/.cpp` | 偏好/收藏/历史 CRUD |
| `SqliteDatabase.h/.cpp` | SQLite 封装（事务、schema、完整性） |
| `PackageBackend.h/.cpp` | 安装暂存：libarchive 安全写入 + 清单长度/SHA-256 校验 |
| `StorageIo.h/.cpp` | 流式哈希/复制、原子发布、路径安全 |
| `StoragePaths.h/.cpp` | 数据目录与 bundled 搜索顺序 |
| `tools/StorageCli.cpp` | 诊断/建包/安装/检查更新/更新/基准 |
| `tests/StorageTests.cpp` | Qt Test 用例（26 个槽） |

## 边界

- 只做存储；不解析地图、不做 UI、不做定位/语音/导航。
- G7 的 HTTP 下载协议未确认：本轮交付传输抽象 + 本地/离线仓库实现，`http(s)://` 会被明确拒绝，不会隐式联网；协议确认后新增一个 `PackageSourceReader` 实现即可。
- 增量更新是文件级的（未变化文件复用 + 变化文件整传 + 断点续传），不做二进制 delta patch。
- 目标环境统一 Ubuntu 24.04 / Qt 6.4.2。2026-12-10 轮次新增源码**未构建、未测试**（宿主终端不可用、无 Ubuntu 环境），详见文档第 10.3 节。
