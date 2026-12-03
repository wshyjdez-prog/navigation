// 4 号：偏离量/沿程距离计算实现（方案 B 过渡，设计与边界说明见头文件）。
#include "navigation/RouteDeviationCalculator.h"

#include "navigation/SphericalGeometry.h"

#include <boost/geometry.hpp>
#include <boost/geometry/algorithms/azimuth.hpp>
#include <boost/geometry/algorithms/distance.hpp>
#include <boost/geometry/strategies/spherical/distance_cross_track.hpp>
#include <boost/geometry/strategies/spherical/distance_haversine.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace p1::navigation {

namespace {
// 与 SphericalGeometry / 1 号 roadmodel 同口径：IUGG 平均球半径。
constexpr double kMeanEarthRadiusM = 6371008.8;

namespace bg = boost::geometry;
using SphericalPoint = bg::model::point<double, 2, bg::cs::spherical_equatorial<bg::degree>>;

bool validCoordinate(const p1::contracts::GeoCoordinate& c) {
    return c.crs == p1::contracts::CoordinateSystem::WGS84 &&
           std::isfinite(c.latitudeDeg) && std::isfinite(c.longitudeDeg);
}

SphericalPoint sphericalPoint(const p1::contracts::GeoCoordinate& c) {
    return SphericalPoint{c.longitudeDeg, c.latitudeDeg};
}

double distanceM(const p1::contracts::GeoCoordinate& a, const p1::contracts::GeoCoordinate& b) {
    return haversineM(a, b);
}

// 球面线性插值（slerp）：A→B 大圆上距 A 弧长 alongInSegM 处的点。
// 与 cross_track 的垂足定义一致（段内插值；两端由调用方处理）。
p1::contracts::GeoCoordinate interpolateOnSegment(const p1::contracts::GeoCoordinate& a,
                                                  const p1::contracts::GeoCoordinate& b,
                                                  double segmentLengthM,
                                                  double alongInSegM) {
    if (segmentLengthM <= 1e-12) return a;
    const double t = std::clamp(alongInSegM / segmentLengthM, 0.0, 1.0);
    if (t <= 0.0) return a;
    if (t >= 1.0) return b;
    const double omega = segmentLengthM / kMeanEarthRadiusM; // A→B 角距（弧度）
    const double sinOmega = std::sin(omega);
    if (sinOmega <= 1e-15) return a; // 极短段：端点即插值（数值退化保护）
    const double latA = a.latitudeDeg * M_PI / 180.0, lonA = a.longitudeDeg * M_PI / 180.0;
    const double latB = b.latitudeDeg * M_PI / 180.0, lonB = b.longitudeDeg * M_PI / 180.0;
    // 单位球面向量
    const double ax[3] = {std::cos(latA) * std::cos(lonA), std::cos(latA) * std::sin(lonA),
                          std::sin(latA)};
    const double bx[3] = {std::cos(latB) * std::cos(lonB), std::cos(latB) * std::sin(lonB),
                          std::sin(latB)};
    const double wa = std::sin((1.0 - t) * omega) / sinOmega;
    const double wb = std::sin(t * omega) / sinOmega;
    const double f[3] = {wa * ax[0] + wb * bx[0], wa * ax[1] + wb * bx[1],
                         wa * ax[2] + wb * bx[2]};
    p1::contracts::GeoCoordinate out;
    out.crs = p1::contracts::CoordinateSystem::WGS84;
    out.latitudeDeg = std::asin(std::clamp(f[2], -1.0, 1.0)) * 180.0 / M_PI;
    out.longitudeDeg = std::atan2(f[1], f[0]) * 180.0 / M_PI;
    return out;
}
} // namespace

std::optional<RouteProjection> projectOntoPolyline(
    const std::vector<p1::contracts::GeoCoordinate>& polyline,
    const p1::contracts::GeoCoordinate& position) {
    if (polyline.size() < 2 || !validCoordinate(position) ||
        !std::all_of(polyline.begin(), polyline.end(), validCoordinate)) {
        return std::nullopt;
    }

    const SphericalPoint point = sphericalPoint(position);
    const bg::strategy::distance::cross_track<double> strategy{kMeanEarthRadiusM};

    RouteProjection best;
    best.deviationM = std::numeric_limits<double>::infinity();
    double cumulativeM = 0.0; // 路线起点到当前段起点的累计弧长
    for (std::size_t i = 0; i + 1 < polyline.size(); ++i) {
        const auto& a = polyline[i];
        const auto& b = polyline[i + 1];
        // 横向垂距（cross_track；垂足在段外时取较近端点距离）——与既有口径一致。
        const bg::model::segment<SphericalPoint> segment{sphericalPoint(a), sphericalPoint(b)};
        const double deviationM = bg::distance(point, segment, strategy);

        // 沿程与垂足（aviation formulary，与 cross_track 正交分解自洽）：
        //   d13 = |A→P|，θ12/θ13 = A→B/A→P 初始方位角（弧度）；
        //   垂足在 A 之前 ⇔ cos(θ13−θ12) ≤ 0；段内沿程 = R·acos(cos(d13/R)/cos(cross/R))；
        //   沿程 ≥ 段长 ⇔ 垂足越过 B（此时 cross_track 已退化为到 B 的距离）。
        double alongM = cumulativeM;
        p1::contracts::GeoCoordinate foot = a;
        const double d12M = distanceM(a, b);
        const double d13M = distanceM(a, position);
        const double theta12 = bg::azimuth(sphericalPoint(a), sphericalPoint(b));
        const double theta13 = bg::azimuth(sphericalPoint(a), point);
        if (d12M > 1e-12 && std::cos(theta13 - theta12) > 0.0) {
            // cos(cross/R) = sqrt(1 − sin²(cross/R))；cross = deviationM（段内垂距）。
            const double cosCross =
                std::sqrt(std::max(0.0, 1.0 - std::pow(deviationM / kMeanEarthRadiusM, 2)));
            const double c = std::clamp(
                std::cos(d13M / kMeanEarthRadiusM) / std::max(cosCross, 1e-15), -1.0, 1.0);
            const double alongInSegM = kMeanEarthRadiusM * std::acos(c);
            if (alongInSegM < d12M) {
                alongM = cumulativeM + alongInSegM;
                foot = interpolateOnSegment(a, b, d12M, alongInSegM);
            } else {
                alongM = cumulativeM + d12M;
                foot = b;
            }
        }
        if (deviationM < best.deviationM) {
            best.deviationM = deviationM;
            best.alongRouteDistanceM = alongM;
            best.footPoint = foot;
            best.segmentIndex = i;
        }
        cumulativeM += d12M;
    }
    if (!std::isfinite(best.deviationM)) return std::nullopt;
    return best;
}

std::vector<p1::contracts::GeoCoordinate> rerouteConnectBackPolyline(
    const std::vector<p1::contracts::GeoCoordinate>& route,
    const p1::contracts::GeoCoordinate& origin) {
    const auto projection = projectOntoPolyline(route, origin);
    if (!projection.has_value()) return {};
    // origin → 垂足（回连段）→ 原路线自垂足所在段下一起点的剩余顶点。
    // 垂足与相邻顶点重合（重合顶点/端点情形）时 GuidanceGenerator 的短段并段
    // 语义可消化，无须在此去重。
    std::vector<p1::contracts::GeoCoordinate> polyline;
    polyline.reserve(route.size() - projection->segmentIndex + 1);
    polyline.push_back(origin);
    polyline.push_back(projection->footPoint);
    polyline.insert(polyline.end(), route.begin() + static_cast<std::ptrdiff_t>(
                                             projection->segmentIndex) + 1,
                    route.end());
    return polyline;
}

bool RouteDeviationCalculator::setRoute(
    const std::vector<p1::contracts::GeoCoordinate>& polyline) {
    if (polyline.size() < 2 ||
        !std::all_of(polyline.begin(), polyline.end(), validCoordinate)) {
        route_.reset();
        return false;
    }
    route_ = polyline;
    return true;
}

void RouteDeviationCalculator::clearRoute() { route_.reset(); }

std::optional<RouteProjection> RouteDeviationCalculator::projectOntoRoute(
    const p1::contracts::GeoCoordinate& position) const {
    if (!route_.has_value()) return std::nullopt;
    return projectOntoPolyline(*route_, position);
}

std::optional<double> RouteDeviationCalculator::deviationM(
    const p1::contracts::GeoCoordinate& position) const {
    const auto projection = projectOntoRoute(position);
    if (!projection.has_value()) return std::nullopt;
    return projection->deviationM;
}

} // namespace p1::navigation
