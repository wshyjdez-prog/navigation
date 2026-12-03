#include "ui/map/SimulatedDrive.h"

#include "app/NavigationWorkflow.h"
#include "app/guidance/RouteGuidance.h"
#include "navigation/SimulatedGpsLocationSource.h"

#include <QDateTime>

#include <algorithm>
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
    connect(flow_, &app::NavigationWorkflow::navigationPositionUpdated, this, &SimulatedDrive::onMatchUpdated);
    connect(flow_, &app::NavigationWorkflow::navigationRerouteRequested, this, [this] {
        // Once per off-route episode: a rejected attempt is retried by the workflow without a new prompt.
        if (!active_ || arrived_ || !liveIsOurs() || offRouteSaid_) return;
        offRouteSaid_ = true;
        say({{QStringLiteral("您已偏离路线，正在重新规划"), true}});
    });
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

bool SimulatedDrive::start() { return begin(nullptr); }

bool SimulatedDrive::startReal(contracts::LocationSource* source) {
    if (!source) {
        stop();
        error_ = QStringLiteral("没有可用的真实定位源（GeoClue2 未编译进本程序）");
        return false;
    }
    return begin(source);
}

bool SimulatedDrive::begin(contracts::LocationSource* external) {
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
    display_.start();
    contracts::LocationSource* input = external;
    if (!external) {
        truth_.setSpeedMultiplier(multiplier_);
        truth_.start();
        // A new deterministic seed per run of this object: same order of runs -> same fixes.
        source_ = new navigation::SimulatedGpsLocationSource(
            this, navigation::GpsDriftModel::kDefaultSeed + ++runs_);
        input = source_;
    }
    if (!flow_->startNavigation(input)) {
        error_ = QStringLiteral("无法开始连续导航（地图匹配）：") + flow_->status();
        delete source_;
        source_ = nullptr;
        truth_.stop();
        display_.stop();
        return false;
    }
    liveSession_ = flow_->liveNavigation().sessionId;
    // Matching needs the FMM programs: say so right away instead of after three failed preparations.
    backendProblem_ = app::NavigationWorkflow::matchingBackendProblem();
    active_ = true;
    spoken_.clear();
    offRouteSaid_ = false;
    resetGuidance(false);
    settledOnRoute_ = 0;
    say(announcer_.update(0.0));  // “开始导航，全程 X …” right away; later prompts follow the matched position
    arrived_ = paused_ = dragging_ = haveMatch_ = false;
    reroutes_ = 0;
    published_ = 0;
    if (external) {
        external_ = external;
        sourceStatus_ = external->status();
        externalConnections_.append(connect(external, &contracts::LocationSource::positionUpdated,
                                            this, &SimulatedDrive::onExternalFix));
        externalConnections_.append(connect(external, &contracts::LocationSource::statusChanged, this,
            [this](contracts::LocationStatus status) {
                sourceStatus_ = status;
                if (status == contracts::LocationStatus::Active) sourceError_.clear();
                emit changed();
            }));
        externalConnections_.append(connect(external, &contracts::LocationSource::errorOccurred, this,
            [this](const contracts::LocationError& error) {
                sourceError_ = error.message;
                emit changed();
            }));
        emit changed();
        external->start();  // status/fixes arrive asynchronously (D-Bus)
        return active_;
    }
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
    const bool wasShown = active_ || source_ || external_;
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
    for (const auto& c : externalConnections_) disconnect(c);
    externalConnections_.clear();
    if (external_) external_->stop();
    external_ = nullptr;
    sourceStatus_.reset();
    sourceError_.clear();
    fixToRouteM_.reset();
    externalSpeedMps_.reset();
    fixes_.clear();
    snapshot_.reset();
    matched_.reset();
    matchedDistanceM_.reset();
    free_.reset();
    arrived_ = paused_ = dragging_ = haveMatch_ = false;
    announcer_.clear();
    truth_.stop();
    display_.stop();
    if (wasShown) emit changed();
}

void SimulatedDrive::setPaused(bool paused) {
    if (!active_ || arrived_ || external_ || paused_ == paused) return;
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
    // One fix per real second while playing faster (fix spacing = multiplier seconds,
    // at most 4 s so the workflow's 5 s gap rule keeps the matching window): fmm runs
    // once per fix, and a result that arrives after a newer fix is discarded.
    const double interval = kGpsIntervalMs * std::clamp(multiplier_, 1.0, 4.0);
    bool published = false;
    for (int guard = 0; simClockMs_ >= interval && guard < 32 && active_ && !arrived_; ++guard) {
        simClockMs_ -= interval;
        simTimeMs_ += qint64(std::lround(interval));
        published = publishFix() || published;
    }
    if (simClockMs_ >= interval) simClockMs_ = 0.0;  // drop a backlog instead of a burst
    if (moved || published) emit changed();
}

std::optional<QPointF> SimulatedDrive::truePosition() const {
    if (!active_ || external_) return std::nullopt;  // real mode has no simulated truth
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

void SimulatedDrive::onExternalFix(const contracts::PositionSample& sample) {
    if (!active_ || arrived_ || !external_ || sample.sessionId != external_->sessionId() ||
        sample.coordinate.crs != contracts::CoordinateSystem::WGS84) return;
    navigation::GpsFix fix;
    fix.latitudeDeg = sample.coordinate.latitudeDeg;
    fix.longitudeDeg = sample.coordinate.longitudeDeg;
    fix.horizontalAccuracyM = sample.horizontalAccuracyM.value_or(0.0);
    fix.seq = sample.seq;
    ++published_;
    fixes_.append(fix);
    if (fixes_.size() > kFixHistory) fixes_.remove(0, fixes_.size() - kFixHistory);
    externalSpeedMps_ = sample.speedMps;
    const auto hit = display_.nearestOnRoute({fix.longitudeDeg, fix.latitudeDeg});
    fixToRouteM_ = hit ? std::optional<double>(hit->distanceM) : std::nullopt;
    emit changed();
}

void SimulatedDrive::onMatchUpdated() {
    if (!flow_ || !active_ || arrived_ || !liveIsOurs()) return;
    const auto& live = flow_->liveNavigation();
    // The newest matched position, also when its fix was superseded by a newer one while
    // FMM was running (see LiveNavigationState::displayMatch).
    const auto& match = live.displayMatch;
    if (!match || !match->matched || match->matched->crs != contracts::CoordinateSystem::WGS84) return;
    if (haveMatch_ && match->locationSeq <= lastMatchSeq_) return;
    haveMatch_ = true;
    lastMatchSeq_ = match->locationSeq;
    const QPointF matched(match->matched->longitudeDeg, match->matched->latitudeDeg);
    matched_ = matched;
    matchedDistanceM_ = match->distanceToRouteM;
    if (matchedDistanceM_ && *matchedDistanceM_ <= 15.0) offRouteSaid_ = false;  // back on the route
    // Progress, guidance and remaining distance at the matched position. The
    // end of the route is reserved for the arrival rule below.
    if (const auto hit = display_.nearestOnRoute(matched))
        display_.seekTo(std::min(hit->travelledM, std::max(0.0, display_.totalM() - 0.05)));
    snapshot_ = display_.snapshot();
    if (snapshot_ && snapshot_->currentPosition) {
        auto& position = *snapshot_->currentPosition;
        position.coordinate = *match->matched;
        if (external_) position.speedMps = externalSpeedMps_;
        else position.speedMps = (!free_ && !dragging_ && !paused_) ? truth_.snapshot()->currentPosition->speedMps
                                                                    : std::optional<double>(0.0);
        position.horizontalAccuracyM = fixes_.isEmpty() ? std::nullopt
                                                        : std::optional<double>(fixes_.back().horizontalAccuracyM);
        snapshot_->paused = paused_;
        snapshot_->source = external_ ? contracts::SourceKind::Real : contracts::SourceKind::Mock;
    }
    const double along = display_.travelledM();
    if (snapshot_) {
        snapshot_->guidance = announcer_.instruction(along);
        snapshot_->guidanceIndex = snapshot_->guidance->index;
    }
    say(announcer_.update(along));
    if (!active_) return;
    // Released off the route but the matching keeps the vehicle on it (no deviation will be
    // declared): rejoin the route instead of waiting for a reroute that never comes.
    if (free_ && !dragging_ && !external_) {
        const bool onRoute = matchedDistanceM_ && *matchedDistanceM_ <= 15.0 && !live.rerouting;
        settledOnRoute_ = onRoute ? settledOnRoute_ + 1 : 0;
        if (settledOnRoute_ >= kSettleOnRouteFixes) {
            if (const auto hit = truth_.nearestOnRoute(*free_)) {
                truth_.seekTo(hit->travelledM);
                if (paused_ && !truth_.arrived()) truth_.pause();
                free_.reset();
                clock_.restart();
            }
            settledOnRoute_ = 0;
        }
    }
    // Real mode: the matched position alone (no simulated truth to reach the end).
    if (!free_ && (external_ || truth_.arrived()) && display_.remainingM() <= kArrivalM + 0.05) {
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
        snapshot_->source = external_ ? contracts::SourceKind::Real : contracts::SourceKind::Mock;
    }
    if (snapshot_) snapshot_->guidance = announcer_.instruction(announcer_.plan().totalM);
    say(announcer_.arrived());
    if (liveIsOurs()) flow_->stopNavigation();
    if (source_) source_->stop();
    if (external_) external_->stop();
    emit changed();
}

void SimulatedDrive::resetGuidance(bool rerouted) {
    const auto network = flow_->state().network;
    const auto mode = flow_->state().routeMode;
    announcer_.reset(app::guidance::buildRouteGuidance(network.get(), route_, mode),
                     mode == app::RouteMode::Driving, rerouted);
}

void SimulatedDrive::say(const QVector<app::guidance::Announcement>& items) {
    for (const auto& item : items) {
        spoken_.append(item.text);
        if (voiceEnabled_) emit announcement(item.text, item.urgent);
    }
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
    if (external_) {
        if (!display_.setRoute(route_)) {
            error_ = QStringLiteral("重算路线无效");
            stop();
            return;
        }
        display_.start();
        resetGuidance(true);
        offRouteSaid_ = false;
        emit changed();
        return;
    }
    if (!truth_.setRoute(route_) || !display_.setRoute(route_)) {
        error_ = QStringLiteral("重算路线无效");
        stop();
        return;
    }
    truth_.setSpeedMultiplier(multiplier_);
    truth_.start();
    display_.start();
    if (paused_) truth_.pause();
    resetGuidance(true);
    offRouteSaid_ = false;
    if (dragging_) reroutedDuringDrag_ = true;
    else if (truth) {
        if (const auto hit = truth_.nearestOnRoute(*truth)) truth_.seekTo(hit->travelledM);
        free_.reset();
    }
    emit changed();
}

void SimulatedDrive::beginDrag() {
    if (!active_ || arrived_ || external_) return;
    settledOnRoute_ = 0;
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
    if (!backendProblem_.isEmpty()) return QStringLiteral("无法地图匹配：未找到 FMM 程序（详见地图提示）");
    if (external_) {
        using contracts::LocationStatus;
        const auto status = sourceStatus_.value_or(LocationStatus::Idle);
        if (status == LocationStatus::PermissionDenied)
            return QStringLiteral("定位权限被拒绝：请在系统设置 → 隐私 → 定位服务中开启");
        if (status == LocationStatus::Unavailable)
            return QStringLiteral("定位服务不可用（GeoClue2）");
        if (status == LocationStatus::Idle || status == LocationStatus::Starting)
            return QStringLiteral("正在启动真实定位（GeoClue2）…");
        if (fixes_.isEmpty()) return QStringLiteral("等待首个真实定位（GeoClue2）");
        if (status == LocationStatus::NoFix) return QStringLiteral("暂时没有定位信号，保留当前路线");
        if (fixToRouteM_ && *fixToRouteM_ > kFarFromRouteM)
            return QStringLiteral("当前位置距路线 %1 km，不在路线附近").arg(*fixToRouteM_ / 1000.0, 0, 'f', 1);
    }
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
    if (external_) {
        const auto accuracy = fixes_.isEmpty() ? 0.0 : fixes_.back().horizontalAccuracyM;
        return accuracy > 0 ? QStringLiteral("导航中 · 真实定位 · 精度约 %1 m").arg(accuracy, 0, 'f', 0)
                            : QStringLiteral("导航中 · 真实定位");
    }
    if (paused_) return QStringLiteral("车辆停止 · GPS 持续定位");
    return QStringLiteral("导航中 · %1× · 可拖动图标").arg(multiplier_, 0, 'g', 2);
}

} // namespace p1::ui
