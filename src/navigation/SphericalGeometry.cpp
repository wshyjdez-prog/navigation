// 4 号第 3 次作业（修复轮）：球面几何原语实现（口径说明见头文件）。
#include "navigation/SphericalGeometry.h"

#include <boost/geometry.hpp>
#include <boost/geometry/algorithms/distance.hpp>
#include <boost/geometry/strategies/spherical/distance_haversine.hpp>

#include <cmath>

namespace p1::navigation {

namespace {
constexpr double kDegToRad = M_PI / 180.0;
constexpr double kRadToDeg = 180.0 / M_PI;
// 与 1 号 roadmodel（DEC-20261126-1-road-model-01）同口径：IUGG 平均球半径。
constexpr double kMeanEarthRadiusM = 6371008.8;

namespace bg = boost::geometry;
using SphericalPoint = bg::model::point<double, 2, bg::cs::spherical_equatorial<bg::degree>>;
} // namespace

double haversineM(const p1::contracts::GeoCoordinate& a,
                  const p1::contracts::GeoCoordinate& b) {
    const bg::strategy::distance::haversine<double> strategy{kMeanEarthRadiusM};
    // spherical_equatorial 坐标序为（经度, 纬度），度。
    return bg::distance(SphericalPoint{a.longitudeDeg, a.latitudeDeg},
                        SphericalPoint{b.longitudeDeg, b.latitudeDeg}, strategy);
}

double sphericalBearingDeg(const p1::contracts::GeoCoordinate& a,
                           const p1::contracts::GeoCoordinate& b) {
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

} // namespace p1::navigation
