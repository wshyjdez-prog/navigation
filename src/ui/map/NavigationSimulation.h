#pragma once

#include "contracts/NavigationTypes.h"

#include <boost/geometry.hpp>
#include <boost/geometry/geometries/point_xy.hpp>

#include <QPointF>
#include <QVector>

#include <memory>
#include <optional>
#include <vector>

namespace p1::algorithms { class RouteProgressIndex; }
namespace p1::navigation { class GeoProjector; }

namespace p1::ui {

using NavigationGeoPoint = boost::geometry::model::d2::point_xy<
    double, boost::geometry::cs::geographic<boost::geometry::degree>>;
using NavigationGeoLine =
    boost::geometry::model::linestring<NavigationGeoPoint>;

// UI-side deterministic playback used for the third-assignment demonstration.
// It produces the same NavigationSnapshot consumed by production presentation
// code; it is not a navigation state machine and never marks source=real.
// Geodesic distance, line interpolation and azimuth use Boost.Geometry's
// geographic Vincenty implementation (BSL-1.0), not a hand-written projection.
class NavigationSimulation final {
public:
    bool setRoute(const QVector<QPointF>& geoRoute,
                  double speedMps = 8.33,
                  const QString& dataVersion = QStringLiteral("mock-navigation-demo"));
    void start();
    void pause();
    void resume();
    void stop();
    void setSpeedMultiplier(double multiplier);
    void advance(int elapsedMs);

    // Manual progress (dragging the current-position marker). Only while a
    // navigation snapshot exists (after start(), before stop()).
    // nearestTravelledM: route distance of the route point closest to geo
    // (x=longitude, y=latitude); nullopt without a route or for invalid input.
    // The closest point is found by the confirmed route-progress module
    // (Boost.Geometry R*-tree + closest_points, DEC-20261201-1-route-progress-01)
    // in the member-4 GeoProjector tmerc plane, then mapped to geodesic metres.
    std::optional<double> nearestTravelledM(QPointF geo) const;
    struct RouteHit {
        double travelledM = 0.0;  // geodesic route distance of the closest route point
        double distanceM = 0.0;   // geo -> closest route point (planar tmerc metres)
    };
    std::optional<RouteHit> nearestOnRoute(QPointF geo) const;
    // Route point at travelledM (clamped), x=longitude, y=latitude.
    std::optional<QPointF> pointAtTravelled(double travelledM) const;
    double totalM() const { return totalM_; }
    // Moves the vehicle to travelledM (clamped to the route). Reaching the end
    // arrives; moving back from an arrival resumes navigation in the paused state.
    bool seekTo(double travelledM);

    bool hasRoute() const { return cumulativeM_.size() >= 2; }
    bool running() const { return running_; }
    bool paused() const { return paused_; }
    bool arrived() const { return arrived_; }
    double speedMultiplier() const { return speedMultiplier_; }
    double travelledM() const { return travelledM_; }
    double remainingM() const { return qMax(0.0, totalM_ - travelledM_); }
    const std::optional<contracts::NavigationSnapshot>& snapshot() const { return snapshot_; }

private:
    void updateSnapshot();
    QPointF pointAt(double distanceM, double* bearingDeg) const;
    void updateGuidance();

    NavigationGeoLine geoRoute_;
    QVector<double> cumulativeM_;
    std::vector<double> planarCumulativeM_;
    std::shared_ptr<const navigation::GeoProjector> projector_;
    std::shared_ptr<const algorithms::RouteProgressIndex> progress_;
    QString dataVersion_;
    std::optional<contracts::NavigationSnapshot> snapshot_;
    double baseSpeedMps_ = 8.33;
    double speedMultiplier_ = 1.0;
    double totalM_ = 0.0;
    double travelledM_ = 0.0;
    std::uint64_t navigationId_ = 0;
    bool running_ = false;
    bool paused_ = false;
    bool arrived_ = false;
};

} // namespace p1::ui
