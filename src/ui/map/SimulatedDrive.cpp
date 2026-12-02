#include "ui/map/SimulatedDrive.h"

#include "app/NavigationWorkflow.h"
#include "navigation/SimulatedGpsLocationSource.h"

#include <QDateTime>

#include <cmath>

namespace p1::ui {

SimulatedDrive::SimulatedDrive(app::NavigationWorkflow* flow, QObject* parent)
    : QObject(parent), flow_(flow) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, [this] {
        const int elapsed = clock_.isValid() ? int(clock_.restart()) : kTickMs;
        tick(qBound(0, elapsed, 1000));
    });
    connect(flow_, &app::NavigationWorkflow::changed, this, &SimulatedDrive::onFlowChanged);
    connect(flow_, &app::NavigationWorkflow::navigationMatchUpdated, this, &SimulatedDrive::onMatchUpdated);
}

SimulatedDrive::~SimulatedDrive() {
    timer_.stop();
    if (active_ && liveIsOurs()) flow_->stopNavigation();
    active_ = false;
}

bool SimulatedDrive::liveIsOurs() const {
    if (!flow_) return false;
    const auto& live = flow_->liveNavigation();
    return live.active && live.sessionId == liveSession_;
}

bool SimulatedDrive::start() {
    stop();
    error_.clear();
    if (!flow_) return false;
    const auto route = flow_->state().route;
    if (flow_->busy() || !flow_->state().network || route.size() < 2) {
        error_ = QStringLiteral("请先加载地图并计算路线");
        return false;
    }
    route_ = route;
    if (!truth_.setRoute(route_) || !display_.setRoute(route_)) {
        error_ = QStringLiteral("路线无效，无法模拟导航");
        return false;
    }
    truth_.setSpeedMultiplier(multiplier_);
    truth_.start();
    display_.start();
    // A new deterministic seed per run of this object: same order of runs -> same fixes.
    source_ = new navigation::SimulatedGpsLocationSource(
        this, navigation::GpsDriftModel::kDefaultSeed + ++runs_);
    if (!flow_->startNavigation(source_)) {
        error_ = QStringLiteral("无法开始连续导航（地图匹配）：") + flow_->status();
        delete source_;
        source_ = nullptr;
        truth_.stop();
        display_.stop();
        return false;
    }
    liveSession_ = flow_->liveNavigation().sessionId;
    active_ = true;
    arrived_ = paused_ = dragging_ = haveMatch_ = false;
    reroutes_ = 0;
    published_ = 0;
    source_->start();
    epochMs_ = QDateTime::currentMSecsSinceEpoch();
    simTimeMs_ = 0;
    simClockMs_ = 0.0;
    publishFix();  // first fix right away
    clock_.restart();
    if (autoTick_) timer_.start();
    emit changed();
    return true;
}

void SimulatedDrive::stop() {
    const bool wasShown = active_ || source_;
    timer_.stop();
    clock_.invalidate();
    const bool ours = active_ && liveIsOurs();
    active_ = false;  // the workflow's "stopped" update must not re-enter onFlowChanged()
    if (ours) flow_->stopNavigation();
    if (source_) {
        source_->stop();
        source_->deleteLater();
        source_ = nullptr;
    }
    fixes_.clear();
    snapshot_.reset();
    matched_.reset();
    matchedDistanceM_.reset();
    free_.reset();
    arrived_ = paused_ = dragging_ = haveMatch_ = false;
    truth_.stop();
    display_.stop();
    if (wasShown) emit changed();
}

void SimulatedDrive::setPaused(bool paused) {
    if (!active_ || arrived_ || paused_ == paused) return;
    paused_ = paused;
    if (paused) truth_.pause();
    else truth_.resume();
    if (snapshot_) snapshot_->paused = paused_;
    emit changed();
}

void SimulatedDrive::setSpeedMultiplier(double multiplier) {
    if (!std::isfinite(multiplier) || multiplier < 0.25 || multiplier > 16.0) return;
    multiplier_ = multiplier;
    truth_.setSpeedMultiplier(multiplier);
    emit changed();
}

void SimulatedDrive::setAutoTick(bool enabled) {
    autoTick_ = enabled;
    if (!enabled) timer_.stop();
    else if (active_ && !arrived_) {
        clock_.restart();
        timer_.start();
    }
}

void SimulatedDrive::tick(int wallElapsedMs) {
    if (!active_ || arrived_ || wallElapsedMs <= 0) return;
    bool moved = false;
    if (!dragging_ && !free_ && !paused_) {
        const double before = truth_.travelledM();
        truth_.advance(wallElapsedMs);
        moved = truth_.travelledM() != before;
    }
    simClockMs_ += wallElapsedMs * multiplier_;
    bool published = false;
    for (int guard = 0; simClockMs_ >= kGpsIntervalMs && guard < 32 && active_ && !arrived_; ++guard) {
        simClockMs_ -= kGpsIntervalMs;
        simTimeMs_ += kGpsIntervalMs;
        published = publishFix() || published;
    }
    if (simClockMs_ >= kGpsIntervalMs) simClockMs_ = 0.0;  // drop a backlog instead of a burst
    if (moved || published) emit changed();
}

std::optional<QPointF> SimulatedDrive::truePosition() const {
    if (!active_) return std::nullopt;
    if (free_) return free_;
    const auto& snapshot = truth_.snapshot();
    if (!snapshot || !snapshot->currentPosition) return std::nullopt;
    const auto& c = snapshot->currentPosition->coordinate;
    return QPointF(c.longitudeDeg, c.latitudeDeg);
}

bool SimulatedDrive::publishFix() {
    if (!source_) return false;
    const auto truth = truePosition();
    if (!truth) return false;
    std::optional<double> speed, bearing;
    if (!free_ && !dragging_) {
        const auto& position = truth_.snapshot()->currentPosition;
        speed = position->speedMps;
        bearing = position->bearingDeg;
    }
    // positionUpdated is delivered synchronously: the workflow may match,
    // stop or publish a new route inside this call.
    const auto fix = source_ ? source_->publish(truth->y(), truth->x(), epochMs_ + simTimeMs_, speed, bearing)
                             : std::nullopt;
    if (!fix || !active_) return false;  // the workflow may have stopped us inside publish()
    ++published_;
    fixes_.append(*fix);
    if (fixes_.size() > kFixHistory) fixes_.remove(0, fixes_.size() - kFixHistory);
    return true;
}

void SimulatedDrive::onMatchUpdated() {
    if (!flow_ || !active_ || arrived_ || !liveIsOurs()) return;
    const auto& live = flow_->liveNavigation();
    if (!live.match || !live.match->matched ||
        live.match->matched->crs != contracts::CoordinateSystem::WGS84) return;
    if (haveMatch_ && live.match->locationSeq == lastMatchSeq_) return;
    haveMatch_ = true;
    lastMatchSeq_ = live.match->locationSeq;
    const QPointF matched(live.match->matched->longitudeDeg, live.match->matched->latitudeDeg);
    matched_ = matched;
    matchedDistanceM_ = live.match->distanceToRouteM;
    // Progress, guidance and remaining distance at the matched position. The
    // end of the route is reserved for the arrival rule below.
    if (const auto hit = display_.nearestOnRoute(matched))
        display_.seekTo(std::min(hit->travelledM, std::max(0.0, display_.totalM() - 0.05)));
    snapshot_ = display_.snapshot();
    if (snapshot_ && snapshot_->currentPosition) {
        auto& position = *snapshot_->currentPosition;
        position.coordinate = *live.match->matched;
        position.speedMps = (!free_ && !dragging_ && !paused_) ? truth_.snapshot()->currentPosition->speedMps
                                                               : std::optional<double>(0.0);
        position.horizontalAccuracyM = fixes_.isEmpty() ? std::nullopt
                                                        : std::optional<double>(fixes_.back().horizontalAccuracyM);
        snapshot_->paused = paused_;
        snapshot_->source = contracts::SourceKind::Mock;
    }
    if (!free_ && truth_.arrived() && display_.remainingM() <= kArrivalM + 0.05) {
        arrive();
        return;
    }
    emit changed();
}

void SimulatedDrive::arrive() {
    arrived_ = true;
    timer_.stop();
    display_.seekTo(display_.totalM());
    const auto matched = snapshot_ && snapshot_->currentPosition ? snapshot_->currentPosition->coordinate
                                                                 : contracts::GeoCoordinate{};
    snapshot_ = display_.snapshot();
    if (snapshot_ && snapshot_->currentPosition) {
        if (matched_) snapshot_->currentPosition->coordinate = matched;
        snapshot_->currentPosition->speedMps = 0.0;
        snapshot_->source = contracts::SourceKind::Mock;
    }
    if (liveIsOurs()) flow_->stopNavigation();
    if (source_) source_->stop();
    emit changed();
}

void SimulatedDrive::onFlowChanged() {
    if (!flow_ || !active_ || arrived_) return;
    if (!liveIsOurs()) {
        // Stopped elsewhere (algorithm page, new plan, endpoint change).
        error_ = QStringLiteral("连续导航已停止：") + flow_->status();
        stop();
        return;
    }
    const auto& route = flow_->state().route;
    if (route.size() >= 2 && route != route_) adoptRoute(route);
}

void SimulatedDrive::adoptRoute(const QVector<QPointF>& route) {
    const auto truth = truePosition();
    route_ = route;
    ++reroutes_;
    if (!truth_.setRoute(route_) || !display_.setRoute(route_)) {
        error_ = QStringLiteral("重算路线无效");
        stop();
        return;
    }
    truth_.setSpeedMultiplier(multiplier_);
    truth_.start();
    display_.start();
    if (paused_) truth_.pause();
    if (dragging_) reroutedDuringDrag_ = true;
    else if (truth) {
        if (const auto hit = truth_.nearestOnRoute(*truth)) truth_.seekTo(hit->travelledM);
        free_.reset();
    }
    emit changed();
}

void SimulatedDrive::beginDrag() {
    if (!active_ || arrived_) return;
    free_ = truePosition();
    dragging_ = bool(free_);
    reroutedDuringDrag_ = false;
    emit changed();
}

void SimulatedDrive::dragTo(QPointF geo) {
    if (!dragging_ || !std::isfinite(geo.x()) || !std::isfinite(geo.y()) ||
        std::abs(geo.x()) > 180.0 || std::abs(geo.y()) > 85.0) return;
    free_ = geo;
    emit changed();
}

void SimulatedDrive::endDrag() {
    if (!dragging_) return;
    dragging_ = false;
    if (free_) {
        // The navigation re-planned from this spot: drive on along the new route.
        const auto hit = truth_.nearestOnRoute(*free_);
        if (hit && (reroutedDuringDrag_ || hit->distanceM <= kRejoinRouteM)) {
            truth_.seekTo(hit->travelledM);
            if (paused_ && !truth_.arrived()) truth_.pause();
            free_.reset();
        }
    }
    clock_.restart();
    emit changed();
}

QString SimulatedDrive::phase() const {
    if (!active_) return QStringLiteral("路线已就绪 · 模拟 GPS + 地图匹配");
    if (arrived_) return QStringLiteral("已到达目的地");
    if (!flow_) return {};
    const auto& live = flow_->liveNavigation();
    if (dragging_) return QStringLiteral("拖动真实位置 · GPS 点随之生成");
    if (live.preparing) return QStringLiteral("准备匹配路网（UBODT）…");
    if (live.rerouting) return QStringLiteral("偏航确认，正在重新规划");
    if (matchedDistanceM_ && *matchedDistanceM_ > 15.0)
        return QStringLiteral("匹配位置偏离路线 %1 m").arg(*matchedDistanceM_, 0, 'f', 0);
    using algorithms::FmmStatus;
    const bool matchFailed = live.matchStatus && *live.matchStatus != FmmStatus::Matched &&
        *live.matchStatus != FmmStatus::WaitingForPoints;
    if (matchFailed && (!snapshot_ || free_))
        return QStringLiteral("地图匹配未成功：") + flow_->status();
    if (free_) return QStringLiteral("已离开路线，等待偏航重算");
    if (!snapshot_) return QStringLiteral("等待首次地图匹配");
    if (paused_) return QStringLiteral("车辆停止 · GPS 持续定位");
    return QStringLiteral("导航中 · %1× · 可拖动图标").arg(multiplier_, 0, 'g', 2);
}

} // namespace p1::ui
