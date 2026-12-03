// 4 号第 3 次作业：导航状态机实现（转换表与策略依据见 NavigationStateMachine.h 文件头）。
#include "navigation/NavigationStateMachine.h"

#include <QDateTime>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace p1::navigation {

using p1::contracts::GuidanceInstruction;
using p1::contracts::LocationError;
using p1::contracts::LocationErrorCode;
using p1::contracts::LocationSource;
using p1::contracts::LocationStatus;
using p1::contracts::MapMatchRequest;
using p1::contracts::MapMatchResult;
using p1::contracts::NavigationError;
using p1::contracts::NavigationErrorCode;
using p1::contracts::NavigationEvent;
using p1::contracts::NavigationEventKind;
using p1::contracts::NavigationStatus;
using p1::contracts::PositionSample;
using p1::contracts::RoutePlanRef;
using p1::contracts::RoutePlanRequest;
using p1::contracts::RoutePlanResult;
using p1::contracts::RerouteRequest;

namespace {
constexpr std::uint64_t kNoRequest = 0; // 与规划无关的事件 requestId 约定为 0
} // namespace

NavigationStateMachine::NavigationStateMachine(QObject* parent)
    : p1::contracts::NavigationController(parent) {
    // 注意：detector_ 是按值成员，不能 setParent(this)——QObject 父子关系会使其
    // 被父对象析构再删一次（double free）。成员对象随宿主自然析构即可。
    connect(&detector_, &OffRouteDetector::offRouteConfirmed, this,
            &NavigationStateMachine::handleOffRouteConfirmed);
    connect(&detector_, &OffRouteDetector::backOnRouteConfirmed, this,
            &NavigationStateMachine::handleBackOnRouteConfirmed);
    lostTimer_.setInterval(500);
    connect(&lostTimer_, &QTimer::timeout, this, &NavigationStateMachine::checkLocationLost);
}

NavigationStateMachine::~NavigationStateMachine() {
    lostTimer_.stop();
    // 契约 ②：析构等价于先 stop()，但不再发出事件。清在途标志即可；
    // 桥/规划器侧由装配层（AsyncPlannerBridge 析构）先行回收。
    currentRequestId_ = 0;
}

// ─────────────────────────────────────────────────────────────────────────────
// 装配
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::attachLocationSource(LocationSource* source) {
    if (source_) source_->disconnect(this);
    source_ = source;
    if (!source_) return;
    // 注意：lambda 连接不能带 Qt::UniqueConnection（Qt 限制）；接线重复由
    // disconnect(this) 前置保证，attach 幂等。
    connect(source_, &LocationSource::positionUpdated, this,
            &NavigationStateMachine::locationUpdated);
    connect(source_, &LocationSource::errorOccurred, this,
            [this](const LocationError& error) { noteLocationError(error); });
    connect(source_, &LocationSource::statusChanged, this,
            [this](LocationStatus status) {
                if (status == LocationStatus::Active) {
                    locationLostSinceMs_.reset(); // 恢复定位
                } else if (status == LocationStatus::NoFix && !locationLostSinceMs_) {
                    locationLostSinceMs_ = now();
                }
                // PermissionDenied/Unavailable 走 errorOccurred 通道处理；此处不重复中止。
            });
}

bool NavigationStateMachine::setArrivalRadiusM(double meters) {
    if (!(meters > 0) || !std::isfinite(meters)) return false;
    arrivalRadiusM_ = meters;
    return true;
}

bool NavigationStateMachine::setLocationLostTimeoutMs(qint64 ms) {
    if (ms <= 0) return false;
    locationLostTimeoutMs_ = ms;
    return true;
}

bool NavigationStateMachine::setMaxHorizontalAccuracyM(double meters) {
    if (!(meters > 0) || !std::isfinite(meters)) return false;
    maxHorizontalAccuracyM_ = meters;
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// 只读视图
// ─────────────────────────────────────────────────────────────────────────────

p1::contracts::NavigationSnapshot NavigationStateMachine::snapshot() const {
    p1::contracts::NavigationSnapshot s;
    s.status = status();
    s.paused = paused_;
    s.navigationId = navigationId_;
    s.currentRequestId = currentRequestId_;
    s.route = route_;
    s.currentPosition = position_;
    s.remainingDistanceM = remainingDistanceM_;
    s.remainingDurationSec = remainingDurationSec_;
    // 引导：放"下一条尚未执行"的指令（契约第 113 行 distanceToManeuverM 为
    // "从当前位置到动作点的沿路线距离"，2026-12-03 再修）。guidanceIndex_ 指向
    // "下一个要执行的动作点"（越过当前动作点即前进，见 advanceGuidanceAndProgress）；
    // instructions_ 的 distanceToManeuverM 存"从路线起点的绝对沿程位置"（推进判定用），
    // 对外须动态换算为相对剩余距离：绝对位置 − 已走距离。Idle/Planning 无路线时不放。
    if (!instructions_.empty() && status() != NavigationStatus::Idle &&
        status() != NavigationStatus::Planning) {
        const std::size_t idx = std::min(guidanceIndex_, instructions_.size() - 1);
        s.guidance = instructions_[idx];
        if (alongRouteDistanceM_.has_value()) {
            const double absolute = instructions_[idx].distanceToManeuverM;
            s.guidance->distanceToManeuverM =
                std::max(0.0, absolute - *alongRouteDistanceM_);
        }
        s.guidanceIndex = static_cast<std::uint32_t>(idx);
    }
    s.dataVersion = dataVersion_;
    if (route_) {
        s.source = route_->source;
    } else if (position_) {
        s.source = position_->source;
    }
    s.updatedAtMs = const_cast<NavigationStateMachine*>(this)->now();
    return s;
}

// ─────────────────────────────────────────────────────────────────────────────
// 命令：start / pause / resume / stop
// ─────────────────────────────────────────────────────────────────────────────

std::uint64_t NavigationStateMachine::start(const RoutePlanRequest& request) {
    if (status() == NavigationStatus::Navigating || status() == NavigationStatus::OffRoute ||
        status() == NavigationStatus::Arrived) {
        emitEvent(NavigationEventKind::IllegalEventDropped, QStringLiteral("start 必须先 stop()"));
        return 0;
    }
    silent_ = false;
    // Planning 中重新 start：先取消旧在途请求（转换表【Planning】行）。
    if (status() == NavigationStatus::Planning && currentRequestId_ != kNoRequest) {
        emit routePlanCancelled(currentRequestId_);
    }
    ++navigationId_;
    currentRequestId_ = ++generatedRequestId_;
    destination_ = request.destination;
    dataVersion_ = request.dataVersion;
    transition(fsm::NavEvent::Start);
    paused_ = false;
    route_.reset();
    instructions_.clear();
    guidanceIndex_ = 0;
    alongRouteDistanceM_.reset();
    remainingDistanceM_.reset();
    remainingDurationSec_.reset();
    lastRerouteSampleMs_.reset();
    locationLostSinceMs_.reset();
    detector_.reset();
    emitEvent(NavigationEventKind::NavigationStarted, QStringLiteral("ok"), currentRequestId_);
    emitEvent(NavigationEventKind::RoutePlanningStarted, QStringLiteral("ok"), currentRequestId_);
    emitStatusChanged();
    RoutePlanRequest outgoing = request;
    outgoing.requestId = currentRequestId_;
    outgoing.issuedAtMs = now();
    emit routePlanRequested(outgoing);
    lostTimer_.start();
    return currentRequestId_;
}

bool NavigationStateMachine::pause() {
    if (silent_) return false; // 契约 ③：stop 后静默，无事件
    if ((status() == NavigationStatus::Navigating || status() == NavigationStatus::OffRoute) && !paused_) {
        paused_ = true;
        emitEvent(NavigationEventKind::NavigationPaused, QStringLiteral("ok"));
        emitStatusChanged();
        emitSnapshot();
        return true;
    }
    emitEvent(NavigationEventKind::IllegalEventDropped,
              status() == NavigationStatus::Planning ? QStringLiteral("规划未完成时不能暂停")
                                                    : QStringLiteral("当前状态不可暂停"));
    return false;
}

bool NavigationStateMachine::resume() {
    if (silent_) return false; // 契约 ③：stop 后静默，无事件
    if (paused_ && (status() == NavigationStatus::Navigating || status() == NavigationStatus::OffRoute)) {
        paused_ = false;
        emitEvent(NavigationEventKind::NavigationResumed, QStringLiteral("ok"));
        emitStatusChanged();
        emitSnapshot();
        return true;
    }
    emitEvent(NavigationEventKind::IllegalEventDropped, QStringLiteral("当前未处于暂停"));
    return false;
}

void NavigationStateMachine::stop() {
    if (silent_ || status() == NavigationStatus::Idle) return; // 重复 stop() 空操作（契约 ③）
    if (currentRequestId_ != kNoRequest) emit routePlanCancelled(currentRequestId_);
    const std::uint64_t id = currentRequestId_;
    transition(fsm::NavEvent::Stop);
    currentRequestId_ = kNoRequest;
    route_.reset();
    instructions_.clear();
    guidanceIndex_ = 0;
    alongRouteDistanceM_.reset();
    remainingDistanceM_.reset();
    remainingDurationSec_.reset();
    lostTimer_.stop();
    locationLostSinceMs_.reset();
    detector_.reset();
    emitEvent(NavigationEventKind::NavigationStopped, QStringLiteral("ok"), id);
    emitStatusChanged();
    silent_ = true; // 返回后不再发出任何信号，直到下一次 start()（契约 ③）
}

// ─────────────────────────────────────────────────────────────────────────────
// 定位样本入口
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::locationUpdated(const PositionSample& sample) {
    if (silent_) return;
    // 契约 ②：陈旧 sessionId 的样本丢弃（会话 ID 单调递增，取已见最大值）。
    if (sample.sessionId < activeSessionId_) return;
    activeSessionId_ = sample.sessionId;

    switch (status()) {
    case NavigationStatus::Idle:
        // 转换表【Idle】行：丢弃，定位源可与导航解耦常开，不计为错误事件——静默忽略。
        return;
    case NavigationStatus::Planning:
        // 转换表【Planning】行：采纳但不改状态，记录为最新位置供规划成功后立即使用。
        position_ = sample;
        locationLostSinceMs_.reset();
        emitSnapshot();
        return;
    case NavigationStatus::Arrived:
        // 转换表【Arrived】行：采纳但不推进（到达后不再需要引导）。
        position_ = sample;
        emitSnapshot();
        return;
    case NavigationStatus::Navigating:
    case NavigationStatus::OffRoute:
        break;
    }

    position_ = sample;
    locationLostSinceMs_.reset(); // 收到有效 fix
    if (paused_) {
        // 转换表【Navigating】行：paused=true 只更新位置不推进。
        emitSnapshot();
        return;
    }
    emitSnapshot();
    // 匹配请求：精度过低（>50m）的样本只更新位置，不参与偏航/到达判定（DEC-20261123-4）。
    const bool accuracyOk = !sample.horizontalAccuracyM.has_value() ||
                            *sample.horizontalAccuracyM <= maxHorizontalAccuracyM_;
    if (!accuracyOk) return;
    MapMatchRequest match;
    match.requestId = ++generatedMatchId_;
    match.position = sample.coordinate;
    match.locationSeq = sample.seq;
    if (route_) match.routeId = route_->routeId;
    emit mapMatchRequested(match);
    // 偏航态：若上一次重算已回流（失败/取消）且距上次重算 ≥10 秒，本样本重试重算
    // （第 ⑥ 节"等 routeResultReady/routeFailed 回流后再判断"的落点；去重由
    // maybeIssueAutoReroute 自行把关）。
    if (status() == NavigationStatus::OffRoute) maybeIssueAutoReroute();
}

void NavigationStateMachine::mapMatchReady(const MapMatchResult& result) {
    if (silent_) return;
    // 只采纳最新一次匹配请求的结果；陈旧匹配静默丢弃。
    if (result.requestId != generatedMatchId_ || result.requestId == 0) return;
    if (!position_.has_value() || result.locationSeq != position_->seq) return;
    if (!acceptingSamples() || paused_) return;

    // 偏航/回归去抖（第 ⑥ 节；deviation 由 3 号 MapMatcher 给出，空 = 无证据）。
    detector_.feed(*position_, result.distanceToRouteM, paused_);

    // 引导推进与到达判定只在 Navigating（OffRoute 期间不推进旧路线的引导）。
    if (status() == NavigationStatus::Navigating && result.alongRouteDistanceM.has_value() &&
        route_.has_value()) {
        advanceGuidanceAndProgress(*result.alongRouteDistanceM, result.locationSeq);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// 规划结果回流
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::routeResultReady(const RoutePlanResult& result) {
    lastCallbackOnControllerThread_ = (QThread::currentThread() == this->thread());
    if (silent_) return; // 契约 ③：stop() 后的残留结果静默丢弃

    switch (status()) {
    case NavigationStatus::Idle:
    case NavigationStatus::Arrived:
        // 【Idle】无在途请求必为陈旧；【Arrived】终止态不得被任何异步结果复活（转换表）。
        emitEvent(NavigationEventKind::RoutePlanRejected, QStringLiteral("stale requestId"),
                  result.requestId);
        return;
    case NavigationStatus::Planning: {
        if (result.requestId != currentRequestId_) {
            emitEvent(NavigationEventKind::RoutePlanRejected, QStringLiteral("stale requestId"),
                      result.requestId);
            return;
        }
        if (result.route.has_value()) {
            currentRequestId_ = kNoRequest; // 首算请求已回流完成，不再是"在途"
            transition(fsm::NavEvent::RouteApplied);
            applyRoute(*result.route, result.instructions, NavigationEventKind::RoutePlanApplied,
                       QStringLiteral("ok"));
            emitStatusChanged();
            emitSnapshot();
            // 规划期间收到过定位：立即按最新位置推进一次匹配（转换表【Planning】行的目的）。
            if (position_ && !paused_ && route_) {
                MapMatchRequest match;
                match.requestId = ++generatedMatchId_;
                match.position = position_->coordinate;
                match.locationSeq = position_->seq;
                match.routeId = route_->routeId;
                emit mapMatchRequested(match);
            }
        } else {
            // 首算失败没有可继续的旧路线：中止（转换表【Planning】行）。
            abortToIdle(NavigationErrorCode::NoRouteAvailable,
                        QStringLiteral("规划结果无可用路线"), result.requestId);
        }
        return;
    }
    case NavigationStatus::Navigating:
    case NavigationStatus::OffRoute: {
        const bool rerouteContext = (status() == NavigationStatus::OffRoute);
        if (result.requestId != currentRequestId_) {
            emitEvent(rerouteContext ? NavigationEventKind::RerouteRejected
                                     : NavigationEventKind::RoutePlanRejected,
                      QStringLiteral("stale requestId"), result.requestId);
            return;
        }
        currentRequestId_ = kNoRequest; // 在途请求已回流，去重窗口重新开放
        if (result.route.has_value()) {
            // 【OffRoute】采纳视为已回归；【Navigating】采纳为主动重算结果。
            transition(fsm::NavEvent::RerouteApplied);
            applyRoute(*result.route, result.instructions, NavigationEventKind::RouteUpdated,
                       rerouteContext ? QStringLiteral("重算结果采纳，视为已回归") : QStringLiteral("ok"));
            detector_.reset();
            emitStatusChanged();
            emitSnapshot();
        } else {
            // 转换表未定义"重算结果无路线"；按重算失败同等处理：提示但不打断导航。
            emitError(NavigationErrorCode::PlanningFailed, QStringLiteral("重算结果无可用路线"),
                      result.requestId);
            emitSnapshot();
        }
        return;
    }
    }
}

void NavigationStateMachine::routeFailed(std::uint64_t requestId, NavigationErrorCode code,
                                         const QString& message) {
    lastCallbackOnControllerThread_ = (QThread::currentThread() == this->thread());
    if (silent_) return;

    switch (status()) {
    case NavigationStatus::Idle:
    case NavigationStatus::Arrived:
        emitEvent(NavigationEventKind::RoutePlanRejected, QStringLiteral("stale requestId"), requestId);
        return;
    case NavigationStatus::Planning: {
        if (requestId != currentRequestId_) {
            emitEvent(NavigationEventKind::RoutePlanRejected, QStringLiteral("stale requestId"),
                      requestId);
            return;
        }
        if (code == NavigationErrorCode::PlanningCancelled) {
            // 主动取消不算故障（转换表【Planning】行）。
            transition(fsm::NavEvent::PlanCancelled);
            currentRequestId_ = kNoRequest;
            emitEvent(NavigationEventKind::NavigationStopped, QStringLiteral("规划被取消"), requestId);
            emitStatusChanged();
            return;
        }
        abortToIdle(code, message, requestId);
        return;
    }
    case NavigationStatus::Navigating:
    case NavigationStatus::OffRoute: {
        const bool rerouteContext = (status() != NavigationStatus::Planning);
        if (requestId != currentRequestId_) {
            // 转换表：Navigating/OffRoute 的陈旧 routeFailed 丢弃为 RerouteRejected。
            emitEvent(rerouteContext ? NavigationEventKind::RerouteRejected
                                     : NavigationEventKind::RoutePlanRejected,
                      QStringLiteral("stale requestId"), requestId);
            return;
        }
        currentRequestId_ = kNoRequest; // 在途请求已回流
        if (code == NavigationErrorCode::PlanningCancelled) {
            // 重算被主动取消：清在途即可，状态与路线不变，不算故障。
            return;
        }
        // 转换表：采纳错误但不改状态，继续用旧路线导航/保持偏航提示（理由：重算失败
        // 不应打断进行中的导航；OffRoute 保持偏航提示等待下次重算）。
        emitError(code, message, requestId);
        emitSnapshot();
        return;
    }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// 偏航 / 到达 / 重算
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::offRoute(std::uint64_t locationSeq) {
    if (silent_) return;
    switch (status()) {
    case NavigationStatus::Navigating:
        handleOffRouteConfirmed(locationSeq);
        return;
    case NavigationStatus::OffRoute:
        emitEvent(NavigationEventKind::IllegalEventDropped, QStringLiteral("already off-route"),
                  kNoRequest, locationSeq);
        return;
    case NavigationStatus::Idle:
    case NavigationStatus::Planning:
    case NavigationStatus::Arrived:
        emitEvent(NavigationEventKind::IllegalEventDropped,
                  QStringLiteral("当前状态无路线，偏航无意义"), kNoRequest, locationSeq);
        return;
    }
}

void NavigationStateMachine::arrived(std::uint64_t locationSeq) {
    if (silent_) return;
    switch (status()) {
    case NavigationStatus::Navigating:
    case NavigationStatus::OffRoute:
        if (currentRequestId_ != kNoRequest) {
            emit routePlanCancelled(currentRequestId_); // 到达后在途重算作废
        }
        currentRequestId_ = kNoRequest;
        transition(fsm::NavEvent::Arrived);
        lostTimer_.stop();
        detector_.reset();
        emitEvent(NavigationEventKind::Arrived, QStringLiteral("ok"), kNoRequest, locationSeq);
        emitStatusChanged();
        emitSnapshot();
        return;
    case NavigationStatus::Arrived:
        emitEvent(NavigationEventKind::IllegalEventDropped, QStringLiteral("already arrived"),
                  kNoRequest, locationSeq);
        return;
    case NavigationStatus::Idle:
    case NavigationStatus::Planning:
        emitEvent(NavigationEventKind::IllegalEventDropped,
                  QStringLiteral("当前状态无路线，到达无意义"), kNoRequest, locationSeq);
        return;
    }
}

std::uint64_t NavigationStateMachine::requestReroute(const RerouteRequest& request) {
    if (silent_) return 0;
    if (status() == NavigationStatus::Navigating || status() == NavigationStatus::OffRoute) {
        // 转换表：采纳，新 requestId 取代旧请求，旧请求作废。
        if (currentRequestId_ != kNoRequest) emit routePlanCancelled(currentRequestId_);
        destination_ = request.destination;
        const std::uint64_t id = issueReroutePlan(request.currentPosition, request.previousRouteId,
                                                  request.locationSeq);
        return id;
    }
    emitEvent(NavigationEventKind::IllegalEventDropped,
              QStringLiteral("当前状态无当前路线可重算"));
    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
// 内部：偏航去重 / 回归 / 引导推进 / 定位丢失
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::handleOffRouteConfirmed(std::uint64_t locationSeq) {
    // 由 OffRouteDetector（≥15m 且 ≥3s 且 ≥3 帧）确认后走转换表【Navigating】offRoute 行。
    if (silent_ || status() != NavigationStatus::Navigating || paused_) return;
    transition(fsm::NavEvent::OffRouteConfirmed);
    emitEvent(NavigationEventKind::OffRouteDetected, QStringLiteral("偏离路线超过 15 米持续 3 秒"),
              kNoRequest, locationSeq);
    emitStatusChanged();
    emitSnapshot();
    maybeIssueAutoReroute();
}

void NavigationStateMachine::handleBackOnRouteConfirmed(std::uint64_t locationSeq) {
    // 回归判定（第 3 次补定，见头文件）：偏航态下偏离 ≤15m 持续 ≥3s 视为回归。
    if (silent_ || status() != NavigationStatus::OffRoute || paused_) return;
    transition(fsm::NavEvent::BackOnRoute);
    // 契约无"回归"专用事件种类，映射为 RouteUpdated（reason 写明，见头文件）。
    emitEvent(NavigationEventKind::RouteUpdated, QStringLiteral("定位回归路线（未重算）"), kNoRequest,
              locationSeq);
    emitStatusChanged();
    emitSnapshot();
}

void NavigationStateMachine::maybeIssueAutoReroute() {
    if (silent_ || !acceptingSamples() || paused_) return;
    if (!position_.has_value()) return;
    // 第 ⑥ 节：已有在途 requestId 时不发新请求，等回流后再判断。
    if (currentRequestId_ != kNoRequest) return;
    // 第 ⑥ 节：重算最小间隔 10 秒，按定位样本时间戳计算（不按墙钟，保证回放确定性）。
    if (lastRerouteSampleMs_.has_value() &&
        position_->timestampMs - *lastRerouteSampleMs_ < kRerouteMinIntervalMs) {
        return;
    }
    const QString previousRouteId = route_ ? route_->routeId : QString();
    issueReroutePlan(position_->coordinate,
                     previousRouteId.isEmpty() ? std::optional<QString>() : previousRouteId,
                     position_->seq);
    lastRerouteSampleMs_ = position_->timestampMs;
}

std::uint64_t NavigationStateMachine::issueReroutePlan(const p1::contracts::GeoCoordinate& origin,
                                                       const std::optional<QString>& previousRouteId,
                                                       std::optional<std::uint64_t> locationSeq) {
    const std::uint64_t id = ++generatedRequestId_;
    currentRequestId_ = id;
    RerouteRequest reroute;
    reroute.requestId = id;
    reroute.issuedAtMs = now();
    reroute.currentPosition = origin;
    reroute.destination = destination_;
    reroute.previousRouteId = previousRouteId;
    reroute.locationSeq = locationSeq;
    emitEvent(NavigationEventKind::RerouteRequested, QStringLiteral("ok"), id, locationSeq);
    // 契约只有 routePlanRequested 一个规划出口：重算请求转换为同形状的规划请求
    // （origin=当前定位点，destination=原终点），消费方无需区分。
    RoutePlanRequest plan;
    plan.requestId = id;
    plan.issuedAtMs = reroute.issuedAtMs;
    plan.origin = origin;
    plan.destination = destination_;
    plan.dataVersion = dataVersion_;
    emit routePlanRequested(plan);
    return id;
}

void NavigationStateMachine::advanceGuidanceAndProgress(double alongRouteM, std::uint64_t locationSeq) {
    if (!route_.has_value()) return;
    // 记录已走沿程距离（快照/信号引导相对距离换算用，2026-12-03 再修）。
    alongRouteDistanceM_ = alongRouteM;
    // 引导推进（2026-12-03 再修）：guidanceIndex_ 指向"下一个要执行的动作点"。
    // 沿程达到当前动作点的沿程位置即前进到下一条（而非"越过下一条才切"——后者
    // 使拐弯前一直显示上一动作、拐完才显示本次动作，播报既晚又错）。末条（到达）
    // 之后不再前进。
    bool changed = false;
    while (guidanceIndex_ + 1 < instructions_.size() &&
           alongRouteM >= instructions_[guidanceIndex_].distanceToManeuverM) {
        ++guidanceIndex_;
        changed = true;
    }
    if (changed) {
        // 发"下一条提示，带相对距离"，与快照 guidance 一致（此前发的是刚走过的
        // 那条、距离仍为从起点算，语音会播成"287米左转"且播晚，2026-12-03 再修）。
        GuidanceInstruction next = instructions_[guidanceIndex_];
        next.distanceToManeuverM =
            std::max(0.0, next.distanceToManeuverM - alongRouteM);
        emit guidanceUpdated(next);
        emitEvent(NavigationEventKind::GuidanceUpdated, QStringLiteral("ok"));
    }
    // 剩余距离/时长：由 3 号给出的 alongRouteDistanceM 推算（契约第 ⑦ 节：不二次换算坐标）。
    const double remaining =
        std::max(0.0, route_->totalDistanceM - alongRouteM);
    remainingDistanceM_ = remaining;
    remainingDurationSec_ = route_->totalDistanceM > 0.0
                                ? route_->totalDurationSec * (remaining / route_->totalDistanceM)
                                : 0.0;
    // 到达判定（DEC-20261123-4）：沿路线剩余距离 ≤ 25 米判到达。
    if (remaining <= arrivalRadiusM_) {
        arrived(locationSeq);
        return;
    }
    emitSnapshot();
}

void NavigationStateMachine::noteLocationError(const LocationError& error) {
    if (silent_) return;
    if (error.sessionId != 0 && error.sessionId < activeSessionId_) return; // 旧会话
    switch (error.code) {
    case LocationErrorCode::PermissionDenied:
    case LocationErrorCode::ServiceUnavailable:
        // 权限拒绝/服务不可用：无定位则无法继续导航，按定位丢失中止（转换表【跨状态·定位丢失】）。
        if (status() != NavigationStatus::Idle && status() != NavigationStatus::Arrived) {
            abortToIdle(NavigationErrorCode::AbortedByLocationLost,
                        error.code == LocationErrorCode::PermissionDenied
                            ? QStringLiteral("定位权限被拒：") + error.message
                            : QStringLiteral("定位服务不可用：") + error.message);
        }
        return;
    case LocationErrorCode::PositionLost:
        if (status() != NavigationStatus::Idle && status() != NavigationStatus::Arrived &&
            !locationLostSinceMs_) {
            locationLostSinceMs_ = now(); // 丢失计时开始；超时由 checkLocationLost 中止
        }
        return;
    case LocationErrorCode::AccuracyTooLow:
        return; // 样本仍会发出；精度过滤在 locationUpdated 内处理
    }
}

void NavigationStateMachine::checkLocationLost() {
    if (silent_ || !locationLostSinceMs_.has_value()) return;
    if (status() == NavigationStatus::Idle || status() == NavigationStatus::Arrived) return;
    if (now() - *locationLostSinceMs_ >= locationLostTimeoutMs_) {
        // 转换表【跨状态·定位丢失】：长时间 NoFix 中止导航。
        abortToIdle(NavigationErrorCode::AbortedByLocationLost,
                    QStringLiteral("定位丢失超过 %1 秒").arg(locationLostTimeoutMs_ / 1000));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// 公共辅助
// ─────────────────────────────────────────────────────────────────────────────

void NavigationStateMachine::applyRoute(const RoutePlanRef& route,
                                        const std::vector<GuidanceInstruction>& ins,
                                        NavigationEventKind kind, const QString& reason) {
    route_ = route;
    instructions_ = ins;
    guidanceIndex_ = 0;
    alongRouteDistanceM_.reset(); // 新路线：已走沿程归零（快照引导相对距离基准换新）
    remainingDistanceM_ = route.totalDistanceM;
    remainingDurationSec_ = route.totalDurationSec;
    emitEvent(kind, reason, route.requestId);
    if (!instructions_.empty()) {
        emit guidanceUpdated(instructions_.front());
    }
}

void NavigationStateMachine::abortToIdle(NavigationErrorCode code, const QString& message,
                                         std::uint64_t requestId) {
    emitError(code, message, requestId);
    transition(fsm::NavEvent::Abort);
    currentRequestId_ = kNoRequest;
    route_.reset();
    instructions_.clear();
    guidanceIndex_ = 0;
    alongRouteDistanceM_.reset();
    remainingDistanceM_.reset();
    remainingDurationSec_.reset();
    lostTimer_.stop();
    locationLostSinceMs_.reset();
    detector_.reset();
    emitEvent(NavigationEventKind::NavigationAborted, message, requestId);
    emitStatusChanged();
}

void NavigationStateMachine::emitEvent(NavigationEventKind kind, const QString& reason,
                                       std::uint64_t requestId, std::optional<std::uint64_t> locationSeq) {
    NavigationEvent event;
    event.kind = kind;
    event.status = status();
    event.paused = paused_;
    event.timestampMs = now();
    event.locationSeq = locationSeq;
    event.requestId = requestId;
    event.navigationId = navigationId_;
    event.reason = reason;
    event.source = route_ ? route_->source : p1::contracts::SourceKind::Mock;
    events_.push_back(event);
    emit navigationEventOccurred(event);
}

void NavigationStateMachine::emitError(NavigationErrorCode code, const QString& message,
                                       std::uint64_t requestId) {
    NavigationError error;
    error.code = code;
    error.message = message;
    error.timestampMs = now();
    error.requestId = requestId;
    error.navigationId = navigationId_;
    error.source = route_ ? route_->source : p1::contracts::SourceKind::Mock;
    emit navigationErrorOccurred(error);
}

void NavigationStateMachine::emitStatusChanged() { emit statusChanged(status(), paused_); }

void NavigationStateMachine::transition(fsm::NavEvent event) {
    // 调用点已按契约转换表做过前置判定；表中缺行即实现错误。
    const bool accepted = fsm_.process(event);
    Q_ASSERT_X(accepted, "NavigationStateMachine::transition", "event not in the transition table");
    Q_UNUSED(accepted);
}

void NavigationStateMachine::emitSnapshot() { emit snapshotUpdated(snapshot()); }

} // namespace p1::navigation
