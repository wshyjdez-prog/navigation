# 3 号第四次作业 FMM 交付实测

2026-12-04 至 05（北京时间）｜Ubuntu Desktop 24.04.5、GCC 13.3、Qt 6.4.2、Release。

固定主线 `5c96bac29be53d924b1144f3cd8711a86f8a519d`。用户选定方案 C，外部 FMM 固定为 `19ef34e1f57ff2f2484231aa0d01dfffea986ec1`。批量走真实 CLI，连续使用真实常驻 Worker。项目算法、路线先验及参数沿用固定主线。

## 选型与生产构建结果

| 核验场景 | 结果 |
| --- | --- |
| Stage 04C 四方案，伦敦 200 m | 每场景四轮，32 项冻结判据通过。C 跨会话与重启准备 P50 11.34/10.04 ms，热批量 P50 319.02 ms，30 Hz 业务展示 P50/P95 1.71/5.89 ms。 |
| Stage 05 Release 200 m 复核 | 两次热批量均零建表，总耗时 P50/P95 343.34/358.67 ms。30 Hz 展示 P50/P95 2.18/4.08 ms，共 360 个展示。 |
| Stage 05 伦敦 1 km、330 s | 固定路网 5,747 节点、9,386 边。3,300 个稳态输入全部形成原生窗口末点并发布，7 个陈旧展示。一名 Worker、一次装载，进程树 RSS 峰值 103.15 MiB。正常退出后保留持久资源。 |
| Stage 05 伦敦 1 km 批量单对 | 冷建约 103.91 s，热命中约 16.64 s，建表分别 1/0 次。持久资产 597,792,946 B，CLI 热命中仍装载大表。 |

Stage 04C 选型的三项关键对照取自相同伦敦 200 m 工作区与四轮配对。准备和批量按请求统计，连续展示按已发布匹配结果统计。

| 指标（ms） | 固定 main | A-F2 | B-03F | C |
| --- | ---: | ---: | ---: | ---: |
| 同图跨会话准备 P50 | 84.73 | 11.19 | 85.68 | 11.34 |
| 热批量至业务完成 P50 | 1,378.28 | 338.98 | 1,488.45 | 319.02 |
| 30 Hz 稳态展示 P50 / P95 | 31.65 / 74.09 | 43.23 / 81.26 | 1.77 / 4.17 | 1.71 / 5.89 |

C 的跨会话准备保持 A-F2 的量级，连续展示接近 B-03F。C 的 30 Hz 排空后 RSS 中位数为 89.05 MiB，A-F2 为 35.33 MiB。C 的冷准备 P50 为 108.11 ms，冷首窗 P50 为 84.92 ms。正式 1 km 连续模式冷准备为 695.95 / 779.97 ms，两次热准备为 21.91 / 12.33 ms，保留 7,070,250 B 持久资产。

时延以各场景的实际业务信号为界。四轮、两轮和单对结果分别报告，不能推断稳定尾部表现。长会话水位只覆盖该次 330 s 回放。外部对标见 [Navit 同源路线与位置补证](../benchmarks/navit/NAVIT-20261204-3-routing-snap-02.md)。

## Stage 05F 正式安装态（2026-12-05，北京时间）

在独立 CMake Release 安装前缀启动 `bin/p1-navigation`，先确认新 XDG 缓存中没有匹配资产。使用已导入的伦敦路网，在主窗口提交 Euston Road 附近 3 个真实道路上的轨迹点。应用读取 1 份 CLI 匹配输出并绘制 FMM/HMM 路径。随后使用应用的模拟定位运行连续导航。同一 Worker 生成 22 个应用已读取的窗口结果，主窗口显示“FMM 匹配成功”。

点击“停止”后导航恢复就绪，再通过窗口关闭按钮正常退出，退出码 0。Worker 和 Guard 均回收，私有临时目录清空，保留批量 2,000 m 和连续 300 m 的两个持久缓存代。进程跟踪记录显示应用仅执行了本前缀的 Guard、Worker、`fmm` 和 `ubodt_gen`。Worker、CLI 和建表工具均从前缀 `lib/` 加载固定版 `libFMMLIB.so`。安装验收用于确认部署和业务行为，时延数据采用此前已签收的测量。

同一干净 Release 的根 CTest 首轮 35/36，入边用例的 55 m 变体等待定位结果时触发「定位中断」。同一构建单独复跑该组 1/1 通过，首轮失败保留。阶段结算与产物指纹见下方分支数据。

## GitHub 证据与复现

GitHub 个人交付分支包含源码、说明和 [FMM 关键实测数据](member3-fmm-evidence.json)。其中保留四方案的选型关键指标、200 m 复核、1 km 批量逐次记录、长会话分段结果、固定输入与安装产物指纹，以及安装态和 CTest 结算。完整逐窗口日志、审核报告及实验驱动留在本地项目归档，按阶段和 SHA-256 查阅。

在 Ubuntu 24.04.5 的 4 vCPU 来宾上串行复验。按 [FMM 发布版安装与验收](../../src/algorithms/FMM_INTEGRATION.md#发布版安装与验收) 构建和安装。使用数据文件中的伦敦公开道路回放点及 SHA-256 相同的 SQLite 输入。以 WGS84 纬度 51.5239028、经度 -0.1340665 为中心，按场景向 `NavigationWorkflow::load` 传入 0.2 或 1.0 km 的查询半径。用新 XDG 缓存验证冷准备，保留同图同模式缓存验证两次热批量。连续使用 300 m UBODT，批量使用 2,000 m。短会话按 30 Hz 投喂，1 km 长会话按 10 Hz 回放 330 s。发布延迟取定位输入至应用发布，覆盖率按作为原生窗口末点的输入比例，陈旧率按发布时已有较新定位的结果比例。RSS 为进程树采样合计，可能重复计入共享页。实验驱动位于维护者的 Stage 04C / Stage 05 本地记录，分支中的 Release 主程序可复核批量、连续、正常停退及动态加载。

从仓库根目录还原两份 22 点轨迹并核对已发布的输入摘要。

```bash
python3 - <<'PY'
import hashlib
import json
from pathlib import Path
data = json.loads(Path('docs/verification/member3-fmm-evidence.json').read_text())
for region, table in data['public_london_replay_points'].items():
    name = f'london-{region}.csv'
    content = 'latitude,longitude\n' + ''.join(f'{lat:.9f},{lon:.9f}\n' for lat, lon in table['rows'])
    digest = hashlib.sha256(content.encode()).hexdigest()
    assert digest == data['input_sha256'][name], name
    Path(name).write_bytes(content.encode())
    print(name, digest)
PY
```

对照数据文件 `stage04c_selected_aggregates` 和 `stage05_selected_aggregates` 中的 `n`、`p50`、`p95`，按场景与指标名读取；`stage05_batch_requests` 保留请求的建表次数和资源消耗，`stage05_soak_windows` 等列名可直接对应报告口径。阶段与样本范围分别比较。

算法侧验收使用模拟定位驱动真实 FMM。完整语音构建、真实定位、G6 双方端到端及整组课程交付继续单列。
