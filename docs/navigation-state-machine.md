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

**已知边界（如实）**：状态机/会话尚未接入应用页面（UI 呈现归 5 号、页面注册归 1 号；5 号已有模拟导航界面，快照来源对齐后接线）；偏离量与沿程距离按既定分工归 3 号（`MapMatchResult` 两字段），但其 FMM 实现明确不填且单次约 47 s（`NAVIT-20261127-1-track-matching-01`）不适合逐帧实时匹配——当前由会话内置 `RouteDeviationCalculator`（Boost.Geometry 点到折线投影，方案 B 过渡）自动应答，偏航重算按"偏航点→回连垂足→原路线剩余"合成回连折线续接几何（`DEC-20261203-4-plan-b-deviation-01` 及二次修复，最终归属仍为 3 号方案 A 接口）；真实取位已走通（GeoClue2 静态源），动态移动定位属第 4 次真机联调。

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
  │     └─ GuidanceRoutePlanner(StubRoutePlanner)        ← 规划器替换点（装饰器可包 3 号真实规划器）
  ├─ MockLocationSource（模拟回放：暂停/0.1–32×/seekTo/单步）  ← 与真实源可互换
  ├─ RouteTrackBuilder（路线折线 → 等距回放轨迹，纯函数）
  ├─ GuidanceGenerator（路线折线 → 转向引导，纯函数）        ← 契约替换点第 5 项（4 号主责）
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

## 5. 转向引导生成（GuidanceGenerator）设计要点

- **算法（`DEC-20261202-4-guidance-01`，方案 B）**：相邻段方位角变化 Δ（归一化到 (−180, 180]，正=顺时针=右转）按可注入阈值分档映射 `GuidanceKind`：<10° 直行不提示 → 10–20° 继续直行 → 20–45° 微转 → 45–120° 转向 → 120–160° 急转 → ≥160° 掉头；首条 Depart、末条 ArriveDestination。
- **开源组件**：段长用 Boost.Geometry haversine（R=6371008.8 m IUGG 平均球，BSL-1.0，与 1 号 roadmodel `DEC-20261126-1` 同库同口径，未改源码）；段方位角为球面初始方位角标准公式（自写）；分档口径参考 OSRM（BSD-2）/Valhalla（MIT）公开 turn-classification 思路，**未复制任何 GPL（Navit）代码**。方案选择为"仅本次忽略多方案对比"（组员 4 选定）。2026-12-02 修复轮起，haversine/方位角经 `navigation/SphericalGeometry.{h,cpp}` 统一入口供引导与回放轨迹构造共用（口径同源）。
- **短段并段（2026-12-02 修复）**：由短段（< minSegmentM，默认 2 m）连接的连续顶点归为一个"簇"——簇间连接段必为长段；内部簇的入方位 = 进入簇的长段方位、出方位 = 离开簇的长段方位、机动点沿程距离 = 簇入口顶点累计弧长。真实路网折线在路口常有米级短段，原"跳过短段两侧顶点"的实现会把整个转向一起丢掉（漏报）；无短段时每顶点自成簇，行为与逐顶点判定一致。
- **输入边界**：折线由调用方提供（本类不读 3 号内部实现，符合契约 6.1 与 AGENTS §6）；真实 A* 路线折线由装配层接线时喂入，过渡期可用 1 号地图页导出轨迹点。
- **产出语义**：`distanceToManeuverM` = 机动点沿路线起点的沿程距离（与状态机 `advanceGuidanceAndProgress` 推进语义一致）；`index` 从 0 单调递增。
- **已知边界**：环岛/靠左/靠右（`RoundaboutEnter/Exit`、`KeepLeft/Right`）需要路网属性，折线输入不适用，不生成（如实标注，路网属性接入后扩展）。
- **接线（2026-12-02 修复：折线一次性注入）**：`GuidanceRoutePlanner` 装饰器拦截内层 `routeReady`，折线已设置且结果含路线时重写 `instructions`（3 号真实规划器不产引导），其余字段透传；**折线在首次回流消费后即失效**——偏航重算/下一次 `start()` 产生的是新路线，按旧折线注入会得到与路线错配的引导与从旧起点起算的距离，每条新路线须重新注入。`NavigationSession::startSimulated(request, polyline)` 折线重载用同一折线同时驱动回放轨迹（RouteTrackBuilder）与引导注入；`start()`/`startSimulated(request, track)` 开程前清除残留折线。
- **`usePlanner` 替换语义（2026-12-02 修复）**：会话构造时已接默认规划器（装饰器包 stub），原桥的"只允许接入一次"断言使 `usePlanner()` 在 Debug 构建必崩（Release 则旧规划器泄漏且新旧同时收请求）。`AsyncPlannerBridge::attachPlanner` 改为替换语义（断开并回收旧规划器，控制器接线保持构造时一次）；替换后折线重载不可用（引导注入由调用方包装饰器，公共件）。

### 5.1 模拟回放轨迹（RouteTrackBuilder）修复要点

- 弧长改用 Boost.Geometry haversine（`SphericalGeometry` 统一入口，去掉自写等距圆柱投影）；段内插值度空间线性（米级演示段长误差可忽略）。
- 每帧填写 `speedMps`（恒 = 配置速度）与 `bearingDeg`（所在段球面方位角），供 5 号仪表盘消费。
- 帧时间戳 = 首帧时间 + 弧长/速度：末帧间隔随实际剩余距离折算（原固定整步长使末段隐含速度偏低）。

## 6. 测试覆盖

| 测试目标（ctest） | 覆盖 |
| --- | --- |
| `navigation-state`（31 例） | 转换表逐条、偏航/重算去重、到达、定位丢失、权限拒绝、暂停、陈旧丢弃、stop 静默 |
| `navigation-contracts`（16 例） | 契约事件/快照/错误码形状、非法事件、RecordingController 对照 |
| `navigation-session`（7 场景） | 全链路到到达、偏航自动重算、暂停/恢复两层语义+单步、倍速/跳转/越界、stop 零回调+重新开程、Mock↔External 切换、**usePlanner 替换（Debug 断言回归 + 替换后仅新规划器收请求）** |
| `navigation-route-track`（6 例） | 路线折线等距采样、跨段插值、末点守卫、非法输入拒绝、与会话联通（**弧长折算时间戳/每帧速度与方向**） |
| `navigation-guidance`（13 例） | 分档/方向镜像/沿程距离（手算交叉验证 haversine）/**短段并段（路口米级短段转向不漏报）**/阈值注入/确定性/非法拒绝/**装饰器一次性注入**/会话全链路（折线开程→引导注入→guidanceUpdated 推进） |
| `navigation-location` / `-fixtures` / `-demo` | 回放语义与五类样例一致性 |
| 演示 | `p1-nav-state-demo`（模拟导航全链路 7 断言）、`p1-location-demo`、`p1-planner-demo` |

全量 CTest 29/29（main@1249d25 + 本模块，VM Debug 构建，158 s；零警告——3 条既有警告均为 5 号 MapScene/2 号 MapAreas）。

## 7. Navit 对标

见 [benchmarks/navit/NAVIT-20261202-4-navigation-engine-01.md](benchmarks/navit/NAVIT-20261202-4-navigation-engine-01.md)：本组已测（端到端场景 0.73–0.74 s、RSS ≈11.3 MiB、27/27）；Navit 侧引导推进/偏航重算/模拟回放受阻未测（Navit 未部署到本机），GeoClue2 vehicle 不适用（无对应插件）。
