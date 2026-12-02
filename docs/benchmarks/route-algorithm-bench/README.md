# 开源路由算法性能基准（p1_algorithms_route_bench）

负责人：4。首次完成：2026-11-23（分支 `codex/member-4/assignment2-bench`，当时未推送）；入库与实测：2026-12-02（PR #26）。

## 目的

第二次作业报告的本地项目性能对比：在同一批**确定性合成网格路网**上，对比多个"相同功能"的开源最短路径算法（全部来自 **Boost.Graph**，程序不自行实现任何路由算法），并复用 3 号的模型/图校验/`findRoute` 成果做端到端参照与正确性交叉验证。

对比算法：

1. `member3-findRoute(end-to-end)`——3 号成果：`astar_search(h=0)` 端到端（含图校验+转换）；
2. `boost-dijkstra-early-exit`——`dijkstra_shortest_paths` + 目标即停 visitor；
3. `boost-astar-h0`——`astar_search` 零启发（与 3 号核心同算法，纯搜索计时）；
4. `boost-astar-euclid`——`astar_search` 欧氏下界启发（边 cost=length，启发可采纳）；
5. `boost-bellman-ford`——全图松弛基线。

图：网格路网（std::mt19937 固定种子，东西南北双向边 + 约 5% 对角捷径，边长 50–500 m）；三种规模 1024/4900/19600 节点，各 10 对随机起终点。**所有算法最短距离交叉验证**，不一致时退出码 2（本次 `cost_cross_verified: true`）。

## 运行方式

```sh
cmake -S . -B build-nav -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DP1_ALGORITHMS_BUILD_ASTAR=ON
cmake --build build-nav --target p1_algorithms_route_bench -j2
build-nav/src/algorithms/p1_algorithms_route_bench    # 输出 JSON 到 stdout
```

## 文件

| 文件 | 内容 |
| --- | --- |
| `run-20261202.json` | 2026-12-02 统一 VM 实测输出（逐算法 avg/P50/P95/样本数） |
| `environment-20261202.txt` | 环境与基线 |
| `sha256.txt` | 校验值 |

## 结果要点（Debug 构建）

- 搜索阶段计时（不含 3 号 findRoute 的校验/转换开销）：**A*(欧氏启发) ≈ A*(h=0) ≈ Dijkstra(早停)**，同量级；**Bellman-Ford 慢约 1–2 个数量级**（全图松弛，19600 节点时超时保护只完成 1 次运行）。
- 3 号 `findRoute` 端到端含图校验+坐标转换，平均耗时约为纯搜索的 4–5 倍（1024 节点：15.4 ms vs ~4 ms）——端到端开销主要在校验/转换，非搜索本身。

限制：Debug 构建（Release 未测）；合成网格路网，非真实 OSM 路网；样本 10 次/规模，分位数稳定性有限。
