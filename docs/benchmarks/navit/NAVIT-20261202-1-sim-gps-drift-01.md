# NAVIT-20261202-1-sim-gps-drift-01

日期：2026-12-02（Asia/Shanghai）。负责人：1（跨模块：地图交互主责 5，模拟定位主责 4）。对标状态：**本组部分已测；Navit 受阻 / 部分不适用**。

## 范围

地图页“导航”按钮启动的模拟导航中，新增两项能力：

| 能力 | 本组实现 | Navit 0.5.7 对应能力 |
| --- | --- | --- |
| 模拟 GPS 漂移点 | `src/navigation/GpsDriftModel.*`：Gauss-Markov 慢漂移 + 白噪声 + 多路径跳点，Boost.Geometry Vincenty 偏移；1 Hz，地图保留最近 24 个 | `vehicle_demo` 插件沿路线移动演示车辆。发行包无源码，无法核实是否带随机扰动（`libvehicle_demo.so` 导入了 `rand` 符号，用途未知），未见公开的漂移参数 |
| 拖动当前位置图标沿路线行进 | `MapCanvas` 拖动 → `NavigationSimulation::nearestTravelledM/seekTo`（复用 `DEC-20261201-1-route-progress-01` 的 R*-tree + `closest_points`，投影用 4 号 `GeoProjector`） | `libgui_internal.so` 含 “Set as position (and deactivate vehicle)” 菜单字符串：点选设置位置，不是拖动，也不吸附路线（据字符串推断，未在本机运行核验） |

## 环境

Ubuntu 24.04.5 LTS（本机桌面，非统一 VM）、i7-13620H 8 线程、9.7 GiB；GCC 13.3.0、CMake 3.28.3、Qt 6.4.2、Boost 1.83.0；`-O2 -DNDEBUG`；单线程；桌面空闲。本组基线：`4a4f9c4` 加本次未提交修改。Navit：`/home/abt/navit`，`navit 0.5.7+git:xdevxgitxnotxfound-` 发行包，无源码。

## 本组结果

| 指标 | 值 | 方法 |
| --- | --- | --- |
| `GpsDriftModel::sample()` 单次耗时 | 中位 325.6 ns（7 轮，每轮 200000 次；最小 321.0、最大 333.4 ns） | `gps_bench.cpp`（本目录），链接 `build/src/navigation/libp1_navigation.a`；`/usr/bin/time -f %M` |
| 基准进程峰值 RSS | 4100 KiB | 同上，含进程本身 |
| 吞吐 | 约 3.07×10⁶ 点/秒 | 由中位耗时换算；应用中只需 1 Hz × 倍速（最多 16） |
| 漂移统计 | 默认参数、20000 点：单轴 RMS 在 3.2–5.2 m 内（理论 4.18 m）；相邻点位移远小于总误差；Vincenty 正解偏移与模型误差差 < 1 mm | `navigation-simulation` CTest `gpsDriftStatisticsAndGeodesicOffset` |
| GPS 图层绘制开销 | 未测 | 绘制在 `draw()` 内与其他叠层一起完成，没有单独计时点；24 个径向渐变圆 + 1 个精度圈。恢复：在 `drawGpsCloud` 前后加计时或离屏基准，负责人 1/5 |
| 拖动响应延迟 | 未测 | 自动化测试只验证结果（吸附、到达、回退）；鼠标事件到新帧发布的延迟未测量 |

复现：

```bash
g++ -O2 -DNDEBUG -std=c++17 -Isrc docs/benchmarks/navit/NAVIT-20261202-1-sim-gps-drift-01/gps_bench.cpp build/src/navigation/libp1_navigation.a -o /tmp/gps_bench && /usr/bin/time -f "peakRSS_KB=%M" /tmp/gps_bench
```

## 与 Navit 的比较

| 项 | 结论 | 依据 / 恢复条件 |
| --- | --- | --- |
| 模拟定位点生成 | 受阻未测 | Navit 只有发行包，无法在 `vehicle_demo` 内部计时，也无法确认它是否产生漂移；外部只能测整个程序。恢复：取得 0.5.7 源码自行编译并加计时点，负责人 1/4 |
| 漂移质量（误差分布） | 不可比 / 受阻 | 本组漂移为显式统计模型；Navit 是否有扰动未知。若取得源码且确有扰动，再在同一路线比较误差分布 |
| 手动设置车辆位置 | 受阻未测 | Navit 为菜单点选、本组为拖动吸附，交互不同；未在本机运行 Navit GUI 计时 |

不计算任何相对 Navit 的倍数。
