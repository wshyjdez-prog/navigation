// 4 号第 3 次作业：转向引导生成实现。算法与口径见头文件说明。
//
// 几何原语（开源，方案 B 的"开源算法"落点）：
//   - Boost.Geometry haversine 球面距离（R = 6371008.8 m，与 1 号 roadmodel 同口径，
//     BSL-1.0；源码未修改）。
//   - 段方位角：球面初始方位角（initial bearing）标准公式
//     θ = atan2( sin Δλ·cos φ2 , cos φ1·sin φ2 − sin φ1·cos φ2·cos Δλ )
//     自写实现（参考文献口径：aviation formulary / OSRM bearing 计算公开做法）。
#include "navigation/GuidanceGenerator.h"

#include <boost/geometry.hpp>
#include <boost/geometry/algorithms/distance.hpp>
#include <boost/geometry/strategies/spherical/distance_haversine.hpp>

#include <cmath>

namespace p1::navigation {

namespace {
using contracts::GeoCoordinate;
using contracts::GuidanceInstruction;
using contracts::GuidanceKind;

constexpr double kDegToRad = M_PI / 180.0;
constexpr double kRadToDeg = 180.0 / M_PI;
// 与 1 号 roadmodel（DEC-20261126-1-road-model-01）同口径：IUGG 平均球半径。
constexpr double kMeanEarthRadiusM = 6371008.8;

namespace bg = boost::geometry;
using SphericalPoint = bg::model::point<double, 2, bg::cs::spherical_equatorial<bg::degree>>;

double haversineM(const GeoCoordinate& a, const GeoCoordinate& b) {
    const bg::strategy::distance::haversine<double> strategy{kMeanEarthRadiusM};
    // spherical_equatorial 坐标序为（经度, 纬度），度。
    return bg::distance(SphericalPoint{a.longitudeDeg, a.latitudeDeg},
                        SphericalPoint{b.longitudeDeg, b.latitudeDeg}, strategy);
}

// 球面初始方位角（度，[0, 360)）：a → b 的行进方向，正北为 0、顺时针增。
double bearingDeg(const GeoCoordinate& a, const GeoCoordinate& b) {
    const double lat1 = a.latitudeDeg * kDegToRad;
    const double lat2 = b.latitudeDeg * kDegToRad;
    const double dLon = (b.longitudeDeg - a.longitudeDeg) * kDegToRad;
    const double y = std::sin(dLon) * std::cos(lat2);
    const double x = std::cos(lat1) * std::sin(lat2) -
                     std::sin(lat1) * std::cos(lat2) * std::cos(dLon);
    double deg = std::atan2(y, x) * kRadToDeg;
    if (deg < 0.0) deg += 360.0;
    return deg;
}

// 方位角变化归一化到 (-180, 180]：正值 = 顺时针（右转）。
double normalizedDeltaDeg(double from, double to) {
    double d = to - from;
    while (d > 180.0) d -= 360.0;
    while (d <= -180.0) d += 360.0;
    return d;
}

GuidanceKind classify(double absDeltaDeg, const GuidanceThresholds& t) {
    if (absDeltaDeg < t.continueMaxDeg) return GuidanceKind::ContinueStraight;
    if (absDeltaDeg < t.slightMaxDeg) return GuidanceKind::SlightRight; // 占位，方向由调用方替换
    if (absDeltaDeg < t.turnMaxDeg) return GuidanceKind::TurnRight;
    if (absDeltaDeg < t.sharpMaxDeg) return GuidanceKind::SharpRight;
    return GuidanceKind::UTurn;
}

// 与 GuidanceKind 对应的引导文本（语音/UI 共用，契约字段说明）。
QString guidanceText(GuidanceKind kind) {
    switch (kind) {
    case GuidanceKind::Depart: return QStringLiteral("出发");
    case GuidanceKind::ContinueStraight: return QStringLiteral("沿当前道路直行");
    case GuidanceKind::TurnLeft: return QStringLiteral("左转");
    case GuidanceKind::TurnRight: return QStringLiteral("右转");
    case GuidanceKind::SlightLeft: return QStringLiteral("稍向左");
    case GuidanceKind::SlightRight: return QStringLiteral("稍向右");
    case GuidanceKind::SharpLeft: return QStringLiteral("向左急转");
    case GuidanceKind::SharpRight: return QStringLiteral("向右急转");
    case GuidanceKind::UTurn: return QStringLiteral("掉头");
    case GuidanceKind::ArriveDestination: return QStringLiteral("到达目的地");
    default: return QStringLiteral("沿路线行驶");
    }
}

bool isValidPolyline(const std::vector<GeoCoordinate>& polyline) {
    if (polyline.size() < 2) return false;
    for (const auto& p : polyline) {
        if (p.crs != contracts::CoordinateSystem::WGS84) return false;
        if (!(std::abs(p.latitudeDeg) <= 90.0 && p.longitudeDeg >= -180.0 &&
              p.longitudeDeg <= 180.0))
            return false;
    }
    return true;
}

} // namespace

std::optional<std::vector<GuidanceInstruction>>
GuidanceGenerator::generate(const std::vector<GeoCoordinate>& polyline,
                            const GuidanceThresholds& thresholds) {
    if (!isValidPolyline(polyline)) return std::nullopt;

    const std::size_t n = polyline.size();

    // ── 段长与方位角（haversine 开源原语；方位角标准公式） ────────────────────
    std::vector<double> segM(n - 1, 0.0);    // 第 i 段 = 顶点 i → i+1
    std::vector<double> segBearing(n - 1, 0.0);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        segM[i] = haversineM(polyline[i], polyline[i + 1]);
        segBearing[i] = bearingDeg(polyline[i], polyline[i + 1]);
    }
    // 全长（引导沿程距离口径）。
    std::vector<double> cumulative(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) cumulative[i] = cumulative[i - 1] + segM[i - 1];

    // ── 指令序列：出发 → 各机动点 → 到达 ─────────────────────────────────────
    std::vector<GuidanceInstruction> instructions;
    GuidanceInstruction depart;
    depart.kind = GuidanceKind::Depart;
    depart.text = guidanceText(GuidanceKind::Depart);
    depart.distanceToManeuverM = 0.0;
    depart.index = 0;
    instructions.push_back(depart);

    for (std::size_t i = 1; i + 1 < n; ++i) { // 内部顶点 = 潜在机动点
        // 短段守卫：相邻任一段短于 minSegmentM 视为顶点噪声，该顶点不作机动点。
        if (segM[i - 1] < thresholds.minSegmentM || segM[i] < thresholds.minSegmentM)
            continue;
        const double delta = normalizedDeltaDeg(segBearing[i - 1], segBearing[i]);
        const double absDelta = std::abs(delta);
        if (absDelta < thresholds.straightMaxDeg) continue; // 直行不提示

        GuidanceKind kind = classify(absDelta, thresholds);
        // 方向：Δ > 0 = 顺时针 = 右转；classify 返回的占位 Right 系按左转镜像。
        if (delta < 0.0) {
            switch (kind) {
            case GuidanceKind::SlightRight: kind = GuidanceKind::SlightLeft; break;
            case GuidanceKind::TurnRight: kind = GuidanceKind::TurnLeft; break;
            case GuidanceKind::SharpRight: kind = GuidanceKind::SharpLeft; break;
            default: break; // ContinueStraight / UTurn 无方向镜像
            }
        }
        GuidanceInstruction ins;
        ins.kind = kind;
        ins.text = guidanceText(kind);
        ins.distanceToManeuverM = cumulative[i];
        ins.index = static_cast<std::uint32_t>(instructions.size());
        instructions.push_back(ins);
    }

    GuidanceInstruction arrive;
    arrive.kind = GuidanceKind::ArriveDestination;
    arrive.text = guidanceText(GuidanceKind::ArriveDestination);
    arrive.distanceToManeuverM = cumulative.back();
    arrive.index = static_cast<std::uint32_t>(instructions.size());
    instructions.push_back(arrive);

    return instructions;
}

} // namespace p1::navigation
