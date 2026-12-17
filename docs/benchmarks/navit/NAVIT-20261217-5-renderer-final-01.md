# 5 号第四次作业 LinuxRenderer 性能与内存记录

报告 ID：`NAVIT-20261217-5-renderer-final-01`

日期：2026-12-17（Asia/Shanghai）

负责人：5 号

对标状态：**受阻（未测）**

## 1. 范围与基线

- 模块与本次变更：LinuxRenderer 的 Navit 结构对齐、显示顺序、视口裁剪、明暗主题导航卡、帧/缓存内存统计及 Linux 采集脚本。
- 本组基线：`cdcabc5`（`main`，即 `codex/member-5/navit-fifth` 起点）加本轮未提交修改；正式入口为 `p1_renderer`、`p1-renderer-tests`，可选基准为 `p1-renderer-benchmark`。
- Navit 来源：本地只读参考仓库 `https://github.com/navit-gps/navit`，提交 `a27e0abef3a317d706ddee52779d114beb3cd377`。
- 关联旧报告：`NAVIT-20261101-5-renderer-01`。旧报告中的 Windows 数据仅作历史冒烟，不与本次混算。
- 源码边界：Navit 为 GPL v2；本轮没有复制 Navit 源码，只参考 `graphics_methods`、显示列表/裁剪、`draw_mode_begin/end` 单帧周期和 Qt 后端呈现结构。

## 2. Navit 对应能力核查

已核对 Navit 提交 `a27e0abef3a317d706ddee52779d114beb3cd377` 的以下实现：

- `navit/graphics.h:113` 定义 `graphics_methods`，统一暴露 `draw_mode`、`draw_lines`、`draw_text`、`draw_image` 等后端入口；
- `navit/graphics.c:1054` 说明 `draw_mode_begin` 后绘制、`draw_mode_end` 完成一帧；折线路径在显示列表裁剪后绘制；
- `navit/graphics/qt5/graphics_qt5.cpp:403` 用 `QPainter::drawPolyline` 绘制线；`:490` 处理文字；`:582` 的 `draw_image` 实际调用 `QPainter::drawPixmap`；`:643` 处理绘制周期；
- `navit/graphics/qt5/QNavitWidget.cpp:59` 递归绘制覆盖层，`:80` 的 `paintEvent` 将缓存位图呈现到控件。

本项目用 `LinuxRenderer::requestRender/render` 接收 `MapScene` 与 `NavigationSnapshot`，用 `QThreadPool/QFutureWatcher` 异步生成 `QImage`，在 `MapCanvas::paintEvent` 呈现。由于本项目图像载荷是 `QImage`，瓦片绘制对应 `QPainter::drawImage`，这是与 Navit `drawPixmap` 的等价映射，不是代码复制。

## 3. 正确性与非目标平台冒烟

Windows 11 + Qt 6.12.0 + MinGW GCC 13.1.0 Release 临时独立工程编译了当前 `MapScene`、`MockMapScene`、`LinuxRenderer`、渲染测试和基准程序，编译成功。`p1-renderer-tests-smoke` 列出并执行 6 个测试函数，退出码 0：

1. 完整场景绘制瓦片、路线、标记和导航层；
2. CachedBase 命中底图缓存、Immediate 不命中；
3. 瓦片内容变化会改变底图缓存键；
4. 无效尺寸、瓦片、路线、坐标被拒绝；
5. 导航覆盖层改变输出，明暗主题输出不同；
6. 异步请求只交付最新结果。

此冒烟只证明代码能够编译且测试逻辑通过，**不是统一 Ubuntu 24.04 / Qt 6.4.2 验收，也不是 Navit 性能比较**。Windows 不读取 Linux `/proc/self/status`，基准中的 `processPeakRssKiB` 为 `-1`；冒烟 JSON 仅作为构建证据保存。

## 4. 统一性能方法（待执行）

双方必须在同一台统一 Ubuntu 桌面虚拟机、同一分辨率与图形后端、相同或同源转换数据、相同视野/缩放/图元密度下分别运行。计时边界固定为“完整场景已给齐 → 生成可呈现帧”，导入、算法、磁盘解压和模拟网络不包含在帧耗时内。预热 5 帧，正式 50 帧，记录 P50/P95、由 P50 换算的等效 FPS、缓存命中、帧/缓存图像字节和单模式单进程 `VmHWM`。

本组命令：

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

Navit 需使用同一区域/视野和内容密度配置运行；不能把 Navit 的整机启动、地图预处理或不同图形后端耗时填入帧耗时。双方数据映射与原始采样完成前不计算差值或倍数。

## 5. 修改前后与 Navit 对比

| 场景 / 指标 / 单位 / 优劣方向 | 本组修改前 | 本组修改后 | Navit | 差值 / 相对变化 | 限制与证据 |
| --- | --- | --- | --- | --- | --- |
| 同源场景帧耗时 P50/P95（µs，越低越好） | 未测 | 未测 | 未测 | 未计算 | 缺统一 Ubuntu 构建与 Navit 同场景运行 |
| 等效 FPS（越高越好） | 未测 | 未测 | 未测 | 未计算 | 仅计划由 P50 换算，不能把等效值写成显示刷新率 |
| 单模式进程峰值 RSS（KiB，越低越好） | 未测 | 未测 | 未测 | 未计算 | 必须单模式单进程；Windows 冒烟值为 `-1` |
| 帧图像内存（B，仅供容量核算） | 未测 | 未测 | 未测 | 不计算优劣 | 只表示图像缓冲区，不是系统工作集 |

不得用 Windows 冒烟的毫秒值、估计 FPS 或文献数字填入上表。

## 6. 受阻原因、恢复步骤与关联记录

- 受阻原因：本轮环境为 Windows；没有可执行统一 Ubuntu 24.04 / Qt 6.4.2 / GCC 13.3.0 构建、同一虚拟机内的 Navit 基线及同源可比场景。
- 恢复步骤：在统一虚拟机更新该分支，完成 Release 配置/构建/测试，分别运行两个渲染模式；按 `docs/navit-benchmark.md` 第 3 节建立 Navit 同场景基线，补入原始 JSON、双方版本/配置/资源与逐项差值。
- 真实截图与 3–5 分钟录像：在 Linux 桌面运行 `tools/capture-linux-final.sh`，人工完成导入、设置起终点、规划路线、开始导航、暂停/继续、倍速、偏航或到达；缺失录像时保留脚本和未测状态，不以拼接或 Windows 截图冒充。
- Linux 功能状态与性能对标状态分开：功能代码已完成但统一环境未实测；本报告保持“受阻（未测）”，模块整体不能据此标为已完成。
- 关联记录：`docs/assignment-4-renderer-final.md`、`project.md`、`README.md` 和本报告的 Windows 冒烟证据。
