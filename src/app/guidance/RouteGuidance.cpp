#include "app/guidance/RouteGuidance.h"

#include "app/NavigationWorkflow.h"

#include <boost/geometry.hpp>

#include <QElapsedTimer>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace p1::app::guidance {
namespace {

namespace bg = boost::geometry;
using GeoPoint = bg::model::point<double, 2, bg::cs::geographic<bg::degree>>;
using GeoLine = bg::model::linestring<GeoPoint>;
using contracts::GuidanceKind;

constexpr double kNodeSnapM = 0.5;          // route vertices are network nodes (tmerc round trip)
constexpr double kApproachM = 20.0;         // bearing window before/after a junction (at most)
constexpr double kMergeM = 5.0;             // junctions this close are one point

bg::srs::spheroid<double> wgs84() { return bg::srs::spheroid<double>(6378137.0, 6356752.3142451793); }

double distanceM(const GeoPoint& a, const GeoPoint& b) {
    static const bg::strategy::distance::geographic<bg::strategy::vincenty> strategy(wgs84());
    return bg::distance(a, b, strategy);
}

double azimuthDeg(const GeoPoint& a, const GeoPoint& b) {
    static const bg::strategies::azimuth::geographic<> strategy(wgs84());
    double degrees = bg::azimuth(a, b, strategy) * 180.0 / 3.14159265358979323846;
    if (degrees < 0.0) degrees += 360.0;
    return degrees;
}

double signedDelta(double from, double to) {
    double d = std::fmod(to - from, 360.0);
    if (d > 180.0) d -= 360.0;
    if (d <= -180.0) d += 360.0;
    return d;
}

// Incoming routable edges per node (the dataset only indexes outgoing ones).
struct ReverseIndex {
    QVector<quint32> offsets; // nodeCount + 1
    QVector<quint32> edges;   // edge indices grouped by to-node
};

std::shared_ptr<const ReverseIndex> reverseIndex(const std::shared_ptr<const data::OsmxDataset>& roads) {
    static std::mutex mutex;
    static std::weak_ptr<const data::OsmxDataset> cachedFor;
    static std::shared_ptr<const ReverseIndex> cached;
    std::lock_guard<std::mutex> lock(mutex);
    if (cached && cachedFor.lock() == roads) return cached;
    auto index = std::make_shared<ReverseIndex>();
    const auto& edges = roads->edges();
    index->offsets.fill(0, int(roads->nodeCount()) + 1);
    for (const auto& e : edges) ++index->offsets[int(e.to) + 1];
    for (int i = 1; i < index->offsets.size(); ++i) index->offsets[i] += index->offsets[i - 1];
    index->edges.resize(edges.size());
    auto cursor = index->offsets;
    for (int i = 0; i < edges.size(); ++i) index->edges[int(cursor[int(edges[i].to)]++)] = quint32(i);
    cached = index;
    cachedFor = roads;
    return cached;
}

struct Context {
    const RoadNetwork* network = nullptr;
    RouteMode mode = RouteMode::General;
    std::vector<GeoPoint> points;
    QVector<QPointF> lonLat;               // same vertices, x=longitude, y=latitude
    QVector<double> vertexM;
    QVector<std::optional<quint32>> nodes; // per vertex
    QVector<int> segmentWay;               // per segment, -1 unknown
    QHash<quint32, bool> carCache;

    bool usable(quint32 way) {
        if (mode != RouteMode::Driving) return true;
        auto it = carCache.find(way);
        if (it == carCache.end()) it = carCache.insert(way, carAllowed(*network->roads, way));
        return *it;
    }

    QString wayName(int segment) const {
        if (!network || segment < 0 || segment >= segmentWay.size() || segmentWay[segment] < 0) return {};
        return network->roads->displayName(quint32(segmentWay[segment]));
    }

    GeoPoint pointAt(double m) const {
        const double total = vertexM.back();
        m = std::clamp(m, 0.0, total);
        int k = int(std::upper_bound(vertexM.cbegin(), vertexM.cend(), m) - vertexM.cbegin()) - 1;
        k = std::clamp(k, 0, int(points.size()) - 2);
        const double within = m - vertexM[k];
        if (within <= 0.0) return points[k];
        if (within >= vertexM[k + 1] - vertexM[k]) return points[k + 1];
        static const bg::strategy::line_interpolate::geographic<bg::strategy::vincenty> strategy(wgs84());
        GeoLine segment{points[k], points[k + 1]};
        GeoPoint result;
        bg::line_interpolate(segment, within, result, strategy);
        return result;
    }
};

void annotate(Context& c, RouteGuidance& g) {
    const int n = int(c.points.size());
    c.nodes.fill(std::nullopt, n);
    c.segmentWay.fill(-1, n - 1);
    g.segments = n - 1;
    if (!c.network || !c.network->roads || !c.network->model) return;
    const auto& roads = *c.network->roads;
    // RoadModel R*-tree nearest node (node index == OSMX node index); a node
    // without outgoing edges (route end on a one-way) only qualifies as a target.
    using algorithms::roadmodel::Profile;
    for (int i = 0; i < n; ++i) {
        const algorithms::roadmodel::GeoPoint at{c.lonLat[i].y(), c.lonLat[i].x()};
        auto node = c.network->model->snap(at, Profile::General, true, kNodeSnapM);
        if (!node) node = c.network->model->snap(at, Profile::General, false, kNodeSnapM);
        if (node) c.nodes[i] = quint32(*node);
    }
    auto edgeWay = [&](quint32 from, quint32 to) -> int {
        const quint32 first = roads.outgoingEdgeFirst(from), count = roads.outgoingEdgeCount(from);
        for (quint32 k = 0; k < count; ++k) {
            const auto& e = roads.edgeAt(first + k);
            if (e.to == to) return int(e.way);
        }
        return -1;
    };
    for (int i = 0; i + 1 < n; ++i) {
        if (!c.nodes[i] || !c.nodes[i + 1]) continue;
        int way = edgeWay(*c.nodes[i], *c.nodes[i + 1]);
        if (way < 0) way = edgeWay(*c.nodes[i + 1], *c.nodes[i]);
        c.segmentWay[i] = way;
    }
    g.annotatedSegments = int(std::count_if(c.segmentWay.cbegin(), c.segmentWay.cend(), [](int w) { return w >= 0; }));
    // Partial segments (non-node ends) belong to the neighbouring road.
    for (int i = 1; i < c.segmentWay.size(); ++i)
        if (c.segmentWay[i] < 0) c.segmentWay[i] = c.segmentWay[i - 1];
    for (int i = c.segmentWay.size() - 2; i >= 0; --i)
        if (c.segmentWay[i] < 0) c.segmentWay[i] = c.segmentWay[i + 1];
}

void speedLimits(const Context& c, RouteGuidance& g) {
    if (!c.network || !c.network->roads) return;
    for (int i = 0; i < c.segmentWay.size(); ++i) {
        if (c.segmentWay[i] < 0) continue;
        const int kmh = c.network->roads->wayAt(quint32(c.segmentWay[i])).attributes.maxSpeedKmh;
        if (kmh <= 0) continue;
        if (!g.speedLimits.isEmpty() && g.speedLimits.back().kmh == kmh &&
            std::abs(g.speedLimits.back().toM - c.vertexM[i]) < 1e-6) {
            g.speedLimits.back().toM = c.vertexM[i + 1];
            continue;
        }
        g.speedLimits.append({c.vertexM[i], c.vertexM[i + 1], kmh, c.wayName(i)});
    }
}

void addManeuver(const Context& c, RouteGuidance& g, int vertex, int outgoingSegment, double turn) {
    const auto kind = classifyTurn(turn);
    if (kind == GuidanceKind::ContinueStraight) return;
    g.maneuvers.append({c.vertexM[vertex], kind, turn, c.wayName(outgoingSegment), vertex});
}

QVector<int> junctionsOf(Context& c) {
    QVector<int> junctions;
    if (!c.network || !c.network->roads) return junctions;
    const auto& roads = *c.network->roads;
    const auto reverse = reverseIndex(c.network->roads);
    for (int i = 1; i + 1 < int(c.points.size()); ++i) {
        if (!c.nodes[i]) continue;
        const quint32 v = *c.nodes[i];
        std::set<quint32> neighbours;
        const quint32 first = roads.outgoingEdgeFirst(v), count = roads.outgoingEdgeCount(v);
        for (quint32 k = 0; k < count; ++k) {
            const auto& e = roads.edgeAt(first + k);
            if (c.usable(e.way)) neighbours.insert(e.to);
        }
        for (quint32 k = reverse->offsets[int(v)]; k < reverse->offsets[int(v) + 1]; ++k) {
            const auto& e = roads.edgeAt(reverse->edges[int(k)]);
            if (c.usable(e.way)) neighbours.insert(e.from);
        }
        if (neighbours.size() >= 3) junctions.append(i);
    }
    return junctions;
}

// Maneuvers at real junctions and road-change corners (DEC-20261202-1-guidance-maneuver-01, B).
void topologyManeuvers(Context& c, RouteGuidance& g) {
    const QVector<int> real = junctionsOf(c);
    g.junctions = real.size();
    const QSet<int> isJunction(real.cbegin(), real.cend());
    // Candidate points: junctions, plus vertices where the route moves onto another road
    // (an L-corner without alternatives still needs a turn prompt when the road changes).
    QVector<int> junctions;
    for (int i = 1; i + 1 < int(c.points.size()); ++i) {
        const bool roadChange = c.segmentWay[i - 1] >= 0 && c.segmentWay[i] >= 0 && c.segmentWay[i - 1] != c.segmentWay[i];
        if (isJunction.contains(i) || roadChange) junctions.append(i);
    }
    // Each junction is measured on its own, with the bearing window shrunk to
    // the gap to the neighbouring junctions (<= 20 m): a staggered crossing
    // (left, then right 20 m later) stays two maneuvers, and on a divided road
    // the near carriageway reads straight while the far one carries the turn.
    // Junctions closer than kMergeM are one point.
    for (int j = 0; j < junctions.size();) {
        int last = j;
        while (last + 1 < junctions.size() && c.vertexM[junctions[last + 1]] - c.vertexM[junctions[last]] < kMergeM) ++last;
        const int firstVertex = junctions[j], lastVertex = junctions[last];
        const double at = c.vertexM[firstVertex], end = c.vertexM[lastVertex];
        const double previous = j > 0 ? c.vertexM[junctions[j - 1]] : -1e9;
        const double next = last + 1 < junctions.size() ? c.vertexM[junctions[last + 1]] : 1e9;
        const double back = std::clamp(at - previous, kMergeM, kApproachM);
        const double ahead = std::clamp(next - end, kMergeM, kApproachM);
        const GeoPoint before = c.pointAt(at - back), pivotIn = c.points[firstVertex];
        const GeoPoint pivotOut = c.points[lastVertex], after = c.pointAt(end + ahead);
        if (distanceM(before, pivotIn) > 0.5 && distanceM(pivotOut, after) > 0.5) {
            const double turn = signedDelta(azimuthDeg(before, pivotIn), azimuthDeg(pivotOut, after));
            // Staying on the same road through a junction (same way, or same non-empty
            // name) with a change under 45° is the road's own bend, not a maneuver.
            const int inWay = c.segmentWay[firstVertex - 1], outWay = c.segmentWay[lastVertex];
            const QString inName = c.wayName(firstVertex - 1), outName = c.wayName(lastVertex);
            const bool sameRoad = inWay >= 0 && (inWay == outWay || (!inName.isEmpty() && inName == outName));
            bool atJunction = false;
            for (int k = j; k <= last; ++k) atJunction = atJunction || isJunction.contains(junctions[k]);
            // Without a junction only a real road change of at least 45° is a maneuver.
            const bool keep = atJunction ? !(sameRoad && std::abs(turn) < 45.0) : (!sameRoad && std::abs(turn) >= 45.0);
            if (keep) addManeuver(c, g, firstVertex, lastVertex, turn);
        }
        j = last + 1;
    }
}

} // namespace

GuidanceKind classifyTurn(double turn) {
    const double a = std::abs(turn);
    if (!std::isfinite(turn) || a < 20.0) return GuidanceKind::ContinueStraight;
    if (a >= 160.0) return GuidanceKind::UTurn;
    if (a < 45.0) return turn > 0 ? GuidanceKind::SlightRight : GuidanceKind::SlightLeft;
    if (a < 120.0) return turn > 0 ? GuidanceKind::TurnRight : GuidanceKind::TurnLeft;
    return turn > 0 ? GuidanceKind::SharpRight : GuidanceKind::SharpLeft;
}

QString maneuverAction(GuidanceKind kind) {
    switch (kind) {
    case GuidanceKind::TurnLeft: return QStringLiteral("左转");
    case GuidanceKind::TurnRight: return QStringLiteral("右转");
    case GuidanceKind::SlightLeft: return QStringLiteral("稍向左转");
    case GuidanceKind::SlightRight: return QStringLiteral("稍向右转");
    case GuidanceKind::SharpLeft: return QStringLiteral("向左急转");
    case GuidanceKind::SharpRight: return QStringLiteral("向右急转");
    case GuidanceKind::UTurn: return QStringLiteral("掉头");
    case GuidanceKind::KeepLeft: return QStringLiteral("靠左行驶");
    case GuidanceKind::KeepRight: return QStringLiteral("靠右行驶");
    default: return {};
    }
}

namespace {
bool prepare(Context& c, const RoadNetwork* network, const QVector<QPointF>& route, RouteMode mode) {
    c.network = network;
    c.mode = mode;
    for (const auto& p : route) {
        if (!std::isfinite(p.x()) || !std::isfinite(p.y()) || std::abs(p.x()) > 180.0 || std::abs(p.y()) > 85.0)
            return false;
        const GeoPoint point(p.x(), p.y());
        if (!c.points.empty() && distanceM(c.points.back(), point) < 1e-3) continue;
        c.points.push_back(point);
        c.lonLat.append(p);
    }
    if (c.points.size() < 2) return false;
    c.vertexM.reserve(qsizetype(c.points.size()));
    c.vertexM.append(0.0);
    for (int i = 1; i < int(c.points.size()); ++i) c.vertexM.append(c.vertexM.back() + distanceM(c.points[i - 1], c.points[i]));
    return true;
}

} // namespace

RouteGuidance buildRouteGuidance(const RoadNetwork* network, const QVector<QPointF>& route,
                                 RouteMode mode) {
    QElapsedTimer clock;
    clock.start();
    RouteGuidance g;
    Context c;
    if (!prepare(c, network, route, mode)) return g;
    g.vertexM = c.vertexM;
    g.totalM = c.vertexM.back();
    annotate(c, g);
    speedLimits(c, g);
    topologyManeuvers(c, g);
    g.elapsedMs = clock.nsecsElapsed() / 1e6;
    return g;
}

} // namespace p1::app::guidance
