# G6 适配层实测证据（第 4 次作业）

> 本目录存放 G6 导航客户端适配层（`src/pal/g6/G6NavigationClient`）的编译、自动化测试与端到端联调的原始证据，供联调报告第 8 节引用与后续复现。
> 提交基线：源码 main `5c96bac`，适配层交付 `0ca8054`，审查修复 `d8ca7b9`，demo 偏差验证 `59d5f4b`，本证据对应修复后的最终代码。

## 1. 编译结果（统一 Ubuntu 虚拟机）

环境：VirtualBox `p1-linux-member4`，Ubuntu 24.04.4 LTS / GCC 13.3.0 / CMake 3.28.3 / Qt 6.4.2 / Boost 1.83 / Ninja 1.11.1。

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-13 \
  -DP1_BUILD_G6_CLIENT=ON -DP1_BUILD_VOICE=OFF
cmake --build build --target p1_g6_client p1-g6-client-demo p1-g6-mock-tests -j2
```

结果：`libp1_g6_client.a`、`p1-g6-client-demo`、`p1-g6-mock-tests` 均构建成功，**0 错误 0 警告**。

## 2. 自动化测试（模拟服务，无需真实 G6）

`p1-g6-mock-tests`：本地 QTcpServer 模拟 G6 服务，喂入 G6 官方 examples 快照（`ready → awaiting_confirmation → replanned`）外加自建 `ready_with_alternatives.json`（多候选），覆盖完整链路：

- `fullSessionFlowWithReroute`：规划→导航→偏航→确认重算→RouteUpdated（含 confirm_reroute 下发 + confirmation_id 精确比对）
- `pauseResumeActions`：未暂停时 resume 拒绝；pause 下发 + 暂停态回填后 resume 成功下发
- `stopSendsActionAndSilences`：stop 动作下发 + NavigationStopped 事件 + **停止后静默**（等待超轮询周期确认无快照/状态/事件回流）
- `alternativeRoutesParsedAndSwitch`：多候选路线解析（3 条）+ switch_route 下发 + 非法 route_id 拒绝
- `failedLifecycleAborts`：lifecycle=failed 时 NavigationAborted + 错误信号
- `baseUrlDefaultHasTrailingSlash`：默认地址带尾斜杠（防拼接出 8060api/... 非法路径）
- `snapshot404Aborts` / `snapshot401Aborts`：会话失效(404)/令牌失效(401) 报错并中止（不静默卡死）
- `repeatedNetworkErrorAborts`：连续网络错误(500) 达阈值按连接丢失中止
- `pausedKeepsOffRoute`：暂停时若处于 confirmed 偏航保留 OffRoute（不被 paused 覆盖）
- `routeCountOutOfRangeRejected`：routeCount 越界拒绝，报错但不发 NavigationAborted、不建会话

```
PASS   : G6MockServiceTests::initTestCase()
PASS   : G6MockServiceTests::fullSessionFlowWithReroute()
PASS   : G6MockServiceTests::pauseResumeActions()
PASS   : G6MockServiceTests::stopSendsActionAndSilences()
PASS   : G6MockServiceTests::alternativeRoutesParsedAndSwitch()
PASS   : G6MockServiceTests::failedLifecycleAborts()
PASS   : G6MockServiceTests::baseUrlDefaultHasTrailingSlash()
PASS   : G6MockServiceTests::snapshot404Aborts()
PASS   : G6MockServiceTests::snapshot401Aborts()
PASS   : G6MockServiceTests::repeatedNetworkErrorAborts()
PASS   : G6MockServiceTests::pausedKeepsOffRoute()
PASS   : G6MockServiceTests::routeCountOutOfRangeRejected()
PASS   : G6MockServiceTests::cleanupTestCase()
Totals: 13 passed, 0 failed, 0 skipped, 0 blacklisted, 10936ms
```

原始日志：`mock-tests.log`（本目录）。

## 3. 端到端联调（真实 G6 服务，跨网络带令牌）

虚拟机 demo 经 NAT 网关 `10.0.2.2` 连宿主机 `G6Service.exe`（新版，含 fusion 包，Bearer 令牌），delayed 策略 + `--diverge --confirm`，验证**偏航 → 确认重算 → RouteUpdated** 完整链路（之前审查标注"待补测"的分支）：

```text
start G6 session: trajectory=route_0_5m strategy=delayed diverge
[status] Planning
[event] NavigationStarted :: G6 会话创建
[event] RoutePlanningStarted :: 向 G6 发起规划
[status] Navigating
[event] RoutePlanApplied :: 路线已就绪
[snapshot] 剩余 5919.79m route=g4-http-c8bba2e70650c8f3feee
[guidance] 前方 1.5 千米 左转 @ 1517.1m (TurnLeft) index=0
...（剩余距离实时递减）...
[status] OffRoute
[event] OffRouteDetected :: 距离超过阈值 / 匹配边不在路线
[demo] 检测到偏航，自动确认重算...
[status] Navigating
[event] RouteUpdated :: 路线已就绪
[guidance] 前方 996 米 左转 @ 995.7m (TurnLeft) index=1
[snapshot] 剩余 4866.36m route=g4-http-ccc8ee955a94b4dde1fe   ← route_id 已变
...（第二次偏航 → 重算）...
[status] OffRoute
[event] OffRouteDetected :: 距离超过阈值 / 匹配边不在路线
[demo] 检测到偏航，自动确认重算...
[event] RouteUpdated :: 路线已就绪
[guidance] 请准备：前方 51 米 右转 @ 51.1m (TurnRight) index=2
[guidance] 前方 319 米 左转 @ 319.4m (TurnLeft) index=3
```

验证通过的链路段：`confirmed→OffRoute` 状态映射、`OffRouteDetected` 事件、`confirm_reroute` 动作、`RouteUpdated` 事件、route_id 变化、guidance index 单调递增（0→1→2→3，即语音桥接可连播多条）、confirmationId 清理（两次确认无 409）。

## 4. G6 官方验收脚本

G6 交付包自带 `verify_g8_service.py`：导航 9 项全过（`ok:true`）；新版 `--verify-fusion` 三场景（scene_straight/urban_turn/junction，各 5050 帧）全过；新版 `--verify-new-g4`（G4 DLL 后端 + 候选路线切换）全过。

- 首次规划 `first_g4_request_id=053a542532ba4fc3a6e026d15f9499f8`
- 重算 `replan_g4_request_id=c46d4dbe8e5543f8a0a9ce1ed6b889ee`
- 新版 G4 后端 `g4_algorithm_backend=g4_a3_cpp`，四种算法距离一致（dijkstra/astar/bidirectional_astar/ch 均 26416.351 m），`supplier_candidate_switch_checked=true`

新版复验原始输出：`verify-new-g4-fusion.log`（本目录，`--verify-new-g4 --verify-fusion`）。

## 5. G6 示例快照 fixtures（随仓入库）

`docs/g6-upstream/examples/{ready,awaiting_confirmation,replanned,events}.json`：G6 官方 examples；`ready_with_alternatives.json`：在 ready.json 上叠加 3 条候选路线（`algorithm_used=astar`）的自建 fixture，用于测多候选解析与 switch_route（与官方样例同目录存放，测试经 CMake 宏 `P1_G6_EXAMPLES_DIR` 直接读此处，避免重复入库）。
