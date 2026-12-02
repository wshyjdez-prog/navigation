// 路由算法性能基准（4 号，第二次作业报告用）。
// 目的：在同一批确定性合成路网上，对比多个"相同功能"的开源最短路径算法
//（全部来自开源库 Boost.Graph，本程序不自行实现任何路由算法），并复用
// 3 号的模型/图校验/findRoute 成果做端到端参照与正确性交叉验证。
//
// 对比算法：
//   1) member3 findRoute        —— 3 号成果：boost::astar_search(h=0) 端到端（含图校验+转换）
//   2) Boost Dijkstra(早停)     —— boost::dijkstra_shortest_paths + 目标即停 visitor
//   3) Boost A*(h=0)            —— boost::astar_search + 零启发（与 3 号核心同算法，纯搜索计时）
//   4) Boost A*(欧氏启发)       —— boost::astar_search + 欧氏下界启发（A* 正确用法）
//   5) Boost Bellman-Ford       —— boost::bellman_ford_shortest_paths（全图松弛基线）
//
// 图为确定性合成网格路网（std::mt19937 固定种子），边 cost_m = length_m，
// 因此欧氏启发是可采纳(admissible)下界；四条非端到端算法共用同一份预构建
// Boost 图，仅对"搜索阶段"计时。所有算法的最短距离做交叉验证。
#include "core/BoostAStar.h"

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/astar_search.hpp>
#include <boost/graph/bellman_ford_shortest_paths.hpp>
#include <boost/graph/dijkstra_shortest_paths.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace model = p1::algorithms::model;
using p1::algorithms::RoutePath;
using p1::algorithms::RouteStatus;

struct EdgeData {
    double cost;
};
using BoostGraph = boost::adjacency_list<boost::vecS, boost::vecS, boost::directedS,
                                         boost::no_property, EdgeData>;
using Vertex = boost::graph_traits<BoostGraph>::vertex_descriptor;

struct GoalReached {};

// ---------------- 确定性合成路网 ----------------
// 网格路网：cols x rows 个节点，东西南北双向有向边 + 约 5% 随机对角捷径。
// 边长 = 50..500 m 随机（固定种子），cost_m = length_m（欧氏启发可采纳）。
struct SyntheticNetwork {
    model::GraphData graph;
    std::size_t cols{}, rows{};
};

SyntheticNetwork makeGridNetwork(std::size_t cols, std::size_t rows, std::uint32_t seed) {
    SyntheticNetwork net;
    net.cols = cols;
    net.rows = rows;
    auto& g = net.graph;
    g.metadata = {"member3-astar-bench", "bench-v1", "deterministic synthetic grid",
                  {model::CoordinateSystem::LocalCartesian, model::LengthUnit::Metres,
                   "synthetic grid; x east / y north in metres"}};
    const double spacing = 50.0;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> len(50.0, 500.0);
    std::uniform_real_distribution<double> shortcut(0.0, 1.0);

    const auto id = [&](std::size_t c, std::size_t r) {
        return static_cast<std::uint64_t>(r * cols + c);
    };
    g.nodes.reserve(cols * rows);
    for (std::size_t r = 0; r < rows; ++r)
        for (std::size_t c = 0; c < cols; ++c)
            g.nodes.push_back({model::NodeId{id(c, r)},
                               {static_cast<double>(c) * spacing, static_cast<double>(r) * spacing}});

    g.edges.reserve(4 * cols * rows);
    std::uint64_t edgeId = 0;
    const auto addEdge = [&](std::size_t c1, std::size_t r1, std::size_t c2, std::size_t r2) {
        const double dx = (static_cast<double>(c2) - c1) * spacing;
        const double dy = (static_cast<double>(r2) - r1) * spacing;
        const double euclid = std::sqrt(dx * dx + dy * dy);
        const double weight = std::max(euclid, len(rng));  // 冗余度>1 的真实路网感
        model::MetricPoint a{static_cast<double>(c1) * spacing, static_cast<double>(r1) * spacing};
        model::MetricPoint b{static_cast<double>(c2) * spacing, static_cast<double>(r2) * spacing};
        g.edges.push_back({model::EdgeId{++edgeId}, model::NodeId{id(c1, r1)},
                           model::NodeId{id(c2, r2)}, {a, b}, weight, weight});
    };
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < cols; ++c) {
            if (c + 1 < cols) { addEdge(c, r, c + 1, r); addEdge(c + 1, r, c, r); }
            if (r + 1 < rows) { addEdge(c, r, c, r + 1); addEdge(c, r + 1, c, r); }
            if (c + 1 < cols && r + 1 < rows && shortcut(rng) < 0.05)
                addEdge(c, r, c + 1, r + 1);  // 单向对角捷径
        }
    }
    return net;
}

// ---------------- Boost 图构建（一次构建，各算法共用） ----------------
struct BenchGraph {
    BoostGraph g;
    std::vector<std::pair<Vertex, Vertex>> od;  // 预解析的查询端点 vertex
};

BenchGraph buildBoostGraph(const model::GraphData& graph,
                           const std::vector<std::pair<model::NodeId, model::NodeId>>& odPairs) {
    BenchGraph bg;
    bg.g.m_vertices.reserve(graph.nodes.size());
    for (std::size_t i = 0; i < graph.nodes.size(); ++i) add_vertex(bg.g);
    const auto indexOf = [&](model::NodeId nid) {
        return static_cast<Vertex>(nid.value);  // 生成时 id == 节点序号（vecS）
    };
    for (const auto& e : graph.edges)
        add_edge(indexOf(e.from), indexOf(e.to), EdgeData{e.cost_m}, bg.g);
    for (const auto& [o, d] : odPairs) bg.od.push_back({indexOf(o), indexOf(d)});
    return bg;
}

// ---------------- 访问器（继承 Boost 默认 visitor，目标即停） ----------------
struct DijkstraGoalVisitor : boost::dijkstra_visitor<> {
    explicit DijkstraGoalVisitor(Vertex g) : goal(g) {}
    Vertex goal;
    void examine_vertex(Vertex v, const BoostGraph&) {
        if (v == goal) throw GoalReached{};
    }
};
struct AStarGoalVisitor : boost::default_astar_visitor {
    explicit AStarGoalVisitor(Vertex g) : goal(g) {}
    Vertex goal;
    void examine_vertex(Vertex v, const BoostGraph&) {
        if (v == goal) throw GoalReached{};
    }
};

// 欧氏启发（网格坐标；cost=length 时为可采纳下界）
struct EuclidHeuristic {
    Vertex goal{};
    std::size_t cols{};
    double spacing{};
    double operator()(Vertex v) const {
        const double dx = (static_cast<double>(v % cols) - static_cast<double>(goal % cols)) * spacing;
        const double dy = (static_cast<double>(v / cols) - static_cast<double>(goal / cols)) * spacing;
        return std::sqrt(dx * dx + dy * dy);
    }
};

// ---------------- 计时辅助 ----------------
double nowMsSince(const std::chrono::steady_clock::time_point& t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

struct AlgoStat {
    std::string name;
    std::vector<double> ms;
    std::vector<bool> ok;      // 是否到达目标
    std::vector<double> cost;  // 最短距离
};

double avg(const std::vector<double>& v) {
    return std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
}
double pctl(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    const auto idx = static_cast<std::size_t>(
        std::min(v.size() - 1, static_cast<std::size_t>(p * (v.size() - 1) + 0.5)));
    return v[idx];
}

}  // namespace

int main() {
    const std::size_t sizes[] = {32 * 32, 70 * 70, 140 * 140};  // 1,024 / 4,900 / 19,600 节点
    const std::size_t queries = 10;                             // 每尺寸的 OD 查询数

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "{\n  \"algorithms\": [\"member3-findRoute(end-to-end)\", \"boost-dijkstra-early-exit\","
                 " \"boost-astar-h0\", \"boost-astar-euclid\", \"boost-bellman-ford\"],\n";
    std::cout << "  \"graphs\": [\n";

    bool allVerified = true;
    for (std::size_t si = 0; si < std::size(sizes); ++si) {
        const std::size_t cols = static_cast<std::size_t>(std::sqrt(double(sizes[si])));
        const std::size_t rows = sizes[si] / cols;
        const SyntheticNetwork net = makeGridNetwork(cols, rows, 20261103u + si);

        // 确定性 OD 对：分散在网格左右两侧之间的 10 对远距查询
        std::mt19937 odRng(4242u + si);
        std::uniform_int_distribution<std::size_t> pickC(0, cols - 1), pickR(0, rows - 1);
        std::vector<std::pair<model::NodeId, model::NodeId>> odPairs;
        for (std::size_t q = 0; q < queries; ++q) {
            const std::size_t c1 = (q % 2 == 0) ? 0 : pickC(odRng);
            const std::size_t c2 = cols - 1 - ((q % 2 == 0) ? 0 : pickC(odRng));
            odPairs.push_back({model::NodeId{static_cast<std::uint64_t>(pickR(odRng) * cols + c1)},
                               model::NodeId{static_cast<std::uint64_t>(pickR(odRng) * cols + c2)}});
        }

        const BenchGraph bg = buildBoostGraph(net.graph, odPairs);
        const auto index = boost::get(boost::vertex_index, bg.g);
        std::vector<double> distance(boost::num_vertices(bg.g));

        std::vector<AlgoStat> stats;
        stats.reserve(5);

        // --- 1) member3 findRoute 端到端（含图校验+Boost 图构建，其他组成果原样调用） ---
        {
            AlgoStat st{"member3-findRoute(end-to-end)"};
            for (const auto& [o, d] : odPairs) {
                const auto t0 = std::chrono::steady_clock::now();
                const RoutePath r = p1::algorithms::findRoute(net.graph, o, d);
                st.ms.push_back(nowMsSince(t0));
                st.ok.push_back(r.status == RouteStatus::Success);
                st.cost.push_back(r.status == RouteStatus::Success ? r.total_cost_m : -1.0);
            }
            stats.push_back(std::move(st));
        }
        // --- 2) Boost Dijkstra + 目标即停 ---
        {
            AlgoStat st{"boost-dijkstra-early-exit"};
            for (const auto& [src, dst] : bg.od) {
                std::fill(distance.begin(), distance.end(),
                          std::numeric_limits<double>::infinity());
                const auto t0 = std::chrono::steady_clock::now();
                bool reached = false;
                try {
                    boost::dijkstra_shortest_paths(
                        bg.g, src,
                        boost::weight_map(boost::get(&EdgeData::cost, bg.g))
                            .distance_map(boost::make_iterator_property_map(distance.begin(), index))
                            .distance_inf(std::numeric_limits<double>::infinity())
                            .distance_zero(0.0)
                            .visitor(DijkstraGoalVisitor{dst}));
                } catch (const GoalReached&) { reached = true; }
                st.ms.push_back(nowMsSince(t0));
                st.ok.push_back(reached);
                st.cost.push_back(reached ? distance[dst] : -1.0);
            }
            stats.push_back(std::move(st));
        }
        // --- 3) Boost A*(h=0)：与 3 号核心同算法，纯搜索计时 ---
        // --- 4) Boost A*(欧氏启发)：A* 正确用法 ---
        const double spacing = 50.0;
        for (int variant = 0; variant < 2; ++variant) {
            AlgoStat st{variant == 0 ? "boost-astar-h0" : "boost-astar-euclid"};
            for (const auto& [src, dst] : bg.od) {
                std::fill(distance.begin(), distance.end(),
                          std::numeric_limits<double>::infinity());
                const auto t0 = std::chrono::steady_clock::now();
                bool reached = false;
                try {
                    if (variant == 0) {
                        boost::astar_search(
                            bg.g, src,
                            boost::astar_heuristic<BoostGraph, double>{},
                            boost::weight_map(boost::get(&EdgeData::cost, bg.g))
                                .distance_map(boost::make_iterator_property_map(
                                    distance.begin(), index))
                                .distance_inf(std::numeric_limits<double>::infinity())
                                .distance_zero(0.0)
                                .visitor(AStarGoalVisitor{dst}));
                    } else {
                        boost::astar_search(
                            bg.g, src,
                            EuclidHeuristic{dst, cols, spacing},
                            boost::weight_map(boost::get(&EdgeData::cost, bg.g))
                                .distance_map(boost::make_iterator_property_map(
                                    distance.begin(), index))
                                .distance_inf(std::numeric_limits<double>::infinity())
                                .distance_zero(0.0)
                                .visitor(AStarGoalVisitor{dst}));
                    }
                } catch (const GoalReached&) { reached = true; }
                st.ms.push_back(nowMsSince(t0));
                st.ok.push_back(reached);
                st.cost.push_back(reached ? distance[dst] : -1.0);
            }
            stats.push_back(std::move(st));
        }
        // --- 5) Boost Bellman-Ford（全图松弛；大图只跑 1 次） ---
        {
            AlgoStat st{"boost-bellman-ford"};
            const std::size_t bfQueries = sizes[si] <= 70 * 70 ? odPairs.size() : 1;
            for (std::size_t q = 0; q < bfQueries; ++q) {
                const auto [src, dst] = bg.od[q];
                std::fill(distance.begin(), distance.end(),
                          std::numeric_limits<double>::infinity());
                const auto t0 = std::chrono::steady_clock::now();
                boost::bellman_ford_shortest_paths(
                    bg.g, static_cast<int>(boost::num_vertices(bg.g)),
                    boost::root_vertex(src)
                        .weight_map(boost::get(&EdgeData::cost, bg.g))
                        .distance_map(boost::make_iterator_property_map(distance.begin(), index))
                        .distance_inf(std::numeric_limits<double>::infinity())
                        .distance_zero(0.0));
                st.ms.push_back(nowMsSince(t0));
                const bool ok = distance[dst] < std::numeric_limits<double>::infinity();
                st.ok.push_back(ok);
                st.cost.push_back(ok ? distance[dst] : -1.0);
            }
            stats.push_back(std::move(st));
        }

        // --- 正确性交叉验证：所有成功算法的 cost 与 member3 findRoute 一致 ---
        const AlgoStat& ref = stats[0];
        for (std::size_t a = 1; a < stats.size(); ++a)
            for (std::size_t q = 0; q < stats[a].ok.size(); ++q)
                if (stats[a].ok[q] && ref.ok[q] &&
                    std::abs(stats[a].cost[q] - ref.cost[q]) >
                        1e-6 * std::max(1.0, ref.cost[q])) {
                    std::cerr << "MISMATCH graph=" << cols << "x" << rows << " algo="
                              << stats[a].name << " q=" << q << " cost=" << stats[a].cost[q]
                              << " ref=" << ref.cost[q] << "\n";
                    allVerified = false;
                }

        // --- JSON 输出 ---
        std::cout << "    {\"nodes\": " << net.graph.nodes.size()
                  << ", \"edges\": " << net.graph.edges.size() << ", \"queries\": " << odPairs.size()
                  << ",\n     \"results\": [\n";
        for (std::size_t a = 0; a < stats.size(); ++a) {
            const AlgoStat& st = stats[a];
            std::cout << "       {\"name\": \"" << st.name << "\", \"avg_ms\": " << avg(st.ms)
                      << ", \"p50_ms\": " << pctl(st.ms, 0.5) << ", \"p95_ms\": " << pctl(st.ms, 0.95)
                      << ", \"runs\": " << st.ms.size() << ", \"reached\": "
                      << std::count(st.ok.begin(), st.ok.end(), true) << "}";
            std::cout << (a + 1 < stats.size() ? ",\n" : "\n");
        }
        std::cout << "     ]}\n" << (si + 1 < std::size(sizes) ? ",\n" : "\n");
    }
    std::cout << "  ],\n  \"cost_cross_verified\": " << (allVerified ? "true" : "false")
              << "\n}\n";
    return allVerified ? 0 : 2;
}
