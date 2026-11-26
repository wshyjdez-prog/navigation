// 4 号第 3 次作业：导航状态机模拟导航演示（退出码 0 = 全部场景符合预期）。
//
// 场景（全程确定性：偏航/重算去重按定位样本时间戳判定，回放倍速不影响判定）：
//   1. start → Planning（经 AsyncPlannerBridge 后台线程调用 StubRoutePlanner）→ 结果回流
//      → Navigating（RoutePlanApplied + 引导 Depart）；
//   2. 沿路线行驶 4 帧（匹配偏离 2m，引导/剩余距离按 alongRouteDistanceM 推进）；
//   3. 连续 4 帧偏离 20m（>15m 且持续 ≥3s 且 ≥3 帧）→ OffRouteDetected → 立即自动重算
//      （RerouteRequested，重算经同一桥后台计算）→ 结果回流 RouteUpdated → Navigating；
//   4. 最后一帧剩余距离 ≤25m → Arrived；
//   5. stop() → Idle，此后零回调（契约 ③）。
//
// 匹配偏离量由脚本提供（生产环境由 3 号 MapMatcher 的 distanceToRouteM/alongRouteDistanceM
// 给出，契约第 ⑦ 节；演示不含匹配算法）。墙钟总耗时 <1 秒（10 倍速回放）。
#include "navigation/AsyncPlannerBridge.h"
#include "navigation/MockLocationSource.h"
#include "navigation/NavigationStateMachine.h"
#include "navigation/StubRoutePlanner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>

#include <cstdio>
#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::AsyncPlannerBridge;
using p1::navigation::MockLocationSource;
using p1::navigation::NavigationStateMachine;
using p1::navigation::StubRoutePlanner;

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

struct Step {
    double deviationM;
    std::optional<double> alongM;
};

int fail(const char* what) {
    std::printf("FAIL: %s\n", what);
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    NavigationStateMachine controller;
    AsyncPlannerBridge bridge(&controller);
    auto* planner = new StubRoutePlanner(); // 所有权归桥
    planner->setComputeDelayMs(30);         // 模拟后台计算耗时（不阻塞主线程）
    bridge.attachPlanner(planner);

    // 事件日志（演示输出）。
    int eventCount = 0;
    std::vector<NavigationEvent> events;
    QObject::connect(&controller, &NavigationStateMachine::navigationEventOccurred,
                     [&](const NavigationEvent& e) {
                         ++eventCount;
                         events.push_back(e);
                         std::printf("  [%2d] %-18s status=%-9s paused=%d req=%llu reason=%s\n",
                                     eventCount, toString(e.kind), toString(e.status),
                                     e.paused ? 1 : 0, static_cast<unsigned long long>(e.requestId),
                                     e.reason.toUtf8().constData());
                     });
    int errors = 0;
    QObject::connect(&controller, &NavigationStateMachine::navigationErrorOccurred,
                     [&errors](const NavigationError& e) {
                         ++errors;
                         std::printf("  ERROR %s: %s\n", toString(e.code),
                                     e.message.toUtf8().constData());
                     });

    // 固定轨迹：9 帧，时间戳 1 秒间隔（偏航判定按样本时间戳，与回放速度无关）。
    MockLocationSource source;
    p1::navigation::FixedTrack track;
    track.sourceName = QStringLiteral("demo-state-track");
    track.dataVersion = QStringLiteral("v1");
    const double lats[9] = {39.90000, 39.90005, 39.90010, 39.90015, 39.90150,
                            39.90155, 39.90160, 39.90165, 39.90170};
    const double lons[9] = {116.40000, 116.40005, 116.40010, 116.40015, 116.40000,
                            116.40005, 116.40010, 116.40015, 116.40020};
    for (int i = 0; i < 9; ++i) {
        PositionSample s;
        s.coordinate = GeoCoordinate{CoordinateSystem::WGS84, lats[i], lons[i], {}};
        s.timestampMs = 1767225600000LL + i * 1000;
        s.horizontalAccuracyM = 5.0;
        s.source = SourceKind::Mock;
        s.seq = static_cast<std::uint64_t>(i);
        s.dataVersion = QStringLiteral("v1");
        track.frames.push_back(std::move(s));
    }
    if (!source.setTrack(std::move(track))) return fail("setTrack");
    source.setStepIntervalMs(50); // 10 倍速回放：墙钟 <1 秒，判定不受影响

    controller.attachLocationSource(&source);

    // 脚本化匹配器：seq→(偏离, 沿路线)。生产环境为 3 号 MapMatcher。
    const std::vector<Step> script = {
        {2.0, 0.0},    {2.0, 30.0},  {2.0, 60.0},  {2.0, 90.0},   // 正常行驶
        {20.0, {}},    {20.0, {}},   {20.0, {}},   {20.0, {}},    // 偏离 → 3 秒后确认偏航+重算
        {2.0, {}} /*along 由当前路线总长动态给出*/,
    };
    QObject::connect(&controller, &NavigationStateMachine::mapMatchRequested,
                     [&](const MapMatchRequest& m) {
                         const auto seq = static_cast<std::size_t>(m.locationSeq);
                         if (seq >= script.size()) return;
                         if (seq == script.size() - 1) {
                             // 最后一帧：等重算结果回流回 Navigating（内层事件循环处理队列，
                             // 与桥的 QueuedConnection 兼容），再按新路线给出剩余距离。
                             // 保险丝：最多等 5 秒，防止异常链路死循环。
                             QElapsedTimer guard;
                             guard.start();
                             while ((controller.status() != NavigationStatus::Navigating ||
                                     controller.currentRequestId() != 0) &&
                                    guard.elapsed() < 5000) {
                                 QEventLoop step;
                                 QTimer::singleShot(10, &step, &QEventLoop::quit);
                                 step.exec();
                             }
                         }
                         MapMatchResult result;
                         result.requestId = m.requestId;
                         result.locationSeq = m.locationSeq;
                         result.distanceToRouteM = script[seq].deviationM;
                         result.alongRouteDistanceM = script[seq].alongM;
                         if (seq == script.size() - 1) {
                             // 重算后的新路线：贴近终点（剩余 20m ≤ 25m 到达半径）。
                             const auto snap = controller.snapshot();
                             if (snap.route) result.alongRouteDistanceM = snap.route->totalDistanceM - 20.0;
                         }
                         controller.mapMatchReady(result);
                     });

    // ── 场景执行 ─────────────────────────────────────────────────────────────
    std::printf("== 1. start → 后台规划 → Navigating ==\n");
    RoutePlanRequest request;
    request.origin = GeoCoordinate{CoordinateSystem::WGS84, 39.9000, 116.4000, {}};
    request.destination = GeoCoordinate{CoordinateSystem::WGS84, 39.9010, 116.4010, {}};
    request.dataVersion = QStringLiteral("v1");
    const auto requestId = controller.start(request);
    if (requestId == 0) return fail("start");
    if (!waitFor([&] { return controller.status() == NavigationStatus::Navigating; }))
        return fail("规划结果未回流为 Navigating");
    std::printf("  route=%s total=%.2fm\n",
                controller.snapshot().route->routeId.toUtf8().constData(),
                controller.snapshot().route->totalDistanceM);

    std::printf("== 2. 回放轨迹：沿路线行驶 → 偏航确认 → 自动重算 → 回归 → 到达 ==\n");
    source.start();
    // 全程按样本时间戳判定，最终以 Arrived 为收敛点（中间事件见上方日志）。
    if (!waitFor([&] { return controller.status() == NavigationStatus::Arrived; }, 8000))
        return fail("未到达（期望经偏航重算后 Arrived）");
    std::printf("  reroute=%s total=%.2fm\n",
                controller.snapshot().route->routeId.toUtf8().constData(),
                controller.snapshot().route->totalDistanceM);

    std::printf("== 4. stop → Idle 且零回调 ==\n");
    controller.stop();
    if (controller.status() != NavigationStatus::Idle) return fail("stop 后非 Idle");
    const int eventsAfterStop = eventCount; // 含 stop 自身的 NavigationStopped
    { // 给足"若有残留回调本应送达"的时间（契约 ③：此后零回调）
        QEventLoop drain;
        QTimer::singleShot(200, &drain, &QEventLoop::quit);
        drain.exec();
    }
    if (eventCount != eventsAfterStop) return fail("stop 后仍产生事件（契约 ③ 被违反）");

    // ── 断言汇总 ─────────────────────────────────────────────────────────────
    std::printf("\n== 断言汇总 ==\n");
    struct Check { const char* name; bool ok; };
    auto count = [&](NavigationEventKind k) {
        int n = 0;
        for (const auto& e : events)
            if (e.kind == k) ++n;
        return n;
    };
    const Check checks[] = {
        {"全程无导航错误（errors==0）", errors == 0},
        {"偏航确认 1 次（OffRouteDetected）", count(NavigationEventKind::OffRouteDetected) == 1},
        {"自动重算 1 次（RerouteRequested）", count(NavigationEventKind::RerouteRequested) == 1},
        {"重算采纳 1 次（RouteUpdated）", count(NavigationEventKind::RouteUpdated) == 1},
        {"到达 1 次（Arrived）", count(NavigationEventKind::Arrived) == 1},
        {"导航会话 id == 1", controller.navigationId() == 1ULL},
        {"终点态 Arrived 后 stop 回 Idle", controller.status() == NavigationStatus::Idle},
    };
    bool allOk = true;
    for (const auto& c : checks) {
        std::printf("  %-40s %s\n", c.name, c.ok ? "OK" : "FAIL");
        allOk = allOk && c.ok;
    }
    std::printf("\n演示完成：事件 %d 条，全程主线程无阻塞（后台规划 30ms 延迟）。\n", eventCount);
    return allOk ? 0 : 1;
}
