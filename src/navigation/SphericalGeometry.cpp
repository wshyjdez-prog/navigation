// 4 号第 3 次作业（修复轮）：球面几何原语实现（口径说明见头文件）。
#include "navigation/SphericalGeometry.h"

#include <boost/geometry.hpp>
#include <boost/geometry/algorithms/azimuth.hpp>
#include <boost/geometry/algorithms/distance.hpp>
#include <boost/geometry/strategies/spherical/distance_haversine.hpp>

#include <cmath>

namespace p1::navigation {

namespace {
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
    // Boost.Geometry azimuth 算法（开源口径统一，2026-12-03）：球面点对的初始
    // 方位角，返回弧度；与既有 atan2 公式同值（现有 bearing 测试为数值回归）。
    // 两点重合时方位角无定义，按 atan2(0,0)=0 的旧口径返回 0（正北）。
    if (a.longitudeDeg == b.longitudeDeg && a.latitudeDeg == b.latitudeDeg) return 0.0;
    const double rad = bg::azimuth(SphericalPoint{a.longitudeDeg, a.latitudeDeg},
                                   SphericalPoint{b.longitudeDeg, b.latitudeDeg});
    double deg = rad * kRadToDeg;
    if (deg < 0.0) deg += 360.0;
    return deg;
}

} // namespace p1::navigation
