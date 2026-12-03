#pragma once
// Deviation from / distance along the current route for a matched position.
// Planar metres in the network projection (RoadModel tmerc). The geometry work
// is done by Boost.Geometry: an R*-tree over the route segments built once per
// route, nearest query, exact closest_points on the candidates
// (DEC-20261201-1-route-progress-01).
#include "model/Types.h"
#include <memory>
#include <optional>
#include <vector>

namespace p1::algorithms {

struct RouteProgress {
    double distanceM{};  // shortest distance from the point to the route
    double alongM{};     // route length from the start to the closest point
    double x{}, y{};     // the closest route point (same planar metres)
    double dirX{}, dirY{};  // unit direction of travel on that route segment
};

// Immutable, thread-safe once built; build it once per published route.
class RouteProgressIndex;

std::shared_ptr<const RouteProgressIndex> buildRouteProgressIndex(
    const std::vector<model::MetricPoint>& route);

// Nearest route point; ties keep the earliest segment. Zero-length segments
// are skipped; nullopt for non-finite input or a route without length.
std::optional<RouteProgress> measureRouteProgress(const RouteProgressIndex& index, double x, double y);

// Convenience: builds a temporary index.
std::optional<RouteProgress> measureRouteProgress(
    const std::vector<model::MetricPoint>& route, double x, double y);

} // namespace p1::algorithms
