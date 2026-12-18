# P1 导航 API 文档（1.0.0）

本文是全组公共接口的索引与使用约定，由 1 号汇总（第 4 次作业）。字段级定义以头文件注释为准，下表给出入口、线程/所有权规则与详细文档；不重复抄写字段表。所有坐标为 WGS84 度（`QPointF` 约定 x=经度、y=纬度），距离为米，时间戳为 Unix 毫秒（UTC）。

## 1. 公共契约（`include/contracts/`）

| 头文件 | 主责 | 主要类型 | 线程 / 所有权 | 详细说明 |
| --- | --- | --- | --- | --- |
| `VoiceFfi.h` | 1 | 纯 C ABI：`p1_voice_create/destroy/speak/listen/stop_listening/cancel/check_microphone/backends/abi_version/error_string` | 回调只在适配器分发线程串行送达；`destroy` 返回后零回调；字符串 UTF-8，调用方持有输入、库持有回调参数（仅回调期间有效） | [voice-adapter.md](voice-adapter.md) |
| `StorageAdapter.h` / `StorageTypes.h` | 2 | `StorageAdapter`（open/close/paths）、`UserStore`（偏好/收藏/历史）、`OfflineStore`（离线包列表/读取/安装/校验/删除/增量更新）、`PackageSourceReader`（下载传输缝） | 实例内部串行化 SQLite，可多线程调用；大包 IO 不得在 GUI 线程，用 `AsyncStorageService`；读取与 remove/update 不可并发 | [storage-adapter.md](storage-adapter.md) |
| `LocationSource.h` / `LocationTypes.h` | 4 | `LocationSource`（start/stop/status/kind/sessionId，信号 `positionUpdated`、`statusChanged`、`errorOccurred`）、`PositionSample` | 对象所在线程发信号；stop 后不再回调；`SourceKind::Mock/Real` 必须如实标注 | [location-adapter.md](location-adapter.md) |
| `NavigationController.h` / `NavigationTypes.h` | 4（3 配合） | `NavigationController`（五态：Idle/Planning/Navigating/OffRoute/Arrived + paused）、`RoutePlanner`、`MapMatcher`、`NavigationSnapshot`、`GuidanceInstruction`、`NavigationEvent` | GUI 线程；requestId 单调，陈旧结果丢弃；stop 静默 | [navigation-contracts.md](navigation-contracts.md)、[navigation-state-machine.md](navigation-state-machine.md) |
| `ImportedDataset.h` / `MapGeometry.h` | 2 | 标准 OSM 导入缓存（道路、POI、面）的只读访问、区域路网提取 | 只读，可多线程；不得直接读私有表 | [osm-import.md](osm-import.md)、[osmx-api.md](osmx-api.md) |

## 2. 模块 API（非 contracts 目录）

| 模块 | 入口 | 说明 |
| --- | --- | --- |
| LinuxRenderer（5） | `src/pal/linux/renderer/LinuxRenderer.h`：`requestRender(scene, navigation, size)` → 信号 `frameReady(QImage, RenderStats)`；静态 `render(...)` 供测试/基准 | 工作线程合成，GUI 线程只合并请求与提交；drawTile→drawImage、drawRoute→drawLine、present→flush 映射见 [renderer/linux-renderer.md](renderer/linux-renderer.md)、[assignment-4-renderer-final.md](assignment-4-renderer-final.md) |
| 算法（3） | `src/algorithms/`：Boost.Graph A*（`BoostAStar.h`、`roadmodel/RoadModel.h`）、FMM/HMM 匹配（`fmm/FmmClient.h`、常驻 Worker） | 后台执行、可取消；接入与安装见 [FMM_INTEGRATION.md](../src/algorithms/FMM_INTEGRATION.md) |
| 导航工作流（1/3/4 装配） | `src/app/NavigationWorkflow.h`：`load/loadNearRoads/plan/setEndpoint/startNavigation/stopNavigation/match/...`，信号 `changed/completed(kind, ok)` | GUI 线程协调者；解析、建图、规划、匹配都在工作线程的不可变快照上进行 |
| G6 客户端（4） | `src/pal/g6/G6NavigationClient.h`：实现 `NavigationController`，HTTP 会话/快照/动作 | 字段映射与联调结论见 [G6-field-mapping.md](G6-field-mapping.md)、[G6-联调测试报告.md](G6-联调测试报告.md) |

## 3. 1 号第 4 次作业新增 API

### 3.1 `p1::app::UserDataService`（`src/app/user/UserDataService.h`）

用户系统的应用侧服务，独占一个 `contracts::StorageAdapter`，只经 `UserStore` 契约读写，不了解 schema。GUI 线程使用；单行事务直接在调用线程执行（实测添加收藏约 0.19 ms/条，列 202 条约 0.13 ms）。

| 方法 | 说明 |
| --- | --- |
| `UserDataService(std::unique_ptr<StorageAdapter> = {}, QObject* = nullptr)` | 为空时用 2 号默认路径（`P1_STORAGE_DATA_DIR` → QStandardPaths）；`available()` 为 false 时其余接口返回失败/空并经 `lastError()` 说明 |
| `preference / boolPreference / intPreference / setPreference / setBoolPreference` | scope/key 常量：`app/theme.dark`、`app/startup.restoreMap`、`app/startup.lastDataset`、`app/startup.lastCenter`、`navigation/route.mode`、`navigation/voice.guidance`、`navigation/history.limit`；值未变化时不写库、不发信号 |
| `favorites / addFavorite / renameFavorite / removeFavorite` | geo 为 x=经度、y=纬度；名称为空由存储层拒绝 |
| `findFavorite(spokenName)` | 忽略空白与标点；完全相同优先，否则取“包含”关系中名称最短者（语音“导航到 X”） |
| `favoriteNear(geo, toleranceM=15)` | Boost.Geometry haversine（R=6371008.8 m，与路网模型同口径） |
| `addRouteHistory(RouteHistoryRecord) / routeHistory(limit) / removeHistory / clearHistory` | 历史 kind=`route`，payload JSON：`start/end`（[lat, lon]）、`distanceM`、`mode`、`startName/endName`；写入后按 `historyLimit()` 裁剪 |
| 信号 | `favoritesChanged()`、`historyChanged()`、`preferenceChanged(scope, key, value)`、`storageError(message)` |

### 3.2 页面与窗口

| 类型 | 说明 |
| --- | --- |
| `p1::app::UserPage` | “收藏历史”页；只发意图信号：`navigateToRequested(geo, name)`、`setStartRequested(geo, name)`、`routeAgainRequested(start, end, startName, endName)`；槽 `requestAddFavorite(geo, suggestedName)` 打开命名对话框 |
| `p1::app::OfflinePage` | “离线数据”页；列表/计划在 QtConcurrent，安装/更新/校验/删除经 2 号 `AsyncStorageService`；槽 `refresh/openSource/installFromDirectory/verifySelected/removeSelected/updateSelectedCandidate/cancelTask`，信号 `taskCompleted(kind, ok, message)`；任务中禁止并发读取 |
| `p1::app::MainWindow` 新增 | `MainWindow(theme, parent, importCacheDirectory, UserDataService* = nullptr)`；槽 `toggleMapVoiceControl()`（地图语音按钮：授权 → 按需启动语音服务 → `listen(8000)`，聆听中再调用则结束）；`registerLazyPage(id, title, description, factory)`（首次打开才创建）；`navigateTo(destination, name, optional start, startName)`；`restoreLastMap()` 与信号 `restoreFinished(ok, message)`、`mapFramePublished()`；`constructionTrace()`（构造分段耗时） |
| 地图页（`MapView.cpp` 内 `MapPage`）新增 | 槽 `navigateNow()`、`rerouteNow()`、`zoomIn()`、`zoomOut()`、`hasMap()`；信号 `favoriteRequested(geo, suggestedName)`（右键“收藏此地点…”、兴趣点“收藏…”）。语音按钮：信号 `voiceControlRequested()`，槽 `setVoiceControlAvailable(available, reason)`、`setVoiceListening(bool)`、`voiceListening()`、`showVoiceStatus(text)`；地图页不依赖语音模块，由 `MainWindow::toggleMapVoiceControl()` 接 `VoiceService`。应用层按字符串信号/`QMetaObject::invokeMethod` 调用 |

### 3.2.1 语音地点指令（`src/app/voice/VoicePlaces.h`、`src/app/MainWindowVoice.cpp`）

| 接口 | 说明 |
| --- | --- |
| `VoiceCommandKind` 新增 | `FindNearby`、`NavigateToNearby`、`SetStart`、`SetDestination`、`SetStartToMyLocation`、`WhereAmI`、`SaveFavorite`、`ClearRoute`、`RouteOverview`、`DrivingMode`、`GeneralMode`、`DarkTheme`、`LightTheme`；`argument` 为地点或收藏名。桥接对这些种类只发 `applicationCommandRequested(command)`，由 `MainWindow::handleVoiceAppCommand` 执行 |
| `placeCategoryFor(spoken, bool* exact)` | 口语类别 → OSM 标签组（43 类）；`exact` 表示说法就是类别词 |
| `findNearestPlace(cachePath, spoken, origin, maxKm=100, cancel)` | 同步，供工作线程调用。类别：经 2 号 `ImportedDataset::pois(bounds, category, ≤10000)` 由 1/3/10/30/100 km 框逐级查找；名称：`data::searchNearestPois`（DEC-20261111-1-poi-index-01）取 20 个再按完全相同/前缀/包含排序。返回 `PlaceHit{geo(x=经度), name, kindLabel, distanceM}` |
| `nearestNamedPlace(cachePath, origin, radiusM=1000, cancel)` | 半径内最近的有名称兴趣点（“我在哪”） |
| `spokenDistance(m)` | “约350米”“约2.4公里” |
| 地图页新增槽 | `currentPosition()`（QVariant：导航中为匹配后车辆位置，否则最近一次定位，均无时无效）、`viewCenter()`、`navigationActive()`、`locateMeNow(asStart)`、`planNow()`、`showRoute()`、`applyRouteMode(driving)` |
| 地图页新增信号 | `myLocationFound(geo, startSet, approximate)`、`myLocationFailed(reason)`：只对 `locateMeNow(true)` 发出 |

线程：地点查找在 `QtConcurrent` 工作线程，`MainWindow` 只保留最近一次请求的取消令牌，旧结果到达时丢弃；起终点设置、规划与播报在 GUI 线程。

### 3.3 `p1::app::DriveNavigationController`（`src/app/voice/DriveNavigationController.h`）

把地图页导航（`ui::SimulatedDrive`）以 4 号 `NavigationController` 契约暴露给 `VoiceNavigationBridge` 的**门面**，不是第二个状态机：

- `snapshot/status/paused/navigationId` 取自 SimulatedDrive（快照来自 FMM 匹配位置）；每次开始导航 `navigationId` 加 1。
- `pause/resume/stop` 调用 SimulatedDrive 并补发 `NavigationPaused/Resumed/Stopped` 事件（桥接据此播报确认语）；真实定位不能暂停。
- `start/locationUpdated/requestReroute/routeResultReady/...` 一律拒绝：地图页由 NavigationWorkflow 驱动，开始导航与重算经桥接信号交给地图页。
- 不转发 `guidanceUpdated`，避免与 `SimulatedDrive::announcement()` 重复播报。

### 3.4 命令行

`p1-navigation --startup-report` 输出一行 JSON：`preMainMs`（/proc 进程年龄）、`qtReadyMs`、`storageReadyMs`、`windowConstructedMs`、`firstExposeMs`、`firstFrameMs`、`restoredMapFrameMs`、`restoredMapCompleteMs`、`peakRssKiB`、`windowTrace`（各页面构造毫秒）。外部计时工具：`tools/bench/window_ready.c`、`tools/bench/startup-benchmark.sh`。

## 4. 构建目标

| 目标 | 类型 | 说明 |
| --- | --- | --- |
| `p1-navigation` | 可执行 | 主程序（链接 `p1_ui`） |
| `p1_ui` | 静态库 | 主窗口、地图页、工作流、用户页面、语音页面 |
| `p1_voice` | 共享库 | LinuxVoiceAdapter（C ABI） |
| `p1_storage` / `p1-storage-cli` | 静态库 / 工具 | StorageAdapter 与诊断 CLI |
| `p1_renderer`、`p1_navigation`、`p1_pal_location`、`p1_algorithms_*`、`p1_g6_client` | 静态库 | 各模块 |
| `p1-fmm-worker`、`p1-fmm-guard` | 可执行 | FMM 常驻匹配进程（3 号） |

测试：`ctest --test-dir build`（第 4 次作业版本 37 项，含 1 号新增 `user-system`）。
