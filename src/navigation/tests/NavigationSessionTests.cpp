// 4 号第 3 次作业：导航会话封装（NavigationSession）测试。
// 覆盖：模拟导航全链路（路线→Mock 回放→状态机→快照）、偏航自动重算、暂停/恢复
// 两层语义、倍速/跳转/单步、stop 后零回调（契约 ③）、定位来源切换（Mock↔External）。
// 匹配结果由脚本化桩提供（生产为 3 号 MapMatcher；偏离量计算不归会话/4 号边界）。
// 脚本长度 ≤ 帧数：脚本内全部条目按 seq 命中，不依赖 fallback 分支（确定性）。
// 2026-12-03 增：内置偏离量/沿程源（方案 B 过渡）——无脚本匹配器时由会话自动
// 应答 distanceToRouteM + alongRouteDistanceM（二次修复补齐沿程：到得了"到达"、
// 剩余距离与转向提示更新），真实流程触发偏航与自动重算，且重算后合成回连折线
// 使偏航可再次触发（见 builtinDeviation* 与 builtinSimulatedJourneyToArrival 用例）。
#include "navigation/MockLocationSource.h"
#include "navigation/NavigationSession.h"

#include <QtTest>

#include <QEventLoop>
#include <QTimer>

#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::FixedTrack;
using p1::navigation::MockLocationSource;
using p1::navigation::NavigationSession;

// 运行中判定（MockLocationSource::isRunning 为私有，用公开 status 等价表达）。
bool sourceRunning(const MockLocationSource& s) {
    switch (s.status()) {
    case LocationStatus::Starting:
    case LocationStatus::Active:
    case LocationStatus::NoFix:
        return true;
    default:
        return false;
    }
}

// 信号手工计数（与既有测试口径一致）。
struct Rig {
    std::vector<NavigationEvent> events;
    std::vector<NavigationError> errors;
    int snapshots = 0;
    int guidanceUpdates = 0;
    std::vector<MapMatchRequest> matches;

    void attach(NavigationSession& session) {
        QObject::connect(&session, &NavigationSession::navigationEventOccurred,
                         [this](const NavigationEvent& e) { events.push_back(e); });
        QObject::connect(&session, &NavigationSession::navigationErrorOccurred,
                         [this](const NavigationError& e) { errors.push_back(e); });
        QObject::connect(&session, &NavigationSession::guidanceUpdated,
                         [this](const GuidanceInstruction&) { ++guidanceUpdates; });
        QObject::connect(&session, &NavigationSession::snapshotUpdated,
                         [this](const NavigationSnapshot&) { ++snapshots; });
        QObject::connect(&session, &NavigationSession::mapMatchRequested,
                         [this](const MapMatchRequest& m) { matches.push_back(m); });
    }
    int eventCount(NavigationEventKind kind) const {
        int n = 0;
        for (const auto& e : events)
            if (e.kind == kind) ++n;
        return n;
    }
};

template <typename Pred>
bool waitFor(const Pred& pred, int timeoutMs = 5000) {
    if (pred()) return true;
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QTimer poller;
    poller.setInterval(10);
    QObject::connect(&poller, &QTimer::timeout, &loop, [&loop, &pred]() {
        if (pred()) loop.quit();
    });
    poller.start();
    deadline.start(timeoutMs);
    loop.exec();
    return pred();
}

// 构造 9 帧轨迹（同 NavigationStateDemo：帧 0-3 沿路线、4-7 偏离、8 回归）。
FixedTrack makeTrack(double latOffset = 0.0) {
    FixedTrack track;
    track.sourceName = QStringLiteral("session-test-track");
    track.dataVersion = QStringLiteral("v1");
    const double lats[9] = {39.90000, 39.90005, 39.90010, 39.90015, 39.90150,
                            39.90155, 39.90160, 39.90165, 39.90170};
    const double lons[9] = {116.40000, 116.40005, 116.40010, 116.40015, 116.40000,
                            116.40005, 116.40010, 116.40015, 116.40020};
    for (int i = 0; i < 9; ++i) {
        PositionSample s;
        s.coordinate = GeoCoordinate{CoordinateSystem::WGS84, lats[i] + latOffset,
                                     lons[i], {}};
        s.timestampMs = 1767225600000LL + i * 1000;
        s.horizontalAccuracyM = 5.0;
        s.source = SourceKind::Mock;
        s.seq = static_cast<std::uint64_t>(i);
        s.dataVersion = QStringLiteral("v1");
        track.frames.push_back(std::move(s));
    }
    return track;
}

// 脚本化匹配器：seq→(偏离, 沿路线)。脚本条目数须 ≤ 轨迹帧数；seq ≥ 脚本长度时
// 按"贴近终点"给剩余距离（驱动到达），测试按需选用。
struct ScriptedMatcher {
    struct Step {
        std::optional<double> deviationM;
        std::optional<double> alongM;
    };
    std::vector<Step> script;

    void attach(NavigationSession& session) {
        QObject::connect(&session, &NavigationSession::mapMatchRequested,
                         [this, &session](const MapMatchRequest& m) {
                             MapMatchResult r;
                             r.requestId = m.requestId;
                             r.locationSeq = m.locationSeq;
                             const auto seq = static_cast<std::size_t>(m.locationSeq);
                             if (seq < script.size()) {
                                 r.distanceToRouteM = script[seq].deviationM;
                                 r.alongRouteDistanceM = script[seq].alongM;
                             } else {
                                 // 超出脚本：贴近终点（剩余 20m ≤ 25m 到达半径）。
                                 const auto snap = session.snapshot();
                                 if (snap.route)
                                     r.alongRouteDistanceM = snap.route->totalDistanceM - 20.0;
                             }
                             session.mapMatchReady(r);
                         });
    }
};

RoutePlanRequest makeRequest() {
    RoutePlanRequest request;
    request.origin = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}};
    request.destination = GeoCoordinate{CoordinateSystem::WGS84, 39.9010, 116.4010, {}};
    request.dataVersion = QStringLiteral("v1");
    return request;
}

// 起终点与折线一致的请求（内置偏航用例用）：origin = 折线起点，destination =
// 折线终点。这样 stub 首次规划 totalDistanceM = haversine(起,终) ≈ 折线弧长，
// 重算 totalDistanceM = haversine(偏航点,终) ≈ 合成回连折线剩余弧长——两者沿程
// 口径自洽，不会因 destination 与折线错配而提前到达。
RoutePlanRequest makeRequestAlong(double destLatDeg, double destLonDeg) {
    RoutePlanRequest request;
    request.origin = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}};
    request.destination = GeoCoordinate{CoordinateSystem::WGS84, destLatDeg, destLonDeg, {}};
    request.dataVersion = QStringLiteral("v1");
    return request;
}

// ── 方案 B（内置偏离量源，2026-12-03）测试辅助 ───────────────────────────────

// 南北向路线折线 (39.9000,116.4000) → (39.9040,116.4000)（约 445 m，5 顶点）。
std::vector<GeoCoordinate> deviationRoutePolyline() {
    std::vector<GeoCoordinate> polyline;
    for (int i = 0; i <= 4; ++i) {
        polyline.push_back(GeoCoordinate{CoordinateSystem::WGS84, 39.9000 + 0.0010 * i,
                                         116.4000, {}});
    }
    return polyline;
}

// 更长南北向折线（二次偏航用例用）：(39.9000,116.4000) → (39.9070,116.4000)
// （约 778 m，11 顶点）——覆盖 makeDeviationTrackTwice 16 帧全程（末帧纬度
// 39.9060），两次偏航都在到达前。
std::vector<GeoCoordinate> longDeviationRoutePolyline() {
    std::vector<GeoCoordinate> polyline;
    for (int i = 0; i <= 10; ++i) {
        polyline.push_back(GeoCoordinate{CoordinateSystem::WGS84, 39.9000 + 0.0007 * i,
                                         116.4000, {}});
    }
    return polyline;
}

// 12 帧轨迹（1 s 间隔）：0-2 沿折线北上；3-6 东偏 ~21 m（0.00025° 经度 ×
// ~85.3 km/°，> 15 m 判定阈值）；7-11 回到折线继续北上（恢复正常导航）。
FixedTrack makeDeviationTrack() {
    FixedTrack track;
    track.sourceName = QStringLiteral("deviation-test-track");
    track.dataVersion = QStringLiteral("v1");
    for (int i = 0; i < 12; ++i) {
        PositionSample s;
        s.coordinate = GeoCoordinate{CoordinateSystem::WGS84, 39.9000 + 0.0004 * i,
                                     (i >= 3 && i <= 6) ? 116.40025 : 116.40000, {}};
        s.timestampMs = 1767225600000LL + i * 1000;
        s.horizontalAccuracyM = 5.0;
        s.source = SourceKind::Mock;
        s.seq = static_cast<std::uint64_t>(i);
        s.dataVersion = QStringLiteral("v1");
        track.frames.push_back(std::move(s));
    }
    return track;
}

// 16 帧轨迹（2 s 间隔）：两段偏出——0-2 北上；3-6 东偏（首次偏航）；7-11 回线
// 北上；12-15 西偏（0.00025° 经度，二次偏航）。验证重算后合成回连折线仍能
// 再次检出偏航（2026-12-03 二次修复：此前每趟仅首次偏航可被检测）。2 s 间隔
// 使两次偏航确认点（帧 6 与帧 14+）相距 >10 s（重算最小间隔），第二次偏航能
// 触发第二次重算。
FixedTrack makeDeviationTrackTwice() {
    FixedTrack track;
    track.sourceName = QStringLiteral("deviation-twice-track");
    track.dataVersion = QStringLiteral("v1");
    for (int i = 0; i < 16; ++i) {
        PositionSample s;
        s.coordinate = GeoCoordinate{CoordinateSystem::WGS84, 39.9000 + 0.0004 * i,
                                     (i >= 3 && i <= 6) ? 116.40025
                                                        : (i >= 12 && i <= 15) ? 116.39975
                                                                               : 116.40000,
                                     {}};
        s.timestampMs = 1767225600000LL + i * 2000;
        s.horizontalAccuracyM = 5.0;
        s.source = SourceKind::Mock;
        s.seq = static_cast<std::uint64_t>(i);
        s.dataVersion = QStringLiteral("v1");
        track.frames.push_back(std::move(s));
    }
    return track;
}

// 替换用确定性规划器：立即回流、路线距离可区分于 stub（1234.5 m）、计数可观测。
// 2026-12-02 修复回归：usePlanner() 此前在 Debug 构建触发桥的"只接一次"断言崩溃。
class ImmediatePlanner final : public RoutePlanner {
    Q_OBJECT
public:
    int requests = 0;
    std::uint64_t requestRoute(const RoutePlanRequest& request) override {
        ++requests;
        RoutePlanResult result;
        result.requestId = request.requestId;
        RoutePlanRef route;
        route.routeId = QStringLiteral("immediate-%1").arg(request.requestId);
        route.dataVersion = request.dataVersion;
        route.geometryRef = QStringLiteral("immediate://route");
        route.totalDistanceM = 1234.5; // 与 stub 的 haversine 直线距离可区分
        route.totalDurationSec = 100.0;
        route.source = SourceKind::Mock;
        route.requestId = request.requestId;
        result.route = route;
        GuidanceInstruction depart;
        depart.kind = GuidanceKind::Depart;
        depart.text = QStringLiteral("出发（测试规划器）");
        depart.distanceToManeuverM = 0.0;
        depart.index = 0;
        GuidanceInstruction arrive;
        arrive.kind = GuidanceKind::ArriveDestination;
        arrive.text = QStringLiteral("到达目的地（测试规划器）");
        arrive.distanceToManeuverM = 1234.5;
        arrive.index = 1;
        result.instructions = {depart, arrive};
        emit routeReady(result);
        return request.requestId;
    }
    void cancel(std::uint64_t) override {}
};

class NavigationSessionTests : public QObject {
    Q_OBJECT

private slots:
    // usePlanner 替换语义（2026-12-02 修复回归）：构造时已接默认规划器（引导注入
    // 装饰器包 stub），usePlanner 替换后 Debug 不再触发桥断言；规划结果来自新
    // 规划器（非 stub 假路线）；停止后可再次替换。折线重载此后不可用（返回 0）。
    void plannerReplacement() {
        NavigationSession session;
        auto* custom = new ImmediatePlanner;
        QVERIFY(session.usePlanner(custom)); // 此前 Debug 在此崩溃（退出码 134）

        QVERIFY(session.start(makeRequest()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        QCOMPARE(custom->requests, 1);
        const auto snap = session.snapshot();
        QVERIFY(snap.route.has_value());
        QCOMPARE(snap.route->totalDistanceM, 1234.5); // 来自替换后的规划器
        session.stop();

        // 停止回 Idle 后可再次替换（旧 custom 由桥回收，不影响新规划器）。
        auto* second = new ImmediatePlanner;
        QVERIFY(session.usePlanner(second));
        QVERIFY(session.start(makeRequest()) != 0);
        QVERIFY(waitFor([&] { return second->requests == 1; }));
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        session.stop();

        // 已换真实规划器后折线重载不可用（引导注入归调用方包装，如实拒绝）。
        QCOMPARE(session.startSimulated(makeRequest(), std::vector<GeoCoordinate>{
                          GeoCoordinate{CoordinateSystem::WGS84, 39.900, 116.400, {}},
                          GeoCoordinate{CoordinateSystem::WGS84, 39.902, 116.400, {}}}),
                 0ULL);
    }

    // 全链路（全程沿线行驶）：startSimulated → Planning → Navigating
    // （快照/引导/事件经会话转发）→ 最后一帧贴近终点 → Arrived。
    void simulatedJourneyToArrival() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        ScriptedMatcher matcher;
        matcher.script = {{2.0, 0.0},   {2.0, 30.0},  {2.0, 60.0},  {2.0, 90.0},
                          {2.0, 120.0}, {2.0, 150.0}, {2.0, 180.0}, {2.0, 210.0}};
        matcher.attach(session);

        const auto requestId = session.startSimulated(makeRequest(), makeTrack());
        QVERIFY(requestId != 0);
        QCOMPARE(session.status(), NavigationStatus::Planning);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        QVERIFY(session.snapshot().route.has_value());
        QCOMPARE(session.navigationId(), 1ULL);

        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Arrived; }, 8000));
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 0);
        QCOMPARE(rig.eventCount(NavigationEventKind::Arrived), 1);
        QCOMPARE(rig.errors.size(), 0);
        QVERIFY(rig.snapshots > 0);   // 快照信号经会话转发
        QVERIFY(rig.guidanceUpdates > 0);
        const auto snap = session.snapshot();
        QCOMPARE(snap.status, NavigationStatus::Arrived);
        QVERIFY(snap.currentPosition.has_value());
        QCOMPARE(snap.source, SourceKind::Mock);
        session.stop();
    }

    // 偏航自动重算（脚本匹配器路径）：4 帧偏离 20m（>15m 且 ≥3s ≥3 帧）→ OffRouteDetected
    // → 自动重算（RerouteRequested）→ 结果回流 RouteUpdated → 回 Navigating。
    void offRouteAutoReroute() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        ScriptedMatcher matcher;
        matcher.script = {{2.0, 0.0},  {2.0, 30.0}, {2.0, 60.0}, {2.0, 90.0},
                          {20.0, {}},  {20.0, {}},  {20.0, {}},  {20.0, {}},
                          {2.0, {}}};
        matcher.attach(session);

        session.mockSource()->setStepIntervalMs(50);
        QVERIFY(session.startSimulated(makeRequest(), makeTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        QVERIFY(waitFor([&] {
            return rig.eventCount(NavigationEventKind::RouteUpdated) == 1;
        }, 8000));
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::RerouteRequested), 1);
        QCOMPARE(session.status(), NavigationStatus::Navigating); // 重算采纳后回导航中
        QCOMPARE(rig.errors.size(), 0);
        session.stop();
    }

    // 方案 B（内置偏离量/沿程源，2026-12-03）：不接任何脚本匹配器——偏离量与
    // 沿程均由会话内置 RouteDeviationCalculator（Boost.Geometry 点到折线投影）
    // 自动应答，真实流程触发偏航与自动重算。偏出 ~21 m 持续 ≥3 s（≥3 帧）→
    // OffRouteDetected → RerouteRequested → RouteUpdated（会话合成回连折线接入
    // 新几何）→ 回 Navigating；随后位置回到原折线继续北上，不再有新偏航/重算
    // （恢复正常导航、无误触发循环——合成回连折线的剩余部分仍覆盖该区域，
    // 几何连续）。
    void builtinDeviationOffRouteRerouteAndReturn() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        session.mockSource()->setStepIntervalMs(50);

        // 折线重载 + 自备偏离轨迹：折线既作引导注入基准，也作内置偏离量/沿程
        // 路线（重算后由会话合成回连折线续接），无需手工 deviationSource()->setRoute。
        // 起终点与折线一致（destination = 折线终点），保证重算口径自洽。
        QVERIFY(session.startSimulated(makeRequestAlong(39.9040, 116.4000),
                                       deviationRoutePolyline(), makeDeviationTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        // 偏航确认（帧 3-6 偏出 >15 m，≥3 帧 + ≥3 s 在帧 6 达成）→ 自动重算 → 采纳。
        QVERIFY(waitFor([&] {
            return rig.eventCount(NavigationEventKind::RouteUpdated) == 1;
        }, 8000));
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::RerouteRequested), 1);
        QVERIFY(rig.matches.size() >= 4); // 内置偏离量/沿程源应答过匹配请求
        QCOMPARE(rig.errors.size(), 0);

        // 重算后：会话已合成回连折线（偏航点→垂足→原路线剩余），偏离量/沿程
        // 证据连续。回到原折线的帧不再产生新的偏航/重算（恢复正常导航，无重算
        // 循环）；沿程证据驱动回归段继续推进（可达 Arrived，属正常闭环）。
        QVERIFY(waitFor([&] { return session.mockSource()->nextTrackFrame() >= 12; }, 8000));
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::RouteUpdated), 1);
        QVERIFY(session.status() == NavigationStatus::Navigating ||
                session.status() == NavigationStatus::Arrived);
        session.stop();
    }

    // 方案 B 二次修复（2026-12-03）：无任何脚本匹配器、折线重载（内置偏离量/
    // 沿程源自动应答），全程沿路线行驶必须能到达 Arrived——此前只填横向偏离、
    // 不填 alongRouteDistanceM，状态机推进/到达缺证据，沿途到不了"到达"、
    // 剩余距离与转向提示不更新。本用例为真实流程缺陷的回归测试。
    void builtinSimulatedJourneyToArrival() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        session.mockSource()->setStepIntervalMs(50);

        // 南北向折线（约 445 m），无自备轨迹：折线等距采样自建沿线回放轨迹。
        // destination 与折线终点一致。
        QVERIFY(session.startSimulated(makeRequestAlong(39.9040, 116.4000),
                                       deviationRoutePolyline()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        // 沿线行驶到终点：内置沿程证据驱动推进与到达判定（25 m 半径）。
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Arrived; }, 12000));
        QCOMPARE(rig.eventCount(NavigationEventKind::Arrived), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 0);
        QCOMPARE(rig.errors.size(), 0);
        QVERIFY(rig.guidanceUpdates >= 1); // 转向提示推进过（不再恒为"出发"）
        const auto snap = session.snapshot();
        QVERIFY(snap.remainingDistanceM.has_value());
        QVERIFY(*snap.remainingDistanceM < 30.0); // 到达时剩余距离近零
        session.stop();
    }

    // 方案 B 二次修复（2026-12-03）：重算后的新路线由装饰器合成回连折线，偏航
    // 可多次触发。轨迹：0-2 北上 → 3-6 东偏（首次偏航+重算）→ 7-11 回线北上
    // → 12-15 再次西偏触发第二次偏航。验证 OffRouteDetected ≥2 且 RouteUpdated ≥2。
    void builtinDeviationTriggersTwice() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        session.mockSource()->setStepIntervalMs(50);

        // 折线重载 + 自备轨迹（含两段偏出，折线用更长折线覆盖全 16 帧，两次
        // 偏航都在到达前；destination 与折线终点一致保证重算口径自洽）。
        QVERIFY(session.startSimulated(makeRequestAlong(39.9070, 116.4000),
                                       longDeviationRoutePolyline(),
                                       makeDeviationTrackTwice()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        QVERIFY(waitFor([&] { return session.mockSource()->nextTrackFrame() >= 16; }, 12000));
        // 两次偏航：重算后合成回连折线仍覆盖后续北向段，第二次偏出仍能被检出。
        QVERIFY(rig.eventCount(NavigationEventKind::OffRouteDetected) >= 2);
        QVERIFY(rig.eventCount(NavigationEventKind::RerouteRequested) >= 2);
        QCOMPARE(rig.errors.size(), 0);
        session.stop();
    }

    // 方案 B 再修 ③（2026-12-03）：拐弯路线（L 形）偏航重算后，剩余距离必须按
    // 真实折线弧长算（不再按 stub 起终点直线距离），避免提前判到达。路线先东约
    // 290 m、再北约 330 m；轨迹沿第一段东行，中途偏北 ~28 m 触发偏航重算，回线
    // 后拐北沿第二段行驶到终点——验证重算后 totalDistanceM ≈ 折线弧长且能正常
    // 到达（不会在离终点还有几百米处提前 arrived）。
    void builtinRerouteOnLShapedRouteReachesArrival() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        session.mockSource()->setStepIntervalMs(50);

        // L 形折线（39.9°N）：P0(39.9000,116.4000) → 东 0.0034°(约 290 m)
        // → P1(39.9000,116.4034) → 北 0.0030°(约 333 m) → P2(39.9030,116.4034)。
        const std::vector<GeoCoordinate> route = {
            GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}},
            GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4034, {}},
            GeoCoordinate{CoordinateSystem::WGS84, 39.9030, 116.4034, {}}};

        // 轨迹：0-3 沿第一段东行（38.5 m/帧），4-7 偏北 ~28 m（0.00025°）触发
        // 偏航，8+ 回线继续东行、拐北沿第二段到终点。帧数足够覆盖到终点。
        // 末帧纬度 ≈ 39.9030（终点），沿程推进到剩余 ≤ 25 m 判到达。
        std::vector<GeoCoordinate> trackCoords;
        for (int i = 0; i <= 8; ++i) trackCoords.push_back(
            GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000 + 0.000425 * i, {}});
        // 偏航段（帧 4-6 偏北 28 m）与回线后（帧 7-8 回到东段并接近拐角）
        for (int i = 4; i <= 6; ++i) trackCoords[i].latitudeDeg = 39.90025;
        trackCoords[7] = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4030, {}};
        trackCoords[8] = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4034, {}};
        // 拐北段（帧 9-18 每帧 ~33 m 向北）
        for (int i = 1; i <= 10; ++i) trackCoords.push_back(
            GeoCoordinate{CoordinateSystem::WGS84, 39.9000 + 0.0003 * i, 116.4034, {}});

        FixedTrack track;
        track.sourceName = QStringLiteral("lshape-deviation-track");
        track.dataVersion = QStringLiteral("v1");
        for (std::size_t i = 0; i < trackCoords.size(); ++i) {
            PositionSample s;
            s.coordinate = trackCoords[i];
            s.timestampMs = 1767225600000LL + static_cast<qint64>(i) * 2000; // 2s 间隔
            s.horizontalAccuracyM = 5.0;
            s.source = SourceKind::Mock;
            s.seq = static_cast<std::uint64_t>(i);
            s.dataVersion = QStringLiteral("v1");
            track.frames.push_back(std::move(s));
        }

        QVERIFY(session.startSimulated(makeRequestAlong(39.9030, 116.4034), route, track) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        // 到达：重算后 totalDistanceM 按折线弧长（约 620 m）算，而非 stub 直线
        // 距离（偏航点到终点的直线 ≈ 430 m），因此不会提前判到达。
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Arrived; }, 20000));
        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::RerouteRequested), 1);
        QCOMPARE(rig.eventCount(NavigationEventKind::Arrived), 1);
        QCOMPARE(rig.errors.size(), 0);
        // 重算采纳后路线总长按折线剩余弧长算（回连 28m + 剩余东段 ~72m + 北段
        // ~333m ≈ 430m），明显大于 stub 起终点直线距离（偏航点→终点 ≈ 314m）。
        // 若仍是直线距离，remaining 会过早 ≤25m 而提前判到达。
        const auto snap = session.snapshot();
        QVERIFY(snap.route.has_value());
        QVERIFY(snap.route->totalDistanceM > 400.0); // > 直线 314m，证明按弧长算
        session.stop();
    }

    // 方案 B：内置偏离量/沿程源可关闭（外接 3 号真实匹配器/脚本匹配器时，避免
    // 同一匹配请求被双重应答）。关闭后即使有路线折线 + 偏出 >15 m 的轨迹，也无
    // 偏航事件（无证据）。
    void builtinDeviationCanBeDisabled() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        session.setBuiltinDeviationEnabled(false);
        session.mockSource()->setStepIntervalMs(50);

        // 折线重载 + 自备偏离轨迹：折线仍作引导注入基准，但内置偏离量/沿程源
        // 已关闭——不再自动应答 mapMatchRequested（无匹配结果回流，无偏航证据）。
        QVERIFY(session.startSimulated(makeRequestAlong(39.9040, 116.4000),
                                       deviationRoutePolyline(), makeDeviationTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        QVERIFY(waitFor([&] { return session.mockSource()->nextTrackFrame() >= 12; }, 8000));

        QCOMPARE(rig.eventCount(NavigationEventKind::OffRouteDetected), 0);
        QCOMPARE(rig.eventCount(NavigationEventKind::RouteUpdated), 0);
        QCOMPARE(session.status(), NavigationStatus::Navigating);
        session.stop();
    }

    // 暂停/恢复两层语义：暂停后不发帧且引导暂停；单步仍可推进；恢复后回放继续。
    // 脚本 9 条覆盖全部帧（无 fallback），不触发到达——只验证暂停/恢复本身。
    void pauseResumeAndStep() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        ScriptedMatcher matcher;
        matcher.script = {{2.0, 0.0},   {2.0, 30.0},  {2.0, 60.0},  {2.0, 90.0},
                          {2.0, 120.0}, {2.0, 150.0}, {2.0, 180.0}, {2.0, 210.0},
                          {2.0, 240.0}};
        matcher.attach(session);

        session.mockSource()->setStepIntervalMs(50);
        QVERIFY(session.startSimulated(makeRequest(), makeTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        // 暂停：回放停发 + 引导暂停（快照 paused=true）。
        QVERIFY(session.pause());
        QVERIFY(session.mockSource()->isPaused());
        QVERIFY(session.paused());
        QVERIFY(session.snapshot().paused);
        QCOMPARE(rig.eventCount(NavigationEventKind::NavigationPaused), 1);
        const auto cursor = session.mockSource()->nextTrackFrame();
        { // 200ms 内不发新帧（定时器暂停）。
            QEventLoop drain;
            QTimer::singleShot(200, &drain, &QEventLoop::quit);
            drain.exec();
        }
        QCOMPARE(session.mockSource()->nextTrackFrame(), cursor);

        // 暂停期间单步仍可发帧；重复暂停无效。
        QVERIFY(session.stepOnce());
        QVERIFY(session.mockSource()->nextTrackFrame() > cursor);
        QVERIFY(!session.pause());

        // 恢复：引导恢复（事件）+ 回放恢复（300ms 内游标继续推进）。
        QVERIFY(session.resume());
        QVERIFY(!session.paused());
        QCOMPARE(rig.eventCount(NavigationEventKind::NavigationResumed), 1);
        QVERIFY(waitFor([&] {
            return session.mockSource()->nextTrackFrame() > cursor + 1;
        }, 3000));
        session.stop();
    }

    // 回放控制：倍速生效、跳转语义（下一帧 = 指定帧号）、越界拒绝。
    void playbackSpeedAndSeek() {
        NavigationSession session;
        session.mockSource()->setStepIntervalMs(100);
        QVERIFY(session.loadTrack(makeTrack()));
        QVERIFY(session.setSpeed(4.0));
        QCOMPARE(session.speed(), 4.0);
        QCOMPARE(session.mockSource()->effectiveIntervalMs(), 25);
        QVERIFY(!session.setSpeed(100.0)); // 越界拒绝
        QCOMPARE(session.speed(), 4.0);
        QVERIFY(session.setSpeed(1.0));

        // 未 start 前回放非运行，seekTo 拒绝（Mock 同规则）。
        QVERIFY(!session.seekTo(5));

        QVERIFY(session.startSimulated(makeRequest()) != 0); // 沿用已加载轨迹
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        QVERIFY(session.pause());
        QVERIFY(session.seekTo(5));
        QCOMPARE(session.mockSource()->nextTrackFrame(), 5ULL);
        QVERIFY(session.stepOnce());
        const auto snap = session.snapshot();
        QVERIFY(snap.currentPosition.has_value());
        QCOMPARE(snap.currentPosition->trackFrame, 5ULL); // 跳转后首帧即指定帧
        session.stop();
    }

    // stop → Idle，此后零事件（契约 ③）；stop 后可重新开程（navigationId 递增）。
    void stopSilence() {
        NavigationSession session;
        Rig rig;
        rig.attach(session);
        ScriptedMatcher matcher;
        matcher.script = {{2.0, 0.0},   {2.0, 30.0},  {2.0, 60.0},  {2.0, 90.0},
                          {2.0, 120.0}, {2.0, 150.0}, {2.0, 180.0}, {2.0, 210.0},
                          {2.0, 240.0}};
        matcher.attach(session);

        QVERIFY(session.startSimulated(makeRequest(), makeTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        const auto navId1 = session.navigationId();
        session.stop();
        QCOMPARE(session.status(), NavigationStatus::Idle);
        QVERIFY(!sourceRunning(*session.mockSource()));
        const int eventsAtStop = static_cast<int>(rig.events.size());
        {
            QEventLoop drain;
            QTimer::singleShot(200, &drain, &QEventLoop::quit);
            drain.exec();
        }
        QCOMPARE(static_cast<int>(rig.events.size()), eventsAtStop); // 此后零回调
        QVERIFY(rig.eventCount(NavigationEventKind::NavigationStopped) >= 1);

        // 重新开程（契约允许 Idle 下 start）。
        QVERIFY(session.start(makeRequest()) != 0);
        QCOMPARE(session.status(), NavigationStatus::Planning);
        QCOMPARE(session.navigationId(), navId1 + 1);
        session.stop();
    }

    // 来源切换：Mock ↔ External（以第二个 Mock 源模拟外部源/GeoClue2 槽位）。
    void sourceSwitching() {
        NavigationSession session;
        ScriptedMatcher matcher;
        matcher.script = {{2.0, 0.0},   {2.0, 30.0},  {2.0, 60.0},  {2.0, 90.0},
                          {2.0, 120.0}, {2.0, 150.0}, {2.0, 180.0}, {2.0, 210.0},
                          {2.0, 240.0}};
        matcher.attach(session);

        // External 模式必须提供外部源；Mock 模式重复接线无改动。
        QVERIFY(!session.setSource(NavigationSession::LocationMode::External));
        QVERIFY(!session.setSource(NavigationSession::LocationMode::Mock));
        QCOMPARE(session.locationMode(), NavigationSession::LocationMode::Mock);

        // 装入内部轨迹后切外部源：内部回放停止，位置改由外部源驱动。
        QVERIFY(session.startSimulated(makeRequest(), makeTrack()) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        MockLocationSource external; // 模拟外部源（同 LocationSource 契约）
        external.setTrack([] {
            FixedTrack t = makeTrack(0.01); // 纬度 +0.01°，与内部轨迹区分
            t.sourceName = QStringLiteral("external-source");
            return t;
        }());
        external.setStepIntervalMs(50);
        QVERIFY(session.setSource(NavigationSession::LocationMode::External, &external));
        QCOMPARE(session.locationMode(), NavigationSession::LocationMode::External);
        QVERIFY(!sourceRunning(*session.mockSource())); // 内部回放已停
        QVERIFY(!session.setSpeed(2.0));             // External 模式回放控制无效
        QVERIFY(!session.stepOnce());

        external.start();
        QVERIFY(external.stepOnce());
        QVERIFY(waitFor([&] {
            const auto s = session.snapshot();
            return s.currentPosition.has_value() &&
                   qFuzzyCompare(s.currentPosition->coordinate.latitudeDeg, 39.91);
        }));

        // 切回 Mock：外部源仅解除接线（由调用方处置），重新启动回放后继续。
        QVERIFY(session.setSource(NavigationSession::LocationMode::Mock));
        QCOMPARE(session.locationMode(), NavigationSession::LocationMode::Mock);
        session.mockSource()->start(); // 切回后重新启动回放（start 为 void，按契约静默）
        QVERIFY(session.stepOnce());
        session.stop();
    }
};

} // namespace

QTEST_MAIN(NavigationSessionTests)
#include "NavigationSessionTests.moc"
