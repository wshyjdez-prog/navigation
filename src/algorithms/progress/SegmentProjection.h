#pragma once
// Point-to-segment projection on planar metre coordinates, delegated to
// Boost.Geometry (closest_points / length / distance, BSL-1.0).
// Coordinates are first translated to the segment start and scaled by the
// segment's largest extent, so that extremely short segments (1e-180 m) do
// not underflow when Boost.Geometry squares the differences; results are
// scaled back to metres.
#include <boost/geometry/algorithms/closest_points.hpp>
#include <boost/geometry/algorithms/distance.hpp>
#include <boost/geometry/algorithms/length.hpp>
#include <boost/geometry/geometries/point_xy.hpp>
#include <boost/geometry/geometries/segment.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace p1::algorithms::progress {

struct SegmentHit {
    double distanceM{};  // point -> closest point on the segment
    double offsetM{};    // segment start -> closest point
    double lengthM{};    // segment length
};

// Returns nullopt for non-finite input or a non-finite segment; a zero-length
// segment yields lengthM == 0 (callers skip it).
inline std::optional<SegmentHit> projectOntoSegment(double ax, double ay, double bx, double by,
                                                    double px, double py) {
    namespace bg = boost::geometry;
    using Point = bg::model::d2::point_xy<double>;
    using Segment = bg::model::segment<Point>;
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by) ||
        !std::isfinite(px) || !std::isfinite(py))
        return std::nullopt;
    const double dx = bx - ax, dy = by - ay, qx = px - ax, qy = py - ay;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(qx) || !std::isfinite(qy))
        return std::nullopt;
    const double scale = std::max(std::abs(dx), std::abs(dy));
    if (scale == 0) return SegmentHit{0, 0, 0};
    const Segment unit{Point(0, 0), Point(dx / scale, dy / scale)};
    const Point query(qx / scale, qy / scale);
    Segment shortest;
    bg::closest_points(query, unit, shortest);
    SegmentHit hit;
    hit.lengthM = bg::length(unit) * scale;
    hit.distanceM = bg::length(shortest) * scale;
    hit.offsetM = std::clamp(bg::distance(Point(0, 0), shortest.second) * scale, 0.0, hit.lengthM);
    if (!std::isfinite(hit.lengthM) || !std::isfinite(hit.distanceM) || !std::isfinite(hit.offsetM))
        return std::nullopt;
    return hit;
}

} // namespace p1::algorithms::progress
