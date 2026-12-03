# p1_storage / StorageAdapter（2 号）

SQLite + 本地文件系统存储适配层：离线资源包读取/安装/校验/删除，以及用户偏好、收藏、历史记录持久化。完整说明、格式、验证结果和限制见 [docs/storage-adapter.md](../../../../docs/storage-adapter.md)。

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

## 命令行

```bash
p1-storage-cli info
p1-storage-cli packages list
p1-storage-cli packages verify demo-basemap
p1-storage-cli packages install resources/offline/demo-basemap --replace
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

依赖：Qt6::Core、系统 SQLite3（项目已有依赖）、libarchive（`sudo apt install -y libarchive-dev`，安装暂存，2026-12-01 起）；不新增 Qt SQL 插件。

## 目录

| 文件 | 作用 |
| --- | --- |
| `LinuxStorageAdapter.h/.cpp` | 组合 SQLite 与文件系统，生命周期 |
| `OfflinePackage.h/.cpp` | manifest 解析/校验/建包 |
| `OfflinePackageStore.h/.cpp` | 包目录扫描、读取、安装/替换、删除、校验 |
| `UserDataStore.h/.cpp` | 偏好/收藏/历史 CRUD |
| `SqliteDatabase.h/.cpp` | SQLite 封装（事务、schema、完整性） |
| `PackageBackend.h/.cpp` | 安装暂存：libarchive 安全写入 + 清单长度/SHA-256 校验 |
| `StorageIo.h/.cpp` | 流式哈希/复制、原子发布、路径安全 |
| `StoragePaths.h/.cpp` | 数据目录与 bundled 搜索顺序 |
| `tools/StorageCli.cpp` | 诊断/建包/安装/基准 |
| `tests/StorageTests.cpp` | Qt Test 用例 |

## 边界

- 只做存储；不解析地图、不做 UI、不做定位/语音/导航。
- G7/X07 下载/增量更新协议未确认；当前只实现随应用分发的只读包与本地安装/替换。
- 目标环境统一 Ubuntu 24.04 / Qt 6.4.2；当前仅完成 Windows Qt 6.11 开发机预检，Ubuntu 复验见文档第 10 节。
