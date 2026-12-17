# 5 号第四次作业：渲染性能、内存、UI 与 Linux 证据

日期：2026-12-17。负责人：5 号。

## Navit 源码对照

本次读取了 Navit `a27e0abef3a317d706ddee52779d114beb3cd377`（2026-12-11）源码，以下文件作为实现参考：

- `navit/graphics.h`：`graphics_methods` 用统一接口描述绘制周期、线条、多边形、文字和图像。
- `navit/graphics.c`：维护显示内容、图层顺序、显示列表和 `draw_mode_begin/end` 提交周期，并在折线绘制前做裁剪。
- `navit/graphics/qt5/graphics_qt5.cpp`：Qt 后端使用 `QPainter` 的 `drawPolyline`、`drawPath`、`drawPixmap` 和 `drawText`，在 `draw_mode_end` 结束本帧。
- `navit/graphics/qt5/QNavitWidget.cpp`：将后端缓存的位图及覆盖层呈现到 Qt 控件。

Navit 采用 GPL v2。本项目不复制其源码，只在 C++17/Qt 6 的结构和绘制顺序上对齐：

| Navit 结构 | 本项目对应实现 |
| --- | --- |
| `graphics_methods` | `LinuxRenderer::render/requestRender` |
| `draw_mode_begin/end` | 准备场景与图元顺序，生成完整 `QImage` 后一次性发布 |
| 图片/位图绘制 | Navit 使用 `QPainter::drawPixmap`；本项目渲染目标是 `QImage`，等价使用 `QPainter::drawImage` 绘制瓦片 |
| 折线绘制 | `QPainterPath/QPen` 绘制路线 |
| Qt 控件呈现 | `MapCanvas::paintEvent` 显示 `frameReady` 图像 |
| 异步加载 | `QThreadPool/QFutureWatcher` 与最新 `requestId` 去重 |

## 第四次代码完善

- 用排序索引构建图元显示顺序，不复制瓦片、路线和标记的载荷容器；瓦片图像仍依赖 `QImage` 隐式共享。
- 跳过完全位于当前逻辑画布外的瓦片、路线和标记；标记裁剪保留圆点和可选文字标签的安全边距。
- 导航卡支持明暗主题，深色地图使用深色表面和高对比文字。
- `RenderStats` 新增 `frameBytes` 和 `baseCacheBytes`，地图画布暴露隐藏诊断属性，不增加可见性能面板。
- 基准程序统计 P50/P95、等效 FPS、帧内存、底图缓存内存和 Linux `VmHWM` 峰值 RSS；两种渲染模式需分进程运行才能比较 RSS。
- 新增 Linux 截图/录屏脚本，可一次执行真实 Qt 控件截图、导航业务截图、分进程渲染基准及可选桌面录像。

## 构建与性能采集

在 Ubuntu 24.04 / Qt 6.4.2 虚拟机的工程根目录运行：

```bash
mkdir -p docs/verification/assignment4-member5
cmake -S . -B build-renderer-final -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-13 \
  -DP1_BUILD_RENDERER_BENCHMARK=ON
cmake --build build-renderer-final -j1
QT_QPA_PLATFORM=offscreen ./build-renderer-final/src/pal/linux/renderer/p1-renderer-benchmark \
  cached-base > docs/verification/assignment4-member5/renderer-cached-base.json
QT_QPA_PLATFORM=offscreen ./build-renderer-final/src/pal/linux/renderer/p1-renderer-benchmark \
  immediate > docs/verification/assignment4-member5/renderer-immediate.json
```

基准输出字段：

- `medianUs`、`p95Us`：逐帧背景绘制耗时；
- `medianFps`：由中位数换算的等效 FPS；
- `cacheHits`：底图缓存复用次数；
- `frameBytes`、`baseCacheBytes`、`imageBufferBytes`：帧、底图缓存和二者图像缓冲区总字节数，不等同于系统工作集；
- `processPeakRssKiB`：Linux `/proc/self/status` 的 `VmHWM`，只在单模式单进程运行时用于该模式比较。

默认不传参数会依次运行两种模式，但此时 `processPeakRssKiB` 是整次进程峰值，不能分别归因给任一模式。用于报告时必须按上面示例分成两个进程。

## Linux 截图与视频

```bash
bash tools/capture-linux-final.sh build-renderer-final
```

默认生成应用页面截图和 `business-workflow` 地图/导航截图。需要录制 3 分钟演示时：

```bash
P1_VIDEO_SECONDS=180 P1_VIDEO_SIZE=1920x1080 \
  bash tools/capture-linux-final.sh build-renderer-final
```

脚本会启动程序并录制桌面，期间应演示导入地图、设置起终点、规划路线、开始导航、暂停/继续、倍速、偏航或到达。纯 Wayland 会话若没有 X11 DISPLAY，使用 GNOME/Wayland 自带录屏工具。

本机 Windows Qt 6.12 只用于代码级冒烟：渲染模块及 6 项渲染测试编译通过，基准程序两种单模式可生成 JSON；Linux `VmHWM` 在 Windows 上返回 `-1`，这些数据不作为性能结论。

## 验收边界

本文件给出代码、指标字段和 Linux 采集流程。最终性能数字必须由统一 Ubuntu 虚拟机实际运行得到，并写入 Navit 对标报告 `NAVIT-20261217-5-renderer-final-01`；当前报告状态为受阻（未测），不填写推测值。
