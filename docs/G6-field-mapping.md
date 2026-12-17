# P1 ⇄ G6 字段映射表（第 4 次作业 · 4 号）

> 目的：将 G6 HTTP 服务（协议 v1）的 `snapshot` / `events` / `actions` 与 P1 组公共契约
> （`include/contracts/NavigationTypes.h` 的 `NavigationSnapshot` / `NavigationStatus` /
> `NavigationEventKind` / `NavigationErrorCode` / `GuidanceKind`）做逐字段映射，作为
> G6 HTTP 客户端适配层（`G6NavigationClient`）的实现依据与联调报告的映射证据。
>
> 更新：2026-12-10 经 G6Service 实测补齐枚举全集（见第 10 节）；2026-12-17 G6 新版（G4 DLL + 多候选路线）补充 `route_count`/`alternative_routes`/`algorithm_backend`（见 0.2 节）。

## 0.2 G6 新版补充（2026-12-17，G4 DLL 多候选路线）

G6 组 12-17 交付新版（44.7 MB），G4 路径规划由 `route_worker.exe` 升级为 **DLL 后端**（`data/g4_algorithms/`），并新增**多候选路线**能力。经实测确认：

| 项 | 内容 | 对 4 号适配层影响 |
| --- | --- | --- |
| `route_count` 请求参数 | 1~4，默认 2；`route_count:0` 返回 `400 INVALID_OPTION` | `SessionOptions.routeCount` 已透传（1~4 才发出）|
| `active_route.metadata.algorithm_backend` | 新版为 `g4_a3_cpp`（DLL） | 只读元数据，不改映射 |
| `active_route.metadata.algorithm_used` | 主路线实际算法（`bidirectional_astar` 等）| 只读元数据 |
| `alternative_routes` 数组 | 候选路线，标 `algorithm_used=astar` | 已映射为 `alternativeRoutes()`（`QVector<RoutePlanRef>`）+ `alternativeRoutesChanged` 信号 |
| `switch_route` 动作 | `{"action":"switch_route","route_id":...}` 切换主路线 | 已提供 `switchRoute(routeId)` 下发（校验 route_id 在候选集内才发）|
| `capabilities.alternative_route_switch` | `false` → **`true`** | 表明多候选已可用 |

**边界说明**：`route_count`/`alternative_routes`/`switch_route` 的**数据链路**已由 4 号适配层接入（透传参数、解析候选、下发切换）；候选路线的** UI 展示与点选切换入口**依赖渲染层，归 1/5 号装配层。`alternative_routes` 映射进 `RoutePlanRef`（复用 `mapRoute`，routeId/geometryRef/总距/时长/source 齐备），UI 无需再解析 G6 原始 JSON。

## 0.1 G6 实测枚举全集（2026-12-10，G6Service v1 实测）

| 字段 | 完整取值 |
| --- | --- |
| `state` | `calculating` / `navigating` / `rerouting` / `paused` / `arrived` / `stopped` / `waiting_for_position`（文档声明，未实测）|
| `lifecycle` | `active` / `arrived` / `stopped` / `failed`（文档声明）/ `waiting_for_position`（文档声明）|
| `deviation.status` | `unknown`（未定位/规划中）→ `on_route`（在路线）→ `suspected`（疑似偏航，累计证据中）→ `confirmed`（确认偏航）|
| `reroute.status` | `idle` / `awaiting_confirmation` / `rerouting` |
| `guidance.status` | `active` / `waiting` / `arrived` |
| `maneuver.kind` | 实测 `left` / `right` / `arrive`；其余（`straight`/`uturn`/`roundabout`…）为语义反推，待官方源码核对 |

## 0. 两套模型的关键差异（先说结论）

| 维度 | G6（上游）| P1 契约（下游）|
| --- | --- | --- |
| 状态模型 | `state`（当前态）+ `lifecycle`（生命周期）**双维度** | 五态单枚举 `NavigationStatus` + `paused` 子标志 |
| 状态值 | `calculating`/`navigating`/`rerouting`/`paused`/`arrived`/`stopped`/`waiting_for_position` | `Idle`/`Planning`/`Navigating`/`OffRoute`/`Arrived` |
| 暂停 | 独立 `state=paused` | `paused` 布尔子标志（契约第 3 版设计）|
| 偏航 | `deviation.status`（`on_route`/`confirmed`）+ `reroute.waiting_confirmation` | `OffRoute` 状态 + `OffRouteDetected` 事件 |
| 事件 | 增量 `events[].event`（`ROUTE_OK`/`REPLAN_WAITING`/`REPLAN_CONFIRM`/`POSITION`/…）| `NavigationEventKind` 15 种枚举 + reason |
| 错误 | HTTP 状态码 + `error.code`（字符串）| `NavigationErrorCode` 4 类枚举 |
| 坐标 | `[longitude, latitude]`（数组）| `GeoCoordinate`（带 crs 标记，见 LocationTypes.h）|
| 距离/时长 | `remaining_distance_m`（米）；`duration_s`（秒，多为 null）| `remainingDistanceM`（米）/`remainingDurationSec`（秒）|

## 1. 状态映射：G6 `state`+`lifecycle` → P1 `NavigationStatus`

| G6 `state` | G6 `lifecycle` | P1 `NavigationStatus` | P1 `paused` | 说明 |
| --- | --- | --- | --- | --- |
| `waiting_for_position` | `active` | `Planning` | false | 等待首个定位，尚未规划 |
| `calculating` | `active` | `Planning` | false | 规划/重算中 |
| `navigating` + `deviation.status=on_route` | `active` | `Navigating` | false | 正常导航 |
| `navigating` + `deviation.status=suspected` | `active` | `Navigating` | false | 疑似偏航、证据累计中，仍导航（G6 未切状态）|
| `navigating` + `deviation.status=confirmed` | `active` | `OffRoute` | false | 已确认偏航、待用户确认重算 |
| `rerouting` | `active` | `OffRoute` | false | 确认后重算中 |
| `paused` | `active` | `Navigating` | **true** | 暂停作为子标志 |
| `arrived` | `arrived` | `Arrived` | false | 到达 |
| `stopped` | `stopped` | `Idle` | false | 手动停止 |
| —（`failed`）| `failed` | `Idle` | false | 失败回 Idle，详见错误映射 |

> 关键差异（实测确认）：G6 的"偏航"是 **`deviation.status` 的三段式**（`on_route`→`suspected`→`confirmed`），
> 在 `suspected` 阶段 G6 仍保持 `state=navigating`，只有 `confirmed`（+ delayed 策略等确认）才进重算。
> 而 P1 契约的 `OffRoute` 状态一旦进入就表示"持有旧路线等待重算"。因此映射时：
> **`suspected` 映射到 `Navigating`（不切状态）**，`confirmed` 才切 `OffRoute`。这是两套偏航语义的实质差异，
> 联调报告必须明确。

## 1.1 偏航语义差异（重要）

| 维度 | G6 | P1 契约 |
| --- | --- | --- |
| 偏航判定粒度 | `suspected`（累计证据）→ `confirmed`（确认）两阶段 | 单次 `OffRoute`（>15m 且 ≥3s ≥3帧）|
| 阈值 | 距离 50 m / 3 s / 置信度 0.5 | 距离 15 m / 3 s / 最小间隔 10 s |
| 确认机制 | `delayed` 策略等用户 `confirm_reroute` | `OffRouteDetected` 后按去重自动重算 |

> 注：G6 的 `lifecycle.failed` 在 P1 五态里无对应位，映射为 `Idle`，并产生 `NavigationAborted`
> 事件（见第 3 节）。

## 2. 快照字段映射：G6 `snapshot` → P1 `NavigationSnapshot`

| P1 `NavigationSnapshot` 字段 | 来源（G6 snapshot 字段）| 换算/备注 |
| --- | --- | --- |
| `status` | 见第 1 节状态映射 | — |
| `paused` | `state == "paused"` | 布尔 |
| `navigationId` | `engine_session`（int → uint64_t）| G6 会话内引擎编号 |
| `currentRequestId` | 由适配层自维护（建会话/重算时递增）| G6 无直接对应；用 `reroute.request` 或事件序号映射 |
| `route` | `active_route` | 见第 4 节 |
| `currentPosition` | `position` | 见第 5 节；`position=null` 时置空 |
| `remainingDistanceM` | `remaining_distance_m` | 直接透传（米）|
| `remainingDurationSec` | —（G6 不提供，`duration_s` 多为 null）| 置 `std::nullopt` |
| `guidance` | `guidance.next_maneuver` | 见第 6 节 |
| `guidanceIndex` | `next_maneuver.id`（`"turn:14"` 解析序号）→ 或由适配层自维护单调序号 | G6 用字符串 id，P1 用 uint32 递增 |
| `dataVersion` | `integration.network_version`（路网版本）| 用作快照数据版本 |
| `source` | `position.source == "G5"` 且 `position_source_mode == "replay"` → `Real`；否则 `Mock` | G6 定位来自真实 G5 匹配，标 Real |
| `updatedAtMs` | `timestamp`（ISO8601 → Unix ms）| 需时区换算 |

## 3. 事件映射：G6 `event` → P1 `NavigationEventKind`

| G6 `event`（events[].event）| P1 `NavigationEventKind` | 触发时机 |
| --- | --- | --- |
| `POSITION` | （不单独映射，只推进 position）| 无对应状态变化事件 |
| `ROUTE_OK`（from=calculating）| `RoutePlanApplied` | 首次规划成功 |
| `ROUTE_OK`（from=rerouting）| `RouteUpdated` | 重算成功 |
| `REPLAN_WAITING` | `OffRouteDetected` | 判偏航、等确认 |
| `REPLAN_CONFIRM` | `RerouteRequested` | 用户确认重算 |
| `REPLAN_*`（取消/降级）| `RerouteRejected` | 重算失败降级 |
| （`PAUSE`/`RESUME`，若有）| `NavigationPaused`/`NavigationResumed` | 暂停/恢复 |
| （`ARRIVED`，若有）| `Arrived` | 到达 |
| （`STOP`，若有）| `NavigationStopped` | 停止 |
| （`FAILED`/`ABORT`，若有）| `NavigationAborted` | 失败中止 |

> 注：G6 事件还带富字段 `from`/`to`/`rule`/`reason`，P1 `NavigationEvent` 的 `reason`
> 字段可直接透传 G6 的 `reason`/`reason` 中文文本；`status` 字段用事件 `to` 经第 1 节映射。

## 4. 路线映射：G6 `active_route` → P1 `RoutePlanRef`

| P1 `RoutePlanRef` 字段 | G6 来源 | 备注 |
| --- | --- | --- |
| `routeId` | `active_route.route_id` | 透传 |
| `dataVersion` | `active_route.network_version` | 透传 |
| `geometryRef` | `active_route.coordinates`（折线）序列化 | 需要把坐标数组序列化成 3 号定义的几何格式（见 2/3 号契约），或透传 JSON |
| `totalDistanceM` | `active_route.metadata.declared_distance_m` | 米 |
| `totalDurationSec` | `active_route.metadata.estimated_time_s`（多为 null）| null 时置 0 |
| `source` | `Real`（来自 G4 真实规划）| 固定 Real |
| `requestId` | 适配层自维护 | G6 用 `g6_request_id` 字符串，无 uint64 |

> 注意：G6 的 `edge_ids` 是深圳路网的边编号（字符串数组），P1 契约的 `geometryRef`
> 是"不透明字符串"，格式由 2/3 号定义。适配层需与 3 号确认如何把 G6 的折线+边
> 序列化为 `geometryRef`。这是跨路网对接的一个待确认点。

## 5. 位置映射：G6 `position` → P1 `PositionSample`

| P1 `PositionSample` 字段 | G6 `position` 来源 | 换算 |
| --- | --- | --- |
| 坐标 | `coordinates` = `[lon, lat]` → `GeoCoordinate`（度，crs=EPSG:4326）| 数组 → 结构体 |
| 速度 | `speed_mps` | 透传（m/s）|
| 方向 | `heading_deg`（`heading_valid=false` 时忽略）| 透传（度，正北顺时针）|
| 时间戳 | `sample_timestamp_s`（相对秒，`sample_time_base=relative`）| 需转 Unix ms（适配层记会话起始墙钟 + 相对秒；回放倍速会拉伸时间轴，20× 时相对秒会冲到未来，属已知边界，见报告）|
| 精度 | G6 无直接水平精度字段 | `horizontalAccuracyM` 保持空（`nullopt`）。`match_distance_m` 是 GPS 到匹配道路残差、`confidence` 是匹配置信度，两者都不是定位精度，不伪造 |
| seq | `sequence` | 透传 |

> 注意：G6 的 `heading_semantics = matched_road_direction_not_vehicle_heading`（匹配道路方向，非车头朝向）；
> `distance_semantics = raw_gps_to_matched_road_residual_not_route_deviation`（GPS 到匹配点残差，非偏离路线距离）。
> 这两点语义差异必须写入联调报告，避免误用 heading 做偏航判定。

## 6. 引导映射：G6 `guidance` → P1 `GuidanceInstruction`

| P1 `GuidanceInstruction` 字段 | G6 `guidance.next_maneuver` | 换算 |
| --- | --- | --- |
| `kind` | `kind`（`left`/`right`/`straight`/`uturn`/`roundabout`/…）| 见下表分档 |
| `text` | `text`（"前方 1.6 千米 左转"）| 透传 |
| `distanceToManeuverM` | `distance_m` | 透传 |
| `index` | 适配层自维护（从 0 递增）；G6 的 `id`（`"turn:14"`）用于去重比对 | 字符串 → uint32 |

G6 `kind` → P1 `GuidanceKind` 分档：

| G6 `kind` | P1 `GuidanceKind` |
| --- | --- |
| `straight` / `continue` | `ContinueStraight` |
| `left` | `TurnLeft` |
| `right` | `TurnRight` |
| `slight left` / `slight_left` | `SlightLeft` |
| `slight right` / `slight_right` | `SlightRight` |
| `sharp left` / `sharp_left` | `SharpLeft` |
| `sharp right` / `sharp_right` | `SharpRight` |
| `uturn` | `UTurn` |
| `roundabout` / `enter_roundabout` | `RoundaboutEnter` |
| `exit_roundabout` | `RoundaboutExit` |
| `merge` | `Merge` |
| `arrive` / `destination` | `ArriveDestination` |
| 未知 | `Unknown` |

> 实测确认（2026-12-10）：G6 `guidance.status` 有 `active` / `waiting` / `arrived` 三态；
> `next_maneuver.kind` 已实测到 `left` / `right` / `arrive`。到达时 `next_maneuver=null`、
> `guidance.status=arrived`、`guidance.text="已到达目的地 · 本次引导结束"`。
> P1 侧到达语义通过 `NavigationStatus::Arrived` + `GuidanceKind::ArriveDestination` 表达，
> 不依赖 `next_maneuver` 非空，适配层需处理 `next_maneuver=null` 的到达态。

## 7. 错误映射：G6 `error.code` + HTTP 状态 → P1 `NavigationErrorCode`

| G6 错误（HTTP 状态 + `error.code`）| P1 `NavigationErrorCode` |
| --- | --- |
| `404` 会话不存在 / `400 ROADNET_MISMATCH` | `NoRouteAvailable` |
| `409` 状态不允许 / `CONFIRMATION_EXPIRED` | `NoRouteAvailable`（或 `PlanningFailed`）|
| `503 LIVE_SOURCE_NOT_CONFIGURED` / `SERVICE_ERROR` | `PlanningFailed` |
| 客户端主动 cancel | `PlanningCancelled` |
| 位置长期无效（G6 `position=null` 持续）| `AbortedByLocationLost` |

## 8. 动作映射：P1 命令 → G6 `/actions`

| P1 操作 | G6 action | body |
| --- | --- | --- |
| 开始导航 | `POST /navigation/sessions` | `{mode, trajectory_id/destination, ...}` |
| 暂停 | `{"action":"pause"}` | — |
| 恢复 | `{"action":"resume"}` | — |
| 停止 | `{"action":"stop"}` | — |
| 确认重算 | `{"action":"confirm_reroute","confirmation_id":"..."}` | confirmation_id 取自快照 |
| 取消重算 | `{"action":"cancel_reroute","confirmation_id":"..."}` | — |

## 9. 待确认项（联调报告必记）

1. G6 `geometryRef` 与 3 号几何格式的对接（`edge_ids`/`coordinates` 折线如何序列化）。
2. ~~G6 完整 `kind` / `state` / `lifecycle` / `event` 枚举全集~~ → **已实测补全**（见 0.1 节）；仅 `maneuver.kind` 的 `straight`/`uturn`/`roundabout` 等罕见值待官方源码核对。
3. 相对时间戳 `sample_time_base=relative` → Unix ms 的换算基准。
4. 深圳路网 `edge_id` 与 P1 导入路网 `NodeId/EdgeId` 的对应关系（跨路网，需 G4/G5 组协商）。
5. P1 `GuidanceInstruction.index` 与 G6 `maneuver.id` 的去重对齐策略。
6. **事件全集**：G6 `events[].event` 目前仅实测 `ROUTE_OK`/`REPLAN_WAITING`/`REPLAN_CONFIRM`/`POSITION`，`PAUSE`/`RESUME`/`ARRIVED`/`STOP`/`FAILED` 等事件名需在 pause/resume/stop 实测时补全。

## 10. 实测记录（2026-12-10，G6Service v1）

- 环境：G6Service.exe，`http://127.0.0.1:8060`，深圳路网，回放轨迹 `route_0_5m`（5,275 采样）。
- 实测场景：immediate 策略到导航、delayed 策略偏航→`confirm_reroute`→重算、近终点强制 `arrived`。
- 完整状态/枚举见 0.1 节；`deviation` 的 `confirmed`/`suspected` 完整对象字段见 `docs/benchmarks/G6-联调实测-20261210.md`。
- 验证脚本：交付包自带 `verify_g8_service.py`，9 项全过（`ok:true`）。
