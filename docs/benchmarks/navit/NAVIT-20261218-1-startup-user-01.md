# NAVIT-20261218-1-startup-user-01：应用启动与用户系统（第 4 次作业）

```text
报告 ID / 日期（Asia/Shanghai）/ 负责人 / 对标状态：NAVIT-20261218-1-startup-user-01 / 2026-12-18 / 1 号 / 部分（启动至窗口可见：本组前后与 Navit 已测；地图绘完、收藏操作：Navit 受阻未测；冷缓存未测）
模块、功能子项、本次变更与报告范围：最终集成与启动性能（非首屏页面延迟创建、首帧后恢复上次地图）、用户系统（收藏/历史/偏好经 2 号 UserStore）。范围：冷启动到窗口可见、首帧、恢复地图首帧/完整、内存；用户数据单行操作耗时（本组）。
本组提交、未提交变更及正式入口；关联决策/旧报告 ID：基线 fa29d9c（仅加入 src/navigation/CMakeLists.txt 的 p1_geo_projector 链接修复，使 BUILD_TESTING=OFF 可构建）；新版 = fa29d9c + 本轮 1 号第 4 次作业未提交修改；入口 build/p1-navigation。无第 7 节关键算法抉择（启动优化只改页面创建时机，不改算法）。
Navit 来源、精确版本/提交或包修订、共同基线 ID（如有）：Navit 0.5.7 CPack 发行包 navit-linux-v0.5.7.sh（sha256 1bf25cd1…0483e），`navit -v` 报告 0.5.7+git:xdevxgitxnotxfound；与 NAVIT-20261111-1-* 系列为同一安装，无源码。
双方构建模式/选项、依赖/插件、配置路径与校验值：本组 Release（-O2），Qt 6.4.2、GCC 13.3.0，二进制 sha256 见 raw/environment.txt；Navit 发行包二进制 sha256 8a97e31b…2b3922c，配置 /home/abt/navit/share/navit/navit.xml（sha256 4caf8913…b76e，gtk_drawing_area + internal GUI），地图 ~/.navit/maps/hubei.bin（54,596,924 B，sha256 58b9fb64…f222），启动位置取 ~/.navit/center.txt（上次位置，武汉城区，不入库具体值）。
宿主与虚拟机资源、OS/工具链、图形/音频/定位后端和后台负载：Ubuntu 24.04.5 LTS 桌面，内核 7.0.0-44，8 vCPU（宿主 i7-13620H），内存 9.7 GiB，GNOME Wayland 会话，1536×864；外部计时双方均走 Xwayland（本组 QT_QPA_PLATFORM=xcb，Navit GTK 默认 X11）；进程内打点走 Wayland 原生平台。软件渲染/虚拟显卡，未单独控制后台负载（仅桌面常驻进程）。
Navit 对应能力、核查依据、等价任务与不可比边界：等价子任务“启动到主窗口可见”（双方都是 X 顶层窗口 IsViewable，同一工具测）。Navit 启动即打开 hubei.bin 并显示上次位置，对应本组“恢复上次地图”；但 Navit 无对外的“地图绘完”事件、发行包无源码计时点，地图绘完时间受阻未测。收藏：Navit 有 bookmarks（~/.navit/bookmark.txt 文本），能力对应，但无可外部计时的接口，受阻未测。
输入来源/版本/规模/校验、坐标/单位、转换步骤与差异：同源 hubei-261109.osm.pbf（sha256 da2b0200…）。本组恢复用导入缓存 d08fd759-….sqlite（271,568,896 B，标准 OSM 要素缓存）；Navit 用 maptool 生成的 hubei.bin。数据格式/内容组织不同，内存只能各自如实记录，不作“同工作量”比较。恢复中心武汉 114.305,30.593（公共地标，非私人轨迹）。
正确性/质量要求、参考结果、通过/总数、误差及失败原因：120 次启动全部成功（6 场景 × 20，failures 0）；恢复场景 20/20 达到“画布含真实路网且可见瓦片全部就绪”；功能正确性另见 CTest 37/37（含 user-system 7 项用例）。
场景、计时起止、预处理/运行边界与冷/热缓存：热缓存（每场景先预热 3 次）。外部：fork 前 CLOCK_MONOTONIC → 本进程顶层窗口 IsViewable 且 ≥200×200；可见后等 3 s 读 VmRSS/VmHWM。内部：/proc 进程起点 + QElapsedTimer 分段（qtReady、窗口构造、首次曝光后一轮事件循环 = 首帧、恢复地图首帧、可见瓦片完整）。导入/maptool 预处理不计入（双方都用已就绪数据，预处理成本见 NAVIT-20261101-1-osm-import-01）。
测量工具/版本、命令/脚本、预热/重复次数、次序、超时与统计方法：tools/bench/window_ready.c（libX11，gcc -O2）、tools/bench/startup-benchmark.sh；每场景预热 3、正式 20 次，场景顺序 Navit → 基线 → 新版无恢复 → 新版恢复 → 内部无恢复 → 内部恢复；超时 30 s（外部）/60 s（内部）；中位数与 P95（最近秩）。基准用临时用户数据目录（P1_STORAGE_DATA_DIR），不读写真实用户偏好。
本组修改前后结果（性能相关变更时；其余说明不适用）：见下表“前后”行：窗口可见中位 162.2 → 157.8 ms（−4.4 ms，−2.7%），P95 185.9 → 189.9 ms；属测量波动范围，结论为“新增两个页面、用户系统和存储初始化后启动不退化”。
比较结论、适用范围、差距与改进计划：见第 3 节。
未测/不适用/不可比项、证据或原因、责任人与恢复/补测步骤：见第 4 节。
报告、原始逐次数据、日志、配置与脚本的位置/校验值：本目录 raw/*.jsonl（逐次）、raw/summary.txt、raw/environment.txt；脚本 tools/bench/。
project.md / decision_log.md / ai_log.md 的引用与下一步：project.md 1 号第 4 次作业完成记录；decision_log 无新条目（无第 7 节抉择）；ai_log 1 号第 4 次作业条目。
```

## 1. 指标表（热缓存，20 次）

| 场景 / 指标 / 单位 / 优劣方向 | 本组值 / 样本数 | Navit 值 / 样本数 | 差值 / 相对变化 | 正确性、质量、失败/超时及可比性限制 | 原始证据 |
| --- | --- | --- | --- | --- | --- |
| 启动到窗口可见（新版，恢复上次地图）/ ms / 越小越好 | 中位 158.8，P95 176.5 / 20 | 中位 51.1，P95 67.7 / 20 | +107.7 ms（中位） | 同一工具、同一 X 服务器；窗口可见时双方地图都可能尚未绘完；0 失败 | raw/p1-window-restore.jsonl、raw/navit-window.jsonl |
| 启动到窗口可见（新版，`--no-restore`）/ ms / 越小越好 | 中位 157.8，P95 189.9 / 20 | 同上 | +106.7 ms（中位） | 恢复在首帧之后的工作线程进行，所以有无恢复的窗口时间相同 | raw/p1-window-norestore.jsonl |
| 前后：启动到窗口可见（基线 fa29d9c）/ ms | 基线中位 162.2，P95 185.9 / 20 → 新版 157.8 / 189.9 | — | −4.4 ms（−2.7%），P95 +4.0 | 新版多 2 个页面、用户数据库与偏好读取，仍不退化；差值在波动范围内 | raw/p1-baseline-window.jsonl |
| 可见后 3 s 常驻内存（恢复湖北地图）/ KiB / 越小越好 | 中位 272,734，P95 282,820 / 20 | 中位 35,584，P95 35,632 / 20 | +237,150 KiB（约 7.7 倍） | **不同工作量**：本组载入武汉周边路网（Boost.Graph + R 树）与瓦片金字塔，Navit 只 mmap 二进制地图按需读；不作同口径效率结论，见第 3 节差距 | 同上 |
| 可见后 3 s 常驻内存（无恢复）/ KiB | 中位 106,222（基线 104,396） | 35,584 | 新版比基线 +1,826 KiB | 新增页面与用户存储约 1.8 MiB | raw/p1-window-norestore.jsonl |
| 进程内：窗口构造（storageReady→windowConstructed）/ ms | 约 53（中位 115.6−62.1 qtReady 及存储 0.4） / 20 | 不适用（无源码计时点） | — | 各页构造：数据导入 16、组件预览+设置 8、语音 7、地图 5.4、收藏历史 1.5、离线数据 1.2、算法实验延迟创建 0.005 | raw/p1-internal-*.jsonl `windowTrace` |
| 进程内：首帧 / ms（Wayland） | 恢复 190.8 / P95 198.0；无恢复 234.1 / P95 245.4 | 不适用 | — | 两者计时定义相同（首次曝光后下一轮事件循环）；无恢复首帧更晚的原因本轮未分析 | 同上 |
| 进程内：恢复地图首帧（含真实路网）/ ms | 中位 295.5，P95 309.9 / 20 | 未测（无事件） | 不计算 | 20/20 成功 | raw/p1-internal-restore.jsonl |
| 进程内：恢复地图完整（可见瓦片就绪）/ ms | 中位 485.9，P95 506.1 / 20 | 未测 | 不计算 | 20/20 成功 | 同上 |
| 进程内峰值内存（Wayland）/ KiB | 恢复 279,466；无恢复 205,138 | — | — | Wayland 原生平台比 xcb 多约 100 MiB（平台插件/EGL），不与外部 xcb 数值混比 | 同上 |
| 收藏添加 / ms/条；收藏列表 202 条 / ms | 0.191；0.128（单次测试运行） | 未测 | 不计算 | 来自 tests/UserSystemTests.cpp `favoritesAndHistoryService`，SQLite 单行事务 | CTest user-system 输出 |
| 吞吐量 | 不适用 | 不适用 | — | 启动是单次事件，没有吞吐量意义 | — |

开发期补充（少量样本，未保存原始数据，仅作方向参考）：“算法实验”“组件预览”改为首次打开才创建前，窗口构造约 70 ms，之后约 54 ms；正式 20 次测量只覆盖改后版本。

## 2. 正确性

- 6 个场景 120 次全部正常退出（外部 SIGTERM 2 s 内退出，内部按 `endedBy` 结束），恢复场景全部到达 `restoredMapComplete`。
- 恢复后地图页显示的是上次导入的湖北缓存与武汉中心（user-system 测试 `favoriteNavigationRecordsHistoryAndRestores` 用临时数据验证“重启后恢复”路径）。

## 3. 结论、差距与改进计划

1. **启动到窗口可见本组慢约 107 ms（中位 158 vs 51 ms）。** 进程内分解：进入 main 前动态链接约 15–25 ms、Qt 初始化到 qtReady 约 62 ms、窗口构造约 53 ms、首次曝光约 50 ms（Wayland）。Navit 为 GTK + C，单一页面。改进计划（1 号）：数据导入页（16 ms）与组件预览/设置（8 ms）可继续延迟创建；语音页（7 ms）推迟到首帧后初始化语音资源；预计还可减少 20–30 ms，未实测前不承诺。
2. **新版相对基线不退化**（−2.7%，P95 +4 ms），新增用户系统与离线页面的启动成本约 2.7 ms、内存约 1.8 MiB。
3. **恢复地图后内存约 266 MiB，Navit 35 MiB**，不是同一工作量：本组把恢复区域路网建成可规划/可匹配的内存图，并生成瓦片金字塔；Navit 按需读取 mmap 的二进制地图。差距真实存在，改进计划转相关负责人：恢复时只加载可见范围（2/5 号：瓦片金字塔与 loadNearRoads 半径）、路网按需建图（3 号）。1 号本轮不改其他模块内部实现。
4. 恢复上次地图不阻塞窗口：恢复在首帧后的工作线程读取，约 0.3 s 出现真实路网、0.5 s 可见瓦片全部就绪。

## 4. 未测 / 不适用 / 不可比

| 项目 | 状态 | 原因 | 责任人与补测步骤 |
| --- | --- | --- | --- |
| 冷缓存启动 | 未测 | 需 root 执行 `echo 3 > /proc/sys/vm/drop_caches`，本轮未取得授权 | 1 号：由组员在 VM 中以 sudo 运行脚本前清缓存，每次清一次，RUNS=10 |
| Navit 地图绘完时间 | 受阻 | 发行包无源码计时点，gtk_drawing_area 无对外“绘制完成”事件 | 1 号：如需可从 Navit a27e0ab 源码构建并在 `graphics_draw` 结束处打点 |
| Navit 书签增删耗时 | 受阻 | bookmarks 只能经 internal GUI 交互操作，无命令行/接口计时 | 不计划补测；本组用户数据为 SQLite 单行事务，量级 <1 ms |
| 进程内分段 Navit 对应值 | 不适用 | 无源码打点 | — |
| 跨平台插件（Wayland vs xcb）内存 | 不可比 | 平台插件不同 | 内外部数值分别报告，不混比 |
| 真实硬件 | 未测 | 统一环境为虚拟机，结果不泛化到物理机 | — |

## 5. 复现

```bash
cmake --build build --target p1-navigation p1-storage-cli
# 基线（可选）：git worktree add <dir> fa29d9c 并只应用 src/navigation/CMakeLists.txt 修复后构建
BASELINE_BIN=<baseline>/p1-navigation \
DATASET=$HOME/.local/share/P1Linux/p1-navigation/imports/<湖北缓存>.sqlite \
tools/bench/startup-benchmark.sh
```
