# 1 号第 4 次作业：最终集成、用户系统、语音完善与启动性能

负责人：1 号（Qt 应用框架、公共组件、CMake 总入口、用户页面、LinuxVoiceAdapter、发布分发）。日期：2026-12-18。环境：统一 Ubuntu Desktop 24.04.5 LTS、Qt 6.4.2、GCC 13.3.0、CMake 3.28.3，Release。

## 1. 交付范围与对应要求

| project.md 第 4 次要求 | 交付 | 状态 |
| --- | --- | --- |
| 用户页面：收藏/历史/偏好，经 2 号接口本地存储 | `UserDataService` + “收藏历史”页 + 设置页偏好；全部经 `contracts::UserStore`（SQLite），重启保留 | 已完成（Ubuntu 测试通过） |
| 离线数据（G7 离线包下载/存储/更新的界面接入；用户选择“1 号接入”） | “离线数据”页：列表、从目录安装、校验、删除、从本地/`file://` 仓库检查与增量更新、进度与取消（经 2 号 `AsyncStorageService`） | 已完成（Ubuntu 测试通过；`http(s)` 按 X07 方案 A 不支持） |
| 语音完善：转向语音播报 / 语音控制 | 语音“导航到 + 收藏名”、重新规划、放大/缩小、开关播报（与地图页、设置页同步并记住）；暂停/继续/停止/还有多远作用于地图页真实导航；地图页麦克风按钮；地点指令（最近的某类地点设为目的地、语音定位设起点、按名称设起终点、我在哪、收藏这里、模式/主题，见 [NAVIT-20261218-1-voice-places-01](benchmarks/navit/NAVIT-20261218-1-voice-places-01.md)） | 已完成（指令→地图导航链路自动测试；真人麦克风/扬声器未测） |
| 启动性能 | 非首屏页面延迟创建、首帧后工作线程恢复上次地图、`--startup-report` 分段打点、外部计时工具；Navit 对标 | 已测，见第 5 节 |
| 最终集成/构建分发 | 版本 1.0.0；`BUILD_TESTING=OFF` Release 构建修复；`cmake --install` 附带 README/用户手册/API 文档 | 已完成（安装态验证见第 4 节） |
| README/用户手册/API 文档汇总 | [用户手册](user-manual.md)、[API 文档](api.md)、README 第 4 次说明 | 已完成 |

## 2. 设计

```text
main ──► UserDataService(StorageAdapter, 2 号) ──► MainWindow(theme, …, userData)
                                                   ├─ 地图页（5 号 MapView / 3、4 号工作流）── favoriteRequested ─┐
                                                   ├─ 收藏历史 UserPage ◄── favorites/history ── UserDataService ◄┘
                                                   ├─ 离线数据 OfflinePage ── AsyncStorageService(2 号, 后台队列)
                                                   ├─ 语音 VoiceNavigationBridge ── DriveNavigationController(门面) ── SimulatedDrive
                                                   └─ 设置：主题 / 启动恢复 / 路线模式 / 语音引导 / 历史条数
```

- **所有权**：`UserDataService` 由 `main` 创建并在 `QApplication` 下存活，窗口持裸指针；它独占一个 `StorageAdapter`。离线页持有自己的适配器与 `AsyncStorageService`，析构时先删任务再等待后台列表线程，不在关闭后回调。
- **线程**：用户数据是单行 SQLite 事务（实测 0.19 ms/条），留在 GUI 线程；离线包安装/更新/校验/删除走 2 号后台队列，列表与更新计划走 `QtConcurrent`；恢复地图的数据集摘要在工作线程读取，路网加载沿用工作流的后台路径。GUI 线程只更新界面。
- **模块边界**：页面只发意图信号（导航到、设为起点、再次导航），由 `MainWindow` 转为工作流调用；不读 2 号 schema、不改 3/4/5 号内部状态。对地图页的补充只加了公开槽/信号（见第 6 节）。

## 3. 关键函数（答辩说明）

| 函数 | 作用与要点 |
| --- | --- |
| `UserDataService::findFavorite(spoken)` | 语音识别文本去空白与标点后先找完全相同的收藏名，再找“包含”关系中最短的名称，避免“公司”命中“公司停车场”。 |
| `UserDataService::favoriteNear(geo, 15 m)` | 用与路网同口径的 haversine（R=6371008.8 m）判断起终点是否为某个收藏，历史记录据此显示“家 → 公司”而不是坐标。 |
| `UserDataService::addRouteHistory` | 写入后按“保留条数”偏好裁剪；起终点以 JSON payload 保存，坐标顺序与 2 号表一致（lat, lon）。 |
| `MainWindow::recordRouteHistory` | 只在 `completed("A* 规划", ok=true)` 时记录；同一对起终点连续规划只记一次（`lastRecorded_`）。 |
| `MainWindow::navigateTo(dest, name, start)` | 收藏导航/再次导航/语音导航共用：设终点 → 切地图页 → 检查有无地图和起点（缺时提示而不是静默失败）→ 调地图页 `navigateNow()`（后台 A* 后自动开始导航）。 |
| `MainWindow::restoreLastMap()` | 偏好允许且上次数据集仍存在时，在工作线程读摘要，再按上次中心加载附近路网；成功/失败都发 `restoreFinished`，失败给出可理解的提示。 |
| `MainWindow::registerLazyPage` | 侧栏立即出现条目，页面在首次打开时才创建；“算法实验”和“组件预览”改为延迟创建。 |
| `DriveNavigationController` | 把地图页的 `SimulatedDrive` 以 4 号 `NavigationController` 契约交给语音桥：暂停/继续/停止和剩余距离直接作用于真实导航；开始/重算由地图页执行，避免第二个状态机。 |
| `OfflinePage::busy()` | 安装/更新/删除进行时禁用刷新，满足 2 号契约“读取不与 remove/update 并发”。 |

## 4. 验证

| 项目 | 命令 / 方法 | 结果 |
| --- | --- | --- |
| 全量回归 | `ctest --test-dir build -j4` | 37/37 通过（含新增 `user-system`） |
| 用户系统 | `tests/UserSystemTests.cpp`：偏好跨重启、收藏/历史服务、右键收藏→收藏导航→真实 A* 路线→历史→重启恢复、离线包 1.0.0 安装→1.1.0 增量更新→校验→删除（随应用分发的包不可删、https 被拒）、语音指令到地图导航 | 7/7 通过 |
| 测试隔离 | UI/业务/用户测试均设 `P1_STORAGE_DATA_DIR` 到临时目录 | 不再写真实用户数据库 |
| 构建 | Release，0 警告；`BUILD_TESTING=OFF` 构建修复后通过 | 通过 |
| 安装态 | `cmake --install` 到临时前缀，运行安装后的 `--smoke` 与 `--startup-report`，检查 `share/doc/p1-navigation/` | 见 project.md 本次记录 |
| 截图 | `p1-navigation --capture-dir`（offscreen 平台，临时数据目录，示例收藏为公共地标） | [收藏历史](verification/assignment4-member1/history-light.png)、[深色](verification/assignment4-member1/history-dark.png)、[离线数据](verification/assignment4-member1/offline-light.png)、[设置](verification/assignment4-member1/settings-light.png) |

## 5. 启动性能（NAVIT-20261218-1-startup-user-01）

热缓存，每场景 20 次（预热 3），同一 VM、同一 X 服务器、同一外部计时器：

| 指标 | 修改前 fa29d9c | 本次 | Navit 0.5.7 |
| --- | --- | --- | --- |
| 启动到窗口可见，中位 / P95（ms） | 162.2 / 185.9 | 157.8 / 189.9（无恢复）；158.8 / 176.5（恢复湖北） | 51.1 / 67.7 |
| 可见后 3 s 常驻内存（MiB） | 102 | 104（无恢复）；266（恢复湖北，含路网与瓦片） | 35 |
| 恢复地图首帧 / 完整（ms，进程内） | 无此功能 | 295.5 / 485.9 | 未测（无事件） |

结论：新增两个页面、用户数据库与启动恢复后，窗口出现不退化；恢复在首帧之后进行，约 0.3 s 出现真实路网。与 Navit 的窗口时间差约 107 ms，内存差主要来自恢复区域的内存路网与瓦片（工作量不同）。完整表格、限制与改进计划见 [报告](benchmarks/navit/NAVIT-20261218-1-startup-user-01.md)。

## 6. 跨模块影响

| 负责人 | 文件 | 改动 | 影响 |
| --- | --- | --- | --- |
| 2 号 | （未改 2 号代码） | 离线数据页使用 `AsyncStorageService`、`LocalMirrorPackageSource`、`OfflineStore`；用户系统使用 `UserStore` | 2 号契约行为变化时需同步页面；页面只用公开接口 |
| 5 号 / 3 号 | `src/ui/map/MapView.cpp` | 地图页新增公开槽 `navigateNow/rerouteNow/zoomIn/zoomOut/hasMap`、信号 `favoriteRequested`；右键与兴趣点卡片增加“收藏…”；语音按钮；语音地点指令用的 `currentPosition/viewCenter/navigationActive/locateMeNow/planNow/showRoute/applyRouteMode` 与 `myLocationFound/myLocationFailed` | 只加入口，不改绘制与规划逻辑 |
| 3 / 5 号 | `src/ui/map/MapPage.cpp` | 算法页改为延迟创建，创建时从工作流读取已有起终点；状态同步 lambda 提取为 `syncState` 并在创建时调用一次 | 算法页行为不变；打开时机变为首次点击 |
| 4 号 | `src/navigation/CMakeLists.txt` | `p1_geo_projector` 库定义移出 `if(BUILD_TESTING)`，修复 `BUILD_TESTING=OFF` 时 `-lp1_geo_projector` 找不到 | 发布构建可链接；测试构建不变 |
| 全体 | `tests/UiTests.cpp`、`tests/BusinessTests.cpp` | 测试使用临时用户数据目录；页面数改为 6/5（含语音/不含），断言算法页延迟创建 | 测试不再污染真实用户数据 |

## 7. 限制与未完成

- 真人麦克风与扬声器实测未做（VM 无音频设备直通）；语音指令链路以识别文本注入方式测试。
- GeoClue2 真实位置在本 VM 仍不可用（定位服务关闭），与第 3 次结论相同。
- `http(s)://` 离线仓库不支持：G7 协议未提供，按 X07 方案 A 只接本地目录与 `file://`。
- 冷缓存启动未测（需 root 清页缓存）；Navit 地图绘完与书签耗时受阻（发行包无源码计时点）。
- 恢复湖北地图后常驻内存约 266 MiB，高于 Navit；改进需 2/3/5 号缩小恢复范围或按需建图，1 号本轮未改其他模块内部实现。
- 3–5 分钟 Linux 演示视频需在桌面会话录制（5 号 `tools/capture-linux-final.sh` 可选录屏），本轮未录制。
