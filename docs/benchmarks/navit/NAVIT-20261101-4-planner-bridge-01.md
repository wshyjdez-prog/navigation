# NAVIT-20261101-4-planner-bridge-01

日期：2026-11-01（Asia/Shanghai）。负责人：4。状态：**受阻（未测）**。

## 范围与基线

本轮为第二次作业 4 号"对接真实计算和导航事件"的对接层交付：`AsyncPlannerBridge`（QThread+Worker 线程化对接桥）、`StubRoutePlanner`（确定性规划桩）、`RecordingController`（验证桩）及 7 例集成测试与演示程序。未新增或优化路径规划、地图匹配算法本身——3 号真实 A*/HMM 交付前，规划计算由 stub 以固定延迟模拟，不存在可与 Navit 比较的真实规划性能。

- 本组基线：`main`（`cb056d0`）+ 本轮对接层提交（分支 `codex/member-4/assignment2-integration`）。
- 本轮验证环境：统一虚拟机 p1-linux-member4，Ubuntu 24.04.4 LTS amd64、G++ 13.3.0、Qt 6.4.2、CMake 3.28.3、Ninja、Debug、-j2。实测：configure 0 / build 0 / 警告 0；全量 CTest **9/9**（新增 navigation-integration 7 例、navigation-planner-demo）。构建与测试串行运行，未采样后台负载，不具备性能比较条件。
- Navit：未建立共同基线；本虚拟机未安装 Navit（沿用 [1 号受阻报告](NAVIT-20261101-1-integration-shell-01.md)的核查结论），无精确版本、插件/配置校验值及能力等价结论。

## 环境、任务与正确性

按 [对标规范](../../navit-benchmark.md) 第 2 节，4 号模块拟核查的等价任务是"同定位输入的更新、引导、偏航触发至新路线可用"。本轮对接层只覆盖其中的**规划请求下发与结果回流链路**；偏航触发、重算去重策略的状态机实现属第 3 次作业，尚无可观测的端到端偏航场景，与 Navit 无等价任务可言。

本轮只做正确性验证（结果不属于 Navit 对标）：链路端到端 7 例全过——回流线程归属（Qt::QueuedConnection）、规划期间主线程心跳（400ms 模拟计算期间 >=3 次心跳，UI 循环不阻塞）、stop() 取消在途后零回调、故障注入下陈旧 requestId 拒绝、桥析构静默、stub 输出确定性。演示程序 300ms 模拟计算实测主线程心跳 4 次、路线 `stub-route-1` 100.08 m。

## 指标与限制

| 场景 / 指标 / 单位 / 优劣方向 | 本组值 / 样本数 | Navit 值 / 样本数 | 差值 / 相对变化 | 原因与证据 |
| --- | --- | --- | --- | --- |
| 规划请求至路线可用 / P50、P95 / ms / 越低越好 | 未测 / 0 | 未测 / 0 | 不计算 | 本组规划为 stub 模拟延迟（可注入常量），不代表真实算法耗时；Navit 版本与等价计时边界未建立 |
| 偏航触发至新路线可用 / P50、P95 / ms / 越低越好 | 未测 / 0 | 未测 / 0 | 不计算 | 偏航状态机属第 3 次作业，本组无可观测场景 |
| 重复请求数（去重正确性） / 次 / 越少越好 | 未测 / 0 | 未测 / 0 | 不计算 | 在途去重属第 3 次状态机职责；本轮仅在对接层验证取消/陈旧结果链路 |
| 等价任务峰值 RSS / MiB / 越低越好 | 未测 / 0 | 未测 / 0 | 不计算 | 未进行进程内存采样；stub 与真实算法资源特征不可比 |

本轮不产生性能结论，未计算优劣倍数。对接层引入的工作线程与队列连接开销（微秒级投递成本）未单独测量，待真实算法接入后随模块补测。

## 复现命令与原始数据（2026-12-02 补）

- 正确性验证命令（当时统一虚拟机、基线 `cb056d0` + 分支 `codex/member-4/assignment2-integration`）：
  ```sh
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
  cmake --build build -j2
  ctest --test-dir build --output-on-failure        # 9/9（含 navigation-integration 7 例、navigation-planner-demo）
  ./build/src/navigation/p1-planner-demo            # 300ms 模拟计算、主线程心跳与路线输出
  ```
- 原始逐次日志**当时未留存**（受阻报告，无性能测量数据；构建/测试输出只记录了汇总结论）——如实登记，不回填。此后 4 号报告的原始数据统一落 `docs/benchmarks/navit/<报告ID>/`（如 `NAVIT-20261202-4-navigation-engine-01/`）。
- 上述测试在当前 main 已由 `navigation-integration`、`navigation-planner-demo`、`navigation-real-planner` 持续回归覆盖（2026-12-02 全量 CTest 29/29，见 `NAVIT-20261202-4-navigation-engine-01/ctest.log`）。

## 恢复与补测

1. 1 号建立 Navit 共同基线（版本/配置/数据）后，4 号核查 Navit 路线重算的可观测计时边界（触发至新路线可用）。
2. 3 号交付真实 A*/HMM（X04/X05 确认后）并按 [contracts::RoutePlanner](../../../include/contracts/NavigationController.h) 接入后，本模块在同一虚拟机、同源路网数据上测量：规划请求 P50/P95、取消响应延迟、重复请求数；偏航重算链路随第 3 次状态机完成后补测。
3. 测量前锁定计时起止（routePlanRequested 发出 → routeResultReady 到达控制器线程）、预热 3 次、独立运行 30 次、超时 30 秒；P95 取 `ceil(0.95*n)` 最近秩。原始逐次数据存 `docs/benchmarks/navit/NAVIT-<日期>-4-<模块>-<序号>/`。
4. 届时更新本记录与 [规范索引](../../navit-benchmark.md)，project.md 模块记录引用新报告 ID；本记录保留受阻事实，不回填指标。

本轮新增两项 decision_log 记录（跨组接口方案 B、异步执行模型单方案忽略），见 `decision_log.md`。关联 AI 日志：对话 13。
