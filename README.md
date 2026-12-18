# P1 Linux 导航项目

**组名：Linux 端导航应用开发组（Linux PAL 适配）。**

5 人使用 C++、Qt Widgets / OpenGL ES 和 CMake 开发 Linux 导航应用，集成 A*/HMM，完成渲染、语音、存储、定位四项 PAL 适配，并与 G6 联调。当前版本 1.0.0（第 4 次作业完整版）：数据导入、地图导航（A* 规划 + FMM 匹配 + 偏航重算）、本地中文语音、收藏/历史/偏好、离线数据包均已集成到同一程序。使用方法见 [用户手册](docs/user-manual.md)，接口见 [API 文档](docs/api.md)；各次作业的验收状态见下文与 [project.md](project.md)。

## 第一次作业：应用框架

根目录 `CMakeLists.txt` 是 Qt Creator 工程入口。窗口、页面导航、明暗主题、文件选择占位页、公共组件演示和模块页面替换已实现；详细构建步骤、关键函数与 2/3/4/5 号交接入口见 [基础框架说明](docs/assignment-1-framework.md)。标准 OSM 导入已由 1 号授权装配，支持 PBF、OSM XML、gzip/bzip2 压缩，后台用 libosmium 提取 POI、道路和面并保存 SQLite 缓存（POI 只入库，不在地图上显示），详见 [导入说明](docs/osm-import.md)。

在团队 Ubuntu 虚拟机的工程目录中执行：

```bash
bash tools/verify-environment.sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=/usr/bin/g++-13
cmake --build build -j1
ctest --test-dir build --output-on-failure
./build/p1-navigation
```

## 第二次作业：应用集成

团队整合版将 2 号 OSMX 源码、3 号 Boost A*/FMM 适配层、4 号异步规划桥和 5 号 LinuxRenderer 纳入同一根工程；导入页保留标准 OSM/PBF 与 OSMX 两条真实路径，地图页仍明确标注 Mock。默认开启真实 A* 对接与 FMM 适配层构建，需补齐 Boost 头文件；真实 HMM 运行另需配置外部 FMM 程序、网络和 UBODT。构建方法、验证证据及未贯通能力见 [团队整合说明](docs/assignment-2-team-integration.md)。算法调用页面、监控及真实数据到算法/地图的转换仍待完成，不把共同构建通过等同完整作业验收。

## 第三次作业：导航仪表盘与模拟回放

地图页消费真实 A* 路线，使用开源 Boost.Geometry Vincenty 策略计算球面距离、沿线位置和航向，生成来源为 `mock` 的导航快照，显示当前位置、转向提示、速度、剩余距离和预计时间，并提供开始、暂停/继续、停止及 `1× / 2× / 4×` 回放。演示流程、线程边界和验证状态见 [导航仪表盘说明](docs/assignment-3-navigation-ui.md)。

第二次、第三次作业采用的开源代码、许可证和“5 号是否自行实现算法”的边界见 [开源代码使用说明](docs/open-source-usage.md)。

在更新的 Ubuntu 工程中重新配置一次，然后构建运行：

```bash
cd /mnt/d/navigation/navigation
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=/usr/bin/g++-13
cmake --build build -j1
./build/p1-navigation
```

进入“地图”，右键设置起点和终点，点击“导航”（无路线时先规划）。导航中的车辆位置来自“模拟 GPS → FMM 地图匹配”，偏航重算也依赖 FMM，因此需要外部 FMM 程序 `fmm` 与 `ubodt_gen`：

```bash
sh tools/build-fmm-backend.sh "$HOME/fmm-backend"      # 一次性构建到任意前缀
cmake -S . -B build -DP1_FMM_BACKEND_DIR="$HOME/fmm-backend/bin"
```

应用按 环境变量 `P1_FMM_EXECUTABLE`/`P1_UBODT_EXECUTABLE` → 程序旁 `../libexec` → 构建时的 `P1_FMM_BACKEND_DIR` → `PATH` 查找；都找不到时，导航栏显示“无法地图匹配”，地图左下角提示上面的配置方法（只显示真实位置与 GPS 点，不显示车辆、不会重算）。

只验证地图、A*/FMM 和导航仪表盘、暂时没有语音资源时，可在首次配置命令末尾加
`-DP1_BUILD_VOICE=OFF`。此时“语音助手”入口禁用，其他导航功能不受影响；默认仍构建完整语音模块。

## 第三次作业：存储适配（StorageAdapter）

2 号新增存储 PAL `p1_storage`：SQLite 保存用户偏好/收藏/历史，本地文件系统保存离线资源包；离线包用目录 + `manifest.json`（逐文件长度/SHA-256），安装走暂存目录 + 原子改名，`cmake --install` 把 `resources/offline/` 安装到 `share/p1-navigation/offline` 随程序分发。公共契约见 `include/contracts/StorageAdapter.h`，命令行 `p1-storage-cli`（info/packages/prefs/favorites/history/bench），CTest `storage-adapter`。**本机 Qt 6.11 预检 20/20、0 warning；统一 Ubuntu/Qt 6.4.2 构建与 CTest 尚未执行**，G7/X07 下载/更新协议待确认。详见 [存储适配说明](docs/storage-adapter.md)。

## 第四次作业：渲染性能、内存与 Linux 证据

5 号按 Navit `a27e0abef3a317d706ddee52779d114beb3cd377` 的 `graphics_methods`、显示顺序、`draw_mode` 单帧提交和 Qt 图片/路径绘制结构完善 LinuxRenderer：图元按索引排序并裁剪画布外内容，导航覆盖层适配明暗主题，渲染统计新增帧与缓存内存。基准程序按进程分出 P50/P95、等效 FPS、图像内存和 Linux 峰值 RSS；`tools/capture-linux-final.sh` 负责应用截图、地图/导航截图、分进程渲染基准及可选桌面录像。实现映射和复现步骤见 [第四次 LinuxRenderer 交付](docs/assignment-4-renderer-final.md)，对标状态见 [`NAVIT-20261217-5-renderer-final-01`](docs/benchmarks/navit/NAVIT-20261217-5-renderer-final-01.md)。Windows Qt 6.12 代码冒烟已通过；统一 Ubuntu 性能与 Navit 同场景比较仍受阻未测，不填写推测数字。

## 第四次作业：最终集成、用户系统、语音完善与启动性能（1 号）

1 号新增“收藏历史”与“离线数据”两个页面：收藏/历史/偏好经 2 号 `UserStore` 存入本机 SQLite、重启保留；离线包安装、校验、删除与从本地/`file://` 仓库增量更新经 2 号 `AsyncStorageService` 在后台执行。语音可“导航到 + 收藏名”、重新规划、缩放、开关播报，暂停/继续/停止作用于地图页真实导航。启动时首帧后恢复上次地图，非首屏页面延迟创建。Release 构建与安装：

```bash
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DP1_FMM_BACKEND_DIR="$HOME/fmm-backend/bin"
cmake --build build-release -j"$(nproc)"
cmake --install build-release --prefix "$HOME/p1-navigation"
```

统一 Ubuntu 上全量 CTest 37/37 通过；启动到窗口可见中位 158 ms（修改前 162 ms，Navit 0.5.7 为 51 ms），见 [`NAVIT-20261218-1-startup-user-01`](docs/benchmarks/navit/NAVIT-20261218-1-startup-user-01.md)。设计、关键函数、跨模块影响与限制见 [1 号第 4 次作业说明](docs/assignment-4-member1-final.md)。

## 统一开发环境

五人统一在 **Linux 桌面虚拟机**中开发和验证：Ubuntu Desktop **24.04 LTS（noble，amd64）**、Qt **6.4.2**、GCC/G++ **13.3.0**、CMake **3.28.3**（C++17）。安装、版本核对与复现步骤见 [统一开发环境](docs/development-environment.md)。1 号本机已完成虚拟机安装、版本核对、Qt 桌面窗口与 Qt Creator 构建验证；其他成员待复现，见 [实测记录](docs/environment/member-1-2026-10-26.md)。

## 团队分工

| 组员 | 主要职责 |
| --- | --- |
| 1 | Qt 框架/公共 UI、CMake 与发布、用户页面、LinuxVoiceAdapter（TTS/ASR/FFI） |
| 2 | 导入、StorageAdapter（SQLite/文件）、离线包、用户本地数据 |
| 3 | C++ A*/HMM 集成、异步任务、算法调用页与性能监控 |
| 4 | LocationAdapter（GeoClue2/权限）、导航/偏航/模拟回放、G6 联调报告 |
| 5 | LinuxRenderer（Qt Widget/OpenGL ES）、地图交互与仪表盘 |

## 提示词框架

UI 设计与实现统一遵循 [design.md](design.md)：包含 Clay 风格明暗配色、字体、留白、组件样式、地图工作台及第一次作业数据导入页面规范。涉及 UI 时先读此文档；当前公共主题与应用外壳已按规范编写，业务导入已接入，地图和导航仍待接入。

新对话可以使用 [prompts/README.md](prompts/README.md)：按“通用开场 + 本人职责 + 本次流程”组合，覆盖五人模块开发、算法方案对比、跨组联调、排错与验收。

例如：`我是 P1 Linux 组员 2，请使用 prompts/start.md、members.md 的 2 号职责和 workflows.md 的模块开发流程，处理本次数据导入任务。`

## 开始工作

1. 阅读 [当前任务书摘录](docs/linux-assignment-reference.md) 与 [project.md](project.md)，确认环境、职责、验收和跨组接口。
2. 阅读 [AGENTS.md](AGENTS.md)，向 AI 说明组员编号和具体任务；查看 [AI 历史日志](ai_log.md) 与 [方案抉择记录](decision_log.md)。
3. 各模块先使用公共契约和固定样例独立开发，完成后联调；算法方案试验与决策按记录模板保留证据。

推荐开场：`我是 P1 Linux 组员 3。请阅读项目规划、协作规则和方案抉择记录，再处理 C++ 算法集成任务。`

支持 AGENTS.md 的工具应读取根目录规则；其他工具请手动附加相关文件。构建步骤与实际验证状态见基础框架说明，未完成的验收不得按示例命令视为通过。最终产物为 Linux 可执行程序及完整 CMake 工程，附运行截图、3–5 分钟 Linux 视频与 G6 联调报告。

旧平台任务摘录仅供历史参考，当前 P1 范围以新 PDF 为准。
