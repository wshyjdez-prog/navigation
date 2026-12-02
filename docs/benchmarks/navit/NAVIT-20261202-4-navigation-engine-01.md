# NAVIT-20261202-4-navigation-engine-01

日期：2026-12-02（Asia/Shanghai）。负责人：4。对标状态：**本组已测；Navit 受阻（未测）/ 部分不适用**。

## 范围

第 3 次作业 4 号模块的 Navit 对标登记与本组实测：

- 导航状态机五态（Idle/Planning/Navigating/OffRoute/Arrived，契约第 ⑤ 节转换表）；
- 偏航检测与自动重算（>15 m 持续 ≥3 s 判偏航；重算最小间隔 10 s；在途请求去重；回归判定对称）；
- 模拟回放（暂停/0.1–32 倍速/seekTo/单步，`MockLocationSource` + `NavigationSession` 装配层）。

不含 GeoClue2 真实取位（本环境无 GPS，从未运行过真实路径，无可比运行指标，见 `docs/location-adapter.md` 已知边界）；不含 3 号真实规划/匹配（偏航偏离量为脚本注入，重算经 StubRoutePlanner）。

本组提交：main `d1e4f80`（第 3 次作业 PR #18–#25 全部合入：状态机、GeoClue2 修复与授权配置、会话封装、路线轨迹构造、转向引导生成、第三方核对四项修复）。关联旧报告：`NAVIT-20261101-4-planner-bridge-01`（第 2 次规划对接层，同分支线）。**修订说明（2026-12-02）**：初版把基线写成 `3ea8cf7`（PR #18–#20）却引用了其后才合入的 29 项 CTest 结果，基线与结果对不上；本版在 `d1e4f80` 复测并附原始数据目录，数字以本版为准。

## 环境与数据

统一虚拟机（Ubuntu 24.04.4 LTS，Qt 6.4.2，GCC 13.3.0，Boost 1.83.0，**Debug 构建**），main `d1e4f80`，**全新构建目录 `~/navigation-m4gd/build-nav`**（CMake configure + Ninja 全量构建 0 错误、4 号零警告；3 条既有警告为 2 号/5 号模块）。数据为**合成 9 帧轨迹**（`NavigationStateDemo` 内嵌，时间戳 1 s 间隔，帧 0–3 沿线、4–7 偏离 20 m、8 回归）——模拟数据，非真实 GPS/地图场景。Navit：**本机未安装**（apt 源候选 `0.5.6+dfsg.1-2build4`；1 号维护的对标基线为 0.5.7，未部署到本机）。环境与逐次原始数据：`docs/benchmarks/navit/NAVIT-20261202-4-navigation-engine-01/`（`environment.txt`、`run-1..3.log`、`ctest.log`、`sha256.txt`）。

## 方法

- 端到端场景：`build-nav/src/navigation/p1-nav-state-demo`（start → 后台规划 → 沿线行驶 → 偏航确认 → 自动重算 → 回归 → 到达 → stop 零回调），10 倍速回放；`/usr/bin/time -f '%e s / %M KB'` 计墙钟与峰值 RSS，连续 3 次，未预热。
- 正确性：CTest 全量（**29 项**，`ctest --test-dir build-nav --output-on-failure`）；`navigation-state-demo` 断言汇总（偏航确认/自动重算/重算采纳/到达各 1 次、导航会话 id==1、stop 后零回调）；`navigation-session`（会话封装 7 场景：全链路到到达、偏航重算、暂停/恢复两层语义、倍速/跳转、stop 静默、来源切换、规划器替换）。

## 结果（本组）

| 指标 | 值 | 说明 |
| --- | --- | --- |
| 端到端模拟导航场景墙钟（3 次） | 0.72 / 0.72 / 0.73 s | 9 帧 × 50 ms 回放节流为主；含 1 次后台重算链路（stub 计算延迟为注入值 30 ms，不代表真实规划）。原始输出 `run-1..3.log` |
| 峰值 RSS（3 次） | 11,316 / 11,332 / 11,348 KB | `/usr/bin/time` 口径的 `%M` |
| CTest | 29/29 通过（288.59 s 全量；navigation-session 6.01 s、navigation-guidance 0.53 s） | 含状态机 31 例、契约 16 例、会话 7 场景、路线轨迹 6 例、转向引导 13 例等；完整逐项输出 `ctest.log` |
| 重算触发正确性 | 偏航确认 1 次、RerouteRequested 1 次、RouteUpdated 1 次、到达 1 次 | 3 次运行断言汇总一致（`run-1..3.log` 末尾"断言汇总"） |

限制：Debug 构建（Release 未测）；合成轨迹；偏离量为脚本注入（生产由 3 号 MapMatcher 提供，见 `NAVIT-20261127-1-track-matching-01` 的 FMM 实测 47 s——实时逐帧匹配不可行，偏离量来源待 4/3 号商定）。

## 与 Navit 的比较

| 项 | 结论 | 依据 |
| --- | --- | --- |
| 导航引导状态推进 / 转向提示 | 受阻未测 | 本组转向引导生成已实现（`GuidanceGenerator`，2026-12-02，DEC-20261202-4-guidance-01：Boost.Geometry haversine 原语 + 自写方位角分档，参考 OSRM/Valhalla 公开思路，未复制 GPL 代码）。Navit `navigation.c` 具备对应能力（route navigation 的 maneuver 生成与状态推进），但本机未安装 Navit，无等价任务计时 |
| 偏航自动重算 | 受阻未测 | Navit 在定位偏离路线时自动重算（route/navigation 子系统）；本机未安装。另注：Navit 无独立的"偏航阈值判定"模块（偏离即重算），本组为阈值+去抖+去重的显式状态机，计时口径不可直接隔离 |
| 模拟回放（暂停/倍速） | 受阻未测 | Navit vehicle demo（沿路线定速行驶）等价存在；本机未安装 |
| GeoClue2 定位源 | 不适用 | Navit 0.5.7 vehicle 后端无 geoclue2 插件（file/demo/gpsd/geojson 等），等价任务不存在 |
| 五态会话状态机整体 | 不适用（计时口径） | Navit 无独立的导航会话状态机子系统，无法在相同计时边界内观测；只可比整流程用户任务，本组亦无 UI 侧集成（5 号界面接线待对齐），本次不做整流程比较 |

差值/比例：Navit 侧全部未测或不适用，按规范第 3.7 条不计算。

## 恢复条件

1 号的 Navit 0.5.7 基线部署到统一虚拟机后，按规范第 3 节口径补测引导推进与偏航重算的等价任务（同源路网 + 同轨迹，端到端"偏航触发至新路线可用"计时）；届时重跑本报告场景并更新索引。
