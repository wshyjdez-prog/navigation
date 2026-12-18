# 方案抉择记录

本文件记录 P1 Linux 组关键模块算法从候选组合到实测、最终选择和代码清理的过程。执行规则见 [AGENTS.md 第 7 节](AGENTS.md#7-关键模块算法的方案组合实测与最终抉择)，项目当前状态见 [project.md](project.md)。

创建日期：2026-10-12（Asia/Shanghai）。目前仅建立流程与模板，**尚未进行算法方案试验，也没有已确认的算法方案或实测指标**。新增文档规则本身不触发算法试验。

2026-10-18：随新任务调整为 Linux PAL 适配；既有候选试验流程保留，尚无真实算法选型或指标。

## 记录方式与索引

- 每项抉择使用 `DEC-日期-组员编号-主题-序号`，例如 `DEC-20261012-1-example-01`（仅格式示例，不是真实记录）。
- 一种候选组合是一套完整的算法与配套实现。先由组员选择 2–3 种试验，实测展示后再确认 1 种写入项目；也可明确选择“忽略：仅本次跳过方案对比规则”。
- 每个阶段及时填写，不等结束才补记。保留已展示数据与确认历史；条件变化导致重做时添加新记录，关联旧 ID，避免改写原始结论。
- 跨组接口决定仍以 `project.md` 接口登记为入口，本文件用接口 ID 关联；方案试验选择不能替代跨组接入确认。
- 时间使用 Asia/Shanghai；未知指标用“未测+原因”，不适用指标用“不适用+原因”；确认人、确认原文和时间不得推测。
- 自 2026-10-31 起，各入选组合及正式方案的性能试验同时遵守 [AGENTS.md 第 8 节](AGENTS.md#8-以-navit-为持续性能对标项目)，关联 [Navit 对标报告](docs/navit-benchmark.md)。Navit 对标要求由用户明确确认，原文见该规范第 1 节；本次只维护规则，未开展算法试验或性能测量。一次忽略仅跳过候选组合之间的试验，不豁免 Navit 对标及记录；历史抉择不补造 Navit 指标。
- 状态：待选择试验组合 → 试验中 → 待最终确认 → 已确认待清理 → 已完成；中间可标受阻。一次忽略单独标记，不等于功能已验收。

| 记录 ID | 模块/组员 | 状态 | 入选试验组合 | 最终方案或忽略去向 | 项目/日志关联 |
| --- | --- | --- | --- | --- | --- |
| `DEC-20261028-4-offroute-reroute-01` | 偏航判定与重算去重 / 4 | 已确认（单方案，未按 7.1 做 2–3 种试验对比，见该记录第 2 节） | 候选 2（偏离 > 15 m 持续 ≥ 3 s；重算最小间隔 10 s；在途不重复请求） | 候选 2，已写入 `NavigationController.h` 第 ⑥ 节与样例 | project.md 2026-10-28 记录；ai_log 对话 8 |
| `DEC-20261101-4-planner-bridge-interface-01` | 规划计算对接接口 / 4（AGENTS 第 3 节跨组接口选择） | 已确认（方案 B） | 不适用（接口选择，非算法试验） | 方案 B：沿用 `include/contracts/NavigationController.h` 既有 `RoutePlanner`/`MapMatcher` 抽象接口为对接缝，4 号交付 `AsyncPlannerBridge` + `StubRoutePlanner`；3 号真实 A*/HMM 实现该接口即插即换 | project.md 第二次作业 4 号行；ai_log 对话 13 |
| `DEC-20261101-4-async-model-01` | 规划对接异步执行模型 / 4 | 本次忽略（单方案，未做 2–3 种试验对比） | QThread+Worker / QtConcurrent / 忽略 三选项展示 | QThread+Worker（`AsyncPlannerBridge` 内部 QThread，functor 队列投递 + QueuedConnection 回流）；契约注释 ① 预设该模式 | project.md 第二次作业 4 号行；ai_log 对话 13；Navit：NAVIT-20261101-4-planner-bridge-01 |
| `DEC-20261126-4-state-machine-01` | 导航状态机与第 3 次补定阈值 / 4 | 已确认（转换表照编码；阈值三选一） | 到达 10/25/50 m、丢失 10/30/60 s、回归：仅重算 vs 对称判定 | 五态状态机照契约第⑤节实现；补定到达 25 m、定位丢失 30 s 中止、精度 >50 m 不参与判定、回归对称判定（≤15 m 持续 ≥3 s）；偏航/重算沿用候选 2 | project.md 第 3 次作业 4 号行；ai_log 对话 29 |
| `DEC-20261202-4-route-bench-01` | 开源路由算法性能基准（Boost 同图对比）/ 4 | 已完成（11-23 完成未推送，12-02 入库补录） | 不适用（基准测量，非算法选型——5 算法全部保留为对比对象） | `p1_algorithms_route_bench`：3 号 findRoute 端到端 vs Boost Dijkstra(早停)/A*(h=0)/A*(欧氏)/Bellman-Ford，确定性合成网格，最短距离交叉验证 | project.md 进度表 4 号行；ai_log 对话 47；docs/benchmarks/route-algorithm-bench/ |
| `DEC-20261101-5-renderer-01` | LinuxRenderer 渲染路径 / 5 | 本次取消界面比较 | 已撤回 A+B 试验入口 | 正式页面固定使用 A 缓存底图；B 仅保留为开发期正确性对照 | project.md 2026-11-01 记录；ai_log 对话 13；NAVIT-20261101-5-renderer-01 |
| 暂无（其他） | — | 尚未开展 | — | — | — |
| `DEC-20261111-1-area-labels-01` | 地图面名称标注（分级瓦片）/ 1 | 已完成（Navit 渲染对标受阻待补） | A 瓦片内烘焙（严格避让）、B 帧级屏幕叠加（贪心避让） | A 瓦片内烘焙；B 已清理 | project.md 2026-11-11 面名称记录；ai_log 对话 19；NAVIT-20261111-1-area-labels-01 |
| `DEC-20261111-1-edge-loading-01` | 地图拖动/缩放边缘加载 / 1 | 已完成（Navit 对标受阻待补） | A 外扩帧+渐进+粗底图、B 后台预取环+渐进 | A；B 已清理 | project.md 2026-11-11 边缘空白记录；ai_log 对话 20；NAVIT-20261111-1-edge-loading-01 |
| `DEC-20261111-1-route-mode-01` | 路线模式（一般/行车）道路选择 / 1 授权，主责 3、4 | 已确认（用户指定单方案，明确不补做对比；Navit 耗时待补） | 不适用 | 参照 Navit 0.5.7 car 配置的硬过滤 | project.md 2026-11-11 路线模式记录；ai_log 对话 22；NAVIT-20261111-1-route-mode-01 |
| `DEC-20261111-1-poi-index-01` | 兴趣点名称索引与最近 20 个 / 1 授权，主责 2 | 已完成（Navit 对标受阻待补） | A FTS5 trigram、B 内存单字倒排、C R 树扩圈 | B；A、C 已清理 | project.md 2026-11-11 兴趣点搜索记录；ai_log 对话 23；NAVIT-20261111-1-poi-index-01 |
| `DEC-20261111-1-poi-dedup-01` | 导入后同名临近 POI 合并 / 1 授权，主责 2 | 用户指定单方案（规则由用户给出）；未做 2–3 种试验对比 | 不适用 | 同名 + ≤100 m 贪心合并（id 序，保留最小 id） | project.md 2026-11-11 兴趣点搜索记录；ai_log 对话 23；NAVIT-20261111-1-poi-index-01 |
| `DEC-20261111-1-long-route-01` | 远距离路线规划的路网加载 / 1 授权，主责 2（接口）、3/4（规划） | 本次忽略（单方案 A） | A 仿 Navit 分级加载 / B 放宽上限 / C 全省主干网常驻 / 忽略 四选项展示 | A：全量超限时改用分级路网 | project.md 2026-11-11 远距离规划记录；ai_log 对话 25；NAVIT-20261111-1-long-route-01 |
| `DEC-20261101-3-open-source-01` | A*/HMM 来源与 Qt 适配 / 3 | 本次忽略多方案比较；独立验收通过，Navit 待测 | Boost.Graph A*、固定 FMM HMM | h=0 有向图、外部 CLI 与有限窗口，公共契约不变 | project.md 三号汇总；ai_log：A* 对话 12，FMM/HMM 对话 13（原 ID 保留） |
| `DEC-20261111-1-osm-feature-import-01` | 标准 OSM 要素导入（POI/道路/面）/ 1 授权，主责 2 | 用户指定单方案；未做 2–3 种试验对比，也未选择“忽略”，待用户确认是否补做 | 不适用 | libosmium 两遍读取 + Assembler 组面 + SQLite schema 2 | project.md 2026-11-11 记录；ai_log 对话 18；NAVIT-20261111-1-osm-feature-import-01 |
| `DEC-20261123-1-voice-backend-01` | LinuxVoiceAdapter 本地 TTS/ASR 后端 / 1（X09：G10 无接口，按组员要求用开源代替） | 已完成（清理与复验完成；真人语音/扬声器、Navit espeak-ng 命令行待补测） | A espeak-ng+Vosk、B speech-dispatcher+Vosk、C Piper+whisper.cpp（三种全选） | D Piper+Vosk（由 C 的 TTS 与 A/B 的 ASR 组成，组员明确选择）；espeak-ng、speech-dispatcher、whisper.cpp 已清理 | project.md 2026-11-23 语音记录；ai_log 对话 26；NAVIT-20261123-1-voice-01 |
| `DEC-20261126-1-road-model-01` | 路网建模（投影/边长、有向图、吸附索引、行车子图）开源化 / 1 授权，主责 3，影响 2、4 | 已完成（Navit 对标受阻待补） | A Boost 一体、B Boost+GeographicLib | A；B、试验开关与试验目标已清理 | project.md 2026-11-26 路网建模记录；NAVIT-20261126-1-road-model-01 |
| `DEC-20261201-1-route-progress-01` | 偏航距离/沿线里程（3 号 `measureRouteProgress`/`projectOnEdge`）开源化 / 1 授权，主责 3，影响 4 | 已完成（Navit 对标受阻待补） | A1 BG closest_points 线性、A2 BG R*-tree 最近段 | A2；A1 已清理 | `NAVIT-20261201-1-open-source-swap-01`、AI 日志 34 |
| `DEC-20261201-1-nav-fsm-01` | 导航五态与偏航去抖（4 号 `NavigationStateMachine`/`OffRouteDetector`）开源化 / 1 授权，主责 4 | 已完成（Navit 对标受阻/不适用） | B1 Boost.MSM、B2 Boost.Statechart | B1；B2 已清理 | `NAVIT-20261201-1-open-source-swap-01`、AI 日志 34 |
| `DEC-20261201-1-geo-projector-01` | 规划对接投影（4 号 `GeoProjector`）开源化 / 1 授权，主责 4，对接 3 | 已完成（Navit 不可比） | C1 Boost.Geometry srs tmerc、C2 GeographicLib TransverseMercator | C1；C2 已清理 | `NAVIT-20261201-1-open-source-swap-01`、AI 日志 34 |
| `DEC-20261201-1-offline-package-01` | 离线包安装暂存（2 号 StorageAdapter）开源化 / 1 授权，主责 2；X07 未替代 | 已完成（Navit 不适用） | D1 libarchive、D2 OSTree | D1；D2 已清理 | `NAVIT-20261201-1-open-source-swap-01`、AI 日志 34 |
| `DEC-20261202-1-guidance-maneuver-01` | 导航语音引导的转弯（机动点）识别 / 1（影响 4 引导、5 转向卡） | 已完成（Navit 对标受阻待补） | A 纯几何转角、B 路网拓扑+转角 | B；A、试验开关与试验程序已清理 | project.md 2026-12-02 语音引导记录；AI 日志 37；NAVIT-20261202-1-voice-guidance-01 |
| `DEC-20261203-1-map-matching-01` | 连续地图匹配（FMM/HMM）在高密度路网的错路 / 1 授权，主责 3，影响 4（偏航判定）、5（车辆显示） | 已完成（Navit 对标受阻待补） | A 参数调整（自适应误差）+扩大候选、B A+输出稳定层 | B（清理后加稳定层 σ 下限 8 m 并复测）；试验开关与试验程序已清理 | project.md 2026-12-03 地图匹配记录；AI 日志 40； `NAVIT-20261203-1-map-matching-01`；试验数据 `docs/benchmarks/trials/DEC-20261203-1-map-matching-01/` |
| `DEC-20261210-2-offline-update-01` | 离线包下载与增量更新 / 2（含 X07 跨组接口选择） | 本次忽略（单方案；新增源码未构建、未测试） | X07：A 传输抽象+本地/离线仓库、B Qt Network HTTP、C 仅本地镜像；增量策略：文件级清单差分、二进制 delta patch、整包替换 | X07 选 **A**（HTTP 预留 seam，`http(s)://` 明确拒绝）；增量选 **文件级清单差分 + 未变化文件本地复用 + 断点续传**；其余候选与 delta/整包未实现、未清理 | project.md 2026-12-10 记录与 X07 接口行；ai_log 对话 50；NAVIT-20261201-2-storage-adapter-01（受阻） |
| `DEC-20261213-4-g6-integration-01` | G6 导航引擎接入（X06 第 4 次）/ 4 | 已完成（适配层交付；整组端到端/真实 GPS 待后续） | 方案 A 替换为 G6 真实 HTTP 实现、方案 B 继续本组自研状态机（第 3 次已采用） | 方案 A：`G6NavigationClient` 实现 `NavigationController`，消费 G6 HTTP 服务替换自研状态机/偏航/引导；详见 `docs/G6-联调测试报告.md` | project.md 进度表 4 号行；ai_log 对话 48；Navit：不适用（纯 HTTP 客户端适配，无算法选型） |

### DEC-20261201-1-route-progress-01：偏航距离/沿线里程改用开源几何

#### 1. 背景与约束

- 发起：2026-12-01（Asia/Shanghai），组员 1（对话中确认“1 号”）。状态：**已完成**（Navit 对标受阻待补）。跨模块：主责 3 号（`src/algorithms/qt/FmmMapMatcher.cpp`、`src/app/NavigationWorkflowLive.cpp`），结果供 4 号状态机使用（`MapMatchResult::distanceToRouteM/alongRouteDistanceM`）。
- 任务原文：“对第三次作业进行集成，若是涉及对外接口的部分并且其他组员又没有使用其他组或开源算法的情况，就将相应模块换成开源算法实现。”范围选择原文：“3号 偏航/沿线距离,4号 导航状态机,4号 GeoProjector 投影,2号 离线包校验/安装”。
- 被替换：`measureRouteProgress`（点到折线最近点、累计里程）与 `projectOnEdge`（点到入边投影）均为手写向量投影。FMM（Apache-2.0）与 Boost A* 已是开源，不改。
- 跨组接口：X04/X05（G4/G5 算法来源，未交付）；本次不接外部组，不改 `MapMatchResult`/`MapMatcher` 公共契约。
- 基线：本地 main `2509995`（含第三次作业五人合并），试验分支 `codex/member-1/assignment3-open-source`。

#### 2. 全部候选与第一次选择

| 组合 | 算法+数据结构+依赖 | 预期利弊（展示时，非实测） | 入选 |
| --- | --- | --- | --- |
| A1 | Boost.Geometry `closest_points`/`length`/`distance` 逐段线性扫描 + 累计里程；米制沿用 RoadModel tmerc | 改动最小，长路线 O(n) | 是 |
| A2 | Boost.Geometry `rtree<segment, rstar<16>>`（每条路线建一次）+ `nearest` + 前缀里程，候选段再用 `closest_points` 精算、并列取最早段 | 长路线查询快；需按路线缓存索引 | 是 |
| A3 | Boost.Geometry geographic 策略直接在 WGS84 上求点到线距离 | 免投影；沿线里程另算、较慢 | 否 |

- 同时展示“忽略：仅本次跳过方案对比规则”。组员 1 于 2026-12-01 选择：“A1 BG closest_points,A2 BG R*-tree 最近段”。

#### 3. 实现范围与实测方法

- 公共：`src/algorithms/progress/RouteProgress.h`（`RouteProgressIndex`、`buildRouteProgressIndex`、`measureRouteProgress`）、`SegmentProjection.h`（Boost.Geometry 单段投影；按段长缩放，避免 1e-180 m 短段平方下溢）。A1 `progress/RouteProgressLinear.cpp`，A2 `progress/RouteProgressRtree.cpp`；CMake 缓存变量 `P1_ROUTE_PROGRESS=A1|A2`（库 `p1_algorithms_progress`）。`FmmMapMatcher` 在 `setReferenceRoute` 时建一次索引；`projectOnEdge` 改用 `SegmentProjection.h`（两方案共用）。
- 试验专属：`tools/trials/RouteProgressBench.cpp`、选项 `P1_ROUTE_PROGRESS_TRIALS`（`p1-route-progress-bench-A1/A2`）。
- 环境（四项共用）：Ubuntu 24.04.5 LTS（内核 7.0.0-44，本机 Ubuntu 桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB 内存；GCC 13.3.0、CMake 3.28.3、Ninja、Qt 6.4.2、Boost 1.83.0、GeographicLib 2.3；CMake Release，基准单线程，桌面空闲。构建目录在 scratchpad（不入库）。
- 数据：合成米制路线（随机游走，步长 10 m，转角 ±0.6 rad，种子 20261201+顶点数），200/2000/20000 顶点；每规模 5000 个查询点（随机顶点 ±60 m）。正确性基准为替换前的手写实现（嵌入基准程序），沿线差 >1e-6 m 记为不一致。
- 计时：每查询单独计时，1 轮预热 + 5 轮正式（每规模 25000 样本），报告中位数/P95；建索引 1+5 次取中位；峰值内存用 `/usr/bin/time -v`。原始输出：`docs/benchmarks/trials/DEC-20261201-1-route-progress-01/`。
- Navit：0.5.7 仅有二进制（`/home/abt/navit/bin/navit`），无源码与可注入计时点，`tracking`/`route` 内部点到路线投影无法同口径计时，受阻。报告 `NAVIT-20261201-1-open-source-swap-01`。

#### 4. 实测指标与已有模块契合度

| 组合 | 正确性 | 20000 顶点查询中位/P95（µs） | 2000 顶点 | 200 顶点 | 建索引（20000 顶点，ms） | 峰值 RSS | 吞吐（20000 顶点） |
| --- | --- | --- | --- | --- | --- | --- | --- |
| A1 | 3×5000 查询与原实现 0 不一致，最大差 2.3e-13 m；`member3-live-geometry`/`-fmm`/`-fix-regressions`、`business-workflow`、FMM 适配/官方样例 6/6 | 219.7 / 244.8 | 21.5 / 24.8 | 2.01 / 2.24 | 0.063（仅复制） | 5.1 MiB | 约 4.4 千次/s |
| A2 | 同上 0 不一致，最大差 2.3e-13 m；同 6/6 | 1.83 / 3.38 | 1.21 / 2.08 | 0.72 / 1.27 | 1.57 | 9.0 MiB | 约 46.9 万次/s |

| 组合 | 回归 | 适配改动 | 线程/资源 | 依赖 | 契合度 |
| --- | --- | --- | --- | --- | --- |
| A1 | 6/6（含真实 FMM 连续导航） | `FmmMapMatcher` 建索引、`projectOnEdge` 改用共享投影；公共契约不变 | 索引不可变，经 shared_ptr 交给 worker | Boost.Geometry（已有） | 高：零新依赖、零契约改动 |
| A2 | 6/6 | 同 A1 | 同 A1，额外持有 R 树 | 同 A1 | 高 |

- 结论：两者结果一致；FMM 每窗口为秒级，进度计算在两种实现下都可忽略，A2 只在长路线高频查询时有明显优势（约 120 倍），代价为建树 1.6 ms 与约 4 MiB 内存。AI 推荐 **A2**（长距离导航 1 Hz 持续查询更稳）；若重视最简实现可选 A1。
- 展示给组员：2026-12-01（同一对话，以对照数据发问）。

#### 5. 最终确认

- 选定：**A2 Boost.Geometry R*-tree**。组员 1，2026-12-01，确认原文：“A2 R*-tree (Recommended)”。
- 理由：与 A1 结果一致，长路线查询快约 120 倍；建树成本只在设置参考路线时付一次。

#### 6. 清理与复验

- 保留：`src/algorithms/progress/RouteProgress.{h,cpp}`（原 `RouteProgressRtree.cpp` 改名）、`SegmentProjection.h`、`p1_algorithms_progress` 库、`FmmMapMatcher` 索引缓存、`projectOnEdge` 改用共享投影、`FmmMapMatcher.h` 中兼容旧签名的 `measureRouteProgress(route, FmmPoint)`。
- 删除：`src/algorithms/progress/RouteProgressLinear.cpp`（A1）、`P1_ROUTE_PROGRESS` 与 `P1_ROUTE_PROGRESS_TRIALS` 及 `p1-route-progress-bench-A1/A2`、`tools/trials/RouteProgressBench.cpp`、`routeProgressStrategy()`。保留 `docs/benchmarks/trials/DEC-20261201-1-route-progress-01/` 原始输出。
- 清理后验证（2026-12-01）：根工程 Release 全新配置构建 0 错误；根 CTest 29 项连续 4 次并行运行，3 次 29/29，第 1 次 `voice-bridge` 失败 1 次（真实 Piper 播报 + 墙钟超时；该测试只用 `NavigationController` 契约，不链接本次改动的状态机/投影；单独复跑与随后 3 次全量均通过，失败输出未保存，原因未确认）；带真实 FMM 的构建中 `member3*`/`navigation*`/`business-workflow` 22/22；Debug 构建 `navigation-state`/`-state-demo`/`-integration`/`-real-planner`/`-real-planner-demo` 5/5。残留检查：仓库内已无 `P1_ROUTE_PROGRESS`/`P1_NAV_FSM`/`P1_GEO_PROJECTOR` 开关、`tools/trials/`、未选实现文件或 GeographicLib/Statechart 引用（试验原始数据中的文件名除外）。
- 性能：清理只删除未选实现与 `routeProgressStrategy()`/`fsmBackend()` 名称函数，正式实现代码路径未变，沿用第 4 节试验数据（基准程序已删除，未在清理后重跑）。
- 未提交：分支 `codex/member-1/assignment3-open-source`；`project.md` 2026-12-01 记录、AI 日志 34。

### DEC-20261201-1-nav-fsm-01：导航五态与偏航去抖改用开源状态机库

#### 1. 背景与约束

- 发起：2026-12-01，组员 1。状态：**已完成**（Navit 对标受阻/不适用）。跨模块：主责 4 号（`NavigationStateMachine`、`OffRouteDetector`）；X06（G6）契约不变——转换表、阈值（`DEC-20261028-4-offroute-reroute-01`、`DEC-20261126-4-state-machine-01`）与事件/错误语义全部保持。
- 任务与范围原文同 `DEC-20261201-1-route-progress-01`。被替换：手写 `status_` 赋值 + `switch` 的阶段推进，以及 `OffRouteDetector` 的四阶段 `switch`。陈旧 requestId 判定、事件发射、重算去重等业务规则仍在 `NavigationStateMachine`。

#### 2. 全部候选与第一次选择

| 组合 | 方案 | 预期利弊 | 入选 |
| --- | --- | --- | --- |
| B1 | Boost.MSM（functor 前端 `Row<>` 转换表，`no_transition` 拒绝非法事件，guard/action 实现 3 帧+3 秒去抖） | header-only、同步、快；编译较重 | 是 |
| B2 | Boost.Statechart（`sc::state`/`transition`/`custom_reaction`，`unconsumed_event` 拒绝） | UML 风格易读；状态对象堆分配，较慢 | 是 |
| B3 | Qt State Machine（`qt6-scxml-dev`） | 需安装；事件经事件循环异步，现有同步断言测试须改 | 否 |

- 组员 1 于 2026-12-01 选择：“B1 Boost.MSM,B2 Boost.Statechart”。

#### 3. 实现范围与实测方法

- 公共接口 `src/navigation/fsm/NavigationFsm.h`（转换表注释即契约第 ⑤/⑥ 节）：`NavigationFsm::process(NavEvent)`、`OffRouteFsm::feed(Deviation, timestampMs)`。B1 `fsm/NavigationFsmMsm.cpp`、B2 `fsm/NavigationFsmStatechart.cpp`；CMake `P1_NAV_FSM=B1|B2`。`NavigationStateMachine` 用 `transition()`（表中缺行时 `Q_ASSERT`）代替直接赋值；`OffRouteDetector` 只把偏离量映射为 Over/Within/NoEvidence。
- 试验专属：`tools/trials/NavFsmBench.cpp`、选项 `P1_NAV_FSM_TRIALS`。
- 环境（四项共用）：Ubuntu 24.04.5 LTS（内核 7.0.0-44，本机 Ubuntu 桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB 内存；GCC 13.3.0、CMake 3.28.3、Ninja、Qt 6.4.2、Boost 1.83.0、GeographicLib 2.3；CMake Release，基准单线程，桌面空闲。构建目录在 scratchpad（不入库）。
- 正确性：两种后端各跑导航相关 16 项 CTest（Release），以及 `navigation-state`/`-state-demo`/`-integration` Debug（启用 `Q_ASSERT`）；去抖与原手写实现（嵌入基准）在 200 万个种子 20261201 的 1 Hz 随机样本（含 3% 无证据、偶发 2–3 s 断档）上逐帧比对。
- 计时：导航表每轮 10 个事件（8 合法 + 2 非法），500 轮一批，20 批预热 + 400 批正式；去抖 200 万次 feed 求均值，每 1000 次抽样单次耗时求 P95。编译：`g++-13 -O2 -std=c++17 -c` 单文件 3 次。原始输出：`docs/benchmarks/trials/DEC-20261201-1-nav-fsm-01/`。
- Navit：`navigation.c` 无可对应的公开状态机，且仅有二进制无源码，受阻/不可比。报告 `NAVIT-20261201-1-open-source-swap-01`。

#### 4. 实测指标与已有模块契合度

| 组合 | 正确性 | 导航事件中位/P95（ns/事件） | 吞吐 | 去抖均值（ns/feed）/抽样 P95 | 去抖与原实现差异 | 单文件编译（s / 峰值内存） | 目标文件 text | 峰值 RSS |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| B1 | Release 16/16，Debug 3/3 | 4.26 / 4.54 | 约 2.35 亿/s | 5.29 / 33 | 0 / 2,000,000 | 2.79 / 538 MiB | 61,344 B | 8.2 MiB |
| B2 | Release 16/16，Debug 3/3 | 14.95 / 19.04 | 约 0.67 亿/s | 8.08 / 44 | 0 / 2,000,000 | 1.64 / 280 MiB | 91,759 B | 8.1 MiB |

| 组合 | 回归 | 适配改动 | 线程/资源 | 依赖 | 契合度 |
| --- | --- | --- | --- | --- | --- |
| B1 | 16/16 + Debug 3/3 | `NavigationStateMachine.{h,cpp}`、`OffRouteDetector.h`；公共契约、信号与测试零改动 | 控制器线程内同步，pimpl 隔离模板 | Boost（已有） | 高 |
| B2 | 同 B1 | 同 B1 | 同 B1；每次转换堆分配状态对象 | 同 B1 | 高 |

- 结论：两者行为一致；单次导航事件均为纳秒级，相对 1 Hz 定位可忽略。AI 推荐 **B1 Boost.MSM**（快约 3.5 倍、无运行时分配，转换表与契约表一一对应）；B2 编译更快、代码更接近 UML。
- 展示给组员：2026-12-01（同一对话，以对照数据发问）。

#### 5. 最终确认

- 选定：**B1 Boost.MSM**。组员 1，2026-12-01，确认原文：“B1 Boost.MSM (Recommended)”。
- 理由：与 B2 行为一致，事件处理快约 3.5 倍、无运行时分配，转换表与契约表一一对应；代价是单文件编译约 2.8 s。

#### 6. 清理与复验

- 保留：`src/navigation/fsm/NavigationFsm.{h,cpp}`（原 `NavigationFsmMsm.cpp` 改名）、`NavigationStateMachine.{h,cpp}` 的 `transition()`、`OffRouteDetector.h` 的事件映射、`p1_navigation` 对 Boost 头文件的私有依赖。
- 删除：`src/navigation/fsm/NavigationFsmStatechart.cpp`（B2）、`P1_NAV_FSM` 与 `P1_NAV_FSM_TRIALS` 及 `p1-nav-fsm-bench-B1/B2`、`tools/trials/NavFsmBench.cpp`、`fsmBackend()`。保留 `docs/benchmarks/trials/DEC-20261201-1-nav-fsm-01/` 原始输出。
- 清理后验证（2026-12-01）：根工程 Release 全新配置构建 0 错误；根 CTest 29 项连续 4 次并行运行，3 次 29/29，第 1 次 `voice-bridge` 失败 1 次（真实 Piper 播报 + 墙钟超时；该测试只用 `NavigationController` 契约，不链接本次改动的状态机/投影；单独复跑与随后 3 次全量均通过，失败输出未保存，原因未确认）；带真实 FMM 的构建中 `member3*`/`navigation*`/`business-workflow` 22/22；Debug 构建 `navigation-state`/`-state-demo`/`-integration`/`-real-planner`/`-real-planner-demo` 5/5。残留检查：仓库内已无 `P1_ROUTE_PROGRESS`/`P1_NAV_FSM`/`P1_GEO_PROJECTOR` 开关、`tools/trials/`、未选实现文件或 GeographicLib/Statechart 引用（试验原始数据中的文件名除外）。
- 性能：清理只删除未选实现与 `routeProgressStrategy()`/`fsmBackend()` 名称函数，正式实现代码路径未变，沿用第 4 节试验数据（基准程序已删除，未在清理后重跑）。
- 未提交：分支 `codex/member-1/assignment3-open-source`；`project.md` 2026-12-01 记录、AI 日志 34。

### DEC-20261201-1-geo-projector-01：规划对接投影改用开源投影库

#### 1. 背景与约束

- 发起：2026-12-01，组员 1。状态：**已完成**（Navit 不可比）。跨模块：主责 4 号（`src/navigation/GeoProjector.h`），对接 3 号 `BoostRoutePlanner::CoordinateProjector`。现仅用于 RealPlannerBridge 测试/演示（样例路网）；生产路径已由 1 号 RoadModel 使用 Boost.Geometry tmerc。
- 被替换：手写等距圆柱（`(lon-lon0)*mLon`）。新接口：`GeoProjector(originLat, originLon)` + `operator()` + `inverse()` + `definition()`，定义统一为原点处 WGS84 横轴墨卡托（k0=1），与 RoadModel 一致；测试/演示用 `inverse()` 生成节点坐标，不再手写逆公式。

#### 2. 全部候选与第一次选择

| 组合 | 方案 | 预期利弊 | 入选 |
| --- | --- | --- | --- |
| C1 | Boost.Geometry srs `tmerc`（PROJ 移植，header-only） | 与 RoadModel 同源、零新依赖 | 是 |
| C2 | GeographicLib 2.3 `TransverseMercator`（Krüger 级数） | 精度高；新增链接依赖（本机已装） | 是 |
| C3 | PROJ 9.4 | 需 proj.db 与线程上下文，分发重 | 否 |

- 组员 1 于 2026-12-01 选择：“C1 Boost.Geometry srs,C2 GeographicLib”。

#### 3. 实现范围与实测方法

- 公共：`GeoProjector.h`；C1 `projector/GeoProjectorBoost.cpp`，C2 `projector/GeoProjectorGeographicLib.cpp`；库 `p1_geo_projector`，CMake `P1_GEO_PROJECTOR=C1|C2`。C1 用 `+a=6378137 +rf=298.257223563` 定义 WGS84（不查 Boost 静态椭球/单位表；否则测试在静态初始化期构造投影器时因初始化顺序抛 “unknown unit conversion id”）。
- 测试调整：`projectorRoundTripAndRejection` 往返阈值 1e-9 m → 1e-7 m（原阈值针对手写公式 ~1e-13 m；两库实测 ≤4e-9 m，仍比 locateNode 1e-6 m 容差小一个数量级）。C1 在旧阈值下失败 1 项（y 误差 >1e-9 m），C2 在 5 个样例点上恰好通过。
- 试验专属：`tools/trials/GeoProjectorBench.cpp`、选项 `P1_GEO_PROJECTOR_TRIALS`；参考值为 GeographicLib `TransverseMercatorExact`。
- 环境（四项共用）：Ubuntu 24.04.5 LTS（内核 7.0.0-44，本机 Ubuntu 桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB 内存；GCC 13.3.0、CMake 3.28.3、Ninja、Qt 6.4.2、Boost 1.83.0、GeographicLib 2.3；CMake Release，基准单线程，桌面空闲。构建目录在 scratchpad（不入库）。
- 数据：原点 (60°N,116°E) 与武汉 (30.5928°N,114.3055°E)；半径 100 m / 10 km / 100 km 内均匀随机米制点各 200000 个（种子 20261201），先 inverse 再 forward。计时每 50 次抽样一次（每组 4000 样本）。原始输出：`docs/benchmarks/trials/DEC-20261201-1-geo-projector-01/`。
- Navit：其 `projection_mg`（球面墨卡托）与本组局部 tmerc 定义不同，且无源码计时点，不可比/受阻。报告 `NAVIT-20261201-1-open-source-swap-01`。

#### 4. 实测指标与已有模块契合度

| 组合 | 正确性 | 往返最大误差 | 与精确 TM 最大差 | forward 中位/P95（ns） | inverse 中位（ns） | 吞吐（forward） | 峰值 RSS |
| --- | --- | --- | --- | --- | --- | --- | --- |
| C1 | `navigation-real-planner` 与 demo 2/2（新阈值） | 3.6e-9 m | 9.2e-9 m | 109–112 / 112–118 | 129 | 约 900 万次/s | 13.8 MiB |
| C2 | 2/2 | 4.0e-9 m | 8.5e-9 m | 286–291 / 306–315 | 351–358 | 约 345 万次/s | 13.2 MiB |

| 组合 | 回归 | 适配改动 | 线程/资源 | 依赖 | 契合度 |
| --- | --- | --- | --- | --- | --- |
| C1 | 2/2 | 构造函数改为仅原点；测试/演示改用 `inverse()`；阈值 1e-7 m | 不可变 Impl 经 shared_ptr 共享，可并发 | Boost（已有） | 高：与 RoadModel 同库同定义 |
| C2 | 2/2 | 同 C1 | 同 C1 | 新增 libGeographicLib 链接（统一基线外，需登记） | 中 |

- 结论：两者精度同级（纳米级），C1 快约 2.6 倍且无新依赖。AI 推荐 **C1**。
- 展示给组员：2026-12-01（同一对话，以对照数据发问）。

#### 5. 最终确认

- 选定：**C1 Boost.Geometry srs tmerc**。组员 1，2026-12-01，确认原文：“C1 Boost.Geometry srs (Recommended)”。
- 理由：与 C2 精度同级，快约 2.6 倍，与 RoadModel 同库同定义且不新增依赖。

#### 6. 清理与复验

- 保留：`src/navigation/GeoProjector.{h,cpp}`（原 `projector/GeoProjectorBoost.cpp` 移至此处）、`p1_geo_projector` 库、测试/演示改用 `inverse()` 及 1e-7 m 往返阈值。
- 删除：`src/navigation/projector/GeoProjectorGeographicLib.cpp`（C2）与 `projector/` 目录、`P1_GEO_PROJECTOR` 与 `P1_GEO_PROJECTOR_TRIALS` 及 `p1-geo-projector-bench-C1/C2`、CMake 中的 GeographicLib 查找、`tools/trials/GeoProjectorBench.cpp`。保留 `docs/benchmarks/trials/DEC-20261201-1-geo-projector-01/` 原始输出。GeographicLib 系统包未卸载（1 号此前为 `DEC-20261126-1-road-model-01` 安装，非本次引入）。
- 清理后验证（2026-12-01）：根工程 Release 全新配置构建 0 错误；根 CTest 29 项连续 4 次并行运行，3 次 29/29，第 1 次 `voice-bridge` 失败 1 次（真实 Piper 播报 + 墙钟超时；该测试只用 `NavigationController` 契约，不链接本次改动的状态机/投影；单独复跑与随后 3 次全量均通过，失败输出未保存，原因未确认）；带真实 FMM 的构建中 `member3*`/`navigation*`/`business-workflow` 22/22；Debug 构建 `navigation-state`/`-state-demo`/`-integration`/`-real-planner`/`-real-planner-demo` 5/5。残留检查：仓库内已无 `P1_ROUTE_PROGRESS`/`P1_NAV_FSM`/`P1_GEO_PROJECTOR` 开关、`tools/trials/`、未选实现文件或 GeographicLib/Statechart 引用（试验原始数据中的文件名除外）。
- 性能：清理只删除未选实现与 `routeProgressStrategy()`/`fsmBackend()` 名称函数，正式实现代码路径未变，沿用第 4 节试验数据（基准程序已删除，未在清理后重跑）。
- 未提交：分支 `codex/member-1/assignment3-open-source`；`project.md` 2026-12-01 记录、AI 日志 34。

### DEC-20261201-1-offline-package-01：离线包打包/校验/安装改用开源方案

#### 1. 背景与约束

- 发起：2026-12-01，组员 1。状态：**已完成**（Navit 不适用）。跨模块：主责 2 号（`src/pal/linux/storage/`）。X07（G7 离线包下载/更新协议）未交付；本次替换不等同于任务书指定的 G7 方案，X07 仍待确认。
- 被替换：自定 `manifest.json` 包格式、逐文件复制 + SHA-256（Qt `QCryptographicHash`）校验、暂存目录 + 原子改名安装/回滚。`StorageAdapter`/`OfflineStore` 公共契约不变。

#### 2. 全部候选与第一次选择

| 组合 | 方案 | 预期利弊 | 入选 |
| --- | --- | --- | --- |
| D1 | libarchive（tar/zstd 包，`ARCHIVE_EXTRACT_SECURE_*` 安全解包）+ SHA-256 清单 | 通用、轻；需 `libarchive-dev` | 是 |
| D2 | OSTree（内容寻址仓库，内置校验、原子部署与回滚） | 适配后续 G7 增量更新；依赖 GLib，需 `libostree-dev` | 是 |
| D3 | minizip（已装）+ CRC32 + 外置 SHA-256 | 依赖最轻；路径安全需自查 | 否 |

- 组员 1 于 2026-12-01 选择：“D1 libarchive,D2 OSTree”。

#### 3. 实现范围与实测方法

- 依赖：组员 1 于 2026-12-01 回复“Installed, continue D”后核实 `libarchive-dev 3.7.2-2ubuntu0.9`、`libostree-dev 2024.5-1build2`（pkg-config：libarchive 3.7.2、ostree-1 2024.5）。
- 公共接缝 `src/pal/linux/storage/PackageBackend.h`：`stagePackageFiles()`（把清单文件按长度+SHA-256 写入暂存目录并写入规范化 manifest.json）、`forgetPackage()`（删除安装目录后的后端清理）、`verifyPackageStore()`（已安装包的后端级完整性检查）。`OfflinePackageStore` 保留契约检查、清单解析、安装后校验、原子改名发布、列表与读取；原 `copyFileHashed` 循环与清单写入改为调用后端。
- D1 `PackageBackendArchive.cpp`：`archive_write_disk` + `ARCHIVE_EXTRACT_SECURE_NODOTDOT|SECURE_SYMLINKS|NO_OVERWRITE|PERM`，源文件单遍读取，边写边算 SHA-256；无额外持久状态。
- D2 `PackageBackendOstree.cpp`：`<userPackageRoot>/.ostree-repo`（bare-user-only）；`write_directory_to_mtree` + 过滤器只收清单文件（非普通文件跳过）、规范化清单写入根目录、提交到 `p1/offline/<id>`（旧提交作父提交）、复制检出（`force_copy`）到暂存目录后逐文件核对 SHA-256；删除 = 删引用 + `prune(REFS_ONLY)`；校验 = 遍历提交可达对象，文件对象用 `ostree_checksum_file_from_input`、元数据对象用 SHA-256 重算比对。本次调用新建的仓库在安装失败/取消时删除（首次运行 `installCancelledLeavesNothing` 曾因残留 `.ostree-repo` 失败，修正后通过）。
- CMake：`P1_OFFLINE_PACKAGE=D1|D2`（pkg-config 导入目标）。试验专属：`tools/trials/OfflinePackageBench.cpp`（只用公共契约；用 `g++-13 -O2` 分别链接修改前 `HEAD 2509995` 的 `libp1_storage.a`、D1、D2 构建，未进 CMake）。
- 环境同 `DEC-20261201-1-route-progress-01`（本机 Ubuntu 24.04.5，i7-13620H，Release，热页缓存，单线程，scratchpad 临时目录，同一磁盘）。
- 数据（种子 20261201 随机字节）：large = 1 个 64 MiB 文件；many = 20 个子目录共 2000 × 4 KiB；update = many 的 v1.0.1，1%（20 个）文件内容变化，`replaceExisting` 覆盖安装。每场景 1 次预热 + 5 次正式，每次全新用户目录；安装含默认 `verifyAfterInstall`。磁盘占用为用户包根下全部文件（含隐藏目录）字节和。峰值内存为整个基准进程 `/usr/bin/time -v`。原始输出 `docs/benchmarks/trials/DEC-20261201-1-offline-package-01/{base,D1,D2}.{csv,time}`。
- 正确性：`storage-adapter`（`p1-storage-tests`）三者均 19 通过 / 1 跳过（跳过项为 2 号压缩包缺 `resources/offline/demo-basemap`）。D2 另做 CLI 探针：安装后校验通过；改写仓库内一个 `.file` 对象后 `packages verify` 报告“OSTree 对象 …cbb0.file 校验和不一致”并失败；删除后引用与对象清零。
- Navit：0.5.7 地图为目录中的 binfile，没有离线包安装/校验/更新流程，不适用；记于 `NAVIT-20261201-1-open-source-swap-01`。

#### 4. 实测指标与已有模块契合度

| 组合 | 正确性 | 安装 64 MiB 中位/最大（ms） | 安装 2000 文件 | 校验 64 MiB / 2000 文件 | 1% 更新覆盖 | 删除 64 MiB / 2000 文件 | 安装后磁盘（64 MiB / 2000 文件） | 更新后磁盘 | 进程峰值 RSS |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 修改前（2 号原实现） | 19/1 跳过 | 670.3 / 680.1 | 172.3 / 175.5 | 330.8 / 68.6 | 184.6 / 185.8 | 1.3 / 12.2 | 67.1 MB / 8.70 MB | 8.70 MB | 16.4 MiB |
| D1 libarchive | 19/1 跳过 | 677.3 / 680.9（+1.0%） | 180.1 / 183.8（+4.5%） | 328.9 / 69.9 | 191.9 / 194.1（+4.0%） | 1.3 / 12.8 | 67.1 MB / 8.70 MB | 8.70 MB | 17.6 MiB |
| D2 OSTree | 19/1 跳过；仓库篡改可检出 | 1041.3 / 1047.2（+55%） | 336.2 / 360.6（+95%） | 509.5 / 114.7 | 316.1 / 320.8（+71%） | 3.6 / 33.2 | 134.2 MB / 17.49 MB（约 2 倍） | 18.09 MB（保留旧提交） | 29.2 MiB |

| 组合 | 回归 | 适配改动 | 线程/资源 | 依赖 | 契合度 |
| --- | --- | --- | --- | --- | --- |
| D1 | 19/1 跳过 | `OfflinePackageStore` 调用后端；契约不变 | 无持久状态，沿用互斥锁 | libarchive（新依赖，需登记到统一环境与分发） | 高 |
| D2 | 19/1 跳过 | 同 D1；用户包根多一个隐藏仓库（列表已跳过隐藏项） | GLib/GIO 进程内初始化；仓库需与 `mutationMutex_` 一样串行访问 | libostree + GLib/GIO（新依赖，较重） | 中：功能更强但耗时/磁盘翻倍 |

- 结论：D1 与原实现几乎同速，额外得到 libarchive 的路径安全写入；D2 带来内容寻址完整性、更新时保留旧提交（可回滚的基础）和增量去重，但当前用法（检出为完整副本）使安装/校验慢约 1.5–2 倍、磁盘约 2 倍。两者都不替代 G7/X07。AI 推荐 **D1**（成本最低、契约贴合）；若计划第 4 次 G7 增量更新/回滚，D2 可作为基础。
- 展示给组员：2026-12-01（同一对话，以对照数据发问）。

#### 5. 最终确认

- 选定：**D1 libarchive**。组员 1，2026-12-01，确认原文：“D1 libarchive (Recommended)”。
- 理由：与原实现几乎同速、同磁盘，获得 libarchive 的路径安全写入；D2 的回滚/去重能力留待 G7/X07 方案确定后再评估。不替代 G7/X07。

#### 6. 清理与复验

- 保留：`src/pal/linux/storage/PackageBackend.{h,cpp}`（原 `PackageBackendArchive.cpp` 改名；只保留 `stagePackageFiles()`，删去仅为 D2 设的 `forgetPackage()`/`verifyPackageStore()` 空钩子及无用参数 `userPackageRoot`）、`OfflinePackageStore::installPackage` 对它的调用、CMake `pkg_check_modules(LIBARCHIVE … libarchive)` 与 `PkgConfig::LIBARCHIVE`。`createPackage` 仍用 2 号原 `copyFileHashed`/`writeFileAtomic`（本次只改安装）。
- 删除：`PackageBackendOstree.cpp`（D2）、`P1_OFFLINE_PACKAGE` 开关与 ostree-1 查找、`tools/trials/OfflinePackageBench.cpp` 与 `tools/trials/` 目录、基线比较用的临时 git worktree（scratchpad）。保留 `docs/benchmarks/trials/DEC-20261201-1-offline-package-01/` 原始输出。`libostree-dev` 系统包未卸载（组员自行决定）。
- 依赖登记：`docs/storage-adapter.md` 第 10 节依赖说明、`src/pal/linux/storage/README.md` 依赖与文件表新增 libarchive（`sudo apt install -y libarchive-dev`）；`docs/storage-adapter.md` 安装流程第 2 步改写。
- 清理后验证（2026-12-01）：仓库内无 ostree/`P1_OFFLINE_PACKAGE`/`tools/trials` 残留；根工程 Release 构建 0 错误，根 CTest 29/29 连续 2 次；真实 FMM 构建中 `member3*`/`navigation*`/`business-workflow`/`storage-adapter` 23/23；CLI 探针：建包→安装→篡改已安装文件后 `packages verify` 报“长度 13 与清单 6 不一致”→删除成功。正式代码路径与试验时 D1 相同（仅删除空钩子与未用参数），性能沿用第 4 节，未重跑基准。
- 未提交：分支 `codex/member-1/assignment3-open-source`；`project.md` 2026-12-01 记录、AI 日志 34。

### DEC-20261126-1-road-model-01：路网建模改用开源算法

#### 1. 背景与约束

- 发起：2026-11-26（Asia/Shanghai），组员 1（对话中确认“1 号”）。状态：**已完成**（Navit 对标受阻待补）。跨模块修改：路网建模主责 3 号；数据契约属 2 号（本次不改）；规划调用影响 4 号。
- 任务原文：“将本项目中路网建模的部分(数据导入模块不变)改为使用开源算法实现”。
- 范围：`NavigationWorkflow` 里自写的路网建模。原来有四部分：等距圆柱投影；把 OSMX 边转成 `GraphData`；吸附（一般模式用 `OsmxDataset::nearestNode` 网格，行车模式线性扫描全部节点）；按次生成行车子图。另外，A* 每次查询都要重建 Boost `adjacency_list`。
- 不变：导入模块、`OsmxDataset`/`ImportedDataset` 契约、行车道路规则 `carAllowed()`（`DEC-20261111-1-route-mode-01`）、分级远距离加载（`DEC-20261111-1-long-route-01`）、`findRoute(GraphData)`（3 号 A*，仍供测试与 RealPlannerBridge 使用）、FMM 导出（改为取模型导出的 `GraphData`）。
- 基线：分支 `codex/member-1/map-poi-labels-route-mode` @ `6b2fc50`，工作区干净；试验在新分支 `codex/member-1/road-model-open-source` 上进行。改动前根 CTest 22 项。
- 跨组接口：X02（G2 有向路网，条件依赖）仍未对接，本次不涉及；不使用外部组交付物。
- 关联：`DEC-20261101-3-open-source-01`（Boost.Graph A* 选型，当时 h=0，原因是 P0 未给出几何下界）。新模型的边长与启发式用同一种地表距离，可以作下界，所以两个候选都改用直线距离启发式。

#### 2. 全部候选与第一次选择

| 组合 | 算法 + 数据结构/索引 + 依赖 | 预期利弊（展示时，非实测） | 与已有模块关系 | 是否入选 |
| --- | --- | --- | --- | --- |
| A Boost 一体 | Boost.Graph `compressed_sparse_row_graph`（每个路网建一次，A* 直接复用）+ `filtered_graph` 行车视图 + Boost.Geometry R*-tree 吸附 + Boost.Geometry srs 横轴墨卡托投影 + haversine 边长 | 不新增依赖，查询快；球面边长有约 0.1–0.3% 的系统差 | 只用已装的 Boost 1.83 | 入选（AI 推荐） |
| B Boost+GeographicLib | Boost.Graph `adjacency_list<vecS>`（建一次）+ `filtered_graph` + R*-tree + GeographicLib LocalCartesian 投影 + WGS84 大地线边长（Karney） | 椭球精度最好；新增 libgeographiclib-dev，大地线计算慢 | 新依赖不在统一基线内，须登记 | 入选（AI 推荐） |
| C RoutingKit | KIT RoutingKit（BSD-2，需下载源码）CSR + GeoPositionToNode + 其 car 规则 | 成熟的路由图；但会改变已确认的行车规则，并且要引入外部源码 | 冲突 `DEC-20261111-1-route-mode-01` | 未入选 |

- 同时展示“忽略：仅本次跳过方案对比规则”。组员 1 于 2026-11-26 选择：“A Boost 一体（推荐）,B Boost+GeographicLib（推荐）”。
- B 的依赖：AI 没有 sudo 权限，由组员 1 在终端执行 `sudo apt install -y libgeographiclib-dev`（noble 2.3-1build1）后回复“已安装”。

#### 3. 实现范围与实测方法

- 公共契约：`src/algorithms/roadmodel/RoadModel.{h,cpp}`（投影/反投影、地表距离、按模式和方向吸附、路线、导出 `GraphData`）。公共模板 `roadmodel/detail/ModelImpl.h`：图容器、`filtered_graph`、带下界的 `astar_search`、R*-tree 打包加载。
- 试验专属文件（未选方案清理依据）：`roadmodel/trial/BoostCsrModel.cpp`（A）、`roadmodel/trial/GeographicLibModel.cpp`（B）、`roadmodel/trial/RoadModelBench.cpp`、`roadmodel/trial/WorkflowBench.cpp`；CMake 中 GeographicLib 的 pkg-config 探测、`P1_HAVE_GEOGRAPHICLIB`、`p1-roadmodel-bench` / `p1-workflow-bench` 目标；`NavigationWorkflow.cpp` 的 `P1_ROAD_MODEL` 试验开关。
- 接入改动：`RoadNetwork` 改为持有 `model`，`graph()` 改为访问器；删除 `drivingGraph()`、`lat0/metresLon` 等字段；`snap()` 改用模型。新增测试 `src/algorithms/tests/RoadModelTests.cpp`（CTest `member3-roadmodel`，每个已编入的后端各跑 7 项）；`tests/BusinessTests.cpp` 适配新访问器。
- 环境：Ubuntu 24.04.5，8 vCPU（i7-13620H 宿主），9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0、GeographicLib 2.3；Release/Ninja；测时无其他计算负载。见 `docs/benchmarks/navit/NAVIT-20261126-1-road-model-01/evidence/environment.txt`。
- 数据：本机湖北导入缓存（sqlite SHA256 `05b67d42…039025`），中心为武昌 30.5530,114.3200，与以往报告一致。
- 组件测试（`p1-roadmodel-bench`）：半径 1/3/5/10 km 的同一区域。建网预热 1 次、正式 5 次。查询为 200 对随机点（种子 20261126），计时含吸附与路线，旧实现另含每次的行车子图构建。正确性：一般模式下，每条成功路线都与同一图上的穷举 h=0 A* 比较代价（相对误差 ≤1e-6）。旧实现是改动前代码的等价复刻（含版本哈希）。
- 端到端测试（`p1-workflow-bench`）：流程与地图一致，先加载起点 1 km，再规划。8 条跨城路线 + 20 对城区路线（种子 20261126），两种模式，每组 3 次。基线为 `6b2fc50` 的 Release 构建，在 worktree 中编译同一测试文件。峰值内存由 `/usr/bin/time -v` 记录。

#### 4. 实测指标与契合度

组件（半径 10 km：155,223 节点 / 273,147 有向边；中位/P95，n=5 次建网，200 次查询）：

| 实现 | 建网 ms | 建网增加 RSS MiB | 一般 查询 ms | 行车 查询 ms | 一般 吞吐 次/s | 一般 成功/路不通/吸附失败 | 代价不一致 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 旧实现 | 14.3 / 19.4 | 29.0 | 43.3 / 53.2 | 48.7 / 55.0 | 27.6 | 158 / 3 / 39 | 0 |
| A | 68.4 / 68.8 | 53.9 | 1.45 / 7.22 | 0.97 / 4.47 | 399.5 | 171 / 7 / 22 | 0 / 171 |
| B | 171.2 / 171.6 | 66.1 | 4.74 / 26.7 | 3.33 / 18.1 | 105.1 | 171 / 7 / 22 | 0 / 171 |

- 其他半径（1/3/5 km）的趋势相同，见 `evidence/component-*.csv`。3 km 时一般模式查询中位：旧 6.20、A 0.21、B 0.76 ms。
- 边长总和（10 km）：旧/A 均为 8306.509 km（与导入时的长度一致），B 为 8303.315 km（椭球大地线，差 −0.04%）。
- 吸附失败减少：旧实现在“最近节点不能出发”时直接报错，新模型取最近的可用节点。
- 组件测试进程峰值 RSS：旧 148.4、A 139.1、B 149.4 MiB。

端到端（`evidence/workflow-summary.csv`；规划请求到结果，中位/P95 ms）：

| 实现 | 城区 一般（成功/60） | 城区 行车（成功/60） | 跨城 一般（成功/24） | 跨城 行车（成功/24） | 算法耗时中位（城区/跨城 一般） | 路线长度比（对基线） | 进程峰值 RSS |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 基线 6b2fc50 | 54.8 / 161.2（54） | 64.1 / 128.7（51） | 369.9 / 640.5（24） | 387.1 / 733.1（24） | 4.5 / 50.2 | 1 | 309.1 MiB |
| A | 62.2 / 168.0（57） | 64.3 / 130.9（51） | 388.2 / 690.5（24） | 376.6 / 706.5（24） | 1.0 / 9.2 | 1.00000（共同成功样本） | 233.7 MiB |
| B | 82.9 / 252.7（57） | 83.0 / 198.6（51） | 497.1 / 941.2（24） | 489.0 / 948.4（24） | 4.5 / 46.4 | 0.9982–1.0013 | 290.0 MiB |

- 端到端时间主要花在区域读取（2 号 SQLite）和每次规划重建的路网上：起终点超出已加载区域时会重建，跨城时还要建分级路网。A 的算法耗时降为约 1/5，但建网变贵，端到端与基线大致持平（城区一般 +13%，跨城一般 +5%，跨城行车 −3%）。B 在各项上都比 A 慢。
- 城区一般模式成功 54→57：基线中城区 7、8 因“选点不能作为当前方向的路网端点”失败（各 3 次）；新吸附能找到最近的可用节点，城区 8 成功（26.2 km）。城区 7 的终点 500 m 内没有可到达节点，A、B 都如实报错。

契合度（标准：既有回归通过数、必需改动范围、线程/资源、依赖）：

| 组合 | 回归 | 必需改动 | 线程/资源 | 依赖 | 结论 |
| --- | --- | --- | --- | --- | --- |
| A | 根 CTest 23/23；roadmodel 7/7 | `NavigationWorkflow`、`BusinessTests`；公共契约不变 | 模型不可变、const 查询，可在 worker 并发；GUI 只调用 project/unproject | 仅 Boost 1.83（已在基线中） | 高 |
| B | 根 CTest 23/23（`P1_ROAD_MODEL=B`）；roadmodel 7/7 | 同 A | 同 A | 新增 libgeographiclib-dev，统一基线之外，五人环境都需安装 | 中（依赖） |

- AI 推荐最终方案：**A**。理由：查询比 B 快约 3 倍，建网约快 2.5 倍；内存最低；不新增依赖。B 的椭球精度只带来约 0.04–0.2% 的长度差，对选路影响可以忽略。限制：A 的建网成本约为旧实现的 4.8 倍，在“每次规划都重建路网”的场景下端到端没有变快；后续可以考虑缓存路网或扩大一次加载的范围。
- Navit：本机未安装 Navit，`route_graph_build` 计时受阻，见 `NAVIT-20261126-1-road-model-01`。
- 未做综合评分。展示时间：2026-11-26。

#### 5. 最终确认

- 选定：**A Boost 一体**。组员 1，2026-11-26，确认原文：“A Boost 一体（推荐）”。
- 理由（AI 依据实测）：查询最快、内存最低、不新增依赖；正确性与 B 相同（代价与穷举 A* 0 不一致，根 CTest 23/23）。限制：建网比旧实现贵约 4.8 倍，端到端与旧实现持平；球面边长与导入长度口径一致，相对 WGS84 椭球约有 0.04% 差。
- 正式入口：`algorithms::roadmodel::build(Input, cancel)`（`src/algorithms/roadmodel/RoadModel.h`）；实现在 `roadmodel/BoostCsrModel.cpp` + `roadmodel/detail/ModelImpl.h`。由 `NavigationWorkflow::buildNetwork()` 调用，参数：吸附半径 500 m，R*-tree 节点容量 16，启发式系数 (1−1e-9)。

#### 6. 清理与复验

- 保留：`roadmodel/RoadModel.h`、`roadmodel/BoostCsrModel.cpp`（由 `trial/` 移出）、`roadmodel/detail/ModelImpl.h`、`tests/RoadModelTests.cpp`（改为单后端 7 项）、`NavigationWorkflow`/`BusinessTests` 的接入改动。
- 删除：`roadmodel/trial/GeographicLibModel.cpp`、`trial/RoadModelBench.cpp`、`trial/WorkflowBench.cpp`、`trial/` 目录；`roadmodel/RoadModel.cpp`（只剩后端分派，`build()` 并入 `BoostCsrModel.cpp`）；`Backend` 枚举与 `available()`；CMake 的 GeographicLib pkg-config 探测与 `P1_HAVE_GEOGRAPHICLIB`；根 CMake 的 `p1-roadmodel-bench`/`p1-workflow-bench` 目标；`NavigationWorkflow.cpp` 的 `P1_ROAD_MODEL` 开关。
- 依赖：项目不再引用 GeographicLib；本机已装的 libgeographiclib-dev 不影响构建，组员可以自行 `sudo apt remove libgeographiclib-dev`，其他四人不需要安装。Boost 1.83 本来就在统一基线中。
- 保留证据：两个测试程序的源码存档为 `evidence/*.cpp.txt`，另有原始 CSV、`/usr/bin/time` 输出、`summarize.py`、`environment.txt`。
- 残留检查：在 `src`、`tests` 和 CMake 中搜索 `GeographicLib|P1_ROAD_MODEL|P1_HAVE|trial/|Backend::`，无残留（其余 “backend” 命中均属语音/瓦片模块）。
- 复验（2026-11-26）：在全新 Release 目录配置和构建，CMakeCache 中无 GeographicLib；根 CTest 23/23；`member3-roadmodel` 7/7。用存档的测试程序对正式代码复测：组件 10 km 一般模式查询中位/P95 1.47 / 6.50 ms，建网 65.2 / 68.4 ms，代价不一致 0；端到端城区一般 64.5 / 176.2 ms（57/60），跨城一般 392.2 / 708.9 ms（24/24），与试验时的 A 一致（`evidence/post-*`）。端到端进程峰值 RSS 为 264.5 MiB（试验时 233.7 MiB，两次运行有波动，仍低于基线 309.1 MiB）。
- 当前项目只保留 A。`project.md` 2026-11-26 路网建模记录；`ai_log.md` 对话 27；未提交（用户未授权提交）。

### DEC-20261123-1-voice-backend-01：LinuxVoiceAdapter 本地 TTS/ASR 后端

#### 1. 背景与约束

- 发起：2026-11-23（Asia/Shanghai），组员 1，第 3 次作业。状态：已完成（真人语音与扬声器听感未测，见第 6 节）。
- 目标：任务书要求 speak() 调本地 TTS、listen() 调本地 ASR、中文语言环境、回调经 FFI 传回核心层、管理语音服务生命周期。质量要求：普通话可懂、指令识别正确、播报可打断、不阻塞 UI、离线可分发。
- 基线：`a6d13cf`（codex/member-1/map-poi-labels-route-mode）+ 本轮未提交修改。公共接口：本轮新增 `include/contracts/VoiceFfi.h`（C ABI），桥接只用 4 号 `NavigationController` 契约。
- 跨组接口 X09（G10）：G10 未提供接口。组员 1 原文：“我是组员1,现在完成第三次作业，目前没有其他组的接口，因此涉及到其他组的接口时就使用开源算法代替。” 据此本次以开源本地语音代替（接近第 3 节方案 B 的“本组可替换实现”；任务书第 4 次允许“G10 方案或本地 TTS”，第 3 次要求本地 TTS/ASR）。G10 若后续交付，需另行确认是否接入。
- 环境：Hyper-V 虚拟机 Ubuntu 24.04.5，8 vCPU、约 9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2；PipeWire 1.0.5，**无声卡/麦克风**（auto_null）。用户安装了 libespeak-ng-dev、libspeechd-dev、libpulse-dev、libgeoclue-2-dev；组员 1 授权下载 Vosk、Piper 与 whisper.cpp 资源（见 ai_log 对话 26）。

#### 2. 全部候选与第一次选择

| 组合 ID | 组成 | 预期利弊（非实测） | 与已有模块关系 | AI 推荐理由 | 是否入选 |
| --- | --- | --- | --- | --- | --- |
| A | TTS libespeak-ng C API（同步合成，cmn 音色）+ PulseAudio 播放；ASR Vosk C API + vosk-model-small-cn-0.22，流式 | 极快、无模型；机械音；直接链接 GPL-3 库 | 同一 C ABI | 作为轻量基线 | 入选 |
| B | TTS 系统 speech-dispatcher（libspeechd SSIP，espeak-ng 模块，zh）；ASR 同 A | Linux 桌面标准服务、异步通知与打断；依赖守护进程；音色同 A | 同一 C ABI | 推荐（服务生命周期典型） | 入选 |
| C | TTS Piper（VITS/onnxruntime，zh_CN-huayan-medium，常驻子进程）；ASR whisper.cpp v1.7.6 + ggml-base，非流式 | 音质/识别率预期高；体积大、延迟高 | 同一 C ABI | 质量上限对照 | 入选 |
| 未单列 | PocketSphinx（Ubuntu 包为 0.8 旧版，无中文模型） | 中文质量差 | — | 不推荐 | 未入选 |

- 同时展示“忽略：仅本次跳过方案对比规则”。组员 1 选择原文：`A: espeak-ng + Vosk,B: speech-dispatcher + Vosk（推荐）,C: Piper + whisper.cpp`（2026-11-23）。

#### 3. 实现范围与实测方法

- 公共适配器：`src/pal/linux/voice/LinuxVoiceAdapter.cpp`、`AudioIo.*`、`VoiceEngine.h`、`EngineFactory.cpp`、`VoiceText.h`；所有组合经同一 C ABI 测量。
- 试验专属文件（已在第 6 节删除）：`backends/EspeakTts.cpp`（A）、`backends/SpeechDispatcherTts.cpp`（B）、`backends/WhisperAsr.cpp`（C）；CMake 中 espeak-ng/speech-dispatcher 的 pkg-config 检查与 whisper/ggml 静态库链接；适配器中只服务 Whisper 的能量 VAD 与静音门限；libespeak-ng 独占后端机制；语音页的组合下拉框；`third_party/voice/whisper*` 构建与 `resources/whisper-model`。共享保留：`backends/PiperTts.cpp`、`backends/VoskAsr.cpp`。
- 输入：`tests/fixtures/voice/nav_phrases_zh.txt`（20 句，SHA256 e520888f…）；ASR 输入为 Piper、espeak-ng 各自合成的 20 个 WAV（校验见报告目录 `corpus-sha256.txt`）。
- 方法：`RUNS=3 tools/voice-bench.sh`；TTS 20 句 × 3 轮，预热 1 次；打断 3 次；ASR 每句 3 次（尽快送入）+ 1 次（实时送入）；VmHWM 峰值内存；CER 按字编辑距离（去标点、数字转汉字、不做繁简转换）。
- 正确性：`voice-adapter` 试验期 143 项、`voice-bridge` 30 项、`voice-ffi-c-smoke` 对三种组合全部通过。
- Navit：0.5.7 `speech_cmdline`，见 `NAVIT-20261123-1-voice-01`。

#### 4. 实测指标与已有模块契合度

| 组合 | 正确性 / 质量 | 耗时（中位/P95） | 峰值内存 MiB | 吞吐 / 补充 | 说明 |
| --- | --- | --- | --- | --- | --- |
| A | 测试全过；espeak 音色可懂度代理差：用其语音识别 CER Vosk 177% / Whisper 115%；Vosk CER 8.0%（Piper 语料），指令 11/12 全对 | 首音 12.6/19.7 ms；播报 2444/5598 ms；打断 21 ms；识别 75/717 ms，句末 58/215 ms | TTS 16.5；ASR 315 | 纯合成 0.29 ms/字；识别 RTF 0.04 | libespeak-ng 1.51 同进程二次初始化会挂起，改为进程内只初始化一次 |
| B | 测试全过；音色同 A；ASR 同 A | 首音 3.7/7.1 ms；播报 2757/6034 ms；打断 37 ms；初始化 159 ms | 13 + 守护进程 14.5 + 模块 12.0；ASR 315 | 依赖系统守护进程 | 与 Navit spd-say 同后端 |
| C | 测试全过；Piper 可懂度代理好：CER Vosk 8.0% / Whisper 10.7%；Whisper CER 10.7%，指令 7/12；纯静音会“幻听”，需 VAD 门限 | 首音 65/121 ms；播报 1707/3692 ms；打断 21 ms；识别 808/886 ms，句末 859/936 ms | TTS 14 + Piper 240.5；ASR 616 | Piper 纯合成 7.4 ms/字；Whisper RTF 0.51 | 分发约 255 MiB |

| 组合 | 回归 | 适配改动 | 线程/资源 | 依赖兼容 | 契合度 |
| --- | --- | --- | --- | --- | --- |
| A | 根 CTest 22/22 | 无（同一 ABI） | 全局状态，进程内独占 | 直接链接 GPL-3.0+ libespeak-ng | 中：功能完整，许可与音质受限 |
| B | 22/22 | 无 | 守护进程 autospawn，回调线程需避免持锁调用 spd_say（实现中已修正） | libspeechd LGPL-2.1+；Flatpak 需放行 socket | 中：系统服务依赖、音质同 A |
| C | 22/22 | 无 | Piper 子进程所有权清晰；Whisper 非流式 | 全为 MIT/Apache；体积大 | 中：TTS 高，ASR 偏慢 |

- AI 推荐：试验数据显示 Piper 播报、Vosk 识别分别最优，推荐由二者组成的 D（不在原入选的三种之内，两组件均已在同一契约下实测，须组员明确选择）；若只能在 A/B/C 中选，推荐 C。综合评分：未评分。
- 展示与回复：2026-11-23 以对照表展示。

#### 5. 最终确认

- 选定：**D Piper + Vosk**。组员 1，2026-11-23，确认原文：`D: Piper + Vosk（推荐）`。
- 理由（AI 依据数据）：播报可懂度代理最好（CER 8%）、总时长最短；识别 CER 8.0%、句末 58 ms、支持中间结果、内存约为 Whisper 一半；依赖均为 MIT/Apache 且以独立进程使用 GPL 组件；不依赖系统守护进程。组员自己的理由待用户填写。
- 尚存限制：Piper 首音约 65 ms（非流式整句合成），常驻子进程约 165–240 MiB；音色许可未核实；真人语音未测。
- 正式入口：`libp1_voice.so`（`include/contracts/VoiceFfi.h`），默认 `tts=piper`、`asr=vosk`；资源 `share/p1-navigation/voice`。

#### 6. 清理与复验

- 保留：`LinuxVoiceAdapter.cpp`、`AudioIo.*`、`VoiceEngine.h`、`VoiceText.h`、`EngineFactory.cpp`、`backends/PiperTts.cpp`、`backends/VoskAsr.cpp`、测试与基准程序；Qt 侧 `src/app/voice/*`。
- 已删除：`src/pal/linux/voice/backends/EspeakTts.cpp`、`SpeechDispatcherTts.cpp`、`WhisperAsr.cpp`；CMake 中 `P1_ESPEAK`/`P1_SPEECHD` 检查、`P1_VOICE_WHISPER_DIR` 与 whisper/ggml 链接、`P1_VOICE_DEFAULT_TTS/ASR` 缓存变量、编译开关 `P1_VOICE_WITH_*`；适配器中的能量 VAD/静音门限与 `hasOwnEndpointing`/`supportsPartial` 接口；`acquire/releaseExclusiveBackend`；语音页组合下拉框；`fetch-voice-deps.sh` 中 whisper 下载/构建与 espeak/speechd 系统包；Flatpak 中 speech-dispatcher socket 放行；本机 `third_party/voice/whisper*`、`resources/whisper-model`、`downloads/whisper-*`。
- 归属核对：均为本轮 1 号新增；系统包（用户安装的 -dev 包）未卸载，不影响构建。
- 残留检查：源码中除 Navit 等价命令与 Piper 包内 espeak-ng 数据路径外无 espeak/speech-dispatcher/whisper 引用；`libp1_voice.so` 只依赖 libvosk 与 libpulse，导出 10 个 `p1_voice_*`。
- 复验：清理后首轮根 CTest 中 `voice-adapter` 失败 1 次；最终方案复测中 Vosk 也出现 1/60 次失败。定位为适配器“先发终态事件、后清除在途标记”的竞态——核心层在 `LISTEN_RESULT` 回调里立即再次 listen 会得到 `BUSY`。已改为先在锁内清除再发事件（listen 与 speak 同理），并新增回归测试（恢复旧顺序时 3/3 失败、修复后通过）。修复后根 CTest 22/22 连续 3 轮通过；`voice-adapter` 101/101、`voice-bridge` 31/31、C 冒烟通过；安装（约 205 MiB，ldd 无缺失）与 Wayland 截图通过；最终方案性能复测见 `NAVIT-20261123-1-voice-01` 第 7 节（0 失败）。
- 保留证据：三组合原始数据 `docs/benchmarks/navit/NAVIT-20261123-1-voice-01/`（`raw.csv`、`run.log` 等），最终方案复测 `…/final/`。
- 完成：2026-11-23。

### DEC-20261203-1-map-matching-01：连续地图匹配在高密度路网的错路

#### 1. 背景与约束

- 发起：2026-12-03（Asia/Shanghai），组员 1（本对话已确认“1 号”）。状态：**已完成**（Navit 对标受阻待补）。跨模块：地图匹配属 3 号（`src/algorithms/`），偏航判定属 4 号（> 15 m 且 ≥ 3 s，未改），车辆显示属 5 号/1 号地图页。
- 任务原文：“地图匹配模块还是存在问题，在新加坡这种高密度路网的情况下经常会偏移到其他道路中，推荐方案并优化这个模块。”（附新加坡 Thomson Road/惠德里路截图：橙色匹配轨迹落到平行道路后折返）
- 诊断（代码事实）：①`FmmConfig` 默认 `candidates = 8`，而导出给 FMM 的是两点有向边，路口处 4–8 条边与观测点几乎等距，正确道路可能不在 8 个最近候选内；②`gpsError = 50 m`、`radius = 300 m`，远大于模拟漂移（默认偏差 σ 4 m），FMM 发射概率 `exp(-0.5(d/σ)²)` 对相距十几米的平行路几乎相同；③每个 16 点窗口独立匹配，只取窗口末点（无后续观测），相邻窗口之间无连续性；④FMM 不使用行驶方向。另：FMM 19ef34e 在任一观测点无候选时整窗失败（`search_tr_cs_knn` 返回空），因此半径不能过小。
- 跨组接口：X05 沿用已确认的开源 FMM（`DEC-20261101-3-open-source-01`），本次不改接口来源；`MapMatcher` 公共契约未改（`FmmMapMatcher` 新增具体类重载，传入定位报告精度）。
- 基线：分支 `codex/member-1/assignment3-open-source` @ `77304d0`，另有未提交修改（语音引导 `DEC-20261202-1-guidance-maneuver-01` 等，见 git status），本次不动这些文件的既有内容。

#### 2. 全部候选与第一次选择

| 组合 | 内容 | 预期利弊（展示时，非实测） | 入选 |
| --- | --- | --- | --- |
| A 参数调整 + 扩大候选 | candidates 8→48；gpsError/radius 按定位精度自适应；窗口 16 不变 | 改动最小；原因 3、4 仍在 | 是 |
| B A + 输出稳定层 | A 之上：航向一致性、滞回（离开路线需连续 2 次）、导航路线先验（2.5σ 门限内且路线与 HMM 道路拟合相差 < σ 时吸附路线） | 覆盖原因 1–4；可能延迟偏航 1–2 s | 是 |
| C A + 固定滞后平滑 | 取 Viterbi 倒数第 3 点再沿边外推 | 路口外推易错、约 2 s 滞后 | 否 |
| D Valhalla Meili 在线匹配 | 换带航向的在线 HMM | 依赖重（瓦片构建、protobuf），离线分发成本高 | 否（不推荐） |

- 同时展示“忽略：仅本次跳过对比”。组员 1 于 2026-12-03 选择原文：“A 参数调整+扩大候选 (Recommended),B A+输出稳定层 (Recommended)”。

#### 3. 实现范围与实测方法

- 共享（A、B 都用）：`FmmConfig::reverseTolerance` 与 `--reverse_tolerance` 参数（FMM 同一有向边上允许的回退比例，取 0.5，消除两点边上的 GPS 抖动回退）；`FmmWindowParameters` 与 `runFmm(..., window)`（按窗口覆盖 gps_error/radius，不复制含全网 ID 表的配置）；`LiveNavigationOptions::matching`（`MatchTuning`：candidates/radiusM/gpsErrorM/reverseTolerance/adaptiveError/routeSnap，默认仍为试验前取值）；`RouteProgress` 增加最近点坐标与路段方向（`x/y/dirX/dirY`）。
- A 专属：`FmmAdaptiveError`、`adaptiveWindowParameters()`（σ = 窗口内报告精度中位数，夹在 5–30 m，无精度时 10 m；radius = 6σ，夹在 60–200 m。展示时写的“40–80 m”下限提高到 60 m，避免 FMM 因单点无候选整窗失败）、`FmmMapMatcher::requestMatch(request, accuracy)` 与 `setAdaptiveError()`。注意 B 也包含 A。
- B 专属：`src/algorithms/progress/RouteSnapPrior.{h,cpp}`（`applyRouteSnap()` 纯函数：FMM 点已在路线上则保留；观测离路线 ≤ 2.5σ 且 ≤ |观测−HMM| + σ、近 3 点位移 ≥ 8 m 时与路线方向夹角 ≤ 100°、沿线位置不回退超过 σ + 20 m → 输出路线投影；已吸附时第一次否决仍保持路线点，第二次或超出门限才离开）；`FmmMapMatcher::setRouteSnap()` 与 `snapState_`；`NavigationWorkflowLive` 中 `setRouteSnap(options.matching.routeSnap)`。
- 试验专属：`tests/MatchingTrial.cpp` 与 CMake 目标 `p1-matching-trial`（不进 CTest）；单元测试 `LiveNavigationTests::adaptiveMatchError`（A）、`routeSnapPrior`（B）、`routeGeometry` 新增断言（共享）。
- 环境：Ubuntu 24.04.5 LTS（本机桌面，非统一 VM，内核 7.0.0-44）、i7-13620H 8 线程、9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0；Release；FMM `/home/abt/fmm-backend/bin/fmm`（cyang-kth/fmm@19ef34e）。
- 数据：新加坡导入缓存（`singapore.osm.pbf` SHA256 `678241f4…a98810d`），行车模式，7 条路线（`thomson-n2s/s2n` 为截图区域 Thomson Road/惠德里路、`toapayoh-w2e/e2w`、`cbd`、`orchard`、`bedok`，各加载半径 1.5 km）。真值按规划路线 11 m/s 行驶，1 Hz；漂移用 `GpsDriftModel`：`default`（地图页 `SimulatedDrive` 所用参数，偏差 σ 4 m、多路径 0.8 次/分 12–35 m）与 `urban`（`urbanCanyon()`，偏差 σ 12 m、多路径 2 次/分 20–50 m）；种子 202612031、202612032。每组合 7×2×2 = 28 次，共 5752 个定位点。
- 正确性口径：匹配点到真值路线（规划路线折线，网络投影米）的横向距离 > 5 m 记为“错路”；跳变 = 错路/正确状态切换次数；误差 = 匹配点到真值点距离；“误重算” = 一直沿原路线行驶却发生的重算次数。每个定位点等待后台任务完成后才发下一点（不丢点）。
- 计时：质量试验三组合并行运行（不影响质量结果）；耗时与内存另做顺序运行（`thomson-n2s` + `toapayoh-w2e`，default，种子 1，`/usr/bin/time -v`，峰值 RSS 含 fmm 子进程）。`applyRouteSnap` 单独微基准（每点 100 次取均值）。
- 迭代 1（已保留，不计入最终比较）：A/B 先用固定 σ = 10 m、radius 120 m，与展示的“按精度自适应”不一致，部分结果显示 urban 漂移下 A 错路 23.4%（基线 13.9%），遂中止并按展示内容改为自适应后重跑（迭代 2）。原始数据：`iter1-fixed-sigma/`。
- 命令：`P1_FMM_EXECUTABLE=… P1_UBODT_EXECUTABLE=… build/p1-matching-trial --cache <singapore.sqlite> --variant baseline|A|B --seeds 1,2 --profiles default,urban --out runs-<v>.csv --fixes fixes-<v>.csv`；汇总 `python3 -I aggregate.py <dir>`。原始数据：`docs/benchmarks/trials/DEC-20261203-1-map-matching-01/`。

#### 4. 实测指标与已有模块契合度

| 指标（28 次，5752 点） | 基线（k8 / σ50 / r300） | A 自适应参数 + k48 | B = A + 稳定层 |
| --- | --- | --- | --- |
| 错路率 default / urban / 合计 | 3.36% / 11.43% / **7.17%** | 6.02% / 16.30% / **11.13%** | 2.52% / 3.75% / **3.13%** |
| 跳变次数（合计） | 284 | 366 | 144 |
| 最长连续错路（s） | 14 | 22 | 9 |
| 横向距离 P95（m） | 8.70 | 15.06 | 0.00 |
| 匹配点误差中位 / P95（m） | 6.03 / 30.06 | 6.03 / 30.07 | 5.44 / 29.06 |
| 无匹配结果的点 | 394（urban 347） | 58 | 38 |
| 误重算（次 / 涉及次数） | 14 / 11 | 30 / 17 | 10 / 9 |
| 截图区域 thomson-s2n 错路率 | 13.45% | 20.34% | 6.12% |
| 每点匹配耗时中位 / P95（ms，顺序运行） | thomson 261.9/267.8；toapayoh 284.4/293.0 | 257.0/262.6；288.7/295.8 | 262.1/267.4；285.2/294.1 |
| 吞吐 | 约 3.5–3.8 点/秒（受 fmm 每次重载 UBODT 限制，三者相同） | 同左 | 同左 |
| 稳定层自身耗时 | 不适用 | 不适用 | 中位 0.47–0.58 µs/点、P95 ≤ 0.76 µs；路线索引构建 5.7–10.5 µs（并行负载下测得） |
| 峰值内存（含 fmm 子进程） | 84.1 MiB | 83.8 MiB | 83.8 MiB |

- 结论：B 在 7 条路线上错路率均最低（1.81–6.12%；基线 4.14–13.45%，A 5.62–20.34%，逐路线见 `per-route.txt`）。
- 更正（2026-12-03）：首次展示时逐路线错路率误用了 `wrong_pct` 列求和（曾写 thomson-s2n 13.86%/17.21%/5.16%、B 0.69–5.16%），已按“错路点数 / 匹配点数”重算；合计指标不受影响。A 单独使用反而变差：σ 收紧后 HMM 更跟随连续偏差（urban 偏差 σ 12 m）走到平行道路，扩大候选也让平行路更容易进入候选；B 的改善主要来自稳定层。B 剩余错误多为 2–6 s 的多路径跳点（观测偏离 17–50 m，超过门限立即离开路线）及其引起的误重算。
- 契合度（标准：契约改动、回归、偏航时延、线程/资源、依赖）：公共契约不变；临时把默认值设为 A、B 时，真实 FMM `p1-live-navigation-tests` 均 34/34；B 默认下根 CTest 30/30，`realDriveReroute`（武汉 + 新加坡真实缓存，拖离路线）2/2，拖离后 4 个模拟秒重算，与改动前一致（未观察到偏航延迟）。线程：稳定层在 FMM 工作线程中执行，状态只在所属线程交付最新结果时更新，`resetWindow`/换路线时清空。依赖：只用已有 Boost.Geometry R*-tree。A、B 契合度均为“高”。
- 局限：漂移为模拟模型（非真实 GNSS），定位精度由模型报告；单一数据集与 7 条路线；无人工标注道路真值，以规划路线为真值；未测拐入平行支路时偏航的最坏时延（只测了垂直拖离）。没有试验“原参数 + 稳定层”的组合（不在入选范围）。
- Navit：0.5.7 `libnavit_core.so` 含 tracking 属性 `route_pref`、`angle_pref`、`connected_pref`、`offroad_limit_pref`，说明 Navit 的吸附也有路线/方向/连通偏好（与 B 思路相近，算法不同）；无源码无法同口径计时与逐点比对，见 `NAVIT-20261203-1-map-matching-01`。
- AI 推荐：B。展示时间：2026-12-03。

#### 5. 最终确认

- 组员 1 于 2026-12-03 最终选择原文：“选 B”。理由（AI 推荐，组员未另述）：错路率 3.13% 对基线 7.17%、A 11.13%，7 条路线均最低；耗时、内存与基线相同；回归与真实偏航重算不变。
- 正式入口：`NavigationWorkflowLive` 创建 `FmmMapMatcher` 后固定 `setAdaptiveError(FmmAdaptiveError{})`、`setRouteSnap(true)`；`LiveNavigationOptions::matching` 默认 candidates 48、reverseTolerance 0.5；每个定位点经 `requestMatch(request, horizontalAccuracyM)` 传入报告精度。地图页 `SimulatedDrive` 与真实定位共用该路径。

#### 6. 清理与复验

- 删除（按第 3 节清单）：`LiveNavigationOptions::MatchTuning` 中的试验开关 `adaptiveError`、`routeSnap` 及只在关闭自适应时才用到的 `radiusM`、`gpsErrorM`（组合 A 已包含在 B 中，不存在 A 独有代码；“只开 A 不开稳定层”的可选路径随开关一并删除）；`tests/MatchingTrial.cpp` 与 CMake 目标 `p1-matching-trial`。保留：共享与 B 的全部实现（`reverseTolerance`、`FmmWindowParameters`、`FmmAdaptiveError`/`adaptiveWindowParameters()`、`RouteSnapPrior.*`、`RouteProgress` 新字段）。`FmmMapMatcher::setRouteSnap/setAdaptiveError` 作为 3 号匹配器的配置接口保留（默认关闭，供无路线的批量匹配与 `FmmTests` 使用）。
- 清理后复验发现的缺陷与修正：`realDriveReroute(wuhan-xudong)` 失败（第 5 个定位点匹配点距路线 15.87 m > 15 m）。原因：模拟接收机报告精度约 4 m，自适应 σ 夹到 5 m，稳定层门限 2.5σ = 12.5 m 小于偏航阈值 15 m，GPS 偏差 15.4 m 时稳定层放手、FMM 点漏出。（试验中 B 的这一缺陷已存在，但 7 条新加坡路线和该用例在固定 σ 10 m 的迭代 1 中未暴露。）修正：稳定层使用 σ ≥ 8 m（`kRouteSnapMinSigmaM`，门限 ≥ 20 m），FMM 自身的自适应 σ 不变；新增单元断言。
- 修正后的 B 用同一 7 条路线、两档漂移、两个种子复测（临时试验程序放在项目外，用完即删；CMake 已还原）：错路率 default 1.54% / urban 3.75% / 合计 **2.64%**（试验中 B 为 3.13%），跳变 120，最长连续错路 9 s，误重算 10 次，每点耗时中位约 260 ms；原始数据 `post-cleanup/`。清理后默认路径对 `thomson-n2s`、`toapayoh-w2e` 的结果与试验中 B 逐项一致（σ 下限修正前），确认正式路径即 B（`post-cleanup/runs-default.csv`）。
- 引用检查：`src/`、`tests/`、`tools/`、`CMakeLists.txt` 中已无 `MatchingTrial`、`matching-trial`、`adaptiveError`/`routeSnap` 选项、`radiusM`、`gpsErrorM`。
- 回归：根 CTest 30/30（`member3-live-geometry` 新增 `adaptiveMatchError`、`routeSnapPrior`）；真实 FMM `p1-live-navigation-tests` 35/35；`realDriveReroute` 武汉 + 新加坡 2/2（拖离后 4 个模拟秒重算并到达，与改动前一致）。
- Navit：`NAVIT-20261203-1-map-matching-01`，受阻未测（无源码）。

### DEC-20261202-1-guidance-maneuver-01：导航语音引导的转弯（机动点）识别

#### 1. 背景与约束

- 发起：2026-12-02（Asia/Shanghai），组员 1（本对话已确认“1”）。状态：**已完成**（Navit 对标受阻待补）。跨模块：引导文本进入 `NavigationSnapshot::guidance`（4 号契约字段，契约不改）与 5 号转向卡显示；语音为 1 号 LinuxVoiceAdapter/VoiceNavigationBridge。
- 任务原文：“对语音播报进行更改，比如在转弯前提醒怎么转、转弯后提醒前行多少米后怎么转、在终点前播报即将到达终点、在行车模式下若有限速路段，还要播报前方路段限速多少等。”
- 现状：`VoiceNavigationBridge` 只接 `NavigationController`，应用内未创建控制器，地图页模拟导航（`SimulatedDrive`）无播报；`NavigationSimulation::updateGuidance` 以折点方位差 ≥ 18° 判转弯（即候选 A 的做法）。
- 跨组接口：X06（G6 引导事件）、X09（G10 语音）均未交付，本次不接外部组；限速数据为 OSM `maxspeed`（2 号导入已解析到 `RoadAttributes::maxSpeedKmh`，标准 OSM 与 OSMX 均保留），未标注不推测。
- 基线：分支 `codex/member-1/assignment3-open-source` @ `77304d0`，工作区干净。

#### 2. 全部候选与第一次选择

| 组合 | 算法 + 数据结构 + 依赖 | 预期利弊（展示时，非实测） | 入选 |
| --- | --- | --- | --- |
| A 纯几何转角 | 每个路线折点前后两段的方位角差（Boost.Geometry geographic azimuth），无需路网拓扑 | 最简单；弯道会误报转弯 | 是 |
| B 路网拓扑 + 转角 | RoadModel R*-tree 把折点对回 OSMX 节点/道路；只在真实路口（无向相邻 ≥ 3）判转弯，方位角取路口前后约 20 m；道路名、限速来自道路属性 | 弯道不误报；需节点邻接（反向）表 | 是 |
| C 移植 Navit 规则 | 参照 Navit `navigation.c`（路口其他道路、道路等级、角度阈值） | 本机无 Navit 源码，需另取 GPL-2.0 源码并处理许可证与耦合，工作量最大 | 否 |

- 播报时机（各组合相同）：转弯前 500/200/50 m、转弯后“沿某路行驶 X 米后…”、终点前 100 m“即将到达”、行车模式进入 `maxspeed` 路段播报限速。
- 同时展示“忽略：仅本次只做 B”。组员 1 于 2026-12-02 选择原文：“B 路网拓扑+转角（推荐）,A 纯几何转角”。

#### 3. 实现范围与实测方法

- 共享（两组合相同，最终保留）：`src/app/guidance/RouteGuidance.{h,cpp}` 的路线标注（折点 → RoadModel `snap` R*-tree ≤ 0.5 m → OSMX 有向边 → 道路名/`maxSpeedKmh`；非节点端点沿用相邻段道路）、沿线里程（Boost.Geometry Vincenty）、转角分级（< 20° 直行；20–45° 稍向；45–120° 转；120–160° 急转；≥ 160° 掉头）、限速区间；`src/app/guidance/GuidanceAnnouncer.{h,cpp}`（播报调度）；`SimulatedDrive` 接入（转向卡同源、`announcement` 信号、`navigationRerouteRequested` 播偏航）；地图导航栏“播报：开/关”；`MainWindow` 把播报交给 `VoiceNavigationBridge::announce`；`tests/GuidanceScenarios.h`（带标注合成场景）。
- A 专属：`RouteGuidance.cpp` 的 `geometricManeuvers()`。B 专属：`reverseIndex()`（反向边索引，按数据集缓存）、`junctionsOf()`、`topologyManeuvers()`（`routeJunctionVertices()` 同时供试验统计）。
- 试验开关与试验专属文件：`ManeuverBackend` 枚举、`backendName()`、`backendFromEnvironment()`（环境变量 `P1_GUIDANCE_BACKEND=geometric|topology`，默认 topology）；`tools/trials/GuidanceTrial.cpp` 与 CMake 目标 `p1-guidance-trial`。
- 试验中对 B 的修正（均因实测发现正确性缺口，按第 7.3 节“先修复候选”）：①沿同一道路（同 way 或同名）穿过路口且 < 45° 不算机动（合成 S7 误报 5 → 0）；②路口方位窗口改为“到相邻路口距离，≤ 20 m”，5 m 内才合并（真实路网错位路口“左转随后右转”原被抵消：武汉 A≥45° 路口转弯 B 漏 62 → 2）；③非路口处换到另一条道路且 ≥ 45° 也算机动（网格重算路线的直角拐角原无提示）。共享修正：节点查找由 `OsmxDataset::nearestNode` 网格扫描改为 RoadModel R*-tree（两组合同时受益；每路线中位耗时武汉 4.8 → 0.11–0.18 ms、新加坡 52 → 0.19–0.49 ms）。
- 环境：Ubuntu 24.04.5 LTS（本机桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0；Release；单线程。
- 数据：①合成 7 场景（S1 网格左转再右转、S2 弯曲道路无路口、S3 直行穿过 3 个路口、S4 Y 形岔路靠右、S5 分隔道路左转、S6 向右急转 140°、S7 弯路带支巷），期望共 5 个机动点；匹配规则：±30 m 且同侧。②真实：湖北导入缓存（`hubei-261109.osm.pbf`，武汉 30.593°N 114.305°E 半径 3 km）与新加坡导入缓存（`singapore.osm.pbf`，1.300°N 103.845°E 半径 3 km），行车模式，种子 20261202 随机节点对（直线 1–4 km），各 100 条可达路线。
- 计时：每条路线每组合预热 1 次后计 1 次（`QElapsedTimer`），报告中位数/P95；B 首次调用（含反向索引构建）单列；内存报告反向索引字节数（计算值）与试验进程峰值 RSS（含数据集，非算法独占）。原始数据：`docs/benchmarks/trials/DEC-20261202-1-guidance-maneuver-01/`（`summary.txt`、`synthetic.csv`、`real-*.csv`、`disputed-*.csv`）。

#### 4. 实测指标与已有模块契合度

| 指标 | A 纯几何转角 | B 路网拓扑 + 转角 |
| --- | --- | --- |
| 合成：精确率 / 召回率 / 动作类型一致 | 5/28 = 0.18 / 5/5 / 5/5（S2 误报 14、S7 误报 9） | 5/5 = 1.00 / 5/5 / 5/5 |
| 武汉 100 条（503 km）：每公里机动点 | 2.22 | 1.76 |
| 武汉：非路口处机动点 | 216（19.4%，含 B 认可的 3 个换路直角） | 3（0.3%，均为换路直角） |
| 新加坡 100 条（360 km）：每公里机动点 | 3.57 | 2.25 |
| 新加坡：非路口处机动点 | 391（30.4%） | 24（3.0%，均为换路直角） |
| 互证：B 的 ≥ 45° 转弯被 A 同侧报告 | — | 武汉 741/741、新加坡 646/648 |
| 互证：A 在路口的 ≥ 45° 转弯 B 未报告 | — | 武汉 2/770（同一 3 m 错位，5 m 内合并）、新加坡 4/624 |
| 每路线耗时中位 / P95（ms） | 武汉 0.113 / 0.216；新加坡 0.191 / 0.344 | 武汉 0.181 / 0.342；新加坡 0.492 / 0.801 |
| 吞吐（路线/秒） | 武汉 8100；新加坡 5061 | 武汉 5332；新加坡 2002 |
| 预处理 | 无 | 首次调用含反向索引：武汉 0.38 ms、新加坡 1.19 ms |
| 额外内存 | 无 | 反向索引 武汉 0.16 MiB、新加坡 0.80 MiB（计算值）；试验进程峰值 RSS 83.9 MiB（含两地路网） |
| 限速覆盖（共享） | 武汉 0%（3 km 内无 maxspeed）；新加坡 97.1% | 同左 |

- 真实路网没有人工标注真值：“非路口机动点”中，除换路直角外均是道路自身弯曲（示例见 `summary.txt`），驾驶者无可选道路；互证项以对方结果为参照，存在偏向，仅作一致性说明。
- 契合度（标准：契约改动、回归、线程/资源、依赖）：两组合都不改公共契约，接入点相同（`SimulatedDrive` → `NavigationSnapshot::guidance` 与语音桥）；回归：B 默认下根 CTest 29/29（首轮 `-j4` 下 `voice-adapter` 偶发失败、单独重跑通过，与本次无关）、真实 FMM `p1-live-navigation-tests` 32/32；A（`P1_GUIDANCE_BACKEND=geometric`）下 business/simulation/ui 3/3。线程：均为纯函数；B 的反向索引为按数据集缓存的不可变对象，互斥量保护，路网释放后随弱引用失效。依赖：均只用已有 Boost.Geometry/RoadModel/OSMX。契合度均为“高”。
- 网格场景全链路（真实 FMM、拖离路线重算）两组合播报一致：“开始导航，全程600米，沿当前道路行驶550米后到达目的地 / 您已偏离路线，正在重新规划 / 已为您重新规划路线，全程650米 / 前方140米右转 / 前方路口右转 / 沿当前道路行驶400米后到达目的地 / 即将到达目的地 / 您已到达目的地，本次导航结束”。
- Navit：0.5.7 仅有发行包、无源码，`navigation.c` 机动点生成无法同口径计时或逐条比对，受阻待补，见 `NAVIT-20261202-1-voice-guidance-01`。
- AI 推荐：B。依据：合成精确率 1.00 对 0.18；真实路网中 A 有 19–30% 的提示落在无岔路的弯道上，会造成频繁误播；B 的耗时虽为 A 的 1.6–2.6 倍，但每条路线 < 1 ms，只在开始与重算时计算一次。

#### 5. 最终选择、清理与复验

- 组员 1 于 2026-12-02 最终选择原文：“选 B”。理由（AI 推荐，组员未另述）：合成精确率 1.00 对 0.18；真实路网 A 有 19–30% 的提示落在无岔路弯道；B 每路线 < 1 ms。
- 删除（按第 3 节清单）：`RouteGuidance.cpp` 的 `geometricManeuvers()`；`ManeuverBackend` 枚举、`backendName()`、`backendFromEnvironment()` 与环境变量 `P1_GUIDANCE_BACKEND`；仅供试验统计的公开函数 `routeJunctionVertices()`（路口判定保留为内部 `junctionsOf()`）；`tools/trials/GuidanceTrial.cpp` 与 CMake 目标 `p1-guidance-trial`（`tools/trials/` 为本次新建，已一并删除）。`buildRouteGuidance()` 去掉后端参数。
- 保留：共享标注/限速/转角分级、B 的 `reverseIndex()`/`junctionsOf()`/`topologyManeuvers()`、`GuidanceAnnouncer`、`SimulatedDrive` 接入与导航栏“播报”开关、`MainWindow` 语音接线、`tests/GuidanceScenarios.h`（改作回归数据）。`NavigationSimulation::updateGuidance()`（5 号既有代码，本次之前即为折点方位差做法）未删：其结果在 `SimulatedDrive` 中被方案 B 的引导覆盖，只在 5 号自有演示中使用，是否改由方案 B 生成请 5 号评审。试验原始数据保留在 `docs/benchmarks/trials/DEC-20261202-1-guidance-maneuver-01/`。
- 引用检查：`src/`、`tests/`、`tools/`、`CMakeLists.txt` 中已无 `ManeuverBackend`、`P1_GUIDANCE_BACKEND`、`geometricManeuvers`、`GuidanceTrial`。
- 清理后复验：新增 `navigation-guidance` CTest（`tests/GuidanceTests.cpp`：7 个合成场景逐一与期望一致、道路名与 maxspeed 区间、取整与转角分级、播报顺序与紧急标记、近转弯起步）；根 CTest 30/30；真实 FMM `p1-live-navigation-tests` 32/32（全链路断言“开始导航 / 偏航 / 重新规划 / 前方路口右转 / 即将到达 / 到达”）；`business-workflow` 的 `mapNavigateGpsAndDrag` 经真实 `VoiceService`（Piper 写 WAV）确认播报到达语音桥。性能（`realRoutesTiming`，同种子同选取，`post-cleanup.txt`）：武汉中位 0.16 ms、P95 0.29 ms，新加坡中位 0.47 ms、P95 0.73 ms，首次调用 0.34/1.27 ms；每公里机动点 1.755/2.253，与试验中 B 完全一致，确认正式路径即方案 B。

## 单次抉择模板（复制后填写，模板不是实际记录）

### DEC-YYYYMMDD-成员编号-主题-序号：模块名称

#### 1. 背景与约束

- 发起日期/时间、组员编号、当前状态：待填写。
- 任务目标、关键算法、必须满足的正确性/质量标准：待填写。
- 当前代码基线（提交与未提交变更）、之前模块/公共接口、已有方案：待填写。
- 相关跨组接口 ID 与已确认接入方案、对方版本：待填写；不涉及则注明。
- 当前环境限制、可用数据、依赖及不允许改变的条件：待填写。
- 关联旧决策（如有）、`ai_log.md` 记录 ID：待填写。

#### 2. 全部候选与第一次选择

| 组合 ID | 算法+数据结构/索引+执行方式+参数/依赖 | 适用场景与预期利弊（非实测） | 与已有模块关系 | AI 推荐理由 | 是否入选试验 |
| --- | --- | --- | --- | --- | --- |
| A | 待填写 | 待填写 | 待填写 | 待填写 | 待组员选择 |
| B | 待填写 | 待填写 | 待填写 | 待填写 | 待组员选择 |
| C | 待填写 | 待填写 | 待填写 | 待填写 | 待组员选择 |

- AI 推荐试验的 2–3 种组合及原因：待填写。
- 同时展示的额外选项：**忽略：仅本次跳过方案对比规则**。
- 组员选择的 2–3 种组合、选择原文、确认人和时间：待填写。
- 若本次忽略：记录原文、人员、时间、唯一决策范围、采用的单方案及理由；对比指标写“本次忽略，未开展”，按通常规则验证单方案。后续关键算法决策恢复正常流程。

#### 3. 实现范围与实测方法

- 各入选组合路径、公共适配器、试验新增文件/依赖清单：待填写。
- Linux 设备/虚拟环境、发行版/OS、CPU、内存、Qt、IDE、编译器/工具链/依赖版本：待填写。
- 构建模式/优化配置、并发数、测试时其他负载：待填写。
- 数据集来源/版本或校验值、规模、输入输出单位/坐标、随机种子：待填写。
- 正确性判定方法、参考结果与误差/质量阈值：待填写。
- 测量工具、运行命令/步骤、预热和正式重复次数、统计口径：待填写。
- 各项指标的单位与优劣方向、预先约定的验收标准：待填写。
- 对比报告/原始测量数据位置、构建和测试失败详情：待填写。
- Navit 对应能力与核查依据、精确版本/配置基线、同源输入、计时边界、可比性及报告 ID：待填写，按 `docs/navit-benchmark.md` 建立记录。
- 环境不足或条件不同导致不可比的项目、原因与恢复条件：待填写。

#### 4. 实测指标与已有模块契合度

按入选数量保留 2–3 行；按模块增加必要指标。以下“未测”为模板占位，实际记录必须说明具体原因。

| 组合 | 正确性通过/总数、质量或误差 | 样本数、耗时中位数/P95（ms） | 峰值内存（MiB） | 吞吐量（注明单位） | 预处理/帧率等补充指标 | 证据/失败或未测原因 |
| --- | --- | --- | --- | --- | --- | --- |
| A | 未测 | 未测 | 未测 | 未测 | 未测 | 待填写 |
| B | 未测 | 未测 | 未测 | 未测 | 未测 | 待填写 |
| C（如入选） | 未测 | 未测 | 未测 | 未测 | 未测 | 待填写 |

| 组合 | 既有接口/回归通过数与总数 | 必需适配改动及受影响模块 | 数据转换/线程/资源问题 | Qt/系统服务/依赖兼容 | 契合度结论、判断标准和证据 |
| --- | --- | --- | --- | --- | --- |
| A | 待测 | 待检查 | 待检查 | 待检查 | 待填写 |
| B | 待测 | 待检查 | 待检查 | 待检查 | 待填写 |
| C（如入选） | 待测 | 待检查 | 待检查 | 待检查 | 待填写 |

- 对比结论、结果限制、AI 推荐最终组合及理由：待填写。
- 各入选组合与 Navit 的指标、差值/相对变化、质量限制及报告链接：待填写；未测/不适用须保留原因、依据和补测责任人，不能省略对标记录。
- 如有综合评分，计算方式与权重：待填写；未评分则注明。
- 展示给组员的日期/时间和关联回复：待填写。

#### 5. 最终确认

- 从试验组合中选择的唯一方案：待组员确认。
- 组员编号、确认时间、确认原文：待填写。
- 选择理由、权衡与尚存限制：待填写。
- 是否满足必要正确性/兼容要求：待填写；全部不合格时修复或受阻，不宣告完成。
- 项目正式入口、所选方案文件/版本、接口与参数：待填写。

#### 6. 清理与复验

- 保留的选定实现及必要共享代码/测试：待填写。
- 删除的未选组合专属代码、依赖、入口、配置和开关（逐项路径）：待填写。
- 共享依赖/他人改动的归属核对结果：待填写。
- 保留的对比文档、原始指标、输入版本及执行步骤：待填写（不保留未选方案源码）。
- 清理后残留引用检查、构建、正确性、集成/回归、受影响性能指标的实际结果：待填写。
- 正式方案的 Navit 对标报告 ID、受清理影响场景的复测结果或基线复用依据：待填写。
- 当前项目只保留最终实现的核对结果：待填写。
- `project.md` 更新位置/状态、`ai_log.md` 记录 ID、已有提交（如有）：待填写。
- 完成时间或未完成原因/下一步：待填写。确认、清理和复验全部完成后才标“已完成”。

---

### DEC-20261028-4-offroute-reroute-01：偏航判定与重算去重策略

#### 1. 背景与约束

- 发起日期/时间、组员编号、当前状态：2026-10-28（Asia/Shanghai）/ 组员 4 / 已确认并写入契约与样例。
- 任务目标：为第 1 次作业的导航状态契约确定"什么算偏航"与"何时发起重算"的策略，
  使模拟样例可按该策略构造、契约测试可按该策略断言，第 3 次作业的状态机实现有明确依据。
- 关键内容与质量标准：偏航判定阈值 + 持续时间；重算最小间隔与在途去重。
  正确性标准：同一固定轨迹回放必须产生确定、可复现的判定序列，不因墙钟或抖动而变化。
- 当前代码基线：分支 `codex/member-4/location-source`。决策作出时的提交为 `7a2cf28`，但该副本是 rebase 后的版本、
  **不在 `main` 历史上**；1 号 PR #3 合入 `main` 的是其 rebase 前同内容提交 **`9919b7f`**（“4号：记录虚拟机实测结果与环境验证”），
  核验本决策的代码基线时请以 `main` 上的 `9919b7f` 为准。
  本次未提交的新增文件为两份契约头、两个测试文件与样例。转换表已写入 `NavigationController.h` 第 ⑤ 节。
- 相关跨组接口：**X06（G6）未确认**，不接入；偏航所需的偏离量由 X04/X05（3 号 MapMatcher）提供，
  本次**不实现**匹配算法，只规定阈值与持续时间，不替 3 号定匹配语义。
- 环境限制：Linux 虚拟机（Ubuntu 24.04.4 / Qt 6.4.2 / GCC 13.3.0）可用；无真实路网几何、
  无真实 GNSS 噪声样本，因此**无法做多候选的实测对比**（这是本次未按 7.1 做 2–3 种试验的客观原因）。
- 关联旧决策：无。`ai_log.md` 关联记录：对话 8（本次 Stage 2/3/5 合并记录；原拟编号 6，因 3 号占用对话 5/6；1 号曾以其合并记录占对话 8，该记录已在 main 上删除、编号 8 空出，故本记录占用 8）。

#### 2. 全部候选与选择

| 组合 ID | 算法+数据结构/索引+执行方式+参数/依赖 | 适用场景与预期利弊（非实测） | 与已有模块关系 | AI 推荐理由 | 是否入选试验 |
| --- | --- | --- | --- | --- | --- |
| 候选 1 | 偏离 > 20 m 且连续 2 帧成立；重算最小间隔 5 s；在途 requestId 未返回不再发新请求 | 触发较快、恢复路径短；连续 2 帧抗抖能力一般，隧道口/高楼区易误判 | 依赖 3 号 MapMatcher 的 `distanceToRouteM` | 判定与去重规则简单，适合路网质量高、定位稳定的场景 | 未入选（组员未选） |
| 候选 2 | 偏离 > 15 m 且持续 ≥ 3 s（≥3 连续帧）；重算最小间隔 10 s；重算在途期间新位置不触发新请求 | 阈值较敏感但用持续时间抗抖；重算间隔长、在途不重复请求，计算压力小，回归稍慢 | 同上；间隔按样本时间戳计算，使回放测试确定性 | 在"抗抖动"与"及时纠偏"之间更均衡，且与 1 s 帧间隔的样例天然对应（3 帧 = 3 s） | **入选（组员直接选定为最终方案）** |
| 候选 3（迟滞带） | 触发 > 25 m，回归需 < 10 m（迟滞避免边界抖动）；重算最小间隔 3 s | 边界最稳定，几乎不会来回切换；触发最迟钝，短距离偏航可能不纠偏 | 同上；需要状态机额外保存迟滞方向 | 适合定位噪声大的环境；但本次样例与第 3 次实现都还没有噪声基线，迟滞参数无法标定 | 未入选（组员未选） |
| 忽略：仅本次跳过方案对比规则 | 不定策略，expected 表保持阈值无关，留到第 3 次作业 | 不阻塞本次交付；但样例无法按具体阈值构造 | — | 备选，避免为定参数而阻塞 | 组员未选 |

- AI 同时展示了上述 3 种候选与"忽略：仅本次跳过方案对比规则"选项（2026-10-28）。
- 组员选择的组合与确认原文：**候选 2**，原文"选择2。进行下一步"（2026-10-28，组员 4）。
- **与 AGENTS.md 7.1 的偏差（如实记录）**：7.1 要求先由组员选 2–3 种组合做试验对比、
  实测后再确认 1 种。本次组员**直接从 3 个候选中选定 1 种**，
  且当前环境无真实路网与真实定位噪声样本，**不具备做可比实测的条件**，因此**未开展 2–3 种试验对比**。
  本条不补造对比数据；下一个关键算法决策（如到达判定、匹配算法接入）自动恢复 7.1 的完整流程。
  本次偏航/重算策略属**参数级策略选择**，不影响跨组接口选择，也不替代 X06 确认。

#### 3. 实现范围与实测方法

- 实现范围：本次**不实现**偏航判定算法（属第 3 次）。落地内容是
  ① `NavigationController.h` 第 ⑥ 节写入策略条文；
  ② `tests/fixtures/location/off_route_recover.csv` 按策略构造（原 12 帧改为 14 帧，
     使 > 15 m 的偏离持续 3 帧 = 3 s 才触发，全程只发 1 次重算）；
  ③ `expected/off_route_recover.md` 与 `README.md` 同步；
  ④ `NavigationContractTests.cpp` 用参考实现脚手架断言"偏离量计算 + 按 T 参数化的事件序列"。
- 试验新增文件/依赖清单：无新增依赖；无临时试验目录（未做多组合试验）。
- 环境：VirtualBox 上的 Ubuntu 24.04.4 LTS amd64、Qt 6.4.2、GCC/G++ 13.3.0、CMake 3.28.3、Ninja，2 核虚拟 CPU。
- 数据：`tests/fixtures/location/` 五类合成样例（虚构网格坐标，WGS84，非真实轨迹），
  沿路线步长 10.0188 m、横向步长 10.0188 m、帧间隔 1000 ms，t0 = 1767225600000。
- 正确性判定：加载器实测加载 + `MockLocationSource` 回放，核对帧数、进度、偏离量、时间空档
  与 `expected/` 手算值一致（±1% 容差，因代码可能用大地线公式）。
- 测量工具与命令：`cmake -S . -B build -G Ninja` / `cmake --build build -j2` /
  `ctest --test-dir build --output-on-failure`；另用一次性检查程序（写在 `/tmp`，不入库）加载样例核对数值。
- 性能/内存指标：**不适用**。本次只定策略参数、没有可运行的多组合对比实现，
  没有可测量的耗时/内存对象；不填估计值。

#### 4. 实测指标与已有模块契合度

- 多组合对比指标：**本次忽略，未开展**（见第 2 节偏差说明），不填、不估计。
- 单方案（候选 2）的正确性证据：`off_route_recover.csv` 实测 14 帧，
  帧 6–8 连续 3 帧横向偏离 20.0376 m（> 15 m 且持续 3 s），第 8 帧触发偏航，全程只发起 1 次重算；
  `navigation-contracts` 19/19、`navigation-location-fixtures` 9/9 通过，整体 ctest 5/5。
- 契合度：与既有 `LocationSource` 契约契合 —— 间隔按样本时间戳而非墙钟，
  使 `MockLocationSource` 的确定性回放可被自动化断言；与 3 号 MapMatcher 契合 ——
  只消费 `distanceToRouteM`，不要求 3 号改接口。
- 综合评分：未评分，不主观给分。

#### 5. 最终确认

- 从候选中选择的唯一方案：**候选 2**。
- 组员编号、确认时间、确认原文：4 / 2026-10-28 / "选择2。进行下一步"。
- 选择理由与权衡：用"持续 ≥ 3 s"而不是"连续 2 帧"换取抗抖动能力；
  代价是纠偏触发比候选 1 晚约 1 s，重算间隔 10 s 也比候选 3 的 3 s 保守。
- 尚存限制：阈值 15 m / 3 s / 10 s 是在**无真实路网、无真实噪声样本**条件下由组员选定的参数，
  尚未经真实数据标定；第 3 次作业接入 3 号 MapMatcher 与真实定位后需复核，
  如偏差明显应新建记录关联本 ID 重新抉择。
- 正式入口与参数：`include/contracts/NavigationController.h` 第 ⑥ 节；
  `docs/navigation-contracts.md` 第 8 节；`tests/fixtures/location/README.md` 第 5 节。

#### 6. 清理与复验

- 保留的实现：无多组合试验代码，因此**无需清理**（这是未按 7.1 做试验的客观结果，不是遗漏）。
  契约头与测试中的 `ReferenceController` 脚手架是**契约测试的必要设施**，不是候选实现，保留。
- 删除项：无。
- 复验：`cmake --build` 退出码 0、warning 0；`ctest` 5/5 通过（含本策略对应的断言）。
- `project.md` 更新：2026-10-28 记录"导航状态事件契约、模拟样例与契约测试"；
  `ai_log.md` 记录：对话 8。已有提交：见上游分支 `codex/member-4/location-source` 的本次提交（文档内不固化自身提交哈希；位置源部分已由 1 号 PR #3 合入 `main`）；本分支重置为增量后以 **PR #4** 提交，已于 2026-10-28 19:29（UTC+8）**合入 `main`**（合并节点 `c0886c8`）。
- 完成状态：策略已确认并落地，标 **已确认**；因未做 2–3 种试验对比，
  按 7.3 不标"已完成"（"已完成"要求确认、清理、复验三项齐备且包含试验流程）。
  待第 3 次作业实现状态机并用真实/更完整的匹配结果复核后，再新建关联记录结案。

#### 补充（2026-12-02，组员 1 授权修改 3 号实现）：重算起点改为“沿当前有向边向前接入”

- 背景：真实湖北路网上把模拟车辆拖离路线并保持静止时，重算 5 次被“当前位置无法正向接入重算路线”拒绝（每次 10 s 冷却），约 54 个模拟秒才生效。临时诊断（未提交）：重算起点取匹配点最近的路网节点，静止车辆的匹配方向在双向道路两条有向边间翻转，新路线从车辆身后出发或需掉头时 `describeEntry()` 找不到向前接入方式（接入前缀为空）。AI 先误判为“后退 > 1 m”门槛，诊断后更正，未改该门槛。
- 组员 1 确认原文：“改重算起点”。
- 改动：`NavigationWorkflowLive.cpp` 新增 `forwardPlan()`：新路线 = 车辆当前匹配的有向边 + 从该边终点出发的 A*（`planFromNode()`，`NavigationRuntime.h`）；失败时回退原 `planOnSnapshot()`。偏离 > 15 m 持续 ≥ 3 s、重算间隔 10 s、在途不重复、反向有向边拒绝、后退 1 m 门槛、60 m 接入窗口均不变；不新选算法（A*、FMM 不变），按第 7 节“修复不触发”处理。
- 已知影响：若最短路需要掉头，新路线会先沿当前边到下一个节点再掉头（路网无转向限制，原规划同样如此）；继续沿原方向行驶而不掉头的车辆仍会被拒绝并在 10 s 后重试（与原规则一致）。
- 验证：新增 `rerouteStartsOnCurrentEdge`（车辆在双向平行路西行后停在刚越过的节点之后；旧起点规则下该用例失败于“当前位置无法正向接入重算路线”，新规则通过，3/3），已加入 `member3-live-fmm`；3 号既有连续导航用例全过（`p1-live-navigation-tests` 33/33）；真实湖北 `realDriveReroute`：拖离路线 4 个模拟秒后重算生效、0 次拒绝（原 54 s、5 次），两次运行一致。**需 3 号评审**（3 号为主责；4 号偏航策略阈值未动）。

#### 补充 2（2026-12-03，组员 1 反馈“当我使当前位置点偏离之后一直没有规划出新的路线”）：连续匹配的 UBODT 阈值

- 现象（新加坡 Toa Payoh）：地图上没有匹配车辆、偏离后不重算。实测原因：连续导航沿用批量匹配的 UBODT 阈值 2000 m，新加坡稠密路网上表为 975 MB、生成约 70 s；`fmm` 每个定位点都重新加载该表，单次 11.0 s（超过 1 Hz 定位间隔与 10 s 匹配超时），结果全部超时或因已有更新定位点而被丢弃，因此既无匹配位置也无偏航判定。
- 实测（同一新加坡临时路网，单次 `fmm`，5 点轨迹，匹配结果五档一致）：2000 m CSV 975 MB / 11.0 s / 1.6 GB；2000 m 二进制 839 MB / 6.8 s；1000 m 二进制 281 MB / 2.2 s；500 m CSV 86 MB / 0.94 s、二进制 74 MB / 0.58 s；300 m CSV 34 MB / 0.39 s、二进制 29 MB / 0.23 s。二进制需改写 3 号逐行校验 CSV 的资源封存，故保持 CSV。
- 改动：`prepareMatchingNetwork()`、`generateUbodt()`、`sealMatchingAssets()` 增加阈值参数（默认 2000 m，批量匹配与 3 号直接调用不变）；`LiveNavigationOptions::ubodtDeltaM = 300`（连续导航）。`SimulatedDrive` 在 2×/4× 时每真实秒只发 1 个定位点（时间戳间隔 = 倍速 × 1 s，上限 4 s，低于 5 s 断档阈值）。不改算法与公共契约；连续 1 Hz 定位点相距几十米，300 m 足够覆盖相邻点间的路网转移；瞬移（拖动）超过 300 m 路网距离时，含跳变的窗口可能暂时无匹配，直到旧点移出窗口。
- 验证：`realDriveReroute`（湖北徐东 + 新加坡 Toa Payoh，均不设 P1_FMM_*）：新加坡 UBODT 0.21 s、单点匹配 112 ms，武汉 28 ms / 22 ms；两地拖离路线 4 个模拟秒后重算、0 次拒绝、到达；`p1-live-navigation-tests` 33/33；根 CTest 30/30。**需 3 号评审**（批量匹配阈值未动）。

### 2026-11-01：三号算法来源与进程适配（DEC-20261101-3-open-source-01）

- 负责人：3；采用用户指定的成熟开源组件。确认原文：“本次无需重新进行大范围算法选型。”“如果仓库 W03 流程要求多方案选型，将本次请求视为选择其中的单方案工作路径，按规范记录选择及跳过多方案比较的原因，但不得跳过必要的正确性和集成验证。”状态为本次忽略多方案比较，功能独立验收已通过，Navit 对标待开展。
- A*：系统 Boost.Graph（BSL-1.0，Ubuntu 实际 1.83.0），以有向图保留道路方向/平行边。P0 允许零代价，未保证几何距离为代价下界，因此使用 h=0；最小代价与声明道路长度分开返回。路由数值域单边 ≤1e9 m、全图长度/代价各自总量 ≤1e12 m，P0 通用模型不收紧。
- HMM：固定 FMM `19ef34e1f57ff2f2484231aa0d01dfffea986ec1`，顶层 Apache-2.0，保留 fiboheap 等独立依赖许可。通过 Qt 工作任务调用已独立验证的外部 fmm CLI，避免把上游全局 CMake 及 GDAL/OpenMP/Serialization/H3 依赖带入导航工程；代价是每窗口启动进程和重载数据，后续以实测决定是否替换后端。外部 C++17、跳过 Python/SWIG、本地输出及 GDAL const 兼容补丁保留在外部源码。
- 适配边界：维持公共 RoutePlanner/MapMatcher 签名，配置只读、轨迹窗口有界，取消及旧结果在所属线程过滤。生产使用显式 WGS84↔米制投影、独立道路 ID 映射及同版本路网/UBODT；未提供既定路线几何时路线距离为空。
- 结果与交接：Ubuntu 独立五项 CTest 5/5，真实 HMM 三轨迹通过；详细输出与原始证据在仓库外，接口说明见 `src/algorithms/ASTAR_INTEGRATION.md`、`FMM_INTEGRATION.md`。合并前根 4/5 的 UI 失败保留为历史；通过 `ad4073d` 合入 `9cc04b1` 后，用户最新确认独立算法 5/5、根工程 7/7、失败 0，libbz2-dev、libosmium2-dev 已补齐；新结果不扩张为完整导航联调或 Navit 对标完成。真实数据/投影由二号协作，四五号负责导航和几何消费。没有其他候选实现需要清理；该决定不代表已完成多方案比较或 Navit 对标。AI 记录：A* 见对话 12，FMM/HMM 及独立验收见对话 13（原记录 ID 保留）。

### DEC-20261101-1-import-backend-01：标准 OSM 导入替换

- 日期：2026-11-01；组员 1 授权跨模块替换，影响 2 号导入、3/5 号数据消费与 1 号装配。基线 main/ca12fe6，已有未提交修改保留，无提交/推送。
- X01 确认原文：“方案 B：本组读取标准 OSM 数据（推荐）”。未取得经验证的 G1 样例，不声称对方交付；保留解析工厂作为后续适配入口。X07/G7 仍未确认，本次不替代完整 StorageAdapter/包协议。
- 格式范围确认：以 OSM 数据为主，PBF、OSM XML、gzip/bzip2 压缩格式。

| 候选组合 | 数据结构与执行方式 | 依赖/参数 | 适用性与代价 |
| --- | --- | --- | --- |
| A：libosmium＋SQLite | 流式 N/W/R 读取，ID B-tree、顺序引用表；Qt 工作线程，单事务临时库原子发布 | libosmium 2.20.0、protozero 1.7.1、Expat/zlib/bzip2、SQLite；8 MiB SQL cache，约 100ms 合并进度 | 推荐；原始拓扑保留，多格式直接读取，磁盘开销较大；不能直接作为算法路由图 |
| B：ReadOSM＋SQLite | C 回调写相同 ID 索引与有序引用；Qt 工作线程；压缩 XML 外部解压到临时文件 | ReadOSM、SQLite、解压依赖；单事务 | 推荐比较；接口简洁，但压缩数据多一道临时文件与错误处理 |
| C：libosmium＋内存快照 | 流式读入哈希 ID 索引和不可变值对象，以 PBF 保存；后台构建 | libosmium；需要显式内存预算及超限拒绝 | 小数据查询快；湖北规模内存峰值与重启索引成本风险高，与持久存储契约适配更多 |

- 推荐 A/B 进入同源数据试验；用户确认原文：“忽略：仅本次跳过方案对比规则，直接采用 A（libosmium＋SQLite 缓存）”。状态：**本次忽略**。仅跳过本次多方案试验及二次选择，未生成 B/C 代码，不补造对比值；下次关键算法选择恢复规则。Navit 对标不豁免。
- 正式路径：src/data/import/、include/contracts/ImportedDataset.h、ImportFactory/ImportTask/ImportPage、MainWindow 注册、根 CMake。新增测试与 CLI 均列于该模块目录及 tests/UiTests.cpp。运行验证通过后已删除旧 OsmxParser.cpp/.h、ImportLanding.cpp/.h；正式 CMake/src/tests 无旧类引用。
- 数据约定、构建步骤与限制见 docs/osm-import.md。导入缓存 schema1 私有，WGS84 度、有符号 OSM ID，消费者走公共只读契约；原始数据不代表路由/渲染数据已生成。
- 恢复前阶段记录：统一 Ubuntu 上完整构建 56/56 成功；首次 Qt/CMake imported target 作用域错误修复后配置通过。运行测试尚未取得结果：继续时 VM 关闭，使用 I 盘既有配置启动后黑屏，SSH banner timeout/connection reset。无正确性通过数和性能数值可报告。恢复后运行 CTest、湖北真实 PBF、重启读取与 Navit 测量，再清理旧文件并复验。
- Navit 关联：NAVIT-20261101-1-osm-import-01，已比较各自预处理成本，输出语义及后台负载限制明确，不计算性能排名。AI 日志关联：11。

- 恢复后验收：Debug/Release CTest 各 7/7，导入专项17/17、真实 Wayland UI12/12；湖北实际导入及 SQLite integrity_check=ok，重启恢复列表。清理后 Release 再验7/7，源码61文件宿主/来宾校验一致；新版已安装并更新快捷方式。功能子项完成，本次忽略仅指免多方案试验。实测、原始报告及限制见上述 Navit 报告；X07/完整存储 PAL、路由图与渲染转换仍未完成。

### DEC-20261101-4-planner-bridge-interface-01：规划计算对接接口（跨组接口选择）

- 日期：2026-11-01；组员 4。基线 `main`/`cb056d0`，分支 `codex/member-4/assignment2-integration`。
- 性质：AGENTS.md 第 3 节跨组接口选择（4 号 ↔ 3 号算法服务），非关键算法试验，不适用候选组合表。
- 背景：第二次作业 4 号任务为"对接真实计算和导航事件"；3 号真实 A*/HMM 尚未实现（X04/X05 待其确认）。
- 可用方案：A：等 3 号真实接口定型后再对接；B：契约先行——沿用第一次作业 `NavigationController.h`
  既定的 `RoutePlanner`/`MapMatcher` 抽象接口（异步 requestId、QueuedConnection 回流、取消语义均已写明，
  注释明示"第 2 次作业替换为 3 号真实实现，控制器侧无需改动"）作为对接缝，4 号本轮交付对接桥与桩；
  C：纯 Mock 不留接口。推荐 B。
- 用户确认原文：“B：契约先行（推荐）”。
- 落地：`src/navigation/AsyncPlannerBridge.{h,cpp}`（线程化对接桥，控制器线程 ⇄ 工作线程）、
  `src/navigation/StubRoutePlanner.{h,cpp}`（确定性桩：延迟/失败/取消语义可注入）、
  `src/navigation/RecordingController.h`（验证桩，非第 3 次状态机）、7 例集成测试与 `p1-planner-demo`。
  3 号交付后只需提供 `RoutePlanner` 实现，控制器/桥/测试零改动替换。
- 状态：**已确认**。注意：方案 B 不替 3 号选择算法本身（X04/X05 仍属 3 号），也不影响第 3 节其他接口。
- Navit 关联：NAVIT-20261101-4-planner-bridge-01（受阻未测）。AI 日志关联：对话 13。

### DEC-20261101-4-async-model-01：规划对接异步执行模型（本次忽略）

- 日期：2026-11-01；组员 4。同基线同分支。按第 7.1 节展示三个候选：

| 候选 | 执行方式 | 取舍 |
| --- | --- | --- |
| QThread+Worker | 桥内 QThread，请求 functor 队列投递、结果 QueuedConnection 回流 | 契约注释 ① 预设该模式；取消/生命周期语义清晰，测试可控（推荐） |
| QtConcurrent::run | 线程池执行，QFutureWatcher 回流 | 代码最少，但取消与迟到结果管理依赖框架，requestId 语义分散 |
| 单线程定时器分片 | 无后台线程，协作式分片 | 不满足真实算法的重计算场景，仅适合演示 |

- 正常流程需选 2–3 种试验对比；用户直接选定单方案，确认原文：“QThread+Worker（推荐）”。
  按第 7.1 记为 **本次忽略**：仅跳过本次多方案试验与二次选择，未生成其余候选代码，不补造对比值；
  下一个关键算法决策自动恢复规则。忽略不豁免 Navit 对标（见受阻报告）与正确性验证
  （7 例集成测试已实测，VM ctest 9/9、警告 0）。
- 正式路径：`AsyncPlannerBridge.{h,cpp}`（单方案去向）。清理范围：无（未产生未选方案代码）。
- 状态：本次忽略。AI 日志关联：对话 13。

### DEC-20261101-5-renderer-01：LinuxRenderer A/B 渲染组合

#### 1. 背景与约束

- 日期、组员和状态：2026-11-01（Asia/Shanghai）/ 5 / 试验中。
- 目标：完成第二次作业的瓦片、路线、标记、导航覆盖层与异步绘制，并用同一 MapScene 比较缓存底图和每次完整重绘。
- 基线：队友最新 `origin/main/cb056d0`；本地分支 `codex/member-5/linux-renderer` 上的未提交修改。
- 输入接口：用户选择 I1，使用显式 Mock 的 `MapScene` 和 `NavigationSnapshot`；2 号真实数据、3 号算法结果、4 号运行期导航和 G8/X08 均未接入。
- 参考源码：Navit `trunk/590b50a14731515307541b4f11ee51be9468e441` 的 `graphics.h`、`graphics.c`、`graphics/qt5/graphics_qt5.cpp`、`graphics/qt5/QNavitWidget.cpp`。参考文件为 GPL v2；本实现未复制源码。
- 环境限制：统一 Ubuntu/Qt 6.4.2 构建与 Wayland 验收未取得；Windows Qt 6.12 仅作开发冒烟，不能替代目标环境。

#### 2. 候选与组员选择

| 组合 | 算法、数据结构与执行方式 | 适用性与代价 | 是否入选 |
| --- | --- | --- | --- |
| A 缓存底图 | 按 zOrder 排序显示列表；QImage 合成瓦片底图并按缓存键复用；每次绘制路线、标记、导航层；QThreadPool 后台渲染 | 导航变化而不换底图时减少瓦片重绘；需维护缓存键和失效 | 是 |
| B 完整重绘 | 每次后台任务重画全部瓦片、路线、标记和导航层 | 实现简单、正确性基线清楚；底图静态时仍有重复成本 | 是 |
| C 仅瓦片缓存，UI 线程即时叠加 | 瓦片缓存，路线与标记每帧在 GUI 线程绘制 | 架构更轻，但复杂路线可能阻塞 UI，和本次非阻塞目标冲突 | 否 |
| 忽略：仅本次跳过方案对比规则 | 不进行 A/B 对比，选单一路径 | 不满足用户已选 A+B 的比较要求 | 否 |

组员最初选择：“接口1，算法A+B”。随后明确要求“给我去掉这个比较我要的是符合需求的东西不需要什么测试”。因此 A+B 用户界面比较撤回，正式地图页只保留 A 缓存底图的一条流程；B 仅作为开发期正确性对照，不构建基准入口。

#### 3. 实现与试验方法

- 新增路径：`src/pal/linux/renderer/`、`src/ui/map/MapPage.*`、`tests/UiTests.cpp` 中的地图首帧检查；根 CMake 与 MainWindow 仅做装配修改。
- 输入：`mock-campus-v1`，1024×640，8 张 256×320 瓦片，1 条路线，3 个标记；基准额外把路线扩展到 1024 点。
- 基准：预热 5 次，A/B 各执行 50 次；进程内 `QElapsedTimer`；排序后取 P50/P95；Linux 额外记录 `/proc/self/status` 的 VmHWM。
- Linux 计划：Release、`-j1`、Qt 6.4.2、GCC 13.3.0、同一 VM；记录 Wayland/图形后端和后台负载。
- Navit 比较：本轮未建立 Navit 等价地图场景与交互输入，不计算本组/Navit 耗时差。

#### 4. 当前结果

| 组合 | 正确性 | Windows 预检中位/P95 µs | 缓存命中 | Linux 指标 |
| --- | --- | ---: | ---: | --- |
| A 缓存底图 | 渲染测试通过；连续请求只发布最新帧 | 9263 / 9691 | 50/50 | 未测 |
| B 完整重绘 | 渲染测试通过；A/B 相同输入图像一致 | 9550 / 9983 | 0/50 | 未测 |

Windows Qt 6.12 Release 预检中 A 相对 B 的中位耗时低约 3.0%，P95 低约 2.9%。样本和场景很小，且不是统一 Linux 环境，不能据此宣布性能优势。原始数据见 `docs/benchmarks/navit/NAVIT-20261101-5-renderer-01/evidence/windows-qt612-smoke.json`。

#### 5. 最终确认

- 组员已明确不需要比较。正式路径固定为 A 缓存底图。
- A/B 切换入口已从 MapPage 移除，普通构建不生成基准程序。
- B 完整重绘代码暂留作开发期正确性对照，不显示且不参与正常流程；为遵循用户不删除代码的要求，本轮不删除该实现。

#### 6. 清理与复验

- 用户入口、CMake 普通构建和文档演示只保留 A 缓存底图。
- 自动化测试仍验证两条渲染函数输出一致，属于代码回归，不要求用户操作或比较。
- 后续统一 Ubuntu 复验只运行正常地图页和根 CTest，不要求运行性能基准。

### INT-20261103-1-team-merge-01：第二次作业团队装配

- 负责人/日期：1 / 2026-11-03。用户授权原文：“进行整合与合并，并将最后的项目上传github。”
- 基线：main/e3fb6a6，合并来源 origin/feature/member3-open-source-integration/c7ee852；开始时已有合并状态及2号解包/适配改动，均保留，未abort/reset覆盖。4号真实规划桥、5号渲染已在main；2号交付压缩包保留，源码另进入正式src目录。
- 方案范围：沿用已确认的标准 OSM libosmium＋SQLite（DEC-20261101-1-import-backend-01）、3号 Boost A*/FMM（DEC-20261101-3-open-source-01）、4号契约/QThread工作线程及5号缓存渲染。加入OSMX格式分发与目录合并、共享导入页目标、公开工厂元数据装配；没有重选关键算法，不新启候选比较。X07/G7、G6等未确认接口未替代。
- 合并取舍：保留双方project/AI记录，3号两条顺延至15/16，原记录ID保留；引用同步。保留原PBF/OSM/压缩XML导入和SQLite数据集，不以OSMX覆盖；两种目录/格式并列显示，只有OSMX可重新装载到OsmxStore。默认装配真实A*桥及FMM调用层，但不声称完整生产业务已连通。
- 验证：独立干净Release目录完整构建141/141；根CTest两次17/17，Wayland UI13/13、OSMX页面4/4；关闭测试的默认构建与启动通过，恢复ON；122源码指纹0差异，安装及快捷方式更新完成。旧目录两次并行构建已停止，最终证据仅使用独立目录；MapScene已有warning1条保留。OSMX真实样例跳过1项、真实FMM官方样例未注册，完整导航/算法页/监控仍未完成。
- 保留/清理：保留2/3/4/5号交付代码、标准导入、历史交付包和独立模块用例，无未选候选源码清理需求；未删除其他成员文件。完整清单及Linux日志见docs/verification/assignment2-team，说明见docs/assignment-2-team-integration.md。
- Navit：NAVIT-20261103-1-team-integration-01，完整业务性能未测，无新的比较数值或倍数。AI日志17。状态：装配与共同回归已完成；完整第二次作业进行中。

### DEC-20261111-1-osm-feature-import-01：标准 OSM 要素导入（POI / 道路 / 面）

- 负责人/日期：1（用户在对话中确认编号“1 号”）/ 2026-11-11。跨模块修改，主责 2 号，影响 3 号（`roads()`）、5 号（面/道路几何）。基线：分支 `claude/nice-brahmagupta-rrnz67` @ `562119e`，工作区干净。关联旧记录 `DEC-20261101-1-import-backend-01`（libosmium＋SQLite 原始缓存），本记录取代其缓存内容设计，解析库选择不变。
- 用户请求原文：“使用开源代码 libosmium替换现在项目中的数据导入模块，使项目能解析osm数据中的POI、道路数据和面数据，POI数据不显示在地图上。”
- 范围确认原文（AI 提供三个选项后用户所选）：“重写 OSM 导入，保留 OSMX (Recommended)”。未入选选项：同时移除 OSMX 导入入口；只增量补 POI 与面组装。
- 与第 7 节的关系：方案由用户直接指定（libosmium），AI 未提供 2–3 种候选组合，用户也**没有**选择“忽略：仅本次跳过方案对比规则”。因此不标“本次忽略”，如实记为“用户指定单方案、未对比”。受影响的关键算法点：multipolygon 组面由手写端点拼接改为 `osmium::area::Assembler`；区域道路选取由全表节点扫描改为道路外包矩形的普通 B-tree 索引 + 逐点判定（未引入 R-tree 等新空间索引）。若需按第 7 节补做对比，请用户明确。
- 正式方案：两遍读取（关系预扫 → 全量）；`NodeLocationsForWays` + `SparseFileArray`/`SparseMemArray` 提供节点坐标；`MultipolygonManager<Assembler>` 组面；要素规则集中在 `src/data/import/FeatureRules.h`；SQLite schema 2 单事务、原子发布。POI 不进入地图绘制路径。
- 新增/修改文件：新增 `src/data/import/FeatureRules.h`；修改 `OsmImportParser.cpp`、`ImportedDataset.cpp`、`ImportedRoads.cpp`、`MapGeometry.cpp`、`MapAreas.cpp`、`Sqlite.h`、`tools/ImportCli.cpp`、`tests/ImportTests.cpp`、`include/contracts/ImportedDataset.h`、`src/app/ImportTypes.h`、`src/app/ImportPage.{h,cpp}`、`tests/TilePyramidTests.cpp`。无未选候选代码，无清理项；`MapAreas.cpp` 的手写拼接仅保留给 OSMX。
- 验证：云端容器 Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 / CMake 3.28.3 / libosmium 2.20.0，Release。修改前根 CTest 19/19，修改后 19/19；导入专项 19 用例通过。**非统一虚拟机**；统一环境复验、真实 PBF 与性能未测，不提供性能结论。
- Navit：`NAVIT-20261111-1-osm-feature-import-01`，受阻未测。AI 日志：18。状态：功能实现完成、目标环境待复验；方案对比是否补做待用户确认。

### DEC-20261111-1-area-labels-01：地图面名称标注与分级显示

#### 1. 背景与约束

- 2026-11-11，组员 1（本对话确认“我是组员1”）。状态：**已完成**（确认、清理、复验均完成；Navit 渲染对标受阻待补）。
- 目标：在地图面图层（水域/绿地/土地利用/建筑）上显示名称，随 XYZ 0–18 级金字塔分级出现；名称必须落在面内，跨瓦片时不能被截断或错位，不阻塞 UI。
- 基线：`/home/abt/navigation` 不是 Git 工作区，无提交哈希；改动前根 CTest 19/19。已有决策：金字塔为 1 号集成的方案 C（project.md），导入沿用 `DEC-20261111-1-osm-feature-import-01`。面名称已经在数据契约 `MapArea::name`（`name:zh` 优先）中提供，2 号的契约不需要改。影响：5 号的渲染（瓦片绘制顺序与样式）。不涉及跨组接口。
- 环境：统一基线版本（Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.3.0 / CMake 3.28.3），Release，8 vCPU / 9.7 GiB 虚拟机。

#### 2. 全部候选与第一次选择

| 组合 | 内容 | 预期利弊（非实测） | 是否入选 |
| --- | --- | --- | --- |
| A 瓦片内烘焙 | 共用：建索引时用 polylabel 求面内最远点（clearance），出现层级 = max(种类最小层级, clearance≥10 px 的首个层级)，建筑另设下限 16 级；点 R-tree。A：生成瓦片时查瓦片外扩 2 个最大名称宽度的范围，锚点吸附到该级全局像素网格，严格避让后写入 PNG | 运行时零额外开销；严格规则保证跨瓦片一致，但比贪心少显示一些名称；父级占位瓦片里的文字会被放大 | 入选（AI 推荐） |
| B 帧级屏幕叠加 | 共用部分同 A；瓦片只画几何，每次合成帧时按当前层级查视野内的锚点，在屏幕范围贪心避让后叠加；保留的底图不含文字 | 无接缝、无重复，文字清晰；每帧多一次查询和绘制 | 入选（AI 推荐） |
| C 预计算全局分级 | 建索引时按每级网格全局去重，算出可见层级区间后烘焙 | 各级一致，但建索引更慢、规则更复杂 | 未入选 |
| 忽略 | 仅本次跳过对比 | — | 未选 |

- 选择原文（AskUserQuestion 回答）：`A 瓦片内烘焙（推荐）,B 帧级屏幕叠加（推荐）`。确认人：组员 1，2026-11-11。

#### 3. 实现范围与实测方法

- 共用：`src/ui/map/AreaLabels.{h,cpp}`（标注点、层级、索引表 `area_labels`/`label_bounds`、两种避让、绘制）；`MapColors` 新增 `waterLabel`、`labelHalo`；索引命名空间升级为 `xyz-v3-labels1`。
- A 专属：`TilePyramid.cpp` 中 `generate()` 的 Baked 分支；栅格样式 `raster-style4-labels`。
- B 专属：`TilePyramid.cpp` 中 `frame()` 合成后的 Overlay 分支；`PyramidStats::labels`（仅 B 填写）；栅格样式 `raster-style4-plain`。
- 试验开关：`AreaLabelMode`、`areaLabelModeFromEnvironment()`（`P1_AREA_LABEL_MODE`）、`MapView.cpp` 构造参数。
- 试验程序：`tests/AreaLabelBench.cpp`，CMake 目标 `p1-area-label-bench`，不进 CTest。
- 测试：`tests/TilePyramidTests.cpp` 新增 4 个用例（面内锚点、层级规则、严格避让与窗口无关、A/B 分级与跨瓦片接缝）。
- 数据、方法与原始数据：见 `NAVIT-20261111-1-area-labels-01`。

#### 4. 实测指标与契合度

| 组合 | 正确性 | 热帧中位（名称密集 z13/z15） | 冷帧中位 | 峰值 RSS | 显示名称数（武汉 z13 / 东湖 z13） |
| --- | --- | --- | --- | --- | --- |
| A | 12/12 金字塔用例；根 CTest 19/19；接缝用例通过 | 3.8–4.8 ms | 与 B 相差 ≤ ±9%（瓦片生成主导） | 208.1 MiB | 24 / 29 |
| B | 同上 | 63.0–85.2 ms | 同左 | 190.1 MiB | 34 / 42 |

| 组合 | 回归 | 必需改动 | 线程/资源 | 契合度 |
| --- | --- | --- | --- | --- |
| A | 19/19 | 只在瓦片生成内部改动；缓存按样式隔离 | 在已有的单线程金字塔工作线程上运行 | 高：沿用“瓦片可缓存、路线实时叠加”的设计 |
| B | 19/19 | 合成路径多一次 SQLite 查询，并要保持底图不含文字 | 同一工作线程；每次请求两次合成都要重新避让 | 中：每帧开销随名称密度上升，拖动结束后的刷新变慢 |

- 两者共有的限制：只有一个锚点，超大面（如丹江口水库）在高层级视野内可能看不到名称；既有道路名按瓦片绘制、没有避让，会与面名称重叠；几何层瓦片接缝处可见细线（改动前就存在）。
- 共用的标注点提取让湖北索引构建增加约 1.6 s（17,751 个名称）。
- AI 推荐：**A**。热帧开销低一个数量级，与缓存金字塔一致；B 的名称数量优势可以以后通过放宽 A 的严格规则来部分弥补。
- Navit：0.5.7 具备面名称能力；渲染耗时受阻未测，见报告。
- 展示日期：2026-11-11。

#### 5. 最终确认

- 选定：**A 瓦片内烘焙**。组员 1，2026-11-11，选择原文（AskUserQuestion 回答）：`A 瓦片内烘焙（推荐）`。
- 理由（依据实测）：热帧开销比 B 低一个数量级，与可缓存的金字塔设计一致；正确性要求都满足。代价是名称数比 B 少 20–40%。
- 正式入口：`TilePyramid` 生成瓦片时调用 `queryAreaLabels` → `placeAreaLabels`（严格）→ `paintAreaLabels`；样式 `raster-style4-labels`，索引 `xyz-v3-labels1`。

#### 6. 清理与复验

- 保留：`src/ui/map/AreaLabels.{h,cpp}`（去掉 Greedy 与模式参数）、`TilePyramid` 的烘焙路径、`MapColors` 新增颜色、4 个新测试（接缝用例改为单模式）。
- 删除：`AreaLabelMode` 枚举与 `areaLabelModeFromEnvironment()`（`P1_AREA_LABEL_MODE`）、`TilePyramid` 构造参数与成员、`TileBackend::labelMode`、`frame()` 中的 Overlay 分支、`raster-style4-plain` 键、`PyramidStats::labels`、`LabelCollision`（含 Greedy 分支）、`MapView.cpp` 构造参数、`tests/AreaLabelBench.cpp` 与 CMake 目标 `p1-area-label-bench`。基准源码作为方法存档放到报告目录 `evidence/AreaLabelBench.cpp.txt`，当前代码已无法编译它，不再参与构建。
- 归属核对：只改动了本轮新增的代码和 1 号整合的 `TilePyramid`/`MapView`/`Theme`；没有改动其他成员的文件。
- 残留检查：`grep` 在 `src`/`tests`/`CMakeLists.txt` 中查 `Overlay|Greedy|LabelCollision|AreaLabelMode|P1_AREA_LABEL_MODE|area-label-bench|raster-style4-plain`，只剩渲染器原有的 `drawNavigationOverlay` 等无关命中。
- 复验：重新构建无错误、无警告；根 CTest 19/19；金字塔 11/11；offscreen 启动检查通过（运行 5 s 后才被 timeout 结束）。用临时目标在同一湖北数据上重测 A（n=5 冷 / 10 热），名称数与试验完全一致；热帧中位相差 ≤ 1.5 ms（丹江口 z9 为 +2.9 ms），峰值 RSS 239.4 MiB（试验时 208.1 MiB，差异未定位，如实记录）。临时目标测完已从 CMakeLists 删除，数据为 `evidence/bench-postclean.csv`。
- 当前项目只保留选定的 A 实现。project.md 已更新；AI 日志 19。仓库不是 Git 工作区，无提交。

#### 7. 后续修正（沿用方案 A，不新开试验）

- 2026-11-11，组员 1 原文：`现在有一个问题，特别是道路的名称显示时会有相同名字重叠在一起的现象，修正，使距离近的相同道路名称合为一个`。
- 判断：这是对已确认方案 A 的缺陷修正，沿用同一种“建索引时取标注点 + 瓦片内严格避让”的机制，算法选择不变，因此按第 7.1 节不新开多方案试验。
- 改动：道路名并入 `map_labels`（每段道路一半长度处的标注点，长度作优先级，≥15 级）；严格规则新增“同名且标注点相距 < 256 px 时，优先级低者不显示”；查询外扩改为 83 + max(166, 256) = 339 px，保证跨瓦片仍一致；删除原逐瓦片道路名绘制。缓存升级为 `xyz-v4-labels2` / `raster-style5-labels`。
- 复验：金字塔 13/13、根 CTest 19/19；湖北实测见 `NAVIT-20261111-1-area-labels-01` 第“道路名修正”节。

### DEC-20261111-1-edge-loading-01：地图拖动/缩放时的边缘加载

#### 1. 背景与约束

- 2026-11-11，组员 1（同一对话已确认编号）。状态：**已完成**（确认、清理、复验均完成；Navit 对标受阻待补）。
- 问题原文：`现在滑动地图、缩放地图时会存在边缘未加载而导致的空白瓦片现象，修复这个现象。`
- 原因：`MapView` 停顿 180 ms 后只按可见范围请求；`TilePyramid::frame()` 只在全部缺失瓦片生成后才发布第二帧；除 8–10 级预生成外，缩小时没有粗略底图。
- 基线：非 Git 工作区；当时根 CTest 19/19；关联旧决策为金字塔方案 C（project.md）和 `DEC-20261111-1-area-labels-01`（瓦片内名称）。不涉及跨组接口。

#### 2. 全部候选与第一次选择

| 组合 | 内容 | 预期利弊（非实测） | 是否入选 |
| --- | --- | --- | --- |
| A 外扩帧+渐进+粗底图 | 帧四周各外扩 256 px；缺失瓦片先生成 z-2 粗略瓦片；中心优先生成，每 100 ms 发布 | 拖动中的空白最少；每帧处理的瓦片更多 | 入选（AI 推荐） |
| B 后台预取环+渐进 | 帧与视野同大；完成后预取当前级外一圈、z-1 全视野、z+1 中心；请求延迟 180→60 ms；同样渐进发布 | 下一帧多半命中缓存；拖动中的边缘仍会短暂空白 | 入选（AI 推荐） |
| C 仅外扩帧 | 只外扩请求范围 | 改动最小；缩小和大量未生成时仍空白 | 未入选 |
| 忽略 | 仅本次跳过对比 | — | 未选 |

- 选择原文：`A 外扩帧+渐进+粗底图（推荐）,B 后台预取环+渐进（推荐）`。确认人：组员 1，2026-11-11。

#### 3. 实现范围与实测方法

- 共用：`frame()` 中心优先生成、每 100 ms 渐进发布、最终帧 `complete`；`PyramidStats::blank`；`frameReady` 的 view 改为图像实际覆盖范围；`MapView` 的 `tilesComplete` 属性；测试改为等待完成帧。
- A 专属：外扩 256 px；z-2 粗略瓦片。
- B 专属：预取一圈 / z-1 / z+1；请求延迟 60 ms。
- 试验开关：`EdgeStrategy`、`edgeStrategyFromEnvironment()`（`P1_EDGE_STRATEGY`）、`requestDelayMs()`、构造参数，以及测试 `panEdgesAreCovered` 的数据行。
- 试验程序：临时 CMake 目标 `p1-edge-bench`（源码在 scratch 目录，存档为报告 `evidence/EdgeBench.cpp.txt`），测完即删除。
- 方法与数据：见 `NAVIT-20261111-1-edge-loading-01`。

#### 4. 实测指标与契合度

| 组合 | 正确性 | 平移空白消失中位 | 缩小首帧空白 / 空白消失中位 | 完成中位（平移 / 缩小） | 峰值 RSS |
| --- | --- | --- | --- | --- | --- |
| A | 金字塔 15/15（含两种策略）、根 CTest 19/19、业务测试在两种策略下均通过 | 19–21 ms | 0% / 51 ms（z13）；11% / 387 ms（z15） | 132–244 ms / 1.5–2.3 s | 253.1 MiB |
| B | 同上 | 5–7 ms | 70% / 853 ms（z13）；73% / 524 ms（z15） | 6–9 ms / 0.5–0.9 s | 234.4 MiB |

- 契合度：两者都只改动 `TilePyramid` 内部与一个画布属性，契合度高。A 让 `frameReady` 的图像大于请求范围，MapView 的重投影原本就支持，不需要改动。B 改变了请求延迟，与 design.md 的“约 180 ms”不一致。
- AI 推荐：**A**。用户反馈的问题是“可见空白”，A 在平移和缩小时首帧空白都最少；完成更慢属于后台成本，画面仍逐步变清晰。
- Navit：受阻未测，见报告。

#### 5. 最终确认

- 选定：**A 外扩帧+渐进+粗底图**。组员 1，2026-11-11，原文：`A 外扩帧+渐进+粗底图（推荐）`。
- 理由：空白最少（实测）；代价是更多瓦片生成与约 19 MiB 的额外峰值内存。

#### 6. 清理与复验

- 删除：`EdgeStrategy`、`edgeStrategyFromEnvironment()`、`P1_EDGE_STRATEGY`、`requestDelayMs()`、`TilePyramid` 的构造参数与 `edges_`、`frame()` 的 Prefetch 分支、`MapView` 的策略参数（请求延迟恢复为常量 180 ms）、测试的 prefetch 数据行与等待；临时目标 `p1-edge-bench` 已从 CMakeLists 移除。
- 保留：外扩、粗底图、渐进发布、`blank`/`complete`、`tilesComplete`、`panEdgesAreCovered`（单策略）。
- 残留检查：`grep EdgeStrategy|Prefetch|prefetch|P1_EDGE_STRATEGY|requestDelayMs` 只剩 OSMX 中无关的 `edges_`。
- 复验：构建无警告；根 CTest 19/19；金字塔 14/14；同数据重测 A，结果与试验一致（见报告“清理后复测”）。
- 当前项目只保留 A。AI 日志 20；未提交（非 Git 工作区）。

### DEC-20261111-1-route-mode-01：路线模式（一般模式 / 行车模式）

- 负责人/日期：1（同一对话已确认编号）/ 2026-11-11。跨模块：路径规划主责 3，导航 4；本次只在 `NavigationWorkflow` 中过滤 A* 输入图的边，不改 A* 算法与公共契约。
- 用户原文：`为体现对标navit，在菜单中再次新增一个选项：一般模式/行车模式，一般模式就是现在这种模式，行车模式就是在路线规划时不将人行道等道路划入计算内，参考navit的道路选择。`
- 与第 7 节的关系：方案由用户直接指定（按 Navit 的道路选择硬性排除），AI 没有提供 2–3 种候选组合（例如用代价惩罚代替排除、基于速度剖面的时间最短等），用户也没有选择“忽略”。因此不标“本次忽略”，如实记为“用户指定单方案、未对比”；是否补做对比待用户确认。
- 正式方案：`src/app/RoutingProfile.{h,cpp}` 的 `carAllowed()`，规则逐项对照 Navit 0.5.7 `navit.xml` car 配置与 `maptool/osm.c`（对照表见 `NAVIT-20261111-1-route-mode-01`）。`NavigationWorkflow::drivingGraph()` 生成同 ID 的行车子图；行车模式吸附到 500 m 内可驶出/驶入的节点。地图菜单“路线模式”默认一般；已有起终点时，切换会立即重新规划。轨迹匹配仍使用全网。
- 未实现的 Navit 能力：速度剖面与时间最短、`route_depth`、through-traffic 限制、`access=no` 被 specific yes 覆盖的情况（导入层已将其设为不可规划）、`highway=road`。
- 验证：`drivingModeExcludesNonCarRoads`（一般模式走 96 m 人行道，行车模式绕行 318 m；逐类断言 carAllowed；人行道中点吸附到车行道节点）、`routeModeMenu`（默认一般、互斥、切换后重新规划）。根 CTest 19/19。湖北实测见报告。
- 新增/修改文件：新增 `src/app/RoutingProfile.{h,cpp}`；修改 `src/app/NavigationWorkflow.{h,cpp}`、`src/ui/map/MapView.cpp`、`CMakeLists.txt`、`tests/BusinessTests.cpp`。没有未选候选代码。
- 补做对比确认：2026-11-11 组员 1 在被问到是否按第 7 节补做多方案对比时回复原文 `不用，就这样`，确认维持单方案、不补做对比。
- 状态：功能完成，目标环境自动化测试通过；方案已确认；Navit 规划耗时对比受阻；需提示 3、4 号评审。

### DEC-20261111-1-poi-index-01：兴趣点名称索引与“离起点最近 20 个”

#### 1. 背景与约束

- 2026-11-11，组员 1（同一对话已确认编号）。状态：**已完成**（确认、清理、复验均完成；Navit 对标受阻待补）。跨模块：POI 数据与导入缓存主责 2 号。
- 用户原文：`如果没有索引就对兴趣点建立索引，在地图视图的右上角添加一个小的搜索按钮，……若符合条件的兴趣点超过20个就筛选离起点最近的20个点展示。……`（完整原文见 ai_log 对话 23）
- 现状：`pois` 表只有 `(lat,lon)` 与 category 两个 B 树索引；`findPois()` 用 `instr` 全表扫描、按行号排序。湖北有 36,875 个 POI（18,669 个有名称）。空间/名称索引属第 7 节列明的关键算法。
- 不涉及跨组接口；不修改 `ImportedDataset` 契约。

#### 2. 全部候选与第一次选择

| 组合 | 内容 | 预期利弊（非实测） | 是否入选 |
| --- | --- | --- | --- |
| A FTS5 trigram + 距离排序 | 首次搜索时在缓存中建外部内容 FTS5 trigram 表；不足 3 字的查询退回扫描；C++ 中按距离取前 20 | 标准 SQLite，索引持久；短查询不走索引 | 入选（AI 推荐） |
| B 内存单字倒排 + 距离排序 | 首次搜索时把有名称的 POI 读入内存，建“字符 → POI”倒排；查询取最稀有字符的列表，再用 contains 校验；按距离取前 20 | 任意长度的中文都走索引；不落盘，每次启动重建 | 入选（AI 推荐） |
| C R 树由近及远扩圈 | 在缓存中给 POI 坐标建 R 树，从 1 km 开始每次半径翻倍，圈内凑够 20 个就停 | 结果在附近时快；稀有或不存在的名称会扩到全省 | 入选 |
| 忽略 | 仅本次跳过 | — | 未选 |

- 选择原文：`A FTS5 三元组+距离排序（推荐）,B 内存单字倒排+距离排序（推荐）,C R 树由近及远扩圈`。确认人：组员 1，2026-11-11。

#### 3. 实现范围与实测方法

- 共用：`src/data/import/PoiSearch.{h,cpp}`（接口、距离、`finish` 取前 N 并读整行、全表扫描参考实现）、`PoiSearchCommon.h`；界面层全部共用（右上角搜索按钮、顶部居中搜索栏、编号点、信息框、“到这去”、吸附虚线）。
- A：`PoiSearchFts.cpp`，表 `poi_fts`。B：`PoiSearchMemory.cpp`。C：`PoiSearchRtree.cpp`，表 `poi_rtree`。
- 试验开关：`PoiIndexKind`、`poiIndexKindFromEnvironment()`（`P1_POI_INDEX`）、`poiIndexKindName()`、`tableExists()`（仅 A/C 使用）、`MapView` 的 `poiIndex_`、测试的三行数据。
- 试验程序：临时目标 `p1-poi-bench`（存档为 `evidence/PoiBench.cpp.txt`），测完即删除。
- 方法与数据：见 `NAVIT-20261111-1-poi-index-01`。

#### 4. 实测指标与契合度

| 组合 | 正确性 | 1–2 字查询中位 | ≥3 字查询中位 | 无匹配 | 建索引 | 磁盘 | 峰值 RSS |
| --- | --- | --- | --- | --- | --- | --- | --- |
| A | 与扫描一致 12/12；单元 3 行之一通过 | 5.0–5.4 ms | 0.33–0.45 ms | 0.16 ms | 658 ms | +0.95 MiB | 16.2 MiB |
| B | 同上 | 0.17–0.31 ms | 0.20–0.29 ms | 0.003 ms | 14 ms（每次启动） | 0 | 16.6 MiB |
| C | 同上 | 3.4–9.3 ms | 5.7–18.6 ms | 49 ms | 671 ms | +0.98 MiB | 14.3 MiB |

- 契合度：B 不改 2 号的缓存文件，契合度最高；A/C 会向导入缓存追加表，需要写权限，并影响缓存的不可变假设。
- AI 推荐：**B**。所有查询最快，不改缓存；内存只占名称与坐标（湖北约 1.9 万条）。

#### 5. 最终确认

- 选定：**B 内存单字倒排**。组员 1，2026-11-11，原文：`B 内存单字倒排（推荐）`。

#### 6. 清理与复验

- 删除：`PoiSearchFts.cpp`、`PoiSearchRtree.cpp`、`PoiIndexKind` 及环境开关和名称函数、`tableExists()`、`searchNearestPois` 的 kind 参数、`MapView::poiIndex_`、测试数据行；临时目标已从 CMake 移除。被测缓存副本在 scratch 目录，没有写入用户的导入缓存。
- 保留：`PoiSearch.{h,cpp}`、`PoiSearchCommon.h`、`PoiSearchMemory.cpp`、单元测试 `poiIndexMatchesFullScan`、业务测试 `poiSearchGoHere`。
- 残留检查：`grep PoiIndexKind|P1_POI_INDEX|searchFts|searchRtree|poi_fts|poi_rtree|tableExists` 无命中。
- 复验：构建无警告；根 CTest 19/19；同数据复测 B 与试验一致（报告“清理后复测”）。
- 当前项目只保留 B。AI 日志 23；未提交（非 Git 工作区）。

### DEC-20261111-1-poi-dedup-01：导入后同名临近 POI 合并

- 负责人/日期：1 / 2026-11-11。跨模块：导入与缓存主责 2 号。
- 用户原文：`现在出现了一个问题，就是同一个POI显示了4次，在数据导入模块后新增一个检查机制，对于POI，如果名称相同且距离太近就视为一个点。……`（附截图：康魅路停车场显示 4 次）
- 与第 7 节的关系：合并规则（同名 + 距离近即视为一点）由用户直接给出，AI 只确定阈值与实现细节（100 m、按 id 贪心、每簇保留最小 id、无名不合并、网格分桶），没有提供多种候选组合，用户也没有选择“忽略”。因此记为“用户指定单方案、未对比”，与 `DEC-20261111-1-route-mode-01` 的处理一致。
- 实现：`src/data/import/PoiDedup.{h,cpp}`；在导入事务内建索引之前执行；旧缓存在搜索时于内存中套用。阈值常量 `kPoiDuplicateMeters=100`。
- 已知取舍：链式点（A–B 80 m、B–C 80 m、A–C 160 m）会保留 A、C；100 m 内的同名连锁店（如马路两侧的同名加油站）也会被合并为一个。
- 验证：`poiDuplicatesMerged`；根 CTest 19/19；湖北合并 3,023 个，康魅路停车场 4 → 1。Navit：maptool 是否做同类合并未在所装版本核实，记录在 `NAVIT-20261111-1-poi-index-01`。

### DEC-20261111-1-long-route-01：远距离路线规划的路网加载（本次忽略）

- 负责人/日期：1 / 2026-11-11。跨模块：`ImportedDataset` 接口主责 2，规划主责 3、4。
- 触发：用户发来截图（武汉武昌 → 黄州商场，直线 53.5 km），状态显示“工作区域无效或过大，请选择半径 0.2–10 km 的区域”。原因：全量区域路网受 `roads()` 的 0.3°×0.5° 与 `buildNetwork` 的 25 万节点限制。
- 展示的候选：A 仿 Navit `route_depth` 分级加载（推荐）；B 放宽区域与节点上限、仍在全量路网上跑 A*（推荐）；C 全省主干网常驻内存 + 两端拼接；忽略。
- 选择过程（原文）：第一次只选了 `A 仉 Navit 分级加载（推荐）`；AI 说明通常需要 2–3 种后再次询问，组员 1 选择 `忽略对比，只做 A`。忽略范围仅限本次决策；下一个关键算法决策恢复正常流程。
- 单方案：全量路网超限，或按 2/4/8 km 扩大后仍不连通时，加载分级路网：两端 3 km 全部道路；两端 15 km 内 motorway…tertiary；外框按距离 25%（≥ 5 km）外扩，其中 motorway/trunk/primary，超过 100 km 时只保留 motorway/trunk。分级路网上限为 100 万节点 / 200 万引用 / 40 万条路；全量路网上限不变。A*、吸附与行车模式不变。
- 新增/修改：`ImportedDataset::roadsLayered()` 与 `RoadLayer`（契约新增，`roads()` 行为不变，内部共用 `load()`）；`NavigationWorkflow::buildNetwork` 新增上限参数（默认值不变）；`plan()` 中的分级回退与状态说明；测试 `longRouteUsesTieredNetwork`。
- 验证：根 CTest 19/19。湖北 8 个终点（53–406 km）× 两种模式 16/16 成功，0.33–0.74 s，峰值 RSS 280.7 MiB；质量对照见 `NAVIT-20261111-1-long-route-01`（与全量相比，长度比中位 1.0004，最大 2.33）。
- 状态：本次忽略，单方案已实现；Navit 同起终点对比受阻；需 2、3、4 号评审。


### DEC-20261126-4-state-machine-01：导航状态机实现与第 3 次补定阈值

- 负责人/日期：4 / 2026-11-26，第 3 次作业。
- 背景：`NavigationController.h` 第 ⑤ 节转换表与第 ⑥ 节偏航/重算策略（`DEC-20261028-4-offroute-reroute-01` 候选 2）已在第 1 次作业定案，第 3 次按表编码；契约同时标注三项"尚未确定"参数由第 3 次确定，本记录即其决策。
- 实现边界（project.md 交接边界）：3 号 MapMatcher 给出偏离量/沿路线距离（米，契约第 ⑦ 节），4 号状态机只做阈值判定、去重与状态推进，不自行计算偏离量。
- 新增/修改：`src/navigation/NavigationStateMachine.{h,cpp}`（五态转换、requestId 单调生成、陈旧结果丢弃、stop 静默、重算去重 10s/在途单请求、引导推进、到达/回归）、`src/navigation/OffRouteDetector.h`（偏航去抖状态机）、`src/pal/linux/location/GeoClue2LocationSource.{h,cpp}`（GeoClue2 真实定位源，Qt6::DBus 不可用自动跳过）、测试 `NavigationStateMachineTests`（30 例逐条覆盖转换表）、演示 `NavigationStateDemo`（后台规划→引导推进→偏航重算→回归→到达→stop 零回调）。
- 补定阈值（均为可注入 setter 的默认值，测试可覆盖）：
  1. 到达半径 **25 米**：沿路线剩余距离 ≤ 25 m 判到达。候选 10 m（过于苛刻，GNSS 噪声下难以触发）/25 m（入选）/50 m（过早判达）。依据：样本水平精度典型 5–10 m，25 m ≈ 2–3 倍噪声，与偏航阈值 15 m 同量级。
  2. 定位丢失阈值 **30 秒**：Planning/Navigating/OffRoute 下连续 30 s 无有效 fix → AbortedByLocationLost 中止。候选 10 s（隧道场景误杀）/30 s（入选）/60 s（丢失感太迟）。短时 NoFix 保持导航等待恢复（契约原文）。
  3. 精度过低阈值 **50 米**：水平精度 > 50 m 的样本只更新位置，不参与偏航/到达判定。
  4. 回归判定（契约 OffRoute 行"回归判定由第 3 次实现"）：**对称候选 2**——偏离 ≤ 15 m 持续 ≥ 3 s（≥3 帧）视为回归，回 Navigating 不发重算；事件无专用枚举，映射 `RouteUpdated` + reason="定位回归路线（未重算）"。候选"仅重算结果可回归"（入选备选：保守但偏航抖动时要求无谓重算）被否。
  5. 暂停语义：paused=true 时不推进引导/偏航/回归计时（冻结），仅更新位置（契约 Navigating 行）。
- 阈值确认原文（2026-12-02 补录，组员 4 指示）：**"1确认"**——对上述五项阈值默认值的整体确认。
- 已知缺口（如实记录）：GeoClue2 真实取位路径（Active+位置样本）在无 GPS 的 CI/VM 不可达，仅验证 Unavailable/PermissionDenied 失败路径，真实定位属第 4 次真机联调；语音桥接（1 号 VoiceNavigationBridge）尚未接入本状态机实测，接入口径见 `docs/voice-adapter.md`。
- 验证：虚拟机全新构建 0 错误、根 CTest 全绿（含新增 navigation-state 30 例、navigation-state-demo、navigation-geoclue2）；结果与复现命令见 ai_log 对话 29。
### DEC-20261128-5-geodesic-strategy-01：模拟导航地理计算改用开源 Boost.Geometry

- 负责人/日期：5 / 2026-11-28。范围：`NavigationSimulation` 中的 WGS84 距离、沿线插值和航向；不改 A*、HMM、导航快照契约或其他组代码。
- 用户原文：`第二次第三次用了开源算法吗，没用要重新写了，换上开源算法`。
- 原因：原实现使用 `111195.08 m/度` 等距圆柱近似和经纬度线性插值，属于 AI 手写地理计算，不适合继续作为第三次作业算法依据。
- 候选：A Boost.Geometry geographic Vincenty；B Boost.Geometry Andoyer；C Boost.Geometry Thomas。三者均为 BSL-1.0 开源实现，接口相同。
- 本次选择：A Vincenty。依据是使用 WGS84 椭球、精度高于手写近似；B/Andoyer 和 C/Thomas 尚未在统一 Ubuntu 环境形成项目内实测，不伪造性能结论。
- 实现：`src/ui/map/NavigationSimulation.*` 使用 Boost.Geometry `distance`、`line_interpolate`、`azimuth` 和 `srs::spheroid`；路线本身仍来自 3 号 Boost.Graph A*，匹配仍来自 3 号 FMM/HMM。
- 验证状态：已基于队友最新 `main/3d2b513` 适配；仍需统一 Ubuntu / Boost 1.83 环境编译、运行导航模拟测试和桌面演示。Andoyer/Thomas 的速度对比与 Navit 渲染对比未测。
- 关联：`docs/open-source-usage.md`、`docs/reports/member-5-assignment-2-3-report.md`、AI 日志 32。


### DEC-20261202-4-guidance-01：转向引导生成的开源算法落点（Boost.Geometry + 自写分类）

- 负责人/日期：4 / 2026-12-02，第 3 次作业（任务书"开源算法适用性"项）。
- 背景：逐模块梳理开源算法适用性：路网建模（1 号，Boost.Graph CSR + Boost.Geometry R*-tree，`DEC-20261126-1-*`）与地图匹配（3 号，FMM）已有开源落点；4 号范围内唯一未落地的是模拟导航的转向引导生成（此前为"出发/到达"占位 stub）。组员 4 选择"仅本次忽略多方案对比 + 方案 B"（AGENTS §7.1"忽略"记法）。
- 候选与选择：
  1. A 自写全部分类（含 haversine 与球面方位角公式）——无外部依赖，但重复造几何原语，且与 1 号 roadmodel 的距离口径易漂移；
  2. B Boost.Geometry 原语 + 自写分类（**入选**）——与 1 号 roadmodel 同库同口径（haversine R=6371008.8，IUGG），BSL-1.0 仅头文件引用未改源码；
  3. C OSRM guidance 移植——BSD-2-Clause 许可可复制，但 guidance 模块与路网属性（车道/路名/环岛）深度耦合，无 tag 输入时移植收益低；
  4. D Valhalla guidance 移植——MIT 许可可复制，同样依赖 turn-lanes 等路网建模，移植重。
  A/B 仅差几何原语两函数，对比增益低；C/D 与路网模型耦合，当前折线输入下不适用。GPL-2 Navit 不复制代码，仅参考分档思路；分档阈值口径参考 OSRM/Valhalla 公开实现（未复制代码）。
- 实现：`src/navigation/GuidanceGenerator.{h,cpp}`（纯函数：相邻段方位角变化 Δ 分档映射契约 `GuidanceKind`——<10° 直行不提示 / 10–20° 继续直行 / 20–45° 微转 / 45–120° 转向 / 120–160° 急转 / ≥160° 掉头，阈值结构可注入；段长 Boost.Geometry haversine；短段并段守卫；非法输入拒绝）；`src/navigation/GuidanceRoutePlanner.{h,cpp}`（`RoutePlanner` 装饰器，QMutex 保护折线，规划结果回流时注入真实引导替换 stub 占位，可包装任意规划器含未来 3 号真实规划器）；`NavigationSession::startSimulated(request, 折线)` 重载（一条 WGS84 折线同时驱动回放轨迹与真实引导全链路，默认规划器 `GuidanceRoutePlanner(new StubRoutePlanner())`）。
- 实现确认原文（2026-12-02 补录）：组员 4 于候选组给出后回复 **"忽略+做 B"**（仅本次忽略多方案对比 + 方案 B）。
- 修订（2026-12-02，第三方核对修复轮，详见 ai_log 对话 46）：①短段守卫由"跳过顶点"改为**真并段**——短段连接的连续顶点归为一簇，入/出方位取簇边界长段方位，机动点距离取簇入口累计弧长（原实现遇路口米级短段会把整个转向一起丢掉，真实路网常见，属漏报缺陷）；②引导折线改**一次性注入**（首次 routeReady 消费即失效，偏航重算/新开程不再按旧折线注入）；③`usePlanner` 改替换语义（桥断言崩溃修复）；④haversine/方位角收敛至 `SphericalGeometry` 统一入口（RouteTrackBuilder 同源）。
- 验证：虚拟机统一构建 0 错误、4 号零警告（3 条既有警告为 2 号/5 号模块）；全量 CTest **29/29**（新增 `navigation-guidance` 11 例 477 ms，原 28 项无回归）；沿程距离以手算值交叉验证 haversine。
- 已知边界（如实）：环岛与靠左/靠右车道提示需路网属性输入，折线输入不适用；路线折线由 1 号集成时喂入（`startSimulated` 重载已备接口）；偏离量归 3 号给出（契约第 6.1/第 8 节），4 号不自算。

### DEC-20261202-4-x06-01：X06（G6 导航引擎组）第 3 次作业方案——方案 B 本组实现

- 负责人/日期：4 / 2026-12-02，第 3 次作业（X06 跨组联调点），补录（该项在组员 4 的补丁指示中、前轮合入时遗漏）。
- 背景：任务书分工表第 3 次给 4 号排了"G6 预联调"；G6 至今未提供任何接口信息，此前亦无 X06 方案选择记录。按 AGENTS §3（2026-11-27 组长新增"用户没有提供跨组接口信息，强制使用开源算法"）与第 3 次交付进度，需补记当次口径。
- 决策：**G6 未提供接口，第 3 次采用方案 B（本组实现）**——导航状态机、偏航去抖/重算、模拟回放、GeoClue2 适配、转向引导生成均由本组自研（开源组件按各自 DEC：Boost.Geometry、GeoClue2 等）；**第 4 次与 G6 真实联调并产出联调报告**（任务书硬性要求，开源代替不免除；报告记录双方版本、环境、样例、预期/实际、缺陷与复测结论）。
- 确认原文（组员 4，2026-12-02 指示补录）："X06 第三次的'方案 B'在 `decision_log` 和 project.md 的 X06 行里都没有记录。这两项原来在我上次给的补丁里，你没有用那个补丁，所以都没进 main。"
- 记录：ai_log 对话 46；project.md 分工表 X06 行同步。

### DEC-20261202-4-route-bench-01：开源路由算法性能基准（Boost 同图对比，第二次作业遗留补录入库）

- 负责人/日期：4 / 首次完成 2026-11-23，入库补录 2026-12-02（分支 `codex/member-4/assignment2-bench` 当时完成但未推送，第三方核对发现代码与结论均不在仓库，PR #26 补齐）。
- 背景：第二次作业要求算法性能对比。本基准不比较选型（5 种算法全部保留为对比对象），而是量化"同一功能的开源最短路径算法"在相同图上的耗时差异，并给 3 号 `findRoute` 端到端开销定位（校验/转换 vs 纯搜索）。
- 实现：`src/algorithms/benchmark/RouteAlgorithmBench.cpp`（339 行，目标 `p1_algorithms_route_bench`，随 `P1_ALGORITHMS_BUILD_ASTAR` 开关构建）。算法全部来自 Boost.Graph（本程序不自实现路由）；图为确定性合成网格（std::mt19937 固定种子，边 cost=length 使欧氏启发可采纳）；三种规模 1024/4900/19600 节点 × 10 对随机起终点；所有算法最短距离交叉验证，不一致退出码 2。
- 实测（2026-12-02，统一 VM，Debug 构建，`docs/benchmarks/route-algorithm-bench/run-20261202.json`）：搜索阶段 A*(欧氏) ≈ A*(h=0) ≈ Dijkstra(早停) 同量级；Bellman-Ford 慢 1–2 个数量级（19600 节点超时保护仅 1 次）；3 号 findRoute 端到端平均约为纯搜索 4–5 倍（1024 节点 15.4 ms vs ~4 ms）——开销主要在图校验+坐标转换。
- 限制（如实）：Debug 构建（Release 未测）；合成网格路网非真实 OSM；10 次/规模样本分位数稳定性有限。
- 记录：ai_log 对话 47；project.md 进度表 4 号行引用。

### DEC-20261203-4-plan-b-deviation-01：偏航偏离量来源——先按方案 B 实现（过渡）

- 负责人/日期：4 / 2026-12-03，第 3 次作业（偏航重算 15% 真实触发收口）。
- 背景：偏航判定需要"当前位置到既定路线的距离"。3 号 MapMatcher 的 `distanceToRouteM` 明确保持空（FMM 的 error 是到道路距离，不能冒充到既定路线的偏离，`FMM_INTEGRATION.md`），且 FMM 单次约 47 s（`NAVIT-20261127-1-track-matching-01`）不适合逐帧调用——真实流程偏航无输入，只有演示脚本注入偏离值时才触发。`docs/navigation-session-integration.md` 第 4 节此前给出两方案：A 3 号提供快速"点到路线距离"接口（符合"偏离量计算归 3 号"的既有边界）；B 4 号用 Boost.Geometry 自算（过渡）。
- 决策确认原文（2026-12-03，组员 4 指示）：**"采用方案B。以及把1、2、6也同步完善"**；DEC 补录口径（同日指示）：**"dec补录就写先按方案B实现"**。
- 方案 B 语义（过渡性质，如实记录）：
  1. `src/navigation/RouteDeviationCalculator.{h,cpp}`（新增）：点到当前路线折线最近距离，Boost.Geometry cross_track（R=6371008.8，与 1 号 roadmodel、SphericalGeometry 同口径）；
  2. `NavigationSession` 内置偏离量源自动应答 `mapMatchRequested`（只填 `distanceToRouteM`，其余匹配语义不动）；折线重载的折线一折线双用途（引导注入 + 偏离证据）；重算 `RouteUpdated` 后新路线无几何时如实清空（无证据，防旧折线伪偏离与重算循环）；外接 3 号真实匹配器时 `setBuiltinDeviationEnabled(false)` 让位；
  3. OffRouteDetector/状态机判定逻辑零改动（15 m/3 s 阈值、去重不动——偏离量本就从外部输入）。
- 边界变更与 3 号确认（如实）：B 将"算偏离量"从 3 号边界过渡挪至 4 号侧，**3 号确认原文尚未取得**；最终归属仍为 3 号方案 A 接口，将来提供后经 `NavigationSession::deviationSource()` 同一入口换新折线，内置源关闭即回 A。拿到 3 号确认后更新本条。
- 同批开源口径收尾（同指示"把1、2、6也同步完善"）：`sphericalBearingDeg` 手写 atan2 换 Boost.Geometry azimuth；`GeoProjector` 第 2 次自写等距圆柱投影换 1 号 roadmodel 同款 srs proj4 tmerc（WGS84 椭球，新增 `inverse()`，往返实测 ~1.5e-9 m，远小于 3 号 locateNode 1e-6 m 容差）。
- 验证：VM 全新构建（Debug，真实规划器开关开）0 错误 0 警告；全量 CTest **30/30**（新增 `navigation-route-deviation` 7 例 0.04s；`navigation-session` 增 2 例——无任何脚本匹配器时偏航触发+自动重算+回归不误触发、内置源可关闭）。
- 状态：已合入 main（PR #28，`18a0e0f`）；3 号边界确认待补。

### DEC-20261203-4-plan-b-deviation-02：方案 B 二次修复——补沿程距离 + 重算几何连续性

- 负责人/日期：4 / 2026-12-03，第 3 次作业（偏航重算 15% 与状态机/到达 20% 收口）。来源：用户提供两处新问题核对，逐项在源码核实属实后修复。
- 背景（两处缺陷，同属方案 B 首版的遗漏）：
  1. **到不了"到达"、剩余距离与转向提示不更新**：状态机推进转向提示、算剩余距离、判到达都依赖 `MapMatchResult::alongRouteDistanceM`，但内置源首版只填 `distanceToRouteM`（横向偏离），3 号也保持空 → 真实流程（`startSimulated(请求,路线)` 无脚本）回放到终点仍是 Navigating、剩余距离恒定、转向恒"出发"、Arrived 0 次。
  2. **每趟导航只能检测一次偏航**：重算采纳后（`RouteUpdated`）内置偏离量一律 `clearRoute()`，而 `StubRoutePlanner` 重算返回的新路线无几何 → 之后再偏离也检不出。
- 修复（提交经 PR #31 合入 main，`1dc91b3`/`f95f614`）：
  1. `RouteDeviationCalculator` 新增点到折线投影 `projectOntoPolyline`（横向偏离 + 沿程弧长 + 垂足 + 段下标；aviation formulary 沿程与 cross_track 正交分解自洽，slerp 垂足，线前/线后钳制端点）；`rerouteConnectBackPolyline` 重算回连折线合成（偏航点→投影垂足→原路线剩余）。
  2. `NavigationSession`：内置源自动应答同时填 `distanceToRouteM` 与 `alongRouteDistanceM`；`RouteUpdated`（重算）时按回连折线合成接入证据（偏航可再次触发），合成失败/无基准才如实清空；新增 3 参 `startSimulated(请求, 折线, 自备轨迹)`。
  3. `GuidanceRoutePlanner`：注入生效时 `totalDistanceM` 按折线累计弧长重算、`totalDurationSec` 同比例折算（与 `instructions.distanceToManeuverM` 及会话沿程同基准，消除弧长 vs 直线距离混用）。
- 验证：VM 构建 0 错误 0 警告；全量 CTest **30/30**（204.69s）；新增 `builtinSimulatedJourneyToArrival`（无脚本到 Arrived）与 `builtinDeviationTriggersTwice`（两次偏航）均通过。
- 边界：判定逻辑（15m/3s 阈值、去重）零改动；最终归属仍为 3 号方案 A 接口（见 DEC-20261203-4-plan-b-deviation-01，3 号确认待补）。
- 记录：本节；project.md 进度表 12-03；navigation-state-machine.md 边界同步。

### DEC-20261203-4-plan-b-deviation-03：方案 B 再修——重算剩余距离按折线弧长 + 快照引导放下一条

- 负责人/日期：4 / 2026-12-03。来源：用户提供三处新问题核对（重算剩余距离偏小提前到达、转向提示显示已走过路口且距离不实时、记录未同步），前两处代码缺陷属实并修复，第三处为记录补录。
- 问题 1（严重）：重算采纳后 `route_` 仍是 `StubRoutePlanner` 结果——`totalDistanceM` 按起终点**直线距离**算、指令是两条英文占位（"Depart (stub)"/"Arrive…"），而偏离计算用的是合成回连折线（真实弧长）→ "已走距离按真实路线、总长按直线"，拐弯路线（如 L 形）剩余距离偏小、离终点还有几百米就判到达。仓库偏航测试全用南北向直线，直线距离=路线长度，故未暴露。
  - 修复：把回连折线合成从"重算结果回来以后（`RouteUpdated`）"提前到"**发出重算请求时（`RerouteRequested`）"——会话在 `RerouteRequested` 时合成回连折线并 `setPolyline` 交给 `GuidanceRoutePlanner`，重算结果回来经折线注入生成**中文引导**、`totalDistanceM` 按回连折线弧长算，偏离计算再用同一条折线。补 L 形折线偏航后到达测试（`builtinRerouteOnLShapedRouteReachesArrival`，断言重算后 totalDistanceM > 直线距离且正常到达）。
- 问题 2：契约（`NavigationTypes.h` 第 113 行）规定 `distanceToManeuverM` 是"从当前位置到动作点的沿路线距离"，但快照放的是 `instructions_[guidanceIndex_]`（已走过的路口）且距离写死为"从起点算"的绝对弧长；拐弯前一直显示"出发"、拐完才显示"左转"、到达时没切到"到达"。
  - 修复：快照 `guidance` 改放"下一条未执行"指令（`guidanceIndex_+1`，末端取到达），`distanceToManeuverM` 动态换算为"动作点沿程位置 − 已走距离"（新增 `alongRouteDistanceM_` 成员，`applyRoute`/`abortToIdle`/`start` 重置）；到达时展示"到达目的地"。`guidanceUpdated` 事件流语义不变。对应测试（state-machine 两处、guidance 一处）按新语义更新。
- 验证：VM 构建 0 错误 0 警告；全量 CTest **30/30**（259.26s）；`navigation-state` 32/32、`navigation-guidance` 15/15、`navigation-session` 14/14（含 L 形偏航到达）。
- 记录：本节；project.md 进度表 12-03；navigation-state-machine.md 边界同步。

### DEC-20261203-4-guidance-signal-01：guidanceUpdated 信号与快照一致——发下一条提示 + 相对距离

- 负责人/日期：4 / 2026-12-03。来源：用户核对发现——快照已放"下一条未执行"，但 `guidanceUpdated` 信号仍是旧做法（走过路口才发、发刚走过的那条、距离从起点算），导致 1 号语音桥接播晚且距离错、5 号界面与语音提示不一致。
- 问题：`NavigationStateMachine::advanceGuidanceAndProgress` 的 `guidanceIndex_` 语义为"已越过动作点数"，推进条件是"沿程越过**下一条**动作点才前进"（拐弯前一直显示上一动作、拐完才显示本次动作）；`emit guidanceUpdated(instructions_[guidanceIndex_])` 发的是刚走过的那条、`distanceToManeuverM` 仍为从起点算的绝对沿程位置。`VoiceNavigationBridge::onGuidance` 据此补距离 → 拐弯时播成"287米左转"（播晚、距离错）。
- 修复：
  1. `guidanceIndex_` 语义改为"下一个要执行的动作点"；推进条件改为"沿程达到**当前**动作点即前进"（`instructions_[guidanceIndex_].distanceToManeuverM`）。
  2. `guidanceUpdated` 信号在切换时发"下一条提示 + 相对距离（绝对沿程位置 − 已走距离）"，与快照 `guidance` 完全一致。
- 提前播报时机：离路口 200 m/50 m 各播一次属后续与 1 号对齐事项（本轮最小改动只保证信号/快照一致、距离相对、拐点前发转向），未在本轮实现，待 1 号商定由状态机按距离阈值再发还是语音侧按快照判断。
- 验证：VM 构建 0 错误 0 警告；全量 CTest **30/30**（136.95s）；`navigation-state` 32/32、`navigation-guidance` 15/15（含重写 `sessionPolylineDrivesGuidance`：拐点前发右转+正距离、走过拐点发到达、快照与信号一致）、`navigation-session` 14/14。
- 记录：本节；project.md 进度表 2026-12-03 追加本条。

### DEC-20261213-4-g6-integration-01：G6 导航引擎接入（X06 第 4 次，方案 A 替换为真实 G6）

- 负责人/日期：4 / 2026-12-13。来源：G6 组交付 HTTP 导航服务（协议 v1），第 3 次作业因 G6 未提供接口按"方案 B 本组实现"（`DEC-20261202-4-x06-01`），第 4 次改为**方案 A：替换为 G6 真实实现**。
- 选择：
  - 方案 A：消费 G6 组 HTTP 服务（`/api/v1/navigation/*`），`G6NavigationClient` 实现 `contracts::NavigationController`，作为自研 `NavigationStateMachine`/`OffRouteDetector`/`GuidanceGenerator` 的**同契约替代实现**（接口替换就绪；应用装配切换见 `docs/G6-替换边界与决策.md`，归 1/5 号、受路网与定位制约）。
  - 方案 B：继续本组自研状态机（第 3 次已采用，作为过渡）。
  - 最终选 **A**。理由：X06 要求"第 4 次必须完成真实联调并输出报告，临时本地状态机/Mock 不能替代该报告"。
- 范围与接口：P1 是 G6 的下游消费方；G6 内部已闭环 G4（深圳 A*/CH 规划）+ G5（HMM/融合定位），P1 经 5 个端点（health / sessions / snapshot / events / actions）消费，字段映射见 `docs/G6-field-mapping.md`。
- 验证：G6Service 9 项官方验收全过 + 新版 fusion 三场景全过 + 新版 `--verify-new-g4`（G4 DLL 多候选）全过；统一 Ubuntu VM 编译 0 错误 0 警告；跨网络带令牌端到端联调通过（状态/事件/引导/剩余距离映射正确）。偏航/确认重算/RouteUpdated 链路已由联调程序 `--diverge/--confirm` 端到端实测通过 + 模拟服务自动化测试 `p1-g6-mock-tests`（8 项全过，2026-12-18 又补齐错误处理/暂停偏航/routeCount 校验回归）。（早期"P1 客户端侧待应用装配后补测"的备注已由上述补测落实。）
- Navit 对标：**不适用**——本次是纯 HTTP 客户端适配 + 字段映射，无自实现算法（状态/偏航/引导判定均在 G6 服务端），无等价本地计算可对标。
- 记录：本节；project.md 进度表 4 号行；ai_log 对话 48；`docs/G6-联调测试报告.md`。

### DEC-20261210-2-offline-update-01：离线包下载与增量更新（X07 接口选择 + 本次忽略）

#### 1. 背景与约束

- 日期 / 组员 / 状态：2026-12-10（Asia/Shanghai）/ 2 号 / **本次忽略**（单方案已写入源码，但新增源码未构建、未测试）。
- 触发：第 4 次作业 2 号分工要求“G7 离线包下载、存储、更新”与“文件读写异步、不能阻塞 Qt UI”。此前 `project.md` 记录 X07/G7 协议未确认，模块只做本地安装/替换，不含下载、版本比对与增量更新。
- 约束：不引入外网依赖、全部离线可用；只改 `navigation/` 内本模块代码；`navit/` 只读。
- 两个待决事项：①X07 跨组接口方案（AGENTS 第 3 节）；②增量更新策略（属关键模块算法，AGENTS 第 7 节）。

#### 2. 展示的候选（未实测，仅方案对比）

| 候选 | 组成 | 取舍 |
| --- | --- | --- |
| X07-A 传输抽象 + 本地/离线仓库 | `PackageSourceReader` 接口 + `LocalMirrorPackageSource`（目录/`file://`）+ 增量安装 | 离线可测、无新增依赖、协议待定也能先落地（**组员选定**） |
| X07-B 直接上 HTTP(S) 断点续传 | 同上 + Qt6::Network `QNetworkAccessManager` + Range | 更接近 G7 形态，但新增 Network 编译依赖、无法离线验证、本机无法编译 |
| X07-C 只做本地镜像，不留接口 | 直接改调用方读目录 | 最小改动，但后续接 G7 要改调用方，不满足“可替换的下载/更新接口” |
| 增量-1 文件级清单差分 | 对比两份 manifest 的 path/bytes/sha256，未变化文件本地复用、变化文件整传、按文件续传 | 实现简单、可离线验证、与现有包格式零冲突（**组员选定**） |
| 增量-2 二进制 delta patch | 为变化文件生成 bsdiff/vcdiff 补丁 | 传输更省字节，但需引入或自写补丁算法与工具链，超出存储 PAL 范围，且无法离线验证 |
| 增量-3 整包替换 | 每次全量重传后原子替换 | 最省实现成本，但完全不满足“增量更新”要求 |

#### 3. 选择与确认

- 组员在本次对话中明确选择（原选项文字）：X07 选“**A. 传输抽象 + 本地/离线仓库，HTTP 预留 seam（推荐）**”；流程选“**忽略：仅本次跳过方案对比规则（推荐）**”。
- 按第 7.1 节记为 **本次忽略**：仅跳过本次“选 2–3 种组合做实测对比 + 二次确认”，未生成 B/C 与增量-2/增量-3 的实现代码，**不补造任何对比数据或实测指标**；下一个关键算法决策自动恢复该规则。
- 忽略不豁免：跨组接口登记（已在 `project.md` X07 行记录）、正常正确性验证、Navit 对标与日志维护。本轮正确性验证**受阻未做**（见第 5 节）。

#### 4. 单方案去向与新增文件清单

- 正式路径（全部为新增，未删除既有文件）：
  - `include/contracts/StorageAdapter.h`（新增 `PackageSourceReader`；`OfflineStore` 新增 `planUpdate/updateFromSource/clearDownloadCache`）
  - `include/contracts/StorageTypes.h`（新增版本关系、更新动作、文件变化、`PackageUpdatePlan/Options`、`PackageSource::Remote`、`StorageErrorCode::VersionConflict`）
  - `src/pal/linux/storage/PackageUpdate.{h,cpp}`、`PackageSource.{h,cpp}`、`AsyncStorageService.{h,cpp}`
  - 修改：`StorageTypes.cpp`、`OfflinePackage.{h,cpp}`（抽出 `scanPackageRoot`）、`OfflinePackageStore.{h,cpp}`、`tools/StorageCli.cpp`、`tests/StorageTests.cpp`、`CMakeLists.txt`、`README.md`
  - 文档：`docs/storage-adapter.md`（4.4/4.5/10.3 节）
- 未选方案代码：无（未生成），因此没有需要清理的试验代码；`p1_storage` 依赖仍是 `Qt6::Core` + 系统 `SQLite3`。

#### 5. 环境与方法 / 未测说明

- 预期验证方法（已写入 `docs/storage-adapter.md` 10.2）：统一 Ubuntu 24.04 / Qt 6.4.2 / g++-13 / CMake 3.28.3 下 `cmake --build`、`ctest -R storage-adapter`、`p1-storage-cli packages available/check/update` 冒烟。
- 实际执行：**未测**。当前宿主终端不可用（`pwsh -Command` 每次以 `0xC0000142`（STATUS_DLL_INIT_FAILED）退出，`Get-Location` 等最小命令同样失败），无法执行构建/测试；也没有统一 Ubuntu 环境。
- 因此本轮不报告任何耗时、内存或吞吐指标；不宣称编译通过、测试通过或功能验收。Navit 对标沿用 `NAVIT-20261201-2-storage-adapter-01` 的“受阻/未测”状态，本轮未新增对比数据（Navit 是否具备等价的离线包增量更新能力待统一 VM 恢复后核实，若无则按“不适用”记录依据）。

#### 6. 已知取舍与风险

- 文件级增量对“大文件内部小改动”不划算（例如 49 MB `test.osmx` 只改 1 KB 也要整传 49 MB）；若 G7 后续要求字节级补丁，需新开决策记录。
- `http(s)://` 被明确拒绝，意味着本轮不具备真正的网络下载；这是组员按“禁止外网依赖”约束做出的选择，不是能力遗漏。
- 断点续传依赖 `<cacheRoot>/downloads/<id>/`；缓存不做自动淘汰，仅提供 `clearDownloadCache()`，长期使用需应用层或后续加配额策略。
- 契约在 `include/contracts/` 新增了方法与枚举（1 号维护该目录），需 1 号评审；目前没有其他模块消费这些新接口，风险集中在评审而非兼容性。

#### 7. 关联

- `project.md` 2026-12-10 记录与 X07 接口行；`ai_log.md` 对话 50；Navit：`NAVIT-20261201-2-storage-adapter-01`（受阻/未测）。

### DEC-20261204-3-fmm-stage04c · 第四次作业 FMM 资源与连续匹配选型

- 日期和负责人：2026-12-04（北京时间），3 号组员。状态：已选方案 C，Stage 05 技术候选独立审核 PASS WITH NOTES，Stage 05F 完成安装与交付收尾。
- 用户确认原文：“用户已确认选择通过 Stage 04C 独立审核的组合方案 C，作为第四次作业的最终生产方案。”
- 基线 `5c96bac29be53d924b1144f3cd8711a86f8a519d`，外部 FMM `19ef34e1f57ff2f2484231aa0d01dfffea986ec1`。A-F2 通过持久资源缓存消除重复建表，B-F2 + Stage 03F 通过常驻 Worker 消除逐窗装载，C 同时保留两项能力。A、B 源码和数据留在历史实验档案，交付候选使用 C。
- Stage 04C 独立审核 PASS WITH NOTES，四方案伦敦 200 m Release 矩阵 32/32。C 热批量 P50 319.02 ms、跨会话准备 11.34 ms，30 Hz 展示 P50/P95 1.71/5.89 ms，排空后 RSS P50 89.05 MiB。冷首窗和空闲 RSS 成本已随选型保留。关键指标纳入 [分支内 FMM 数据](docs/verification/member3-fmm-evidence.json)，候选源码冻结及完整审核记录留在本地项目归档。
- 正式候选保留批量真实 CLI、连续真实 Worker、目录租约、出错回收及 Stage 03F 退出收尾。实验探针与故障开关退出正常构建。压力结果和复现边界见 [交付实测](docs/verification/member3-fmm-release.md)，完整记录留在本地项目归档。
- Navit 登记 `NAVIT-20261204-3-routing-snap-02`，关联 `NAVIT-20261204-3-routing-snap-01`。正式 G6 联调状态独立登记。
- 交付复验记录：最终 Release 正常安装。根工程首轮 35/36，新增事件用例重新生成 Qt 测试目标后复验通过，独立算法 6/6。200 m 热批量零重复建表。1 km 330 s 会话一次装载，进程树峰值 103.15 MiB，换图和退出完成资源结算。该结果已通过 Stage 05 独立审核，AI 使用日志 48。
- 2026-12-05 收尾通过。固定 main 的真实 Git 对象已恢复，交付补丁在独立本地分支通过核验。安装态主窗口通过批量、连续匹配及正常停退。正式使用方式及现有性能依据见 [3 号交付实测](docs/verification/member3-fmm-release.md)。C 的算法及资源设计沿用 Stage 05 版本。正式源码、说明与必要证据通过 GitHub 个人交付分支交付。
