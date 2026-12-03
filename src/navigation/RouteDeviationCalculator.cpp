// 4 号：偏离量计算实现（方案 B 过渡，设计与边界说明见头文件）。
#include "navigation/RouteDeviationCalculator.h"

#include <boost/geometry.hpp>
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
} // namespace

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

std::optional<double> RouteDeviationCalculator::deviationM(
    const p1::contracts::GeoCoordinate& position) const {
    if (!route_.has_value() || !validCoordinate(position)) return std::nullopt;

    // cross_track：球面点到大圆弧段的垂距（垂足在段外时取端点距离）。
    const bg::strategy::distance::cross_track<double> strategy{kMeanEarthRadiusM};
    const SphericalPoint point{position.longitudeDeg, position.latitudeDeg};
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i + 1 < route_->size(); ++i) {
        const bg::model::segment<SphericalPoint> segment{
            SphericalPoint{(*route_)[i].longitudeDeg, (*route_)[i].latitudeDeg},
            SphericalPoint{(*route_)[i + 1].longitudeDeg, (*route_)[i + 1].latitudeDeg}};
        best = std::min(best, bg::distance(point, segment, strategy));
    }
    if (!std::isfinite(best)) return std::nullopt;
    return best;
}

} // namespace p1::navigation
