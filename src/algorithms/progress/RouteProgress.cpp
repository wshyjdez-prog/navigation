// DEC-20261201-1-route-progress-01 (A2): Boost.Geometry R*-tree over the
// route segments (built once per route) + nearest query, then exact
// closest_points on the candidates within that distance so that ties keep the
// earliest segment, like the linear scan.
#include "progress/RouteProgress.h"
#include "progress/SegmentProjection.h"
#include <boost/geometry/geometries/box.hpp>
#include <boost/geometry/index/rtree.hpp>
#include <boost/geometry/strategies/strategies.hpp>
#include <iterator>

namespace p1::algorithms {
namespace {
namespace bg = boost::geometry;
namespace bgi = boost::geometry::index;
using Point = bg::model::d2::point_xy<double>;
using Segment = bg::model::segment<Point>;
using Box = bg::model::box<Point>;
using Value = std::pair<Segment, std::size_t>;
} // namespace

class RouteProgressIndex {
public:
    bool valid = true;
    std::vector<model::MetricPoint> route;
    std::vector<double> prefix;  // route length before segment i (route[i] -> route[i+1])
    bgi::rtree<Value, bgi::rstar<16>> tree;
};

std::shared_ptr<const RouteProgressIndex> buildRouteProgressIndex(
    const std::vector<model::MetricPoint>& route) {
    auto index = std::make_shared<RouteProgressIndex>();
    index->route = route;
    index->prefix.assign(route.empty() ? 0 : route.size() - 1, 0.0);
    std::vector<Value> values;
    double total = 0;
    for (std::size_t i = 1; i < route.size(); ++i) {
        const auto& a = route[i - 1];
        const auto& b = route[i];
        const auto hit = progress::projectOntoSegment(a.x_m, a.y_m, b.x_m, b.y_m, a.x_m, a.y_m);
        if (!hit || !std::isfinite(total + hit->lengthM)) { index->valid = false; break; }
        index->prefix[i - 1] = total;
        if (hit->lengthM == 0) continue;
        values.emplace_back(Segment{Point(a.x_m, a.y_m), Point(b.x_m, b.y_m)}, i - 1);
        total += hit->lengthM;
    }
    if (index->valid) index->tree = decltype(index->tree)(values.begin(), values.end());  // packing
    return index;
}

std::optional<RouteProgress> measureRouteProgress(const RouteProgressIndex& index, double x, double y) {
    if (!index.valid || index.tree.empty() || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    const auto& route = index.route;
    auto evaluate = [&](std::size_t i) {
        const auto& a = route[i];
        const auto& b = route[i + 1];
        return progress::projectOntoSegment(a.x_m, a.y_m, b.x_m, b.y_m, x, y);
    };
    const Point query(x, y);
    std::vector<Value> nearest;
    index.tree.query(bgi::nearest(query, 1), std::back_inserter(nearest));
    const auto first = evaluate(nearest.front().second);
    if (!first) return std::nullopt;
    // All segments within the nearest distance (plus rounding slack) are
    // re-evaluated exactly; keep the minimum, earliest segment on ties.
    const double r = first->distanceM * (1 + 1e-9) + 1e-9;
    const Box window(Point(x - r, y - r), Point(x + r, y + r));
    std::vector<Value> candidates;
    index.tree.query(bgi::intersects(window), std::back_inserter(candidates));
    std::optional<RouteProgress> best;
    std::size_t bestIndex = 0;
    for (const auto& [segment, i] : candidates) {
        (void)segment;
        const auto hit = evaluate(i);
        if (!hit) return std::nullopt;
        if (!best || hit->distanceM < best->distanceM || (hit->distanceM == best->distanceM && i < bestIndex)) {
            const auto& a = route[i];
            const auto& b = route[i + 1];
            const double t = hit->lengthM > 0 ? hit->offsetM / hit->lengthM : 0;
            best = RouteProgress{hit->distanceM, index.prefix[i] + hit->offsetM,
                a.x_m + (b.x_m - a.x_m) * t, a.y_m + (b.y_m - a.y_m) * t,
                (b.x_m - a.x_m) / hit->lengthM, (b.y_m - a.y_m) / hit->lengthM};
            bestIndex = i;
        }
    }
    return best;
}

std::optional<RouteProgress> measureRouteProgress(
    const std::vector<model::MetricPoint>& route, double x, double y) {
    return measureRouteProgress(*buildRouteProgressIndex(route), x, y);
}

} // namespace p1::algorithms
