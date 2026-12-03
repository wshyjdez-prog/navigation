#pragma once
// 1 号：路线引导计划——机动点（怎么转、在哪转、转进哪条路）与限速区间，供语音播报与转向卡使用。
//
// 输入：一条 WGS84 路线（x=经度，y=纬度；规划或偏航重算后发布的 state().route）与当前路网。
// 组成：
//   · 路线标注：路线折点 → OSMX 节点（RoadModel R*-tree 最近节点，≤ 0.5 m），相邻节点 → 有向边 → 道路
//     （道路名、maxspeed）；非节点端点（重算后的半段起点等）沿用相邻段的道路。
//   · 沿线里程：Boost.Geometry Vincenty（WGS84 椭球），与 NavigationSimulation 一致。
//   · 转角分级：|角| < 20° 直行（不播报）；20–45° 稍向左/右；45–120° 左/右转；120–160° 急转；≥ 160° 掉头。
//   · 限速：道路 maxspeed（km/h，0 = 未标注）连续相同值合并为区间；未标注不推测。
//   · 机动点（DEC-20261202-1-guidance-maneuver-01 选定方案 B“路网拓扑 + 转角”）：
//     只看真实路口（无向相邻道路节点 ≥ 3）；方位角在路口前后各取一段，
//     长度为到相邻路口的距离且不超过 20 m（错位路口“左转随后右转”仍为两次机动，分隔道路的
//     近侧车道读作直行）；5 m 内的路口视为同一点；沿同一道路（同一 way 或同名）穿过路口且
//     转角 < 45° 时视为道路自身弯曲，不作机动；非路口处只有换到另一条道路且转角 ≥ 45°
//     （无岔路的直角拐入另一条路）才算机动。
// 线程：纯函数，可在任意线程调用；network 须在调用期间存活。
#include "app/RoutingProfile.h"
#include "contracts/NavigationTypes.h"

#include <QPointF>
#include <QString>
#include <QVector>

#include <cstdint>

namespace p1::app {
struct RoadNetwork;
}

namespace p1::app::guidance {

struct Maneuver {
    double atM = 0.0;    // route distance of the maneuver point (metres from the route start)
    contracts::GuidanceKind kind = contracts::GuidanceKind::Unknown;
    double turnDeg = 0.0;  // signed, clockwise positive (right turn > 0)
    QString roadName;      // road entered after the maneuver; empty when untagged/unknown
    int vertex = 0;        // route vertex index of the maneuver point
};

struct SpeedLimitSpan {
    double fromM = 0.0;
    double toM = 0.0;
    int kmh = 0;
    QString roadName;
};

struct RouteGuidance {
    QVector<Maneuver> maneuvers;
    QVector<SpeedLimitSpan> speedLimits;
    QVector<double> vertexM;  // cumulative route distance per vertex
    double totalM = 0.0;
    int segments = 0;          // route segments
    int annotatedSegments = 0; // segments mapped to a road (way)
    int junctions = 0;         // route vertices at junctions (undirected degree >= 3)
    double elapsedMs = 0.0;
};

// Empty guidance for fewer than two valid points. network may be null (no roads:
// no names, no speed limits, no junctions). In Driving mode only
// car-accessible roads count towards a junction (footways do not make one).
RouteGuidance buildRouteGuidance(const RoadNetwork* network, const QVector<QPointF>& route,
                                 RouteMode mode);

contracts::GuidanceKind classifyTurn(double turnDeg);
// “左转”“稍向右转”……；直行/未知为空。
QString maneuverAction(contracts::GuidanceKind kind);

} // namespace p1::app::guidance
