# 模拟导航界面对接说明（NavigationSession ← 5 号模拟导航界面）

最后更新：2026-12-02（Asia/Shanghai）。作者：4 号（接口提供方）。适用对象：5 号模拟导航界面（`codex/member-5/assignment2-3-open-source` 分支 `src/ui/map/NavigationSimulation` + `MapView`）、1 号页面装配。本文档只做接口说明，不改动 5 号代码；切换时机由 4/5 号对齐后确定。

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

## 4. 偏离量来源（待 4/3 号确认，不改变既有边界前不动代码）

- 现状：FMM 单次约 47 s（`NAVIT-20261127-1-track-matching-01` 实测），不适合逐帧实时匹配；演示偏离量为脚本注入。
- **方案 A**：3 号提供"点到当前路线的距离"快速接口（符合既有边界：偏离量计算归 3 号，`OffRouteDetector.h` 与 DEC 均已写明）。
- **方案 B（过渡）**：4 号侧用 Boost.Geometry 算点到路线折线的投影距离（与 1 号/5 号同库），标注过渡方案。
- **4 号倾向 B**（不阻塞演示，成本=复用既有库），但 B 改变"偏离量计算归 3 号"的既定边界，**须经 3 号同意**后方可实现；A/B 最终由 4/3 号商定，本文档不代行决定。
