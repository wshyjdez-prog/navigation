# 模拟导航界面对接说明（NavigationSession ← 5 号模拟导航界面）

最后更新：2026-12-03（Asia/Shanghai；第 4 节方案 B 落地并二次修复填补沿程与重算连续性）。作者：4 号（接口提供方）。适用对象：5 号模拟导航界面（`codex/member-5/assignment2-3-open-source` 分支 `src/ui/map/NavigationSimulation` + `MapView`）、1 号页面装配。本文档只做接口说明，不改动 5 号代码；切换时机由 4/5 号对齐后确定。

## 1. 接口对照（拉模型 → 推模型）

5 号 `NavigationSimulation` 是 UI 定时器驱动的拉模型（`advance(elapsedMs)` + 轮询 `snapshot()`）；4 号 `NavigationSession` 是 Qt 信号推模型（状态机推进即发 `snapshotUpdated`）。两模型输出**同一个契约类型** `contracts::NavigationSnapshot`，MapView 渲染代码无需换数据类型。

| 5 号 NavigationSimulation | 4 号 NavigationSession 等价物 | 说明 |
| --- | --- | --- |
| `setRoute(QVector<QPointF>, speedMps, dataVersion)` | `startSimulated(request, track)`（轨迹经 `RouteTrackBuilder::buildFromPolyline` 由路线折线构造） | 路线折线顶点直接喂给会话，见第 2 节 |
| `start()` | `startSimulated()` 内部完成（规划 + 回放启动） | 规划经 AsyncPlannerBridge 后台线程，UI 不阻塞 |
| `pause()` / `resume()` | `pause()` / `resume()` | 会话为两层语义：回放停发帧 + 引导暂停 |
| `stop()` | `stop()` | 回 Idle，stop 后零回调（契约 ③） |
| `setSpeedMultiplier(m)` | `setSpeed(m)` | 范围 [0.1, 32]（5 号为 1/2/4 档，会话支持连续倍速） |
| `advance(elapsedMs)` | **删除**——回放定时器在会话内部 | UI 定时器只剩渲染刷新 |
| `snapshot()` 轮询 | 订阅 `snapshotUpdated(const NavigationSnapshot&)` 信号；同步查询 `snapshot()` 仍可用 | 快照由状态机推进产生（含状态/引导/剩余距离），不再是纯几何推算 |
| `arrived()` bool | `status() == NavigationStatus::Arrived`（或快照 status 字段） | 到达是状态机判定（≤25 m），非几何到达 |
| 事件列表（如需展示） | `navigationEventOccurred` / `guidanceUpdated` 信号 | 偏航/重算/到达等事件，5 号可按需展示 |

**接线后的最小改动（MapView 侧）**：成员 `NavigationSimulation simulation_` → `NavigationSession session_`（或由 1 号装配层注入）；删 `advance()` 调用与轮询，`connect(&session_, &NavigationSession::snapshotUpdated, this, [this](const NavigationSnapshot& s){ updateNavOverlay(s); update(); });`；路线来源改为第 2 节两行调用。渲染/仪表盘逻辑不动。

## 2. 路线 → 模拟定位（4 号已提供 RouteTrackBuilder）

5 号界面当前由路线折线 + 固定速度直接推算位置；接线后位置改由 **Mock 回放经状态机**产生。折线 → 轨迹由 4 号 `RouteTrackBuilder` 完成（main@cd6545d 起）：

```cpp
#include "navigation/RouteTrackBuilder.h"

std::vector<GeoCoordinate> polyline = /* 真实 A* 路线顶点（WGS84 度）或样例路线 */;
p1::navigation::RouteTrackOptions options; // stepM=15m、speedMps=8.33 等均可配
auto track = p1::navigation::RouteTrackBuilder::buildFromPolyline(polyline, options, "astar-route");
session.startSimulated(planRequest, *track); // 规划 → 回放 → 状态机 → 快照
```

确定性保证：同一折线 + 同一操作序列 → 完全相同的样本序列；偏航/重算判定按样本时间戳，与倍速无关。

## 3. 待 4/5 号对齐的两件事（本文档为 4 号提案，切换以双方确认为准）

1. **快照来源切换**：5 号界面快照从 `NavigationSimulation`（纯几何推算，不经过状态机）切换到 `NavigationSession`（状态机产生）。5 号文档已声明该界面"不重复实现 4 号状态机、不能作为状态机完成证据"——切换后"导航状态机集成"（考核 20%）与"模拟导航演示"两项即真正落地。
2. **转向引导归属**：契约替换点清单第 5 项已写明"正式引导生成模块…4 号主责；1 号播报、5 号展示"。5 号分支在界面侧做了简易版（航向变化 ≥18° 判左右转）。**4 号提案**：正式引导生成归 4 号（参考 Navit navigation.c 转角分类思路，产 `GuidanceInstruction` 经状态机下发）；5 号简易版在 4 号数据源接入前作为展示层兜底保留，接入后替换，接口文档同步更新归属。请 5 号确认。

## 4. 偏离量与沿程来源（方案 B 已落地，2026-12-03，过渡方案）

- 现状：FMM 单次约 47 s（`NAVIT-20261127-1-track-matching-01` 实测），不适合逐帧实时匹配；其 `MapMatchResult::distanceToRouteM/alongRouteDistanceM` 保持空（`FMM_INTEGRATION.md`）。
- **方案 B（已实现，经用户 2026-12-03 指示采用）**：4 号侧 `RouteDeviationCalculator`（Boost.Geometry cross_track + azimuth + haversine，R = 6371008.8 m，与 1 号 roadmodel / SphericalGeometry 同口径）计算"当前定位点到当前路线折线"的投影——**横向偏离**（偏航/回归判定）与**沿程距离**（引导推进/剩余距离/到达判定，二次修复补齐）。`NavigationSession` 内置该源自动应答 `mapMatchRequested`（同时填 `distanceToRouteM` 与 `alongRouteDistanceM`，此前只填横向偏离、漏沿程，导致真实流程到不了"到达"、剩余距离与转向提示不更新）：
  - 折线重载 `startSimulated(request, polyline[, track])` 的折线即当前路线（一折线多用途：引导注入 + 偏离量/沿程基准；自备轨迹用于偏离/二次偏航场景）；
  - 自备轨迹/外接定位源场景也可经 `deviationSource()->setRoute()` 配置（即第 4 次真实规划器提供路线几何的接法）；
  - **偏航重算的几何连续性（二次修复）**：偏航重算采纳新路线后（RouteUpdated），默认桩路径的新路线无几何。此前一律清空偏离量（每趟只能检测一次偏航）。现会话按"偏航点 → 投影垂足（回连）→ 原路线剩余部分"**合成回连折线**（`rerouteConnectBackPolyline`）作新路线几何，在 RouteUpdated 时接入继续提供证据——**偏航可多次触发**；真实规划器无几何路径仍如实清空，3 号提供几何后经同一入口换新折线；
  - 外接 3 号真实匹配器（方案 A）时经 `setBuiltinDeviationEnabled(false)` 关闭内置源，避免同一匹配请求双重应答。
- 沿程口径统一（二次修复）：引导注入/重算合成生效时，路线 `totalDistanceM` 按折线累计弧长重算（`totalDurationSec` 同比例折算保留速度口径），与 `instructions.distanceToManeuverM`（弧长累计）及会话内置沿程推进同一基准。
- 测试：`navigation-route-deviation`（计算器单元：量值/端点/多段/确定性，二次修复增投影沿程/垂足与回连合成）；`navigation-session`（无脚本沿线行驶到到达、偏航+重算+回归、**二次偏航可再触发**、内置源可关闭）。
- 边界说明：偏离量/沿程计算按既定分工归 3 号（`OffRouteDetector.h` 与状态机推进的输入约定），B 为过渡方案；3 号提供方案 A 快速"点到路线投影"接口后整体替换（契约入口 `mapMatchReady` 的两个字段不变）。
