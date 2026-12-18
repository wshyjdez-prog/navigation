# NAVIT-20261201-2-storage-adapter-01：StorageAdapter 对标（受阻/未测）

报告 ID / 日期（Asia/Shanghai）/ 负责人 / 对标状态：
`NAVIT-20261201-2-storage-adapter-01` / 2026-12-01 / 2 号 / **受阻（未测）**

## 1. 模块、功能子项、本次变更与报告范围

- 模块：StorageAdapter（SQLite + 本地文件系统）。
- 本次变更：新增 `src/pal/linux/storage/`、`include/contracts/StorageAdapter.h`、`StorageTypes.h`、`p1-storage-cli`、`p1-storage-tests`、示例离线包与 CMake 安装分发规则。
- 报告范围：**只做功能正确性验证和本机工具链预检；没有在统一 Ubuntu 虚拟机中运行，也没有建立 Navit 对应基线，因此不产生任何“本组 vs Navit”性能差值或倍数。**
- 关联决策/旧报告：不涉及 AGENTS 第 7 节关键算法抉择（存储格式与清单结构不属于列举的算法；未实现缓存淘汰）。X07/G7 协议仍未确认，本模块不替代 G7 的下载/增量更新。

## 2. 本组提交、未提交变更及正式入口

- 基线：当前工作区 `navigation/`，未提交、未推送；无可用提交哈希。
- 正式入口：
  - `include/contracts/StorageAdapter.h`、`include/contracts/StorageTypes.h`
  - `src/pal/linux/storage/LinuxStorageAdapter.{h,cpp}`
  - `p1-storage-cli`（info/packages/prefs/favorites/history/bench）
  - `p1-storage-tests`（CTest `storage-adapter`）
- 关联旧报告：无。

## 3. Navit 来源、版本、共同基线

- **Navit 未安装、未构建、未运行**；1 号维护的共同 Navit 版本/配置基线尚未建立（见 `docs/navit-benchmark.md` 第 1 节）。
- 因此本报告无法登记 Navit 精确版本、包修订、构建选项、插件或配置路径。

## 4. 双方构建模式、依赖、配置与校验值

- 本组：
  - 目标环境约定 Ubuntu 24.04 / Qt 6.4.2 / GCC 13.3.0 / CMake 3.28.3，**未执行**；
  - 本机预检 Windows 11 / Qt 6.11.0 / MinGW GCC 13.1.0 / CMake 3.30 / SQLite 3.35.5 / Debug；
  - 依赖 `Qt6::Core`、系统 `SQLite::SQLite3`，不新增 Qt SQL 插件；
  - 预检工程 `build-storage-precheck/`（`.gitignore` 忽略 `/build*/`）。
- Navit：未获取，无法登记。

## 5. 宿主与虚拟机资源、OS/工具链、后端与后台负载

| 项目 | 本组预检 | 统一目标环境 |
| --- | --- | --- |
| 宿主 | Windows 11 x86_64 | Windows 宿主机 + Ubuntu 桌面虚拟机 |
| 客户机 | 无（直接 Windows） | Ubuntu 24.04 LTS amd64 |
| 工具链 | Qt 6.11.0 / MinGW 13.1.0 / CMake 3.30 | Qt 6.4.2 / GCC 13.3.0 / CMake 3.28.3 |
| 显示/图形 | 无 UI，Qt Core/Test 控制台 | 未测 |
| 音频/定位 | 不涉及 | 不涉及 |
| 后台负载 | 未受控（普通开发机） | 未测 |

Navit 侧资源、后端和负载均未登记。

## 6. Navit 对应能力、核查依据、等价任务与不可比边界

- 待核查能力：Navit 地图数据（bin）加载、加载延迟、地图数据磁盘体积、重启后加载；Navit 是否有等价的 SQLite 用户偏好/收藏/历史存储待核查。
- 本组等价任务：
  1. 离线包安装（复制 + SHA-256 + 原子发布）；
  2. 离线包列表/清单读取；
  3. 按清单读取 1 MiB 资源与返回本地路径；
  4. SQLite 偏好写入/读取；
  5. 用户数据 schema 初始化/重开。
- 不可比边界：
  - Navit 使用 `.bin` 地图格式、C 实现和自身配置；本组包格式、SQLite schema、缓存策略不同，不能按内部结构直接比较；
  - Navit 地图加载包含解析/索引，本模块只负责文件复制与完整性校验，解析由既有导入器完成；
  - 本组 `readResource` 包含清单解析和路径安全检查，与 Navit 的裸文件读取边界不同；
  - 本机预检是 Windows + Qt 6.11，不能与目标 Ubuntu + Qt 6.4.2 数值混用。
- 结论：**能力只部分对应，缺少 Navit 运行基线，不能计算性能差值。**

## 7. 输入来源/版本/规模/校验、坐标/单位、转换步骤

- 本次预检使用合成数据：
  - `demo-basemap`：3 个文件、1430 字节、WGS84 边界（30.54–30.55, 114.30–114.31），SHA-256 见 `resources/offline/demo-basemap/manifest.json`；
  - 基准包：1 个 1 MiB 合成 blob + 1 个 JSON，由 CLI 现场生成，无随机种子。
- 真实 `test.osmx`（49,356,479 B，SHA-256 `a9c4d90b…6467`）**只做了功能冒烟**：`packages create` 0.77 s、`verify` 0.40 s、`install` 0.65 s（Windows 开发机、热缓存、单次）；未与 `OsmxParser` 消费联调，也不进入本报告性能对比。
- 坐标 WGS84 度、大小字节、时间 Unix 毫秒；无坐标转换。

## 8. 正确性/质量要求、通过/总数、误差与失败

- 本机预检（非验收）：
  - 全量构建退出码 0，`-Wall -Wextra -Wpedantic` **0 warning**；另做 Release + `BUILD_TESTING=OFF` 构建，退出码 0、0 warning；
  - `p1-storage-tests`：**20 passed / 0 failed / 0 skipped**（含 init/cleanup；18 个测试槽）；
  - `cmake --install --prefix <temp>`：CLI、公共头、`share/p1-navigation/offline/demo-basemap` 安装成功；安装后的 CLI 能列出并校验该包；
  - CLI 冒烟：`info`、`packages list/verify/read/install`、`prefs set/get`、`favorites add`、`history add` 均退出码 0。
- 覆盖：清单 6 类非法输入、路径穿越/保留名、符号链接拒绝、篡改源/安装后篡改、取消清理、同 ID 覆盖、bundled 只读、损坏 SQLite、多线程偏好写入。
- 统一 Ubuntu 正确性：**未测**。

## 9. 场景、计时起止、预处理/运行边界与冷热缓存

- 本机 `bench` 场景（一次性、非正式）：
  - `listPackages`：扫描用户目录 + bundled 根并解析一个包的清单；
  - `resourcePath`：解析清单、校验路径/长度、返回绝对路径；
  - `readResource1MiB`：上述检查 + 读 1 MiB 到内存；
  - `setPreference`/`getPreference`：SQLite 单条 upsert / select；
  - `install_once_us` 包含建包 + 安装，**未拆分**，不用于比较。
- 计时：`QElapsedTimer::nsecsElapsed()` 单次操作，无预热；冷/热缓存未区分；临时目录在系统盘。
- 这些数字仅证明功能可运行和量级，**不作为目标环境或 Navit 对比依据**。

## 10. 测量工具/版本、命令、重复次数、次序、超时与统计

- 工具：`p1-storage-cli bench`（本仓库）、CMake/CTest、Qt Test 6.11.0。
- 命令：

```bash
p1-storage-cli --data-dir /tmp/p1-storage-bench bench --iterations 50
```

- 重复次数：50（`readResource1MiB` 为 25）；单次次序：list → resourcePath → read → set → get；无预热；无超时设置；统计为中位数和 P95（`(n*95+99)/100` 索引，简单分位数）。
- 原始输出：本次未归档到仓库外；如后续需要，可重跑并保存 CSV。
- 正式对标时须在统一 Ubuntu 虚拟机、受控后台负载下重新设定预热/重复次数。

## 11. 本组修改前后结果

- 本次为新增模块，无本组修改前基线；不适用“修改前后”比较。

## 12. 比较结论、适用范围、差距与改进计划

- **没有可报告的 Navit 比较结论**：Navit 未安装、共同基线未建立、目标 Ubuntu 未运行。
- 已知差距/改进方向：
  - `resourcePath`/`readResource` 每次调用都会重新读取并校验清单；如需高频读取，可在应用层缓存 `OfflinePackageInfo` 或模块内增加按 mtime 失效的清单缓存（需重新评估并发与更新一致性）；
  - 安装大包会复制并校验（默认 `verifyAfterInstall=true`），对 40 MB 级 OSMX 可接受，对 GB 级数据需在目标环境实测并决定是否关闭二次校验；
  - 尚无 SQLite 查询 P50/P95、峰值 RSS、磁盘体积和重启恢复时间的正式测量。

## 13. 未测/不适用/不可比项、原因、责任人与恢复步骤

| 项目 | 状态 | 原因 | 恢复步骤 |
| --- | --- | --- | --- |
| Ubuntu 24.04 / Qt 6.4.2 构建与 CTest | 未测 | 当前无可用虚拟机/WSL/SSH 入口 | 在统一虚拟机执行 `docs/storage-adapter.md` 10.2 命令并保存日志 |
| Navit 安装/版本/配置基线 | 未测 | 1 号共同基线未建立，本机未安装 Navit | 由 1 号提供基线；在相同 VM 安装同版本 Navit，记录包修订/插件 |
| Navit 地图加载/磁盘体积/重启加载 | 未测 | 无 Navit、无同源数据与等价场景 | 用同源 `test.osmx` 与 Navit `.bin` 转换数据，分别计时并记录质量/格式差异 |
| SQLite 查询 P50/P95、峰值 RSS、磁盘体积 | 未测 | 本机未采样 RSS/磁盘；仅单次操作计时 | 在 Ubuntu 用 `/usr/bin/time -v`、`perf`/`getrusage` 或 CLI 扩展采样 |
| G7/X07 下载/增量更新/回滚 | 不适用（当前实现） | X07 未确认；本模块仅本地包 | 待 G7 交付后按协议适配，不复用本报告结论 |

## 14. 证据位置

- 代码与测试：`src/pal/linux/storage/`、`include/contracts/StorageAdapter.h`、`StorageTypes.h`；
- 模块说明与复验命令：`docs/storage-adapter.md`；
- 示例包清单：`resources/offline/demo-basemap/manifest.json`；
- 本机预检工程：`build-storage-precheck/`（不提交；构建日志与安装前缀为本机临时证据，未入库）。

## 15. 项目记录引用与下一步

- `project.md`：2026-12-01 StorageAdapter 记录；模块状态“进行中（本机预检通过，Ubuntu 未验证）”。
- `decision_log.md`：不涉及关键算法抉择；X07 保持待确认。
- `ai_log.md`：对话 27。
- 下一步：统一 Ubuntu 复验 → 接入 1 号用户页面/3 号算法/5 号地图读取 → 与 G7 确认协议后补下载/更新；在此之前不把本模块标为“已完成”。

## 16. 2026-12-10 增补（离线包下载 / 版本比对 / 增量更新 / 异步层）的对标状态

- 本轮新增能力：`PackageSourceReader` + `LocalMirrorPackageSource`（本地/离线仓库）、`OfflineStore::planUpdate()`（版本比对）、`OfflineStore::updateFromSource()`（文件级增量、断点续传、未变化文件本地复用）、`AsyncStorageService`（后台线程 + 排队信号）。见 `DEC-20261210-2-offline-update-01`。
- **本轮没有任何新的本组或 Navit 测量数据**：宿主终端不可用（`pwsh -Command` 每次以 `0xC0000142` 退出），未构建、未运行 `bench`、未在统一 Ubuntu 虚拟机执行；因此本报告第 8/9/10 节的数值仍只代表 2026-12-01 轮次的既有代码，**不覆盖新增文件**。
- Navit 侧对应能力待核实：Navit 是否具备“离线包增量更新/断点续传”等价能力尚未在本组可访问的 Navit 版本上核查。若确认无对应能力，本轮子项应按“不适用”记录并附核查依据与版本，而不是记为 Navit 耗时为零或本组领先。
- 恢复后可测的等价任务（待统一 VM 建立基线后执行）：`planUpdate`（只读比对耗时）、`updateFromSource` 的“仅 1 个文件变化”与“全部文件变化”两种增量场景（传输字节、耗时中位数/P95、峰值 RSS），与 Navit 地图数据重新加载/替换场景按同口径分开记录。
- 模块整体对标状态：**仍为受阻（未测）**，本报告不因本轮实现推进而升级。
