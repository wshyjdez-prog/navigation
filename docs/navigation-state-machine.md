# 导航状态机与偏航检测设计说明（第 3 次作业 · 4 号）

最后更新：2026-12-02（Asia/Shanghai）。负责人：4 号。关联：`DEC-20261126-4-state-machine-01`（阈值确定）、PR #18（状态机交付）/ PR #19（GeoClue2 修复）/ PR #20（会话封装与授权配置）、X06（G6 导航引擎：未提供接口，本组实现 + 契约替换点，联调属第 4 次）。定位部分见 [location-adapter.md](location-adapter.md)。

## 1. 任务要求与实现范围

任务书第 3 次作业要求（4 号对应部分）：

| 要求 | 实现 | 证据 |
| --- | --- | --- |
| 集成导航状态机：idle/规划中/导航中/偏航/到达 | `NavigationStateMachine`：契约第 ⑤ 节转换表逐条编码（不自创行为） | `navigation-state`（31 例）、`navigation-contracts`（16 例） |
| 偏航检测与重算：基于定位和地图匹配结果检测偏航，自动重算路径 | `OffRouteDetector` + 状态机第 ⑥ 节策略（阈值判定/去抖/重算去重/回归对称）；偏离量由 3 号 MapMatcher 契约输入 | `navigation-state`；演示场景断言 |
| 模拟导航：模拟 GPS 轨迹驱动，可暂停/加速/回放 | `MockLocationSource`（确定性回放）+ `NavigationSession`（应用侧装配层） | `navigation-location`、`navigation-session`（6 场景）；CLI 演示 |
| LOCATION 权限 | GeoClue2 授权三路径（桌面代理/白名单/Flatpak app-id） | [location-adapter.md](location-adapter.md) 第 4 节 |

**已知边界（如实）**：状态机/会话尚未接入应用页面（UI 呈现归 5 号、页面注册归 1 号；5 号已有模拟导航界面，快照来源对齐后接线）；偏航偏离量为脚本/匹配器注入，FMM 单次约 47 s（`NAVIT-20261127-1-track-matching-01`）不适合逐帧实时匹配，偏离量来源待 4/3 号商定；真实取位属第 4 次真机联调。

## 2. 结构

```text
UI（5 号）/ 装配（1 号）
      │ 只依赖会话信号：snapshotUpdated / guidanceUpdated / navigationEventOccurred
      ▼
NavigationSession（src/navigation/NavigationSession.{h,cpp}，装配层）
  ├─ NavigationStateMachine ── 契约 NavigationController（五态/偏航/重算去重）
  │     ├─ OffRouteDetector（15 m / ≥3 s 阈值判定，纯函数无状态）
  │     └─ attachLocationSource(contracts::LocationSource)   ← 定位源替换点
  ├─ AsyncPlannerBridge ── 后台线程规划（UI 永不阻塞）
  │     └─ contracts::RoutePlanner                           ← 规划器替换点（默认 StubRoutePlanner）
  ├─ MockLocationSource（模拟回放：暂停/0.1–32×/seekTo/单步）  ← 与真实源可互换
  └─ mapMatchRequested → 3 号 MapMatcher → mapMatchReady      ← 匹配器替换点
```

三层各司其职、互不越界：**会话只装配转发**（零加工）、**状态机只判定推进**（偏离量不自算）、**回放只产样本**（确定性）。替换点均为契约接口，导航层零改动（G6 接口到位后即插换）。

## 3. 状态机设计要点

- **五态转换**照契约第 ⑤ 节转换表编码：Idle↔Planning→Navigating⇄OffRoute→Arrived；非法事件发 `IllegalEventDropped` 并丢弃，不改变状态。`paused` 为 Navigating/OffRoute 的子标志（暂停只冻结引导推进，样本照常采纳）。
- **四条硬性契约规则**：①结果在控制器线程回调（AsyncPlannerBridge 队列回流）；②控制器不持有定位源/规划器（解耦常开）；③`stop()` 后静默至下次 `start()`（演示中实测 stop 后零回调）；④陈旧 requestId/sessionId 丢弃（重算取消、旧源样本）。
- **偏航判定（第 ⑥ 节候选 2）**：偏离 >15 m 且持续 ≥3 s（≥3 帧）判偏航 → 立即自动重算；重算最小间隔 10 s（按定位样本时间戳计，不受回放倍速影响）；在途 requestId 未回流不发新请求；回归判定对称（≤15 m 持续 ≥3 s → 回 Navigating，映射为 `RouteUpdated`）。**偏离量/沿路线距离来自 3 号 `MapMatchResult::distanceToRouteM/alongRouteDistanceM`**，状态机只做阈值判定与去重。
- **阈值**（`DEC-20261126-4-state-machine-01`，可经 setter 覆盖便于测试）：到达半径 25 m、定位丢失 30 s 中止、水平精度 >50 m 不参与判定、回归对称候选 2。
- **引导推进**：按 `alongRouteDistanceM` 推进 `instructions_`（`distanceToManeuverM` 递减），指导文本/剩余距离/剩余时间随快照更新。

## 4. 会话封装（NavigationSession）设计要点

- **数据流**：`startSimulated(request, track)` → 状态机 `start()`（发规划请求）→ Mock 回放启动 → 样本经 `locationUpdated` 驱动状态机 → 匹配回流推进 → `snapshotUpdated` 等信号**原样转发**给 UI（零加工）。
- **暂停两层语义**：`pause()` = 回放停发帧 + 引导暂停（仅导航相关状态）；避免"只停回放"时定位丢失计时（墙钟 30 s）误中止导航。`resume()` 反序恢复。
- **来源切换 `setSource(Mock/External)`**：切外部源（如 GeoClue2LocationSource）不取得所有权、不停止外部源（契约 ②）；切回前先停内部回放防双源混流。切换不产生导航事件。
- **回放确定性**：相同轨迹 + 相同操作序列 → 完全相同的样本序列（seq/sessionId/trackFrame）；定时器只决定"何时发"，不影响"发什么"——偏航/重算判定按样本时间戳，与倍速无关。
- **所有权与析构序**：状态机/桥/Mock 源由会话拥有，声明顺序即析构依赖（先停回放 → 退桥的工作线程并回收规划器 → 析构状态机）。

## 5. 测试覆盖

| 测试目标（ctest） | 覆盖 |
| --- | --- |
| `navigation-state`（31 例） | 转换表逐条、偏航/重算去重、到达、定位丢失、权限拒绝、暂停、陈旧丢弃、stop 静默 |
| `navigation-contracts`（16 例） | 契约事件/快照/错误码形状、非法事件、RecordingController 对照 |
| `navigation-session`（6 场景） | 全链路到到达、偏航自动重算、暂停/恢复两层语义+单步、倍速/跳转/越界、stop 零回调+重新开程、Mock↔External 切换 |
| `navigation-location` / `-fixtures` / `-demo` | 回放语义与五类样例一致性 |
| 演示 | `p1-nav-state-demo`（模拟导航全链路 7 断言）、`p1-location-demo`、`p1-planner-demo` |

全量 CTest 27/27（main@3ea8cf7，VM Debug 构建）。

## 6. Navit 对标

见 [benchmarks/navit/NAVIT-20261202-4-navigation-engine-01.md](benchmarks/navit/NAVIT-20261202-4-navigation-engine-01.md)：本组已测（端到端场景 0.73–0.74 s、RSS ≈11.3 MiB、27/27）；Navit 侧引导推进/偏航重算/模拟回放受阻未测（Navit 未部署到本机），GeoClue2 vehicle 不适用（无对应插件）。
