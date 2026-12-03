// 4 号第 3 次作业：转向引导生成（GuidanceGenerator）与引导注入（GuidanceRoutePlanner
// 经 NavigationSession 折线重载）测试。
//
// 纯函数部分：分类分档（直行/继续/微转/转向/急转/掉头）、方向镜像（左/右）、
// 沿程距离（与状态机推进语义一致）、短段并段（2026-12-02 修复：路口米级短段
// 并入簇后转向不漏报）、非法输入拒绝。
// 会话联通部分：折线重载 startSimulated → 规划回流一次性注入真实引导（替换
// stub 占位）→ 状态机沿程推进 guidanceUpdated（出发 → 右转）。
//
// 距离期望值在测试内独立手算（等弧长公式），与实现的 Boost.Geometry haversine
// 交叉验证（非同源复述）。方位角在赤道构造为精确角度（小角度下 atan2 精确）。
#include "navigation/GuidanceGenerator.h"
#include "navigation/GuidanceRoutePlanner.h"
#include "navigation/NavigationSession.h"
#include "navigation/StubRoutePlanner.h"

#include <QtTest>

#include <cmath>
#include <optional>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::FixedTrack;
using p1::navigation::GuidanceGenerator;
using p1::navigation::GuidanceRoutePlanner;
using p1::navigation::GuidanceThresholds;
using p1::navigation::NavigationSession;
using p1::navigation::StubRoutePlanner;

constexpr double kDegStep = 0.001; // 赤道 1 步 ≈ 111.195 m（弧长公式手算）
constexpr double kStepM = 6371008.8 * kDegStep * M_PI / 180.0;

GeoCoordinate wgs84(double lat, double lon) {
    return GeoCoordinate{CoordinateSystem::WGS84, lat, lon, {}};
}

// 三点折线：P0→P1 正北（方位角 0°），P1→P2 方位角 = bearingDeg。
std::vector<GeoCoordinate> cornerPolyline(double bearingDeg) {
    const double rad = bearingDeg * M_PI / 180.0;
    return {wgs84(0.0, 0.0), wgs84(kDegStep, 0.0),
            wgs84(kDegStep + std::cos(rad) * kDegStep, std::sin(rad) * kDegStep)};
}

RoutePlanRequest makeRequest() {
    RoutePlanRequest request;
    request.origin = wgs84(0.0, 0.0);
    request.destination = wgs84(0.001, 0.001);
    request.dataVersion = QStringLiteral("v1");
    return request;
}

template <typename Pred>
bool waitFor(const Pred& pred, int timeoutMs = 8000) {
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

} // namespace

class GuidanceGeneratorTests : public QObject {
    Q_OBJECT

private slots:
    // 两点直线：仅出发 + 到达，无中间指令；沿程距离 = 0 / 总长（手算交叉验证）。
    void straightLineMinimal() {
        const auto result = GuidanceGenerator::generate({wgs84(0.0, 0.0), wgs84(kDegStep, 0.0)});
        QVERIFY(result.has_value());
        QCOMPARE(result->size(), std::size_t{2});
        QCOMPARE((*result)[0].kind, GuidanceKind::Depart);
        QCOMPARE((*result)[0].distanceToManeuverM, 0.0);
        QCOMPARE((*result)[0].index, 0u);
        QCOMPARE((*result)[1].kind, GuidanceKind::ArriveDestination);
        QVERIFY(std::abs((*result)[1].distanceToManeuverM - kStepM) < 1e-6);
        QCOMPARE((*result)[1].index, 1u);
    }

    // 直行抖动（Δ = 4° < 10°）：不生成中间指令。
    void jitterSuppressed() {
        const auto result = GuidanceGenerator::generate(cornerPolyline(4.0));
        QVERIFY(result.has_value());
        QCOMPARE(result->size(), std::size_t{2});
    }

    // 分档右转：15° 继续 / 25° 微转 / 70° 转向 / 130° 急转 / 175° 掉头。
    void rightTurnBuckets() {
        struct Row {
            double bearing;
            GuidanceKind kind;
        };
        const Row rows[] = {{15.0, GuidanceKind::ContinueStraight},
                            {25.0, GuidanceKind::SlightRight},
                            {70.0, GuidanceKind::TurnRight},
                            {130.0, GuidanceKind::SharpRight},
                            {175.0, GuidanceKind::UTurn}};
        for (const auto& row : rows) {
            const auto result = GuidanceGenerator::generate(cornerPolyline(row.bearing));
            QVERIFY2(result.has_value(), "generate failed");
            QCOMPARE(result->size(), std::size_t{3});
            const auto& turn = (*result)[1];
            QCOMPARE(turn.kind, row.kind);
            QCOMPARE(turn.index, 1u);
            // 机动点沿程距离 = 第一段长（手算交叉验证 haversine 原语）。
            QVERIFY2(std::abs(turn.distanceToManeuverM - kStepM) < 1e-6,
                     qPrintable(QString::number(turn.distanceToManeuverM)));
            QCOMPARE((*result)[2].kind, GuidanceKind::ArriveDestination);
            QVERIFY(std::abs((*result)[2].distanceToManeuverM - 2 * kStepM) < 1e-6);
        }
    }

    // 分档左转（方向镜像）：-25° / -70° / -130°；掉头无方向镜像。
    void leftTurnMirroring() {
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(-25.0))->at(1).kind,
                 GuidanceKind::SlightLeft);
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(-70.0))->at(1).kind,
                 GuidanceKind::TurnLeft);
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(-130.0))->at(1).kind,
                 GuidanceKind::SharpLeft);
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(-175.0))->at(1).kind,
                 GuidanceKind::UTurn);
    }

    // 引导文本（契约：语音/UI 共用）。
    void guidanceTexts() {
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(-70.0))->at(1).text,
                 QStringLiteral("左转"));
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(70.0))->at(1).text,
                 QStringLiteral("右转"));
        QCOMPARE(GuidanceGenerator::generate(cornerPolyline(175.0))->at(1).text,
                 QStringLiteral("掉头"));
    }

    // 阈值可注入：把"直行不提示"阈值调到 30°，25° 抖动仍被抑制。
    void thresholdsInjectable() {
        GuidanceThresholds t;
        t.straightMaxDeg = 30.0;
        const auto result = GuidanceGenerator::generate(cornerPolyline(25.0), t);
        QVERIFY(result.has_value());
        QCOMPARE(result->size(), std::size_t{2});
    }

    // 短段并段（2026-12-02 修复）：路口米级短段并入簇，转向不漏报。
    // P0 → P1 北 111 m → P2 北 1 m（短段）→ P3 东 111 m：P1/P2 归为一簇，
    // 入方位 = P0→P1（北）、出方位 = P2→P3（东）→ 右转在 P1（沿程 111 m）。
    void shortSegmentMergedNotSkipped() {
        const double oneMeterDeg = 1.0 / kStepM * kDegStep;
        const auto result = GuidanceGenerator::generate(
            {wgs84(0.0, 0.0), wgs84(kDegStep, 0.0), wgs84(kDegStep + oneMeterDeg, 0.0),
             wgs84(kDegStep + oneMeterDeg, kDegStep)});
        QVERIFY(result.has_value());
        QCOMPARE(result->size(), std::size_t{3}); // 出发 + 右转 + 到达（不再整体消失）
        QCOMPARE((*result)[1].kind, GuidanceKind::TurnRight);
        // 机动点沿程距离 = 簇入口顶点 P1 的累计弧长（手算交叉验证）。
        QVERIFY2(std::abs((*result)[1].distanceToManeuverM - kStepM) < 1e-6,
                 qPrintable(QString::number((*result)[1].distanceToManeuverM)));
        QCOMPARE((*result)[1].index, 1u);
        QVERIFY(std::abs((*result)[2].distanceToManeuverM - (2 * kStepM + 1.0)) < 1e-6);
    }

    // 短段并段不产生伪转向：直线上的米级短段并段后 Δ 仍为 0，无中间指令。
    void shortSegmentStraightStaysSilent() {
        const double oneMeterDeg = 1.0 / kStepM * kDegStep;
        const auto result = GuidanceGenerator::generate(
            {wgs84(0.0, 0.0), wgs84(kDegStep, 0.0), wgs84(kDegStep + oneMeterDeg, 0.0),
             wgs84(2 * kDegStep + oneMeterDeg, 0.0)});
        QVERIFY(result.has_value());
        QCOMPARE(result->size(), std::size_t{2}); // 仅出发 + 到达
    }

    // 确定性：同输入同输出（index/kind/距离逐条一致）。
    void deterministic() {
        const auto a = GuidanceGenerator::generate(cornerPolyline(70.0));
        const auto b = GuidanceGenerator::generate(cornerPolyline(70.0));
        QVERIFY(a.has_value() && b.has_value());
        QCOMPARE(a->size(), b->size());
        for (std::size_t i = 0; i < a->size(); ++i) {
            QCOMPARE((*a)[i].kind, (*b)[i].kind);
            QCOMPARE((*a)[i].text, (*b)[i].text);
            QCOMPARE((*a)[i].distanceToManeuverM, (*b)[i].distanceToManeuverM);
            QCOMPARE((*a)[i].index, (*b)[i].index);
        }
    }

    // 非法输入拒绝：空折线 / 单点 / 非 WGS84 / 坐标越界。
    void invalidInputs() {
        QVERIFY(!GuidanceGenerator::generate({}).has_value());
        QVERIFY(!GuidanceGenerator::generate({wgs84(0.0, 0.0)}).has_value());
        const GeoCoordinate gcj{CoordinateSystem::GCJ02, 0.0, 0.0, {}};
        QVERIFY(!GuidanceGenerator::generate({gcj, wgs84(0.0, 0.0)}).has_value());
        QVERIFY(!GuidanceGenerator::generate({wgs84(91.0, 0.0), wgs84(0.0, 0.0)}).has_value());
        QVERIFY(!GuidanceGenerator::generate({wgs84(0.0, 181.0), wgs84(0.0, 0.0)}).has_value());
    }

    // 装饰器一次性注入（2026-12-02 修复）：折线在首次规划回流消费后失效——
    // 第二次请求（对应偏航重算/新路线）不再按旧折线注入（返回内层原结果）。
    void decoratorPolylineIsOneShot() {
        GuidanceRoutePlanner planner(new StubRoutePlanner());
        std::vector<RoutePlanResult> results;
        QObject::connect(&planner, &RoutePlanner::routeReady,
                         [&results](const RoutePlanResult& r) { results.push_back(r); });

        // L 形折线（北 111 m → 东 111 m）：注入后 instructions = 出发/右转/到达。
        planner.setPolyline(
            {wgs84(0.0, 0.0), wgs84(kDegStep, 0.0), wgs84(kDegStep, kDegStep)});
        planner.requestRoute(makeRequest());
        QVERIFY(waitFor([&] { return results.size() == 1; }));
        QCOMPARE(results[0].instructions.size(), std::size_t{3});
        QCOMPARE(results[0].instructions[1].kind, GuidanceKind::TurnRight);

        // 同一装饰器再请求（无新折线）：透传内层 stub 占位，不再注入旧折线。
        planner.requestRoute(makeRequest());
        QVERIFY(waitFor([&] { return results.size() == 2; }));
        QCOMPARE(results[1].instructions.size(), std::size_t{2});
        QCOMPARE(results[1].instructions[0].kind, GuidanceKind::Depart);
        QCOMPARE(results[1].instructions[1].kind, GuidanceKind::ArriveDestination);
    }

    // 会话全链路：折线重载 → 规划回流一次性注入真实引导（出发/右转/到达，替换
    // stub 占位）→ 沿程推进 guidanceUpdated。新增验证（2026-12-03 再修）：信号
    // 与快照一致——拐点前发"右转"且距离为正（相对距离），走过拐点后发"到达"。
    void sessionPolylineDrivesGuidance() {
        NavigationSession session;
        std::vector<GuidanceInstruction> guidanceLog;
        QObject::connect(&session, &NavigationSession::guidanceUpdated,
                         [&guidanceLog](const GuidanceInstruction& ins) {
                             guidanceLog.push_back(ins);
                         });
        // 脚本化匹配：沿线（偏离 0.5 m）、沿程按帧推进（回放步长 15 m）。
        QObject::connect(&session, &NavigationSession::mapMatchRequested,
                         [&session](const MapMatchRequest& m) {
                             MapMatchResult r;
                             r.requestId = m.requestId;
                             r.locationSeq = m.locationSeq;
                             r.distanceToRouteM = 0.5;
                             r.alongRouteDistanceM = static_cast<double>(m.locationSeq) * 15.0;
                             session.mapMatchReady(r);
                         });

        session.mockSource()->setStepIntervalMs(50);
        // L 形折线（赤道）：北 111 m（机动点=右转）→ 东 111 m（终点，总 222 m）。
        const auto requestId = session.startSimulated(
            makeRequest(), {wgs84(0.0, 0.0), wgs84(kDegStep, 0.0), wgs84(kDegStep, kDegStep)});
        QVERIFY(requestId != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));

        // 第一条是"出发"（导航开始播报）。
        QVERIFY(waitFor([&] { return !guidanceLog.empty(); }));
        QCOMPARE(guidanceLog.front().kind, GuidanceKind::Depart);

        // 拐点前发出"右转"，距离为正（相对拐点的实时距离，而非从起点算）。
        QVERIFY(waitFor([&] {
            return guidanceLog.size() >= 2 && guidanceLog.back().kind == GuidanceKind::TurnRight;
        }));
        QVERIFY(guidanceLog.back().distanceToManeuverM > 0.0); // 相对距离为正
        QVERIFY(guidanceLog.back().distanceToManeuverM < 120.0); // 未到拐点（< 111 m 附近）

        // 快照与信号一致：拐点前快照动作点也是"右转"。
        QCOMPARE(session.snapshot().guidance->kind, GuidanceKind::TurnRight);

        // 走过拐点后（沿程越过 111 m），发出"到达"。
        QVERIFY(waitFor([&] {
            return guidanceLog.back().kind == GuidanceKind::ArriveDestination;
        }));
        QVERIFY(guidanceLog.back().distanceToManeuverM >= 0.0);
        session.stop();
    }

    // 折线重载的非法输入拒绝：单点折线返回 0（不静默开程）。
    void sessionRejectsInvalidPolyline() {
        NavigationSession session;
        QCOMPARE(session.startSimulated(makeRequest(), {wgs84(0.0, 0.0)}), 0ULL);
    }
};

#include "GuidanceGeneratorTests.moc"

QTEST_MAIN(GuidanceGeneratorTests)
