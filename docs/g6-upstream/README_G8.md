# G6 导航 HTTP 服务 · G8 接入说明

协议 `v1`，基于第三次作业 v3.0.6。G6 消费 G4 路线与 G5 匹配定位，负责导航状态、偏航判定与处理策略、转向、距离提醒、车道、途经点和到达。G8 使用返回结果绘制地图、车辆和提示，将用户操作提交给 G6。

## 启动

Windows x64 解压 `G6_G8_HTTP_API_v1_Windows_x64.zip`，在 `G6Service` 目录运行 `G6Service.exe`，保留同目录的 `_internal`。服务在独立控制台运行，使用自带的 G4 深圳服务和 G5 回放包。源码启动命令为 `python serve_g6.py`。两种入口接受相同参数。

同机默认地址为 `http://127.0.0.1:8060`。可加 `--port 8061` 更换端口。与另一台电脑联调时，在服务机的 PowerShell 设置令牌并监听局域网地址，G8 使用服务机的局域网 IP 与同一令牌。

```powershell
$env:G6_SERVICE_TOKEN = '替换为双方约定的长随机令牌'
.\G6Service.exe --host 0.0.0.0 --port 8060
```

客户端请求头为 `Authorization: Bearer <令牌>`。如果 G8 网页使用浏览器直接调用，同时传入 `--cors-origin http://G8前端主机:端口`，该来源须与网页实际 Origin 一致。服务采用明文 HTTP，适用于受控联调网络。

上游可由服务机配置。`--g4-url http://G4主机:8000/api/route` 使用已有 G4 服务，该服务须使用与本包相同的深圳路网。`--g5-package <目录>` 指定 G5 HMM 回放包。`--g5-live <文件>` 监听 G5 持续写入的 `.jsonl` 或最新位置 JSON。实时模式等待具有有效采样时间、同路网身份及道路匹配的 G5 新观测；源已配置和现场 GPS 验收分别记录。

## 端点

新版 G5 EKF 融合定位使用 `/api/v1/fusion/*`，提供独立的三场景回放和逐帧质量字段。配置参数为 `--g5-fusion-package`。具体接口、数据导入和字段说明见 [G5 融合定位接入说明](G5融合定位接入说明.md)。

| 方法 | 路径 | 用途 |
|---|---|---|
| `GET` | `/api/v1/health` | 服务就绪、已配置模式、路网版本和可选轨迹 |
| `POST` | `/api/v1/navigation/sessions` | 创建并启动导航，返回 `201`、`Location` 和初始快照 |
| `GET` | `/api/v1/navigation/sessions/{id}/snapshot` | 读取该会话当前完整状态 |
| `GET` | `/api/v1/navigation/sessions/{id}/events?after=0&limit=100` | 读取 `after` 之后的事件 |
| `POST` | `/api/v1/navigation/sessions/{id}/actions` | 暂停、恢复、停止、确认或取消重算、候选切换 |

所有 `POST` 使用 UTF-8 `application/json`。健康检查表示 G6 可以接收请求，G4 规划是否成功由会话状态和事件报告。

## 创建会话

Windows PowerShell 本机测试，未启用令牌时可直接执行以下示例。默认回放轨迹为 `route_0_5m`，终点由该轨迹最后一个有效匹配点提供。

```powershell
$base = 'http://127.0.0.1:8060/api/v1'
Invoke-RestMethod "$base/health"
$body = @{mode='replay'; trajectory_id='route_0_5m'; playback_speed=5; reroute_strategy='delayed'} | ConvertTo-Json
$session = Invoke-RestMethod "$base/navigation/sessions" -Method Post -ContentType 'application/json' -Body $body
$url = "$base/navigation/sessions/$($session.session_id)"
Invoke-RestMethod "$url/snapshot"
Invoke-RestMethod "$url/events?after=0&limit=100"
```

| 字段 | 约定 |
|---|---|
| `mode` | `replay` 或 `live`，默认 `replay` |
| `trajectory_id` | 回放轨迹 ID，见健康接口 |
| `playback_speed` | 回放倍率 0.25～20，默认 1。定位采样时间沿用 G5 时间轴 |
| `route_count` | 随包 G4 的期望路线数，1～4，默认 2。候选按实际返回数量展示 |
| `destination` | 自定义终点对象。实时会话必填，回放可省略 |
| `network_version` | 可带上健康接口返回的路网版本以校验客户端数据 |
| `reroute_strategy` | `immediate`、`delayed`、`smart`，默认 `immediate` |
| `algorithm` | `dijkstra`、`astar`、`bidirectional_astar`、`ch`。默认双向 A* |

自定义终点使用同一深圳路网的有向边，`offset_m` 从边起点沿行驶方向累计。G6 使用 G5 当前匹配点作为起点。示例终点来自 G4 随包的有向边定位样例，配合 `route_0_5m` 回放可复现偏航场景。

```json
{
  "mode": "replay",
  "trajectory_id": "route_0_5m",
  "playback_speed": 20,
  "reroute_strategy": "delayed",
  "destination": {
    "coordinate": [113.87934695794839, 22.55514558407136],
    "edge_id": 29424,
    "offset_m": 150.0
  }
}
```

实时会话将 `mode` 设为 `live`，提交真实终点道路定位，并省略回放轨迹和倍率。起始快照可能为 `waiting_for_position`。G5 发来有效定位后，G6 自动开始规划。

## 渲染和操作

| 快照字段 | G8 用途 |
|---|---|
| `session_id`、`state`、`lifecycle` | 绑定会话，显示当前导航状态。`lifecycle` 区分等待定位、活动、失败、到达和手动停止 |
| `position`、`last_observation` | `position.coordinates` 用于显示当前车辆。有效定位缺失时 `position` 为 `null`，最近观测可用于诊断 |
| `active_route`、`previous_route`、`alternative_routes` | 分别绘制主、旧、备选路线。可用候选由实际规划响应决定 |
| `deviation`、`deviation_point` | 使用 G6 已计算的判断、原因、证据和偏航点 |
| `reroute` | 显示当前策略、是否待确认、请求 ID、失败降级及确认编号 |
| `next_maneuver`、`lane_guidance`、`guidance` | 渲染转向、距离、车道、途经点和到达提示。缺少上游车道属性时车道字段可为 `null` |
| `remaining_distance_m`、`progress_m` | 距离和进度，单位米 |
| `integration` | 读取 G4 请求、G5 采样、路网版本和数据来源 |

坐标为 WGS84 `[longitude, latitude]`，速度单位 m/s，`heading_deg` 从正北顺时针。发布时刻 `timestamp` 与原采样时间不同，采样时间按 `integration.sample_time_base` 解释。回放结果可见 `g4_http_g5_replay` 和 `supplier_synthetic_replay`。是否已有同版上游结果可查 `integration.deliverable`，是否现场验收可查 `physical_live_gps_verified`。

当 `reroute.waiting_confirmation` 为 `true` 时，G8 显示确认按钮。将当次快照 `reroute.confirmation_id` 原样传回：

```json
{"action":"confirm_reroute","confirmation_id":"由当前快照取得"}
```

`cancel_reroute` 同样带确认编号。`pause`、`resume` 和 `stop` 只需 `action`。`switch_route` 还需当前候选的 `route_id`。确认后的 `rerouting` 表示正在计算，可继续查询快照。成功时得到 `active_route` 和 `previous_route`，失败时由 G6 保留当前路线并标记降级。

G6 的默认偏航判定综合有向道路身份、到规划线路的距离、有效航向和连续采样。默认距离阈值 50 米、基础确认时间 3 秒、匹配置信度阈值 0.5。有效航向在达到最低速度后参与判断。同路网高置信度的不同道路身份也可提供偏航证据，低质量定位会暂停累计证据。G8 根据 `deviation.status` 和 `deviation.reason` 展示实际判定。`immediate` 确认后直接重算，`delayed` 等待当次用户操作，`smart` 根据额外持续或道路偏离证据重算。

## 事件与错误

增量响应包含 `events`、`next_after`、`has_more`。首次取近期完整状态后，可用快照的 `event_sequence` 作为 `after`，以后按 `next_after` 续读。若需检查创建之初的完整过程，可从 `after=0` 读取保留窗口内的事件。每个会话保留最近 3000 条事件。游标过期或超前会返回 `409 EVENT_CURSOR_INVALID`，客户端应刷新快照并从新的游标继续。

`400` 表示参数有误，`401` 表示访问令牌缺失或无效，`404` 表示会话或端点不存在，`409` 表示当前状态不允许该操作，`503` 表示来源未配置或服务暂不可用。错误结构为 `{"error":{"code":"...","message":"..."}}`。`CONFIRMATION_EXPIRED` 时刷新快照再决定。`RESULT_UNKNOWN` 时先核对会话状态。

服务最多保留 16 个会话，达到上限时优先回收已停止、已到达或失败的会话。会话和事件保存在进程内，服务重启后重新创建。G8 可在联调结束时提交 `stop`。

## 验收

服务运行后，可以用交付中的 `verify_g8_service.py` 从 HTTP 客户端完成验收：

```powershell
python verify_g8_service.py --url http://127.0.0.1:8060
```

验证内容包含创建会话、暂停恢复、G6 自动判偏航、等待 G8 确认、实际 G4 重算、固定终点、事件游标和会话结束。回放输入为 G5 交付的合成轨迹匹配结果。该过程约需 20 秒。

交付包 `examples/` 提供这次 HTTP 联调得到的首次规划、待确认、新路线和事件响应。需要重新生成时向验证脚本传 `--examples-dir examples`。示例中的会话和请求编号属于该次测试，接入时使用本次服务实际返回的编号。
