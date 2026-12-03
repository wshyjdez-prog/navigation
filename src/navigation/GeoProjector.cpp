// DEC-20261201-1-geo-projector-01 (C1): Boost.Geometry srs (PROJ port,
// Boost 1.83, BSL-1.0) transverse Mercator, same definition as RoadModel.
#include "navigation/GeoProjector.h"

#include <boost/geometry.hpp>
#include <boost/geometry/srs/projection.hpp>
#include <cmath>
#include <cstdio>
#include <string>

namespace p1::navigation {
namespace bg = boost::geometry;
using LonLat = bg::model::point<double, 2, bg::cs::geographic<bg::degree>>;
using XY = bg::model::point<double, 2, bg::cs::cartesian>;

struct GeoProjector::Impl {
    std::string definition;
    bg::srs::projection<> projection;
    explicit Impl(std::string def) : definition(std::move(def)), projection(bg::srs::proj4(definition)) {}
};

namespace {
// WGS84 given as explicit a/rf and metres as the default unit: no lookup in
// Boost.Geometry's static ellipsoid/unit tables, so the projector is safe to
// construct during static initialisation of another translation unit.
std::string tmerc(double lat0, double lon0) {
    char text[200];
    std::snprintf(text, sizeof text,
                  "+proj=tmerc +a=6378137 +rf=298.257223563 +lat_0=%.12f +lon_0=%.12f +k=1 +x_0=0 +y_0=0",
                  lat0, lon0);
    return text;
}
} // namespace

GeoProjector::GeoProjector(double originLatDeg, double originLonDeg)
    : impl_(std::make_shared<const Impl>(tmerc(originLatDeg, originLonDeg))) {}

std::optional<p1::algorithms::model::MetricPoint> GeoProjector::operator()(
    const p1::contracts::GeoCoordinate& c) const {
    if (c.crs != p1::contracts::CoordinateSystem::WGS84 || !std::isfinite(c.latitudeDeg) ||
        !std::isfinite(c.longitudeDeg) || std::abs(c.latitudeDeg) > 90 || std::abs(c.longitudeDeg) > 180)
        return std::nullopt;
    XY xy;
    try {
        impl_->projection.forward(LonLat(c.longitudeDeg, c.latitudeDeg), xy);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const p1::algorithms::model::MetricPoint point{bg::get<0>(xy), bg::get<1>(xy)};
    if (!std::isfinite(point.x_m) || !std::isfinite(point.y_m)) return std::nullopt;
    return point;
}

std::optional<p1::contracts::GeoCoordinate> GeoProjector::inverse(p1::algorithms::model::MetricPoint m) const {
    if (!std::isfinite(m.x_m) || !std::isfinite(m.y_m)) return std::nullopt;
    LonLat ll;
    try {
        impl_->projection.inverse(XY(m.x_m, m.y_m), ll);
    } catch (const std::exception&) {
        return std::nullopt;
    }
    p1::contracts::GeoCoordinate c;
    c.crs = p1::contracts::CoordinateSystem::WGS84;
    c.longitudeDeg = bg::get<0>(ll);
    c.latitudeDeg = bg::get<1>(ll);
    if (!std::isfinite(c.latitudeDeg) || !std::isfinite(c.longitudeDeg)) return std::nullopt;
    return c;
}

const char* GeoProjector::definition() const { return impl_->definition.c_str(); }

} // namespace p1::navigation
