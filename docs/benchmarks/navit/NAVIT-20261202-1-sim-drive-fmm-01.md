# NAVIT-20261202-1-sim-drive-fmm-01

日期：2026-12-02（Asia/Shanghai）。负责人：1（跨模块：地图交互主责 5，模拟定位/导航主责 4，FMM 主责 3）。对标状态：**本组已测（小样本）；Navit 受阻**。关联：同日 `NAVIT-20261202-1-sim-gps-drift-01`（漂移模型单点耗时，仍有效）。

## 范围

地图页模拟导航改为“真值 → 模拟 GPS → 连续 FMM 匹配 → 偏航重算”：`SimulatedDrive`（`src/ui/map/`）把真值交给 `SimulatedGpsLocationSource`（`src/navigation/`），样本经 `NavigationWorkflow::startNavigation()` 进入 3/4 号既有连续导航（16 点窗口 FMM、偏离 > 15 m 且 ≥ 3 s 重算）。车辆图标为匹配位置；拖动真值可离开道路触发偏航。

## 环境与方法

Ubuntu 24.04.5 LTS（本机桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0；Release。FMM：`/home/abt/fmm-backend/bin/fmm`、`ubodt_gen`（`tools/build-fmm-backend.sh` 构建，提交 19ef34e）。本组基线：`faecfd0` 加本次未提交修改。

用例 `LiveNavigationTests::simulatedDriveMatchesReroutesAndArrives`（合成 OSM 网格：主路 30.593、单行平行路 30.597、两条连接路；行车模式；种子 20261203），`setAutoTick(false)` 后每步 `tick()` 一个模拟秒并等待后台任务归零，计墙钟时间（`QElapsedTimer`）。3 次独立运行（不同进程，UBODT 每次重建）。

```bash
P1_FMM_EXECUTABLE=/home/abt/fmm-backend/bin/fmm P1_UBODT_EXECUTABLE=/home/abt/fmm-backend/bin/ubodt_gen \
QT_QPA_PLATFORM=offscreen build/p1-live-navigation-tests simulatedDriveMatchesReroutesAndArrives
```

## 本组结果（3 次）

| 指标 | 第 1 次 | 第 2 次 | 第 3 次 | 说明 |
| --- | --- | --- | --- | --- |
| 前 4 个定位点（含首个匹配）墙钟 | 122 ms | 121 ms | 131 ms | 约 30 ms/点：样本 → FMM 子进程 → 匹配结果 |
| 拖离路线到新路线发布 | 4 模拟秒 / 131 ms | 4 / 132 ms | 4 / 151 ms | 模拟秒受 3 s 偏航确认规则约束；墙钟为本步骤计算耗时（不含等待） |
| 重算后到达（4×） | 71 步 / 2202 ms | 71 / 2267 ms | 71 / 2252 ms | 每步 = 1 模拟秒 |
| 正确性 | 通过 | 通过 | 通过 | 匹配点在主路上且偏离 < 15 m；拖到平行路后新路线起点在平行路；松开后沿新路线到达 |

- 样本只有 3 次，不报告 P95；峰值内存、UBODT 生成时间未单独测量（`state.ubodtMs` 未导出到本用例）。
- 观察：拖动是瞬移，窗口里仍有旧路线上的点，HMM 会把第一批新点匹配到最近可达的节点（实测 114.304，比真值西偏约 48 m）；单行道反方向一侧（114.3015）会被匹配到连接口 114.303 附近，约 144 m。属于 FMM/HMM 的拓扑约束，不是本次代码缺陷。
- 未测：交互帧率、拖动到画面更新的延迟、GPS 图层绘制开销。

## 与 Navit 的比较

| 项 | 结论 | 依据 / 恢复条件 |
| --- | --- | --- |
| 模拟定位驱动导航 | 受阻未测 | Navit 0.5.7 可用 `vehicle_demo` 或 `vehicle_file`（NMEA）驱动导航，但本机只有发行包、无源码，无法在定位→吸附（tracking）内部计时；外部只能测整个程序。恢复：取得 0.5.7 源码自行编译并加计时点，负责人 1/4 |
| 偏航重算 | 受阻未测 | Navit 的路线跟踪/重算发生在 `route`/`tracking` 内部，无源码不能取同口径计时；也未在本机 GUI 实测“偏航到新路线”的时间 |
| 地图匹配算法 | 不可比 | 本组为窗口 FMM/HMM；Navit tracking 为基于当前位置的路段吸附，算法与输入窗口不同 |

不计算任何相对 Navit 的倍数。
