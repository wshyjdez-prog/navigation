# NAVIT-20261204-3-routing-snap-02 · 伦敦路线与位置发布

2026-12-04（北京时间）｜3 号组员｜同源业务补证已签收。初始对标编号 `NAVIT-20261204-3-routing-snap-01`，本记录补齐路线发布和位置发布边界。

P1 使用 `5c96bac29be53d924b1144f3cd8711a86f8a519d`、Release 和真实 FMM `19ef34e1f57ff2f2484231aa0d01dfffea986ec1`。Navit 使用 v0.5.7。双方在同一 Ubuntu 24.04.5 来宾运行，由同一伦敦 PBF 分别导入 SQLite 和 binfile。本组以 5 km 查询范围取得 5,937 节点、9,717 条有向边。使用固定 OD 和 22 点 1 Hz 序列，各三次新进程会话。最终 Navit 测量是独立补跑批次，以输入序号配对。

| 指标（P50 / P95） | P1 固定 main | Navit v0.5.7 |
| --- | ---: | ---: |
| 路线请求至各自发布事件，ms | 0.443 / 0.510 | 4.873 / 5.280 |
| 共同有效位置的输入至各自发布事件，ms | 224.715 / 272.285 | 0.515 / 1.478 |
| 任务树采样峰值 RSS，MiB | 92.57 / 92.73 | 11.38 / 11.40 |

每会话各投喂 22 个输入。P1 发布 21 个有效位置，Navit 发布 22 个。三会话 63 个共同有效位置的坐标距离为 P50 **0.279 m**、P95 **0.456 m**、最大 **0.459 m**。坐标对照未核验道路身份或渲染消费位置。样本少，分位数用于描述。

P1 路线从调用 `plan` 至应用 `completed`，Navit 从 `navit_set_destination` 至状态 17 的分发入口。路线输出分别约 191.98 m 和 172 m，路线成本、端点吸附和车行约束未等价。位置测量分别从 `PositionSample` 经 FMM 积窗到稳定层发布，以及从 NMEA 到 Navit 位置分发入口。RSS 包含各自应用任务树的组件和共享页，上表不能换算为通用性能倍数。固定 Navit 配置未发现离线批量 FMM/HMM 与 UBODT 缓存等价入口，列为不适用。

## GitHub 数据与复算

[Navit 对标数据](NAVIT-20261204-3-routing-snap-02-data.json)保留三组路线与进程树 RSS，以及三组各 22 个输入的发布时延和共同位置距离。表格按各自场景的中位数和线性插值 P95 计算，定位时延和位置距离使用两侧共同有效的 63 个样本。读取同一文件的 `columns` 与 `rows` 即可对应记录。以下命令在仓库根目录复算主要表格和坐标差。

```bash
python3 - <<'PY'
import json
from pathlib import Path
from statistics import median, quantiles
path = Path('docs/benchmarks/navit/NAVIT-20261204-3-routing-snap-02-data.json')
data = json.loads(path.read_text())
for section, keys in [
    ('route_and_rss', ('main_route_ms', 'navit_route_ms',
                       'main_peak_rss_mib', 'navit_peak_rss_mib')),
    ('fixes', ('main_ingress_to_publish_ms', 'navit_ingress_to_publish_ms', 'position_gap_m')),
]:
    table = data[section]
    rows = [dict(zip(table['columns'], row)) for row in table['rows']]
    if section == 'fixes':
        rows = [row for row in rows if row['main_matched'] and row['navit_valid']]
    for key in keys:
        values = [row[key] for row in rows]
        print(key, len(values), f'{median(values):.3f}', f'{quantiles(values, n=100, method="inclusive")[94]:.3f}',
              f'{max(values):.3f}')
PY
```

## 复现测量条件

使用 Ubuntu 24.04.5、4 vCPU、5,920 MiB RAM。Navit 官方 Linux 归档 v0.5.7 的 SHA-256 为 `502a7caa3215d6d5a01ba9bf78a42ed459370da27b3375a2bd3524dac5f1ac8d`，`navit -v` 自报 `0.5.7+git:xdevxgitxnotxfound-`。同源伦敦 PBF 的 SHA-256 为 `83c5f64599bb94aca599c10d657163c2112e23b84f4eaa4a44d58652d4cd7c21`。P1 导入 SQLite，Navit 通过 `maptool -P -i london.pbf london.bin` 转成 binfile，后者 SHA-256 为 `fa7d5c4e00934ac2c72b6637fb2e79b7de601bad3208fd0f999e79b6879261c1`。Navit 使用 null graphics、GLib 事件循环、私有 D-Bus、binfile 和 NMEA socket。路线端点见数据中的 `route_od_wgs84_lat_lon`，回放点见 [FMM 数据](../../verification/member3-fmm-evidence.json)中的 `200m`。P1 直接送入 WGS84 `PositionSample`，Navit 用相邻坐标派生 NMEA 航向、速度。前两点入窗，余下 20 点按 1 Hz 投喂。P1 使用 5 km 查询半径，两侧各启动三个独立进程，按上述业务边界打点，任务树 RSS 目标每 10 ms 采样。阶段专用 Navit 配置、运行脚本、输入副本和完整日志留在本地项目归档。方案 C 的内部性能及正式程序验收见 [3 号交付实测](../../verification/member3-fmm-release.md)。
