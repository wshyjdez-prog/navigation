// 4 号第 3 次作业：导航状态机测试。
// 依据 include/contracts/NavigationController.h 第 ⑤ 节转换表逐条覆盖 + 第 ⑥ 节
// 偏航判定/重算去重策略 + DEC-20261126-4-state-machine-01 补定阈值（到达 25m、
// 定位丢失 30s、精度 50m、回归对称判定）。偏航/重算去重全部按样本时间戳驱动（确定性）。
#include "navigation/MockLocationSource.h"
#include "navigation/NavigationStateMachine.h"

#include "contracts/LocationSource.h"

#include <QtTest>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::NavigationStateMachine;

// 事件/信号手工计数（避免 QSignalSpy 元类型时序问题），与既有测试口径一致。
struct Rig {
    NavigationStateMachine controller;
    std::vector<NavigationEvent> events;
    std::vector<NavigationError> errors;
    std::vector<RoutePlanRequest> plans;
    std::vector<std::uint64_t> cancels;
    std::vector<MapMatchRequest> matches;
    int statusChanges = 0;
    int guidanceUpdates = 0;
    int positionCallbacks = 0;

    Rig() {
        QObject::connect(&controller, &NavigationStateMachine::navigationEventOccurred,
                         [this](const NavigationEvent& e) { events.push_back(e); });
        QObject::connect(&controller, &NavigationStateMachine::navigationErrorOccurred,
                         [this](const NavigationError& e) { errors.push_back(e); });
        QObject::connect(&controller, &NavigationStateMachine::statusChanged,
                         [this](NavigationStatus, bool) { ++statusChanges; });
        QObject::connect(&controller, &NavigationStateMachine::guidanceUpdated,
                         [this](const GuidanceInstruction&) { ++guidanceUpdates; });
        QObject::connect(&controller, &NavigationStateMachine::routePlanRequested,
                         [this](const RoutePlanRequest& r) { plans.push_back(r); });
        QObject::connect(&controller, &NavigationStateMachine::routePlanCancelled,
                         [this](std::uint64_t id) { cancels.push_back(id); });
        QObject::connect(&controller, &NavigationStateMachine::mapMatchRequested,
                         [this](const MapMatchRequest& m) { matches.push_back(m); });
    }

    int eventCount(NavigationEventKind kind) const {
        int n = 0;
        for (const auto& e : events)
            if (e.kind == kind) ++n;
        return n;
    }
    const NavigationEvent* lastEvent(NavigationEventKind kind) const {
        for (auto it = events.rbegin(); it != events.rend(); ++it)
            if (it->kind == kind) return &*it;
        return nullptr;
    }
};

RoutePlanRequest makeRequest() {
    RoutePlanRequest r;
    r.origin = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}};
    r.destination = GeoCoordinate{CoordinateSystem::WGS84, 39.9010, 116.4010, {}};
    r.dataVersion = QStringLiteral("v1");
    return r;
}

RoutePlanResult makeResult(std::uint64_t requestId, double totalM,
                           const std::vector<double>& maneuverDistances) {
    RoutePlanResult result;
    result.requestId = requestId;
    RoutePlanRef route;
    route.routeId = QStringLiteral("route-%1").arg(requestId);
    route.dataVersion = QStringLiteral("v1");
    route.geometryRef = QStringLiteral("stub://%1").arg(requestId);
    route.totalDistanceM = totalM;
    route.totalDurationSec = totalM / 5.0;
    route.source = SourceKind::Mock;
    route.requestId = requestId;
    result.route = route;
    std::uint32_t index = 0;
    for (const double d : maneuverDistances) {
        GuidanceInstruction ins;
        ins.kind = index == 0 ? GuidanceKind::Depart : GuidanceKind::TurnLeft;
        ins.text = QStringLiteral("step %1").arg(index);
        ins.distanceToManeuverM = d;
        ins.index = index++;
        result.instructions.push_back(ins);
    }
    return result;
}

PositionSample makeSample(qint64 timestampMs, std::uint64_t seq, double hAccuracyM = 5.0,
                          std::uint64_t sessionId = 1) {
    PositionSample s;
    s.coordinate = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}};
    s.timestampMs = timestampMs;
    s.horizontalAccuracyM = hAccuracyM;
    s.source = SourceKind::Mock;
    s.seq = seq;
    s.sessionId = sessionId;
    s.dataVersion = QStringLiteral("v1");
    return s;
}

// 一步到位：发样本 → 取回匹配请求 id → 以给定偏离/沿路线距离回流匹配结果。
void feedSample(Rig* rig, qint64 timestampMs, std::uint64_t seq, std::optional<double> deviationM,
                std::optional<double> alongM = {}) {
    rig->controller.locationUpdated(makeSample(timestampMs, seq));
    QVERIFY(!rig->matches.empty());
    MapMatchResult match;
    match.requestId = rig->matches.back().requestId;
    match.locationSeq = seq;
    match.distanceToRouteM = deviationM;
    match.alongRouteDistanceM = alongM;
    rig->controller.mapMatchReady(match);
}

} // namespace

class NavigationStateMachineTests final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { p1::contracts::registerNavigationMetaTypes(); }
    void init() { rig_ = std::make_unique<Rig>(); }

    // ──【Idle】───────────────────────────────────────────────────────────────
    void startIssuesIdsAndRequests() {
        QCOMPARE(rig_->controller.start(makeRequest()), 1ULL);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Planning);
        QCOMPARE(rig_->controller.navigationId(), 1ULL);
        QCOMPARE(rig_->controller.currentRequestId(), 1ULL);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationStarted), 1);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RoutePlanningStarted), 1);
        QCOMPARE(static_cast<int>(rig_->plans.size()), 1);
        QCOMPARE(rig_->plans[0].requestId, 1ULL); // 控制器统一生成 requestId（契约 ④）
        QVERIFY(rig_->plans[0].issuedAtMs > 0);
    }

    void idleLocationUpdateIsSilentlyIgnored() {
        // 转换表【Idle】行 + DEC 决策：定位源解耦常开，Idle 丢弃且不计错误事件。
        rig_->controller.locationUpdated(makeSample(1000, 0));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QVERIFY(rig_->events.empty());
        QVERIFY(rig_->errors.empty());
        QCOMPARE(rig_->eventCount(NavigationEventKind::IllegalEventDropped), 0);
    }

    void idleCommandsDropped() {
        QVERIFY(!rig_->controller.pause());
        QVERIFY(!rig_->controller.resume());
        QCOMPARE(rig_->controller.requestReroute(p1::contracts::RerouteRequest{}), 0ULL);
        QCOMPARE(rig_->eventCount(NavigationEventKind::IllegalEventDropped), 3);
        rig_->controller.arrived(0);
        rig_->controller.offRoute(0);
        QCOMPARE(rig_->eventCount(NavigationEventKind::IllegalEventDropped), 5);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
    }

    // ──【Planning】───────────────────────────────────────────────────────────
    void planningRestartCancelsOldRequest() {
        rig_->controller.start(makeRequest());
        QCOMPARE(rig_->controller.start(makeRequest()), 2ULL);
        QCOMPARE(rig_->controller.navigationId(), 2ULL);
        QCOMPARE(static_cast<int>(rig_->cancels.size()), 1);
        QCOMPARE(rig_->cancels[0], 1ULL); // 旧在途请求被取消（转换表【Planning】行）
    }

    void routeAppliedToNavigating() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 200.0, {0.0, 200.0}));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RoutePlanApplied), 1);
        QCOMPARE(rig_->guidanceUpdates, 1); // Depart 指令发出
        const auto snap = rig_->controller.snapshot();
        QVERIFY(snap.route.has_value());
        QCOMPARE(snap.remainingDistanceM.value(), 200.0);
        // 快照引导 = 下一个要执行的动作点（2026-12-03 再修）：{0.0, 200.0}，刚
        // applyRoute 后 guidanceIndex 仍指 Depart（index 0，出发）。
        QCOMPARE(snap.guidanceIndex.value(), 0U);
        QCOMPARE(snap.guidance->index, 0U);
    }

    void emptyRouteAbortsToIdle() {
        const auto id = rig_->controller.start(makeRequest());
        RoutePlanResult result;
        result.requestId = id; // 无路线
        rig_->controller.routeResultReady(result);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QCOMPARE(rig_->errors.size(), 1);
        QCOMPARE(rig_->errors[0].code, NavigationErrorCode::NoRouteAvailable);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationAborted), 1);
    }

    void planningFailureAborts() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeFailed(id, NavigationErrorCode::PlanningFailed, QStringLiteral("boom"));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QCOMPARE(rig_->errors.size(), 1);
        QCOMPARE(rig_->errors[0].code, NavigationErrorCode::PlanningFailed);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationAborted), 1);
    }

    void planningCancelledIsNotFailure() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeFailed(id, NavigationErrorCode::PlanningCancelled, {});
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationStopped), 1);
        QVERIFY(rig_->errors.empty()); // 主动取消不算故障（契约 ④）
    }

    void pauseInPlanningDropped() {
        rig_->controller.start(makeRequest());
        QVERIFY(!rig_->controller.pause());
        QCOMPARE(rig_->eventCount(NavigationEventKind::IllegalEventDropped), 1);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Planning);
    }

    // ── 陈旧结果（契约 ④）──────────────────────────────────────────────────
    void staleResultsRejected() {
        rig_->controller.start(makeRequest());                          // 请求 1
        const auto id2 = rig_->controller.start(makeRequest());         // 请求 2（取消 1）
        rig_->controller.routeResultReady(makeResult(1, 100.0, {0.0})); // 陈旧
        QCOMPARE(rig_->eventCount(NavigationEventKind::RoutePlanRejected), 1);
        QCOMPARE(rig_->lastEvent(NavigationEventKind::RoutePlanRejected)->requestId, 1ULL);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Planning);
        rig_->controller.routeResultReady(makeResult(id2, 100.0, {0.0}));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);

        rig_->controller.routeFailed(99, NavigationErrorCode::PlanningFailed, {});
        // 转换表【Navigating】routeFailed(非当前) 行：丢弃为 RerouteRejected。
        QCOMPARE(rig_->eventCount(NavigationEventKind::RerouteRejected), 1);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RoutePlanRejected), 1);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating); // 不受影响
    }

    // ──【Navigating】────────────────────────────────────────────────────────
    void pauseResumeWorks() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 200.0, {0.0}));
        QVERIFY(rig_->controller.pause());
        QCOMPARE(rig_->controller.paused(), true);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationPaused), 1);
        // 暂停中：位置只更新不推进（不发匹配请求）。
        rig_->controller.locationUpdated(makeSample(1000, 0));
        QVERIFY(rig_->matches.empty());
        QVERIFY(rig_->controller.snapshot().currentPosition.has_value());
        QVERIFY(rig_->controller.resume());
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationResumed), 1);
        QCOMPARE(rig_->controller.paused(), false);
    }

    void accuracyTooLowSkipsMatching() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 200.0, {0.0}));
        rig_->controller.locationUpdated(makeSample(1000, 0, /*hAcc=*/80.0)); // >50m 阈值
        QVERIFY(rig_->matches.empty()); // 只更新位置，不参与偏航/到达判定
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
    }

    void guidanceAdvancesAlongRoute() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 200.0, {0.0, 50.0, 100.0}));
        feedSample(rig_.get(), 1000, 0, /*dev=*/2.0, /*along=*/60.0);
        // 快照/信号引导 = 下一个要执行的动作点（2026-12-03 再修）：{0.0,50.0,100.0}
        // 三条，along=60 越过 0m（Depart）与 50m 两个动作点 → 当前动作点 = index 2（100m）。
        QCOMPARE(rig_->controller.snapshot().guidanceIndex.value(), 2U); // 当前动作点
        QCOMPARE(rig_->guidanceUpdates, 2); // applyRoute 发 Depart 1 次 + 推进切换 1 次
        QCOMPARE(rig_->eventCount(NavigationEventKind::GuidanceUpdated), 1);
        const auto snap = rig_->controller.snapshot();
        QCOMPARE(snap.remainingDistanceM.value(), 140.0);
        QCOMPARE(snap.remainingDurationSec.value(), 140.0 / 5.0);
    }

    void arrivalByRemainingDistance() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 200.0, {0.0, 200.0}));
        feedSample(rig_.get(), 1000, 0, 2.0, /*along=*/180.0); // 剩余 20m ≤ 25m 到达半径
        QCOMPARE(rig_->controller.status(), NavigationStatus::Arrived);
        QCOMPARE(rig_->eventCount(NavigationEventKind::Arrived), 1);
        QCOMPARE(rig_->controller.currentRequestId(), 0ULL);
    }

    // ── 偏航判定（第 ⑥ 节：>15m 且 ≥3s 且 ≥3 帧）───────────────────────────
    void offRouteRequiresDebounce() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        feedSample(rig_.get(), 1000, 0, 20.0);
        feedSample(rig_.get(), 2000, 1, 20.0);
        feedSample(rig_.get(), 3000, 2, 20.0); // 3 帧、2 秒：未到 3 秒
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        feedSample(rig_.get(), 4000, 3, 20.0); // 持续 3 秒达成 → 确认偏航
        QCOMPARE(rig_->controller.status(), NavigationStatus::OffRoute);
        QCOMPARE(rig_->eventCount(NavigationEventKind::OffRouteDetected), 1);
    }

    void singleSpuriousDeviationDoesNotTrigger() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        feedSample(rig_.get(), 1000, 0, 20.0);
        feedSample(rig_.get(), 2000, 1, 3.0); // 回到路线内：连续性中断
        feedSample(rig_.get(), 3000, 2, 20.0);
        feedSample(rig_.get(), 6000, 3, 20.0);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating); // 未连续 ≥3s
    }

    // ── 重算去重（第 ⑥ 节：10 秒最小间隔 + 在途不发新请求）─────────────────
    void offRouteTriggersAutoReroute() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 4; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0);
        QCOMPARE(rig_->controller.status(), NavigationStatus::OffRoute);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RerouteRequested), 1); // 立即发起
        QCOMPARE(static_cast<int>(rig_->plans.size()), 2);                   // 首算 + 重算
        QCOMPARE(rig_->plans[1].requestId, 2ULL);
        QCOMPARE(rig_->plans[1].origin.latitudeDeg, 39.9000); // 起点=当前定位
        QCOMPARE(rig_->controller.currentRequestId(), 2ULL);
    }

    void inFlightRerouteSuppressesNewRequests() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 8; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0); // 偏航持续
        QCOMPARE(static_cast<int>(rig_->plans.size()), 2); // 在途期间不再发新请求
        QCOMPARE(rig_->eventCount(NavigationEventKind::RerouteRequested), 1);
    }

    void rerouteFailureKeepsOffRouteAndRetriesAfter10s() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 4; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0);
        QCOMPARE(rig_->controller.currentRequestId(), 2ULL);
        rig_->controller.routeFailed(2, NavigationErrorCode::PlanningFailed, QStringLiteral("boom"));
        QCOMPARE(rig_->controller.status(), NavigationStatus::OffRoute); // 保持偏航提示（转换表）
        QCOMPARE(rig_->controller.currentRequestId(), 0ULL);            // 在途已回流
        feedSample(rig_.get(), 9000, 4, 20.0);  // 距上次重算(样本 ts=4000)5 秒：仍受 10 秒约束
        QCOMPARE(static_cast<int>(rig_->plans.size()), 2);
        feedSample(rig_.get(), 14000, 5, 20.0); // ≥10 秒：重试
        QCOMPARE(static_cast<int>(rig_->plans.size()), 3);
        QCOMPARE(rig_->plans[2].requestId, 3ULL);
    }

    void backOnRouteReturnsToNavigatingWithoutReroute() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 4; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0); // 偏航+重算
        rig_->controller.routeFailed(2, NavigationErrorCode::PlanningFailed, {});
        feedSample(rig_.get(), 5000, 4, 4.0);  // 回归观察开始（<10s 不重发重算）
        feedSample(rig_.get(), 6000, 5, 4.0);
        feedSample(rig_.get(), 7000, 6, 4.0);
        QCOMPARE(rig_->controller.status(), NavigationStatus::OffRoute);
        feedSample(rig_.get(), 8000, 7, 4.0); // ≤15m 持续 ≥3s → 回归
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        const auto* ev = rig_->lastEvent(NavigationEventKind::RouteUpdated);
        QVERIFY(ev != nullptr);
        QVERIFY(ev->reason.contains(QStringLiteral("回归")));
        QCOMPARE(rig_->eventCount(NavigationEventKind::RerouteRequested), 1); // 未额外发重算
    }

    void offRouteRepeatedDropped() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 4; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0);
        rig_->controller.offRoute(99); // 已在偏航态
        QCOMPARE(rig_->lastEvent(NavigationEventKind::IllegalEventDropped)->reason,
                 QStringLiteral("already off-route"));
        QCOMPARE(rig_->eventCount(NavigationEventKind::OffRouteDetected), 1);
    }

    // ── 到达（转换表）────────────────────────────────────────────────────────
    void arrivalInOffRouteAlsoEndsNavigation() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        for (int i = 0; i < 4; ++i) feedSample(rig_.get(), 1000 + i * 1000, i, 20.0);
        QCOMPARE(rig_->controller.currentRequestId(), 2ULL); // 重算在途
        rig_->controller.arrived(3);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Arrived);
        QCOMPARE(rig_->controller.currentRequestId(), 0ULL); // 在途重算作废
        QCOMPARE(static_cast<int>(rig_->cancels.size()), 1);
        QCOMPARE(rig_->cancels[0], 2ULL);
        rig_->controller.arrived(4); // 重复到达
        QCOMPARE(rig_->lastEvent(NavigationEventKind::IllegalEventDropped)->reason,
                 QStringLiteral("already arrived"));
    }

    // ──【Arrived】终态不得被异步结果复活（转换表）────────────────────────────
    void arrivedTerminalStateIgnoresAsyncResults() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 100.0, {0.0, 100.0}));
        feedSample(rig_.get(), 1000, 0, 1.0, 95.0); // 到达
        QCOMPARE(rig_->controller.status(), NavigationStatus::Arrived);
        rig_->controller.routeResultReady(makeResult(id, 90.0, {0.0})); // 迟到结果
        rig_->controller.routeFailed(id, NavigationErrorCode::PlanningFailed, {});
        QCOMPARE(rig_->eventCount(NavigationEventKind::RoutePlanRejected), 2);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Arrived);
        QVERIFY(!rig_->controller.pause());
        QCOMPARE(rig_->controller.requestReroute(p1::contracts::RerouteRequest{}), 0ULL);
    }

    // ── 手动重算（requestReroute）────────────────────────────────────────────
    void manualRerouteAcceptedWhileNavigating() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        feedSample(rig_.get(), 1000, 0, 2.0, 10.0); // 先有当前位置（重算起点）
        p1::contracts::RerouteRequest req;
        req.currentPosition = rig_->controller.snapshot().currentPosition->coordinate;
        req.destination = makeRequest().destination;
        req.previousRouteId = QStringLiteral("route-%1").arg(id);
        const auto newId = rig_->controller.requestReroute(req);
        QCOMPARE(newId, 2ULL);
        QCOMPARE(rig_->controller.currentRequestId(), 2ULL);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RerouteRequested), 1);
        QCOMPARE(static_cast<int>(rig_->plans.size()), 2);
        rig_->controller.routeResultReady(makeResult(2, 480.0, {0.0})); // 重算结果
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QCOMPARE(rig_->eventCount(NavigationEventKind::RouteUpdated), 1);
        QCOMPARE(rig_->controller.snapshot().route->totalDistanceM, 480.0);
    }

    // ── stop()（契约 ③）──────────────────────────────────────────────────────
    void stopSilencesEverything() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        rig_->controller.stop();
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationStopped), 1);
        QCOMPARE(rig_->eventCount(NavigationEventKind::NavigationAborted), 0);
        const int eventsBefore = static_cast<int>(rig_->events.size());
        const int statusBefore = rig_->statusChanges;
        rig_->controller.stop(); // 重复 stop 空操作
        QCOMPARE(static_cast<int>(rig_->events.size()), eventsBefore);
        rig_->controller.locationUpdated(makeSample(5000, 0));
        rig_->controller.routeResultReady(makeResult(id, 100.0, {0.0}));
        rig_->controller.routeFailed(id, NavigationErrorCode::PlanningFailed, {});
        rig_->controller.arrived(0);
        rig_->controller.offRoute(0);
        QVERIFY(!rig_->controller.pause());
        QCOMPARE(static_cast<int>(rig_->events.size()), eventsBefore); // 全部静默（契约 ③）
        QCOMPARE(rig_->statusChanges, statusBefore);
    }

    void startAfterStopStartsNewSession() {
        rig_->controller.start(makeRequest());
        rig_->controller.stop();
        QCOMPARE(rig_->controller.start(makeRequest()), 2ULL); // navigationId=2, requestId=2
        QCOMPARE(rig_->controller.navigationId(), 2ULL);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Planning);
    }

    // ── 会话与定位丢失 ────────────────────────────────────────────────────────
    void staleSessionSamplesDropped() {
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        rig_->controller.locationUpdated(makeSample(1000, 0, 5.0, /*session=*/2));
        QCOMPARE(static_cast<int>(rig_->matches.size()), 1);
        rig_->controller.locationUpdated(makeSample(2000, 1, 5.0, /*session=*/1)); // 旧会话
        QCOMPARE(static_cast<int>(rig_->matches.size()), 1); // 静默丢弃
        QCOMPARE(rig_->controller.snapshot().currentPosition->seq, 0ULL);
    }

    void permissionDeniedAbortsNavigation() {
        p1::navigation::MockLocationSource source;
        p1::navigation::FixedTrack track;
        track.dataVersion = QStringLiteral("v1");
        // 3 帧保证 1.2 秒观察窗内回放未结束（1 帧轨迹会在首帧后自动 stop，
        // Stopped 状态下 simulateError 不生效）。
        for (int i = 0; i < 3; ++i) track.frames.push_back(makeSample(1000 + i * 1000, i));
        QVERIFY(source.setTrack(std::move(track)));
        rig_->controller.attachLocationSource(&source);
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        source.start();
        QTest::qWait(1200); // 等首帧 → Active
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QVERIFY(source.simulateError(p1::contracts::LocationErrorCode::PermissionDenied));
        QCOMPARE(rig_->controller.status(), NavigationStatus::Idle);
        QCOMPARE(rig_->errors.size(), 1);
        QCOMPARE(rig_->errors[0].code, NavigationErrorCode::AbortedByLocationLost);
        QVERIFY(rig_->errors[0].message.contains(QStringLiteral("权限")));
    }

    void locationLostTimesOutAndAborts() {
        p1::navigation::MockLocationSource source;
        p1::navigation::FixedTrack track;
        track.dataVersion = QStringLiteral("v1");
        // 3 帧保证 1.2 秒观察窗内回放未结束（1 帧轨迹会在首帧后自动 stop，
        // Stopped 状态下 simulateError 不生效）。
        for (int i = 0; i < 3; ++i) track.frames.push_back(makeSample(1000 + i * 1000, i));
        QVERIFY(source.setTrack(std::move(track)));
        rig_->controller.attachLocationSource(&source);
        rig_->controller.setLocationLostTimeoutMs(600); // 测试用短阈值
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        source.start();
        QTest::qWait(1200); // 首帧 → Active
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        source.pause(); // 暂停回放：确保恢复帧不来（否则会清掉丢失计时，与用例目的相悖）
        QVERIFY(source.simulateError(p1::contracts::LocationErrorCode::PositionLost));
        // 短时丢失保持导航（转换表【跨状态·定位丢失】）。
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QVERIFY(rig_->errors.empty());
        // 超过阈值 → 中止（500ms 定时器 + 600ms 阈值）。
        QTRY_COMPARE_WITH_TIMEOUT(rig_->controller.status(), NavigationStatus::Idle, 5000);
        QCOMPARE(rig_->errors.size(), 1);
        QCOMPARE(rig_->errors[0].code, NavigationErrorCode::AbortedByLocationLost);
    }

    void locationRecoveryKeepsNavigating() {
        p1::navigation::MockLocationSource source;
        p1::navigation::FixedTrack track;
        track.dataVersion = QStringLiteral("v1");
        // 3 帧保证 1.2 秒观察窗内回放未结束（1 帧轨迹会在首帧后自动 stop，
        // Stopped 状态下 simulateError 不生效）。
        for (int i = 0; i < 3; ++i) track.frames.push_back(makeSample(1000 + i * 1000, i));
        QVERIFY(source.setTrack(std::move(track)));
        rig_->controller.attachLocationSource(&source);
        rig_->controller.setLocationLostTimeoutMs(2000);
        const auto id = rig_->controller.start(makeRequest());
        rig_->controller.routeResultReady(makeResult(id, 500.0, {0.0}));
        source.start();
        QTest::qWait(1200);
        QVERIFY(source.simulateError(p1::contracts::LocationErrorCode::PositionLost));
        // 恢复定位（NoFix→下一帧 Active）在丢失超时前到达。
        QTRY_VERIFY_WITH_TIMEOUT(source.status() == p1::contracts::LocationStatus::Active, 4000);
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QTest::qWait(2200); // 若丢失未清除，2000ms 阈值早已触发中止
        QCOMPARE(rig_->controller.status(), NavigationStatus::Navigating);
        QVERIFY(rig_->errors.empty());
    }

private:
    std::unique_ptr<Rig> rig_;
};

QTEST_MAIN(NavigationStateMachineTests)
#include "NavigationStateMachineTests.moc"
