// 1 号：导航语音引导（DEC-20261202-1-guidance-maneuver-01 方案 B）——机动点识别、道路名与限速、播报调度。
#include "GuidanceScenarios.h"
#include "app/NavigationRuntime.h"
#include "app/NavigationWorkflow.h"
#include "app/guidance/GuidanceAnnouncer.h"
#include "app/guidance/RouteGuidance.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <random>

using namespace p1;
using namespace p1::app::guidance;
using K = contracts::GuidanceKind;

namespace {

struct Built {
    std::shared_ptr<const app::RoadNetwork> network;
    QVector<QPointF> route;
};

Built build(const QByteArray& osm, QPointF from, QPointF to, QTemporaryDir& dir) {
    Built b;
    const auto file = dir.filePath("roads.osm");
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly) || f.write(osm) != osm.size()) return b;
    f.close();
    const auto entry = data::OsmImportParser(dir.filePath("cache")).parse(file, {}, {}, {});
    if (!entry.ok) return b;
    b.network = app::NavigationWorkflow::buildNetwork(
        data::ImportedDataset(entry.cachePath).roads({30.49, 114.29, 30.52, 114.32, true}));
    using algorithms::roadmodel::Profile;
    const auto a = b.network->model->snap({from.y(), from.x()}, Profile::Driving, true, 500);
    const auto z = b.network->model->snap({to.y(), to.x()}, Profile::Driving, false, 500);
    if (!a || !z) return b;
    const auto path = b.network->model->route(*a, *z, Profile::Driving);
    if (path.status == algorithms::RouteStatus::Success) b.route = app::geographicRoute(*b.network, path.geometry);
    return b;
}

QStringList texts(const QVector<Announcement>& items) {
    QStringList out;
    for (const auto& a : items) out << a.text;
    return out;
}

} // namespace

class GuidanceTests : public QObject {
    Q_OBJECT
private slots:
    // Labelled scenarios: every expected maneuver (±30 m, exact kind) and nothing else.
    void scenariosMatchExpectedManeuvers() {
        for (const auto& s : test::guidanceScenarios()) {
            QTemporaryDir dir;
            const auto b = build(s.osm, s.start, s.end, dir);
            QVERIFY2(b.route.size() >= 2, qPrintable(s.name));
            const auto g = buildRouteGuidance(b.network.get(), b.route, app::RouteMode::Driving);
            QString got;
            for (const auto& m : g.maneuvers) got += QString("%1@%2 ").arg(maneuverAction(m.kind)).arg(m.atM, 0, 'f', 0);
            QVERIFY2(g.maneuvers.size() == s.expected.size(), qPrintable(s.name + ": " + got));
            for (int i = 0; i < s.expected.size(); ++i) {
                QVERIFY2(std::abs(g.maneuvers[i].atM - s.expected[i].atM) <= 30.0, qPrintable(s.name + ": " + got));
                QVERIFY2(g.maneuvers[i].kind == s.expected[i].kind, qPrintable(s.name + ": " + got));
            }
            QCOMPARE(g.annotatedSegments, g.segments);  // every segment mapped to a road
        }
    }

    // Road entered after a turn, and maxspeed spans (untagged roads give no span).
    void roadNamesAndSpeedLimits() {
        test::OsmBuilder o;
        const int a = o.node(0, 0), j = o.node(400, 0), e = o.node(700, 0);
        const int n1 = o.node(400, 300), n2 = o.node(400, 600), s = o.node(400, -100);
        o.way({a, j, e}, "甲路", false, "primary", "60");
        o.way({s, j, n1}, "乙路", false, "secondary", "40 km/h");
        o.way({n1, n2}, "丙路");
        QTemporaryDir dir;
        const auto b = build(o.xml(), test::OsmBuilder::geo(0, 0), test::OsmBuilder::geo(400, 600), dir);
        QVERIFY(b.route.size() >= 2);
        const auto g = buildRouteGuidance(b.network.get(), b.route, app::RouteMode::Driving);
        QCOMPARE(g.maneuvers.size(), 1);
        QCOMPARE(g.maneuvers[0].kind, K::TurnLeft);
        QCOMPARE(g.maneuvers[0].roadName, QStringLiteral("乙路"));
        QVERIFY(std::abs(g.totalM - 1000.0) < 3.0);
        QCOMPARE(g.speedLimits.size(), 2);
        QCOMPARE(g.speedLimits[0].kmh, 60);
        QVERIFY(std::abs(g.speedLimits[0].toM - 400.0) < 2.0);
        QCOMPARE(g.speedLimits[1].kmh, 40);
        QVERIFY(std::abs(g.speedLimits[1].fromM - 400.0) < 2.0);
        QVERIFY(std::abs(g.speedLimits[1].toM - 700.0) < 2.0);  // 丙路 is untagged
        QCOMPARE(g.speedLimits[1].roadName, QStringLiteral("乙路"));
        // Without a network: geometry only, no roads, no maneuvers.
        const auto bare = buildRouteGuidance(nullptr, b.route, app::RouteMode::Driving);
        QVERIFY(bare.maneuvers.isEmpty() && bare.speedLimits.isEmpty());
        QVERIFY(std::abs(bare.totalM - g.totalM) < 1e-6);
        QVERIFY(buildRouteGuidance(b.network.get(), {b.route.front()}, app::RouteMode::Driving).maneuvers.isEmpty());
    }

    void phrases() {
        QCOMPARE(GuidanceAnnouncer::lengthPhrase(487), QStringLiteral("500米"));
        QCOMPARE(GuidanceAnnouncer::lengthPhrase(143), QStringLiteral("140米"));
        QCOMPARE(GuidanceAnnouncer::lengthPhrase(3), QStringLiteral("10米"));
        QCOMPARE(GuidanceAnnouncer::lengthPhrase(1000), QStringLiteral("1公里"));
        QCOMPARE(GuidanceAnnouncer::lengthPhrase(2340), QStringLiteral("2.3公里"));
        QCOMPARE(GuidanceAnnouncer::aheadPhrase(480), QStringLiteral("前方500米"));  // 50 m steps above 200 m
        QCOMPARE(GuidanceAnnouncer::aheadPhrase(160), QStringLiteral("前方160米"));
        QCOMPARE(classifyTurn(10), K::ContinueStraight);
        QCOMPARE(classifyTurn(-30), K::SlightLeft);
        QCOMPARE(classifyTurn(90), K::TurnRight);
        QCOMPARE(classifyTurn(-140), K::SharpLeft);
        QCOMPARE(classifyTurn(175), K::UTurn);
    }

    // Before/after turns, then-chaining, speed limits (driving only), approach and arrival.
    void announcerSequence() {
        RouteGuidance plan;
        plan.totalM = 1500;
        plan.maneuvers = {{800, K::TurnLeft, -90, QStringLiteral("乙路"), 10}, {860, K::TurnRight, 90, QStringLiteral("丙路"), 12}};
        plan.speedLimits = {{0, 700, 60, QStringLiteral("甲路")}, {900, 1500, 40, QStringLiteral("丙路")}};
        GuidanceAnnouncer announcer;
        announcer.reset(plan, true);
        QStringList said;
        QVector<bool> urgent;
        for (double along = 0; along <= 1500; along += 10) {
            for (const auto& a : announcer.update(along)) { said << a.text; urgent << a.urgent; }
        }
        for (const auto& a : announcer.arrived()) { said << a.text; urgent << a.urgent; }
        QCOMPARE(announcer.arrived().size(), 0);  // once
        const QStringList expected{
            QStringLiteral("开始导航，全程1.5公里，沿当前道路行驶800米后左转"),
            QStringLiteral("当前道路限速60公里"),
            QStringLiteral("前方500米左转，进入乙路，随后右转"),
            QStringLiteral("前方200米左转，进入乙路，随后右转"),
            QStringLiteral("前方路口左转，进入乙路，随后右转"),
            QStringLiteral("前方路段限速40公里"),  // 150 m before the 40 km/h span (900 m)
            QStringLiteral("前方路口右转，进入丙路"),
            QStringLiteral("沿丙路行驶600米后到达目的地"),
            QStringLiteral("即将到达目的地"),
            QStringLiteral("您已到达目的地，本次导航结束")};
        QCOMPARE(said, expected);
        QCOMPARE(urgent, (QVector<bool>{false, false, false, false, true, false, true, false, false, true}));

        // General mode: no speed-limit prompts; a reroute starts with its own sentence.
        GuidanceAnnouncer general;
        general.reset(plan, false, true);
        const auto first = texts(general.update(0));
        QCOMPARE(first, QStringList{QStringLiteral("已为您重新规划路线，全程1.5公里，沿当前道路行驶800米后左转")});
        QStringList rest;
        for (double along = 10; along <= 1500; along += 10) rest += texts(general.update(along));
        for (const auto& t : rest) QVERIFY2(!t.contains(QStringLiteral("限速")), qPrintable(t));
    }

    // The same limit resuming after a short untagged piece is not announced again;
    // after a long gap, or with a different value, it is.
    void speedLimitNotRepeated() {
        RouteGuidance plan;
        plan.totalM = 3000;
        plan.speedLimits = {{0, 600, 50, {}}, {640, 1200, 50, {}}, {1700, 2200, 50, {}}, {2200, 3000, 70, {}}};
        GuidanceAnnouncer announcer;
        announcer.reset(plan, true);
        QStringList limits;
        for (double along = 0; along <= 3000; along += 10)
            for (const auto& t : texts(announcer.update(along)))
                if (t.contains(QStringLiteral("限速"))) limits << t;
        QCOMPARE(limits, (QStringList{QStringLiteral("当前道路限速50公里"), QStringLiteral("前方路段限速50公里"),
                                      QStringLiteral("前方路段限速70公里")}));
    }

    // Starting close to a turn: the nearest tier only, no “沿…行驶” sentence.
    void announcerStartNearTurn() {
        RouteGuidance plan;
        plan.totalM = 400;
        plan.maneuvers = {{150, K::SlightRight, 30, {}, 3}};
        GuidanceAnnouncer announcer;
        announcer.reset(plan, false);
        QCOMPARE(texts(announcer.update(0)),
                 (QStringList{QStringLiteral("开始导航，全程400米"), QStringLiteral("前方150米稍向右转")}));
        QVERIFY(announcer.update(20).isEmpty());  // still in the same tier
        const auto card = announcer.instruction(20);
        QCOMPARE(card.kind, K::SlightRight);
        QVERIFY(std::abs(card.distanceToManeuverM - 130) < 1e-9);
        QCOMPARE(card.text, QStringLiteral("前方130米稍向右转"));
        QCOMPARE(announcer.instruction(380).text, QStringLiteral("即将到达目的地"));
    }

    // Opt-in timing on real imports (same seed/selection as the trial in DEC-20261202-1-guidance-maneuver-01):
    // P1_GUIDANCE_REAL="wuhan.sqlite;30.593;114.305|singapore.sqlite;1.300;103.845"
    void realRoutesTiming() {
        const auto spec = qEnvironmentVariable("P1_GUIDANCE_REAL");
        if (spec.isEmpty()) QSKIP("Set P1_GUIDANCE_REAL to time guidance on real imports");
        for (const auto& item : spec.split('|')) {
            const auto parts = item.split(';');
            QCOMPARE(parts.size(), 3);
            const double lat = parts[1].toDouble(), lon = parts[2].toDouble();
            const double dLat = 3000.0 / 111320.0, dLon = dLat / std::cos(lat * M_PI / 180.0);
            auto roads = data::ImportedDataset(parts[0]).roads({lat - dLat, lon - dLon, lat + dLat, lon + dLon, true});
            auto network = app::NavigationWorkflow::buildNetwork(roads);
            std::mt19937_64 random(20261202);
            std::uniform_int_distribution<quint32> pick(0, roads->nodeCount() - 1);
            QVector<double> ms;
            double km = 0, maneuvers = 0, cold = -1;
            int attempts = 0;
            using algorithms::roadmodel::Profile;
            while (ms.size() < 100 && attempts++ < 4000) {
                const auto& a = roads->nodeAt(pick(random));
                const auto& b = roads->nodeAt(pick(random));
                const double straight = std::hypot((a.lat - b.lat) * 111320.0, (a.lon - b.lon) * 111320.0 * std::cos(lat * M_PI / 180.0));
                if (straight < 1000.0 || straight > 4000.0) continue;
                const auto from = network->model->snap({a.lat, a.lon}, Profile::Driving, true, 500);
                const auto to = network->model->snap({b.lat, b.lon}, Profile::Driving, false, 500);
                if (!from || !to || *from == *to) continue;
                const auto path = network->model->route(*from, *to, Profile::Driving);
                if (path.status != algorithms::RouteStatus::Success) continue;
                const auto route = app::geographicRoute(*network, path.geometry);
                if (route.size() < 2) continue;
                QElapsedTimer t;
                if (cold < 0) { t.start(); buildRouteGuidance(network.get(), route, app::RouteMode::Driving); cold = t.nsecsElapsed() / 1e6; }
                buildRouteGuidance(network.get(), route, app::RouteMode::Driving);  // warm-up
                t.start();
                const auto g = buildRouteGuidance(network.get(), route, app::RouteMode::Driving);
                ms << t.nsecsElapsed() / 1e6;
                km += g.totalM / 1000.0;
                maneuvers += g.maneuvers.size();
            }
            QCOMPARE(ms.size(), 100);
            auto sorted = ms;
            std::sort(sorted.begin(), sorted.end());
            auto at = [&](double p) { const double r = p * (sorted.size() - 1); const int lo = int(r), hi = std::min(lo + 1, int(sorted.size()) - 1);
                                      return sorted[lo] + (sorted[hi] - sorted[lo]) * (r - lo); };
            qInfo().noquote() << QFileInfo(parts[0]).fileName() << "routes" << ms.size() << "km" << km << "maneuvers/km"
                              << maneuvers / km << "ms median" << at(.5) << "p95" << at(.95) << "cold-first" << cold;
        }
    }
};

QTEST_GUILESS_MAIN(GuidanceTests)
#include "GuidanceTests.moc"
