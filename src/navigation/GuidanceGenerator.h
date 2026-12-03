#pragma once
// 4 号第 3 次作业：转向引导生成（契约替换点清单第 5 项——"正式引导生成模块，4 号主责"）。
//
// 输入：调用方提供的 WGS84 路线折线顶点（与 RouteTrackBuilder 同模式——本类不读取
// 3 号内部实现，符合契约 6.1 节坐标边界与 AGENTS 第 6 节；真实 A* 路线折线由装配层
// （1 号）在接线时喂入，过渡期可用 1 号地图页"导出轨迹点"CSV 或样例折线）。
//
// 算法（DEC-20261202-4-guidance-01，方案 B：开源几何原语 + 自写分类）：
//   - 段长：Boost.Geometry haversine（R = 6371008.8 m，IUGG 平均球——与 1 号
//     roadmodel DEC-20261126-1-road-model-01 同口径同库，BSL-1.0 开源组件，
//     来源 Boost 1.83/Ubuntu 24.04 软件包，未修改其源码）。
//   - 段方位角：球面初始方位角公式（标准公式自写，见 .cpp 实现注释）。
//   - 分类：相邻段方位角变化 Δ 归一化到 (-180, 180]，按阈值映射契约 GuidanceKind；
//     阈值口径参考 OSRM（BSD-2）turn classification 与 Valhalla（MIT）maneuver
//     分档的公开思路，**未复制任何 GPL（Navit）代码**。
//
// 产出语义（与契约/状态机消费一致）：
//   - GuidanceInstruction::distanceToManeuverM = 机动点沿路线起点的沿程距离（米）；
//     状态机 advanceGuidanceAndProgress 按沿程位置越过该值推进引导；
//   - index 从 0 单调递增；首条 Depart（0 m），末条 ArriveDestination（总长）。
//
// 已知边界（如实）：
//   - GuidanceKind 的环岛/靠左/靠右（RoundaboutEnter/Exit、KeepLeft/Right）需要
//     路网属性（环岛标志、车道），纯折线输入不适用，本类不生成（Unknown 不产出）；
//   - 短于 minSegmentM 的段视为顶点噪声并段处理，避免密集顶点产生伪转向。
#include "contracts/LocationTypes.h"
#include "contracts/NavigationTypes.h"

#include <optional>
#include <vector>

namespace p1::navigation {

// 转角分类阈值（度）。默认值为公开口径的分档，全部可注入覆盖（评审/实测可调）。
struct GuidanceThresholds {
    double straightMaxDeg = 10.0;   // |Δ| < 10°：直行，不生成指令（直行不提示）
    double continueMaxDeg = 20.0;   // 10°–20°：ContinueStraight（沿当前道路直行）
    double slightMaxDeg = 45.0;     // 20°–45°：SlightLeft / SlightRight
    double turnMaxDeg = 120.0;      // 45°–120°：TurnLeft / TurnRight
    double sharpMaxDeg = 160.0;     // 120°–160°：SharpLeft / SharpRight
                                    // ≥ 160°：UTurn（掉头）
    double minSegmentM = 2.0;       // 段长下限：更短的段并入邻段（顶点噪声）
};

class GuidanceGenerator {
public:
    // 从 WGS84 折线生成引导指令序列（纯函数，确定性：同输入同输出）。
    // 非法输入（折线不足 2 点 / 非 WGS84 / 坐标越界）返回 std::nullopt，不静默。
    static std::optional<std::vector<contracts::GuidanceInstruction>>
    generate(const std::vector<contracts::GeoCoordinate>& polyline,
             const GuidanceThresholds& thresholds = {});
};

} // namespace p1::navigation
