# NAVIT-20261201-1-open-source-swap-01

日期：2026-12-01（Asia/Shanghai）。负责人：1（跨模块授权；偏航几何主责 3，状态机与投影主责 4）。对标状态：**本组已测；Navit 受阻**。

## 范围

第三次作业中，四处涉及对外接口的手写算法换成开源实现。正式方案与试验数据见 `decision_log.md`：

| 能力 | 正式方案 | 决策 |
| --- | --- | --- |
| 偏航距离 / 沿线里程（`measureRouteProgress`、`projectOnEdge`） | Boost.Geometry R*-tree + `closest_points` | `DEC-20261201-1-route-progress-01`（A2） |
| 导航五态 / 偏航去抖（`NavigationStateMachine`、`OffRouteDetector`） | Boost.MSM | `DEC-20261201-1-nav-fsm-01`（B1） |
| 规划对接投影（`GeoProjector`） | Boost.Geometry srs tmerc | `DEC-20261201-1-geo-projector-01`（C1） |
| 离线包安装暂存（`OfflinePackageStore::installPackage`） | libarchive `archive_write_disk` | `DEC-20261201-1-offline-package-01`（D1） |

## 环境

Ubuntu 24.04.5 LTS（本机桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0；Release；单线程；桌面空闲。本组基线：本地 main `2509995` 加分支 `codex/member-1/assignment3-open-source` 上的未提交修改。Navit：`/home/abt/navit/bin/navit`，版本输出为 `navit 0.5.7+git:xdevxgitxnotxfound-`（发行包，无源码）。

## 本组结果（原始数据：`docs/benchmarks/trials/`）

| 能力 | 正确性 | 正式方案耗时 | 说明 |
| --- | --- | --- | --- |
| 偏航/沿线 | 与原手写实现 3×5000 个查询 0 不一致（最大差 2.3e-13 m） | 20000 顶点路线：中位 1.83 µs、P95 3.38 µs；建索引 1.57 ms | 合成路线，种子 20261201 |
| 状态机 | 去抖与原实现 2,000,000 帧 0 差异；导航回归 16/16，Debug 3/3 | 导航事件中位 4.26 ns、P95 4.54 ns；去抖均值 5.29 ns/次 | 合成事件流 |
| 投影 | 往返最大误差 3.6e-9 m；与精确横轴墨卡托最大差 9.2e-9 m | forward 中位 109–112 ns、inverse 129 ns | 原点 60°N/116°E 与武汉，半径 100 m–100 km |
| 离线包安装 | `storage-adapter` 19 通过 / 1 跳过（缺 demo-basemap 样例） | 64 MiB：修改前 670.3 → 677.3 ms（+1.0%）；2000×4 KiB：172.3 → 180.1 ms（+4.5%）；1% 更新覆盖 184.6 → 191.9 ms | 修改前后同一基准程序（只用公共契约），5 次中位，热缓存；磁盘占用不变 |

- 修改前后的耗时：离线包一项已对修改前实现计时（上表）。另外三项的试验程序只把原手写实现当作正确性参照，没有单独计时；它们都是每次定位（1 Hz）或每次规划请求才调用一次的微秒/纳秒级计算，相对 FMM 秒级的窗口匹配可以忽略。如需补测，可在试验基准中给原实现加计时（基准已随清理删除，见决策记录第 6 节）。

## 与 Navit 的比较

| 项 | 结论 | 依据 / 恢复条件 |
| --- | --- | --- |
| 车辆位置到路线的投影（tracking） | 受阻未测 | Navit 0.5.7 只有发行包二进制，没有源码，无法在 `tracking`/`route` 内部插入计时；外部只能测整个程序。恢复：取得 0.5.7 源码自行编译并加计时点，负责人 1/3 |
| 导航状态推进 | 不适用 / 受阻 | Navit `navigation.c` 按机动点生成提示，没有与本组五态契约对应的独立状态机；也没有源码可以计时 |
| 坐标投影 | 不可比 | Navit 内部用球面墨卡托 `projection_mg`，本组用原点处 WGS84 横轴墨卡托，定义不同；也没有源码可以计时 |
| 离线包安装/校验 | 不适用 | Navit 0.5.7 直接读取目录中的 binfile 地图，没有离线包安装、清单校验或更新流程 |

不计算任何相对 Navit 的倍数。
