#include "app/NavigationWorkflow.h"
#include "app/location/CurrentLocation.h"
#include "app/NavigationRuntime.h"
#include "algorithms/qt/FmmMapMatcher.h"
#include "data/import/OsmImportParser.h"
#include "navigation/MockLocationSource.h"
#include "ui/map/SimulatedDrive.h"
#include <QElapsedTimer>
#include <QDateTime>
#include <QSemaphore>
#include <QThread>

#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <limits>

using namespace p1;
using algorithms::FmmStatus;

namespace {
constexpr double routeLat = 30.593;
constexpr double parallelLat = 30.597;
constexpr double isolatedLat = 30.601;
constexpr qint64 epoch = 1767225600000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

template<class Predicate>
bool await(Predicate predicate, int timeout = 6000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout) QTest::qWait(10);
    return predicate();
}

QByteArray osmFixture() {
    QByteArray xml("<osm version='0.6'>");
    auto addRow = [&](int first, double latitude) {
        for (int i = 0; i < 7; ++i)
            xml += QString("<node id='%1' lat='%2' lon='%3'/>")
                .arg(first + i).arg(latitude,0,'f',7).arg(114.300 + i*0.001,0,'f',7).toUtf8();
    };
    auto addWay = [&](int id, std::initializer_list<int> refs, const char* highway, bool oneWay = false) {
        xml += "<way id='" + QByteArray::number(id) + "'>";
        for (const int ref : refs) xml += "<nd ref='" + QByteArray::number(ref) + "'/>";
        xml += "<tag k='highway' v='" + QByteArray(highway) + "'/>";
        if (oneWay) xml += "<tag k='oneway' v='yes'/>";
        xml += "</way>";
    };
    addRow(1, routeLat);
    addRow(11, parallelLat);
    addRow(21, isolatedLat);
    addRow(31, routeLat - 0.0001);
    addWay(100, {1,2,3,4,5,6,7}, "residential");
    addWay(101, {11,12,13,14,15,16,17}, "residential", true);
    addWay(102, {21,22,23,24,25,26,27}, "residential");
    addWay(103, {4,14}, "residential");
    addWay(104, {7,17}, "residential");
    addWay(105, {31,32,33,34,35,36,37}, "footway");
    return xml + "</osm>";
}


constexpr double corridorLon(double metres) { return 114.300 + metres * 0.00001044; }

QByteArray orderedCorridor(int step, int finish, bool bidirectional = false) {
    QByteArray xml("<osm version='0.6'>");
    for (auto [first, lat] : {std::pair{1, routeLat}, std::pair{101, parallelLat}}) {
        for (int x = 0; x <= finish; x += step)
            xml += QString("<node id='%1' lat='%2' lon='%3'/>").arg(first + x / step)
                .arg(lat, 0, 'f', 7).arg(corridorLon(x), 0, 'f', 9).toUtf8();
    }
    auto way = [&](int id, const QByteArray& refs, bool oneway = true) {
        xml += "<way id='" + QByteArray::number(id) + "'>" + refs +
               "<tag k='highway' v='residential'/>";
        if (oneway) xml += "<tag k='oneway' v='yes'/>";
        xml += "</way>";
    };
    const auto ref = [](int id) { return "<nd ref='" + QByteArray::number(id) + "'/>"; };
    for (int first : {1, 101}) {
        QByteArray refs;
        for (int i = 0; i <= finish / step; ++i) refs += ref(first + i);
        way(first + 1000, refs, first == 1 || !bidirectional);
    }
    way(2000, ref(101 + finish / step) + ref(1 + finish / step));
    return xml + "</osm>";
}


contracts::PositionSample sample(quint64 seq, int second, double lat, double lon, quint64 session = 1) {
    contracts::PositionSample fix;
    fix.coordinate = {contracts::CoordinateSystem::WGS84, lat, lon, {}};
    fix.seq = seq;
    fix.timestampMs = epoch + qint64(second)*1000;
    fix.sessionId = session;
    fix.dataVersion = "phase3-synthetic";
    return fix;
}

QByteArray shellQuote(const QString& path) {
    QByteArray result = path.toUtf8();
    result.replace("'", "'\\''");
    return "'" + result + "'";
}

struct Scenario {
    QTemporaryDir dir;
    app::NavigationWorkflow flow;
    app::LiveNavigationOptions options;
    quint64 seq{};

    Scenario() {
        options.fmmExecutable = qEnvironmentVariable("P1_FMM_EXECUTABLE");
        options.ubodtExecutable = qEnvironmentVariable("P1_UBODT_EXECUTABLE");
        options.fixGapMs = 5000;
    }

    bool load(const QByteArray& fixture = osmFixture(), double destinationLon = 114.306) {
        const auto path = dir.filePath("roads.osm");
        if (!writeFile(path, fixture)) return false;
        const auto entry = data::OsmImportParser(dir.filePath("cache")).parse(path, {}, {}, {});
        if (!entry.ok) return false;
        QSignalSpy done(&flow, &app::NavigationWorkflow::completed);
        flow.load(entry, 30.596, 114.303, 1.5);
        if (!await([&]{ return done.count() == 1; }) || !done.last()[1].toBool()) return false;
        flow.setRouteMode(app::RouteMode::Driving);
        flow.plan({114.300, routeLat}, {destinationLon, routeLat});
        return await([&]{ return done.count() == 2; }) && done.last()[1].toBool();
    }

    bool start(contracts::LocationSource* input = nullptr) {
        if (!flow.startNavigation(input, options)) return false;
        return await([&] { return flow.liveNavigation().matchStatus == FmmStatus::WaitingForPoints &&
            !flow.liveNavigation().preparing; });
    }

    void push(int second, double lat, double lon, quint64 session = 1) {
        flow.locationUpdated(sample(seq++, second, lat, lon, session));
    }

    bool match(int second, double lat, double lon) {
        const auto sent = seq;
        push(second, lat, lon);
        return await([&] {
            const auto& value = flow.liveNavigation();
            return value.match && value.match->locationSeq == sent;
        });
    }

    bool waiting() {
        return await([&] { return flow.navigationTaskCount() == 0 &&
            flow.liveNavigation().matchStatus == FmmStatus::WaitingForPoints; });
    }
};



// Stand-in for the GeoClue2 source (real D-Bus service and authorisation are not
// available in tests): same contract, statuses and fixes driven by the test.
class ManualLocationSource final : public contracts::LocationSource {
    Q_OBJECT
public:
    using contracts::LocationSource::LocationSource;
    void start() override { ++session_; seq_ = 0; set(contracts::LocationStatus::Starting); }
    void stop() override { set(contracts::LocationStatus::Stopped); }
    contracts::LocationStatus status() const override { return status_; }
    contracts::SourceKind kind() const override { return contracts::SourceKind::Real; }
    std::uint64_t sessionId() const override { return session_; }
    void set(contracts::LocationStatus status) { if (status_ != status) { status_ = status; emit statusChanged(status); } }
    void deny() {
        set(contracts::LocationStatus::PermissionDenied);
        contracts::LocationError error;
        error.code = contracts::LocationErrorCode::PermissionDenied;
        error.message = QStringLiteral("GeoClue2 Start 被拒：AccessDenied");
        error.sessionId = session_;
        emit errorOccurred(error);
    }
    void fix(int second, double lat, double lon, double accuracy = 5.0) {
        auto value = sample(++seq_, second, lat, lon, session_);
        value.horizontalAccuracyM = accuracy;
        value.speedMps = 10.0;
        value.source = contracts::SourceKind::Real;
        set(contracts::LocationStatus::Active);
        emit positionUpdated(value);
    }
private:
    contracts::LocationStatus status_ = contracts::LocationStatus::Idle;
    std::uint64_t session_ = 0, seq_ = 0;
};

QList<QByteArray> readLines(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed().split('\n') : QList<QByteArray>{};
}

bool recordNetworks(Scenario& s, const QString& marker) {
    const auto wrapper = s.dir.filePath("fmm-record-path");
    if (!writeFile(wrapper, "#!/bin/sh\nprev=\nfor arg do\n"
        "  if [ \"$prev\" = --network ]; then printf '%s\\n' \"$arg\" >> " + shellQuote(marker) +
        "; break; fi\n  prev=$arg\ndone\nexec " + shellQuote(s.options.fmmExecutable) + " \"$@\"\n") ||
        !QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner)) return false;
    s.options.fmmExecutable = wrapper;
    return true;
}


void showMeasurements(const app::NavigationWorkflow& flow, int ticks) {
    const auto& live = flow.liveNavigation();
    qInfo().noquote() << "phase3 fixture"
                      << "export_ms" << live.exportMs << "ubodt_generate_ms" << live.ubodtMs
                      << "ubodt_load_ms" << (live.ubodtLoadMs ? QString::number(*live.ubodtLoadMs) : QString("unavailable"))
                      << "fmm_window_ms" << live.matchMs << "astar_ms" << live.planMs
                      << "cancel_ms" << live.cancellationMs << "ui_heartbeat_ticks" << ticks
                      << flow.runtimeStatus();
}
}

class LiveNavigationTests : public QObject {
    Q_OBJECT
private slots:

    void gapAndStaleRegression() {
        Scenario s;
        QVERIFY(s.load());
        const auto marker = s.dir.filePath("fmm-starts");
        const auto wrapper = s.dir.filePath("fmm-gate");
        QVERIFY(writeFile(wrapper, "#!/bin/sh\nprintf 'start\\n' >> " + shellQuote(marker) +
            "\nsleep .35\nexec " + shellQuote(s.options.fmmExecutable) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.fmmExecutable = wrapper;
        QVERIFY(s.start());
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QList<quint64> published;
        connect(&s.flow, &app::NavigationWorkflow::navigationMatchUpdated, &s.flow, [&] {
            if (s.flow.liveNavigation().match) published.append(s.flow.liveNavigation().match->locationSeq);
        });
        s.seq = 9;
        s.push(0, parallelLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY(s.match(1, parallelLat, 114.301));
        auto starts = [&] {
            QFile f(marker);
            return f.open(QIODevice::ReadOnly) ? f.readAll().count('\n') : 0;
        };
        s.push(2, parallelLat, 114.3013); // 11
        QVERIFY(await([&] { return starts() == 2; }));
        s.push(3, routeLat, 114.3016); // 12 is overwritten
        s.push(4, parallelLat, 114.3019); // 13
        QVERIFY(await([&] { return starts() == 3; }));
        s.push(5, routeLat, 114.3022); // 14 is unconfirmed while 13 returns
        QVERIFY(await([&] { return s.flow.navigationTaskCount() == 0; }));
        qInfo() << "published" << published << "requests" << requests.count();
        if (!requests.isEmpty()) {
            const auto request = qvariant_cast<contracts::RerouteRequest>(requests[0][0]);
            qInfo() << "unconfirmed reroute source" << request.locationSeq.value_or(0)
                    << request.currentPosition.latitudeDeg;
        }
        QVERIFY(!published.contains(11) && !published.contains(12) && !published.contains(13));
        QCOMPARE(requests.count(),0);
    }

    void missingDbfRegression() {
        Scenario s;
        QVERIFY(s.load());
        const auto marker = s.dir.filePath("used-networks");
        const auto wrapper = s.dir.filePath("fmm-paths");
        QVERIFY(writeFile(wrapper, "#!/bin/sh\nprev=\nfor arg do\n"
            "  if [ \"$prev\" = --network ]; then printf '%s\\n' \"$arg\" >> " + shellQuote(marker) +
            "; break; fi\n  prev=$arg\ndone\nexec " + shellQuote(s.options.fmmExecutable) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.fmmExecutable = wrapper;
        QVERIFY(s.start());
        s.push(1, routeLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY(s.match(2, routeLat, 114.301));
        auto starts = [&] {
            QFile f(marker);
            return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().split('\n') : QList<QByteArray>{};
        };
        const auto original = starts().value(0);
        QVERIFY(original.endsWith(".shp"));
        QVERIFY(QFile::remove(QString::fromUtf8(original.chopped(4) + ".dbf")));
        s.push(3, routeLat, 114.3015);
        QVERIFY(await([&]{return s.flow.navigationTaskCount() == 0;}));
        QTest::qWait(1100);
        s.push(4, routeLat, 114.302);
        QVERIFY(await([&]{return s.flow.navigationTaskCount() == 0;}));
        const bool recovered = s.match(5, routeLat, 114.3025);
        qInfo() << "FMM networks" << starts() << "preparations" << s.flow.liveNavigation().preparationCount;
        QVERIFY(recovered);
        QCOMPARE(starts().count(original), 1);
        QCOMPARE(s.flow.liveNavigation().preparationCount, std::size_t(2));
    }


    void movingCandidate_data() {
        QTest::addColumn<int>("step");
        QTest::newRow("100m-edge-stopped-at-40m") << 100;
        QTest::newRow("10m-edges-moving-10m-per-second") << 10;
    }

    void movingCandidate() {
        QFETCH(int, step);
        Scenario s;
        constexpr int finish = 200;
        QVERIFY2(s.load(orderedCorridor(step, finish), corridorLon(finish)), qPrintable(s.flow.status()));
        s.options.windowSize = 3;
        s.options.rerouteResultReady = [] { QThread::msleep(1300); };
        QVERIFY(s.start());
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        const auto originalDestination = s.flow.state().route.last();
        QElapsedTimer clock;
        clock.start();
        s.push(-1, parallelLat, corridorLon(step == 100 ? 40 : 1));
        QVERIFY(s.waiting());
        const auto at = [&](int second) { return step == 100 ? 40 : 2 + 10 * second; };
        for (int second = 0; second <= 4; ++second) {
            QVERIFY(await([&] { return clock.elapsed() >= 1000 * second; }));
            const auto seq = s.seq;
            s.push(second, parallelLat, corridorLon(at(second)));
            QVERIFY2(await([&] {
                const auto& current = s.flow.liveNavigation().match;
                return (current && current->locationSeq == seq) || (second == 4 && !results.isEmpty());
            }), qPrintable(s.flow.status()));
            if (second == 3) {
                QCOMPARE(requests.count(), 1);
                QVERIFY(s.flow.liveNavigation().rerouting);
                QVERIFY(results.isEmpty());
                const auto request = qvariant_cast<contracts::RerouteRequest>(requests[0][0]);
                QCOMPARE(request.locationSeq.value_or(0), seq);
                QVERIFY(std::abs(request.currentPosition.longitudeDeg - corridorLon(at(3))) < 1e-7);
                QVERIFY(request.issuedAtMs != sample(seq, 3, parallelLat, corridorLon(at(3))).timestampMs);
            }
        }
        QVERIFY2(await([&] { return results.count() == 1; }), qPrintable(s.flow.status()));
        const auto result = qvariant_cast<contracts::RoutePlanResult>(results[0][0]);
        QVERIFY2(result.route, qPrintable(results[0][1].toString()));
        QCOMPARE(requests.count(), 1);
        QCOMPARE(s.flow.liveNavigation().routeRevision, std::uint64_t(2));
        QVERIFY(!s.flow.liveNavigation().rerouting);
        const auto route = s.flow.state().route;
        QVERIFY(std::abs(route.first().x() - corridorLon(at(4))) < 1e-7);
        QVERIFY(std::abs(route[1].x() - corridorLon(step == 100 ? 100 : 50)) < 1e-7);
        QCOMPARE(route.last(), originalDestination);
        const double expected = data::osmxDistanceMeters(parallelLat, corridorLon(at(4)), parallelLat, corridorLon(finish)) +
            data::osmxDistanceMeters(parallelLat, corridorLon(finish), routeLat, corridorLon(finish));
        QVERIFY(std::abs(result.route->totalDistanceM - expected) < 0.2);
        qInfo() << "entry" << at(4) << "next node" << route[1] << "remaining m" << result.route->totalDistanceM
                << "elapsed ms" << clock.elapsed() << "requests" << requests.count();
    }

    void cancelledRerouteRetainsPhysicalSlot() {
        Scenario s;
        QVERIFY(s.load(orderedCorridor(10, 200), corridorLon(200)));
        const auto original = s.flow.state().route;
        // Keep off-route observations out of the confirmation window.
        s.options.windowSize = 2;
        const auto ready = std::make_shared<QSemaphore>();
        const auto allow = std::make_shared<QSemaphore>();
        s.options.rerouteResultReady = [ready, allow] {
            ready->release();
            allow->tryAcquire(1, 9000);
        };
        QVERIFY(s.start());
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        s.push(-1, parallelLat, corridorLon(1));
        QVERIFY(s.waiting());
        for (int time = 0; time < 4; ++time) QVERIFY(s.match(time, parallelLat, corridorLon(32)));
        QCOMPARE(requests.count(),1);
        QVERIFY(await([&] { return ready->available() == 1; }));
        s.flow.pauseNavigation();
        QVERIFY(!s.flow.liveNavigation().rerouting);
        QVERIFY(s.flow.navigationTaskCount() >= 1);
        allow->release();
        QVERIFY(await([&] { return s.flow.navigationTaskCount() == 0; }));
        QCOMPARE(results.count(), 0);
        QCOMPARE(s.flow.state().route, original);
        s.flow.stopNavigation();
        QVERIFY(s.start());
        QCOMPARE(s.flow.liveNavigation().routeRevision,std::uint64_t(1));
    }

    void sixSecondIntegrity_data() {
        QTest::addColumn<bool>("corrupt");
        QTest::newRow("healthy") << false;
        QTest::newRow("same-size-same-mtime-dbf-change") << true;
    }

    void sixSecondIntegrity() {
        QFETCH(bool, corrupt);
        Scenario s;
        QVERIFY(s.load());
        const auto marker = s.dir.filePath("fmm-networks");
        QVERIFY(recordNetworks(s, marker));
        const auto calls = std::make_shared<std::atomic<int>>(0);
        s.options.resourceAuditIntervalMs = 350;
        s.options.resourceAuditStarted = [calls] {
            if (++*calls == 1) QThread::msleep(6000);
        };
        QVERIFY(s.start());
        const auto generation = s.flow.liveNavigation().resourceGeneration;
        const auto route = s.flow.state().route;
        s.push(1, routeLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY(s.match(2, routeLat, 114.301));
        const auto original = readLines(marker).value(0);
        QVERIFY(original.endsWith(".shp"));
        if (corrupt) {
            const auto dbfPath = QString::fromUtf8(original.chopped(4) + ".dbf");
            QFile dbf(dbfPath);
            QVERIFY(dbf.open(QIODevice::ReadWrite));
            const auto timestamp = dbf.fileTime(QFileDevice::FileModificationTime);
            auto bytes = dbf.readAll();
            QVERIFY(bytes.size() > 203);
            const auto first = bytes.mid(130, 12), second = bytes.mid(167, 12);
            QVERIFY(first != second);
            bytes.replace(130, 12, second);
            bytes.replace(167, 12, first);
            QVERIFY(dbf.seek(0));
            QCOMPARE(dbf.write(bytes), bytes.size());
            QVERIFY(dbf.flush());
            QVERIFY(dbf.setFileTime(timestamp, QFileDevice::FileModificationTime));
            dbf.close();
            QCOMPARE(QFileInfo(dbfPath).lastModified(), timestamp);
            QCOMPARE(QFileInfo(dbfPath).size(), qint64(bytes.size()));
        }
        QTest::qWait(400);
        s.push(3, routeLat, 114.3015);
        QVERIFY(await([&] { return calls->load() == 1; }));
        // Keep feeding at 1 Hz with the usual GPS gap policy. An old window can
        // discover damage to the current resource without publishing its fix.
        for (int second = 4; second <= 8; ++second) {
            QTest::qWait(1000);
            s.push(second, routeLat, 114.3015 + (second - 3) * 0.0002);
        }
        const auto newest = s.seq - 1;
        if (corrupt) {
            QVERIFY2(await([&] { return s.flow.liveNavigation().resourceGeneration == 0; }, 9000),
                qPrintable(s.flow.status()));
            QVERIFY(s.flow.status().contains("SHA-256"));
            QCOMPARE(readLines(marker).count(original),1);
            QVERIFY(s.flow.liveNavigation().resourceScanMs >= 6000);
            QTest::qWait(1100);
            s.push(9, routeLat, 114.3002);
            QVERIFY(s.waiting());
            QVERIFY(s.match(10, routeLat, 114.3048));
            QVERIFY(s.flow.liveNavigation().resourceGeneration > generation);
            QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(2));
        } else {
            QVERIFY2(await([&] {
                const auto& current = s.flow.liveNavigation().match;
                return current && current->locationSeq == newest;
            }, 9000), qPrintable(s.flow.status()));
            QCOMPARE(s.flow.liveNavigation().resourceGeneration,generation);
            QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(1));
            QVERIFY(readLines(marker).count(original) >= 2);
            QVERIFY(s.flow.liveNavigation().resourceScanMs >= 6000);
        }
        QCOMPARE(s.flow.state().route, route);
        QVERIFY(s.flow.liveNavigation().matchedEdge);
        const auto roads = s.flow.state().network->roads;
        const auto matchEdge = roads->edgeAt(quint32(s.flow.liveNavigation().matchedEdge->value - 1));
        QCOMPARE(roads->wayAt(matchEdge.way).id, qint64(100));
        qInfo() << "audit ms" << s.flow.liveNavigation().resourceScanMs << "corrupt" << corrupt
                << "asset gen" << generation << s.flow.liveNavigation().resourceGeneration
                << "fmm uses" << readLines(marker);
    }



    void incomingEdgeRemainsOnRoute_data() {
        QTest::addColumn<int>("position");
        QTest::newRow("75m-with-25m-remaining") << 75;
        QTest::newRow("55m-with-45m-remaining") << 55;
    }

    void incomingEdgeRemainsOnRoute() {
        QFETCH(int, position);
        Scenario s;
        constexpr int junction = 100, finish = 200;
        QVERIFY(s.load(orderedCorridor(junction, finish), corridorLon(finish)));
        s.options.windowSize = 3;
        s.options.rerouteResultReady = [] { QThread::msleep(1300); };
        QVERIFY(s.start());
        const auto original = s.flow.state().route;
        const auto originalId = s.flow.liveNavigation().routeId;
        const auto version = s.flow.liveNavigation().networkVersion;
        const auto session = s.flow.liveNavigation().sessionId;
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        const auto lon = corridorLon(position);
        constexpr double rawLat = parallelLat + 0.000015;
        QElapsedTimer clock;
        clock.start();
        s.push(-1, rawLat, lon);
        QVERIFY(s.waiting());
        for (int second = 0; second <= 4; ++second) {
            QVERIFY(await([&] { return clock.elapsed() >= 1000 * second; }));
            QVERIFY2(s.match(second, rawLat, lon), qPrintable(s.flow.status()));
        }
        const auto confirmed = s.flow.liveNavigation().match->matched;
        const auto matchedEdge = s.flow.liveNavigation().matchedEdge;
        QVERIFY(confirmed && matchedEdge);
        QVERIFY(std::abs(confirmed->latitudeDeg - rawLat) > 1e-6);
        const auto network = s.flow.state().network;
        const auto edge = network->roads->edgeAt(quint32(matchedEdge->value - 1));
        QVERIFY(std::abs(network->roads->nodeAt(edge.from).lon - corridorLon(0)) < 1e-7);
        QVERIFY(std::abs(network->roads->nodeAt(edge.to).lon - corridorLon(junction)) < 1e-7);
        QVERIFY2(await([&] { return results.count() == 1; }), qPrintable(s.flow.status()));
        QCOMPARE(requests.count(), 1);
        const auto request = qvariant_cast<contracts::RerouteRequest>(requests[0][0]);
        QCOMPARE(request.previousRouteId, originalId);
        const auto first = qvariant_cast<contracts::RoutePlanResult>(results[0][0]);
        const auto applied = s.flow.state().route;
        const auto geometry = s.flow.state().routeGeometry;
        const auto appliedId = s.flow.liveNavigation().routeId;
        const auto appliedRevision = s.flow.liveNavigation().routeRevision;
        const auto entry = network->project({confirmed->longitudeDeg, confirmed->latitudeDeg});
        const auto entryToRoute = algorithms::measureRouteProgress(*geometry, {entry.x(), entry.y()});
        QVERIFY(entryToRoute);
        const auto metresFromU = [](double longitude) { return (longitude - corridorLon(0)) / 0.00001044; };
        const double expectedTail = data::osmxDistanceMeters(parallelLat, lon, parallelLat, corridorLon(junction));
        const double expectedDistance = data::osmxDistanceMeters(parallelLat, lon, parallelLat, corridorLon(finish)) +
            data::osmxDistanceMeters(parallelLat, corridorLon(finish), routeLat, corridorLon(finish));
        qInfo() << "stop x" << position << "success" << bool(first.route)
                << "first x" << metresFromU(applied.first().x()) << "next x" << metresFromU(applied[1].x())
                << "first y" << applied.first().y() << "distance m" << s.flow.state().distanceM
                << "expected m" << expectedDistance << "matched distance to route m" << entryToRoute->distanceM
                << "revision" << appliedRevision << "error" << results[0][1].toString();
        QVERIFY2(first.route, qPrintable(results[0][1].toString()));

        // Keep the same valid FMM position beyond the 10 s cooldown from t=3.
        // The first matched window on the replacement route must include the tail.
        double firstMatchedDistance = -1;
        for (int second = 5; second <= 15; ++second) {
            QVERIFY(await([&] { return clock.elapsed() >= 1000 * second; }));
            QVERIFY2(s.match(second, rawLat, lon), qPrintable(s.flow.status()));
            const auto distance = s.flow.liveNavigation().match->distanceToRouteM;
            QVERIFY(distance);
            if (firstMatchedDistance < 0) firstMatchedDistance = *distance;
        }
        const auto& live = s.flow.liveNavigation();
        qInfo() << "stop x" << position << "first post-apply deviation m" << firstMatchedDistance
                << "requests after cooldown" << requests.count() << "results" << results.count()
                << "revision after cooldown" << live.routeRevision << "expected incoming tail m" << expectedTail;
        QVERIFY(std::abs(applied.first().x() - confirmed->longitudeDeg) < 1e-7);
        QVERIFY(std::abs(applied.first().y() - confirmed->latitudeDeg) < 1e-7);
        QVERIFY(std::abs(applied[1].x() - corridorLon(junction)) < 1e-7);
        QVERIFY(std::abs(applied[1].y() - parallelLat) < 1e-7);
        QCOMPARE(applied.last(), original.last());
        QVERIFY(std::hypot(geometry->front().x_m - entry.x(), geometry->front().y_m - entry.y()) < 1e-5);
        const auto& next = (*geometry)[1];
        const double publishedTail = std::hypot(next.x_m - entry.x(), next.y_m - entry.y());
        qInfo() << "stop x" << position << "published incoming tail m" << publishedTail
                << "directed legs" << s.flow.state().count;
        QVERIFY(std::abs(publishedTail - expectedTail) < 0.2);
        QVERIFY(entryToRoute->distanceM < 1e-5);
        QVERIFY(firstMatchedDistance < 0.2);
        QVERIFY(std::abs(first.route->totalDistanceM - expectedDistance) < 0.2);
        QCOMPARE(s.flow.state().distanceM, first.route->totalDistanceM);
        QCOMPARE(s.flow.state().count, 3);
        QCOMPARE(first.route->routeId, appliedId);
        QCOMPARE(first.route->geometryRef, appliedId);
        QCOMPARE(first.route->dataVersion, version);
        QCOMPARE(appliedRevision, std::uint64_t(2));
        QCOMPARE(live.routeId, appliedId);
        QCOMPARE(live.routeRevision, appliedRevision);
        QCOMPARE(live.networkVersion, version);
        QCOMPARE(live.sessionId, session);
        QVERIFY(!live.rerouting);
        QCOMPARE(requests.count(), 1);
        QCOMPARE(results.count(), 1);
        QCOMPARE(s.flow.state().route, applied);
    }

    void candidateWaitsForLatest_data() {
        QTest::addColumn<int>("holdMs");
        QTest::newRow("confirmed-after-astar") << 800;
        QTest::newRow("confirmation-after-deadline") << 3100;
    }

    void candidateWaitsForLatest() {
        QFETCH(int, holdMs);
        Scenario s;
        QVERIFY(s.load(orderedCorridor(10, 200), corridorLon(200)));
        const auto gate = s.dir.filePath("delay");
        const auto wrapper = s.dir.filePath("fmm-delay");
        QVERIFY(writeFile(wrapper, "#!/bin/sh\n[ ! -f " + shellQuote(gate) + " ] || sleep " +
            QByteArray::number(holdMs / 1000.0) + "\nexec " + shellQuote(s.options.fmmExecutable) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.fmmExecutable = wrapper;
        s.options.rerouteResultReady = [] { QThread::msleep(400); };
        QVERIFY(s.start());
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        s.push(-1, parallelLat, corridorLon(1));
        QVERIFY(s.waiting());
        for (int second = 0; second < 4; ++second)
            QVERIFY2(s.match(second, parallelLat, corridorLon(2 + 10 * second)), qPrintable(s.flow.status()));
        QVERIFY(s.flow.liveNavigation().rerouting);
        QVERIFY(writeFile(gate,"on"));
        s.push(4, parallelLat, corridorLon(42));
        QVERIFY(await([&] { return s.flow.navigationTaskCount() == 1 && s.flow.liveNavigation().rerouting; }));
        QVERIFY(!s.flow.liveNavigation().match);
        QCOMPARE(s.flow.liveNavigation().routeRevision,std::uint64_t(1));
        QVERIFY2(await([&] { return results.count() == 1; }), qPrintable(s.flow.status()));
        const auto route = qvariant_cast<contracts::RoutePlanResult>(results[0][0]).route;
        if (holdMs < 2000) {
            QVERIFY2(route, qPrintable(results[0][1].toString()));
            QVERIFY(std::abs(s.flow.state().route.first().x() - corridorLon(42)) < 1e-7);
        } else {
            QVERIFY(!route);
            QVERIFY(results[0][1].toString().contains("超时"));
            QVERIFY(!s.flow.liveNavigation().rerouting);
            QVERIFY(await([&] { return s.flow.navigationTaskCount() == 0; }));
            QCOMPARE(s.flow.liveNavigation().routeRevision,std::uint64_t(1));
            QCOMPARE(results.count(),1);
        }
    }

    void incompatibleCandidate_data() {
        QTest::addColumn<QString>("cause");
        QTest::newRow("return-to-original-route") << QString("return");
        QTest::newRow("confirmed-reverse-edge") << QString("reverse");
        QTest::newRow("expired-worker") << QString("timeout");
    }

    void incompatibleCandidate() {
        QFETCH(QString, cause);
        Scenario s;
        constexpr int finish = 200;
        QVERIFY(s.load(orderedCorridor(10, finish, cause == "reverse"), corridorLon(finish)));
        const auto original = s.flow.state().route;
        const auto ready = std::make_shared<QSemaphore>();
        const auto allow = std::make_shared<QSemaphore>();
        s.options.windowSize = 2;
        s.options.rerouteResultReady = [ready, allow] {
            ready->release();
            allow->tryAcquire(1, 9000);
        };
        if (cause == "timeout") s.options.rerouteTimeoutMs = 300;
        QVERIFY(s.start());
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        const int base = cause == "return" ? 162 : 2;
        s.push(-1, parallelLat, corridorLon(base - 1));
        QVERIFY(s.waiting());
        for (int second = 0; second < 4; ++second)
            QVERIFY2(s.match(second, parallelLat, corridorLon(base + 10 * second)), qPrintable(s.flow.status()));
        QVERIFY(await([&] { return ready->available() == 1; }));
        if (cause == "return") {
            QVERIFY2(s.match(4, routeLat, corridorLon(finish)), qPrintable(s.flow.status()));
            QVERIFY(s.flow.liveNavigation().match->distanceToRouteM.value() < 15.0);
            QVERIFY(await([&] { return !results.isEmpty(); }));
            QVERIFY(results[0][1].toString().contains("已回到原路线"));
            QVERIFY(!s.flow.liveNavigation().rerouting);
            QVERIFY(s.flow.navigationTaskCount() >= 1);
        } else if (cause == "reverse") {
            QVERIFY(s.match(4, parallelLat, corridorLon(21)));
            const auto p0 = s.flow.liveNavigation().matchedEdge;
            QVERIFY(p0);
            const auto roads = s.flow.state().network->roads;
            const auto edge = roads->edgeAt(quint32(p0->value - 1));
            QVERIFY(roads->nodeAt(edge.from).lon > roads->nodeAt(edge.to).lon);
        } else {
            QVERIFY(await([&] { return !results.isEmpty(); }));
            QVERIFY(results[0][1].toString().contains("超时"));
            QVERIFY(!s.flow.liveNavigation().rerouting);
            QVERIFY(s.flow.navigationTaskCount() >= 1);
        }
        allow->release();
        QVERIFY(await([&] { return s.flow.navigationTaskCount() == 0; }));
        QCOMPARE(results.count(), 1);
        QVERIFY(!qvariant_cast<contracts::RoutePlanResult>(results[0][0]).route);
        QCOMPARE(s.flow.state().route, original);
        QCOMPARE(s.flow.liveNavigation().routeRevision, std::uint64_t(1));
        qInfo() << "rejection" << cause << results[0][1].toString();
    }

    void initialPreparationRejected_data() {
        QTest::addColumn<QByteArray>("row");
        QTest::newRow("only-header") << QByteArray("");
        QTest::newRow("partial-row") << QByteArray("0;1;1;0;");
        QTest::newRow("outside-edge-index") << QByteArray("0;1;1;0;300000;100\n");
        QTest::newRow("wrong-directed-edge") << QByteArray("0;1;1;0;8;100\n");
    }

    void initialPreparationRejected() {
        QFETCH(QByteArray, row);
        Scenario s;
        QVERIFY(s.load());
        const auto marker = s.dir.filePath("fmm-launched");
        QVERIFY(recordNetworks(s, marker));
        const auto generator = s.dir.filePath("bad-generator");
        QVERIFY(writeFile(generator, "#!/bin/sh\nprev=\nfor arg do\n"
            "  if [ \"$prev\" = --output ]; then cat > \"$arg\" <<'TABLE'\n"
            "source;target;next_n;prev_n;next_e;distance\n" + row +
            (row.isEmpty() || row.endsWith('\n') ? "" : "\n") +
            "TABLE\n    exit 0\n  fi\n  prev=$arg\ndone\nexit 1\n"));
        QVERIFY(QFile::setPermissions(generator,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.ubodtExecutable = generator;
        QVERIFY(s.flow.startNavigation(nullptr, s.options));
        QVERIFY(await([&] { return s.flow.liveNavigation().matchStatus == FmmStatus::InvalidConfiguration; }));
        QCOMPARE(s.flow.liveNavigation().resourceGeneration, quint64(0));
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(1));
        QVERIFY(s.flow.status().contains("UBODT"));
        QVERIFY(!QFileInfo::exists(marker));
        qInfo() << "initial publish refused" << s.flow.status();
    }

    void legalEmptyTableAndManualMatching() {
        Scenario s;
        QVERIFY(s.load());
        const auto network = s.flow.state().network;
        auto sparse = network->graph();
        sparse.edges.resize(1);
        auto& edge = sparse.edges.front();
        edge.geometry.back().x_m = edge.geometry.front().x_m + 2300.0;
        edge.geometry.back().y_m = edge.geometry.front().y_m;
        edge.length_m = edge.cost_m = 2300.0;
        sparse.nodes[edge.to.value - 1].position = edge.geometry.back();
        const auto prepared = app::prepareMatchingNetwork(*network, sparse, network->version,
            std::make_shared<std::atomic_bool>(false), s.options.fmmExecutable, s.options.ubodtExecutable);
        QFile table(prepared.config.ubodtFile);
        QVERIFY(table.open(QIODevice::ReadOnly));
        QCOMPARE(table.readAll().trimmed(), QByteArray("source;target;next_n;prev_n;next_e;distance"));
        QVERIFY(prepared.config.resources);

        const auto csv = s.dir.filePath("manual.csv");
        QVERIFY(writeFile(csv, "latitude,longitude\n30.593,114.3004\n30.593,114.3020\n30.593,114.3047\n"));
        QSignalSpy done(&s.flow, &app::NavigationWorkflow::completed);
        s.flow.match(csv);
        QVERIFY2(await([&] { return done.count() == 1; }), qPrintable(s.flow.status()));
        QVERIFY2(done[0][1].toBool(), qPrintable(s.flow.status()));
        QVERIFY(s.flow.state().matched.size() > 2);
        qInfo() << "legal empty table and shared preparation for manual match" << s.flow.status();
    }

    void preparationBudgetRecovers() {
        Scenario s;
        QVERIFY(s.load());
        s.options.fixGapMs = 20000;
        const auto wrapper = s.dir.filePath("unhealthy-then-real-generator");
        const auto real = s.options.ubodtExecutable;
        QVERIFY(writeFile(wrapper, "#!/bin/sh\nexit 8\n"));
        QVERIFY(QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.ubodtExecutable = wrapper;
        const auto route = s.flow.state().route;
        QVERIFY(s.flow.startNavigation(nullptr, s.options));
        for (int attempt = 1; attempt <= 3; ++attempt) {
            QVERIFY(await([&] { return s.flow.liveNavigation().preparationCount == std::size_t(attempt) &&
                s.flow.liveNavigation().matchStatus == FmmStatus::ExecutionFailed && s.flow.navigationTaskCount() == 0; }));
            if (attempt != 3) {
                s.push(attempt * 2, routeLat, 114.301);
                QTest::qWait(attempt == 1 ? 1100 : 5100);
                QCOMPARE(s.flow.liveNavigation().preparationCount, std::size_t(attempt));
                s.push(attempt * 2 + 1, routeLat, 114.3011);
            }
        }
        QVERIFY(s.flow.status().contains("次数已用完"));
        s.flow.pauseNavigation();
        s.flow.resumeNavigation();
        QTest::qWait(1100);
        s.push(8, routeLat, 114.302);
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(3));
        QCOMPARE(s.flow.navigationTaskCount(),0);
        QCOMPARE(s.flow.state().route,route);
        QVERIFY(writeFile(wrapper, "#!/bin/sh\nexec " + shellQuote(real) + " \"$@\"\n"));
        s.flow.stopNavigation();
        QVERIFY(s.start());
        s.push(20,routeLat,114.3025);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(21,routeLat,114.3035),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(1));
    }

    void integrityBudgetStops() {
        Scenario s;
        QVERIFY(s.load());
        const auto calls = std::make_shared<std::atomic<int>>(0);
        const auto marker = s.dir.filePath("fmm-launched");
        QVERIFY(recordNetworks(s, marker));
        s.options.fixGapMs = 15000;
        s.options.resourceAuditIntervalMs = 350;
        s.options.resourceAuditBudgetMs = 80;
        s.options.resourceAuditStarted = [calls] {
            ++*calls;
            QThread::msleep(150);
        };
        QVERIFY(s.start());
        s.push(1, routeLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY(s.match(2, routeLat, 114.301));
        const auto generation = s.flow.liveNavigation().resourceGeneration;
        QTest::qWait(400);
        const auto failed = [&] {
            return s.flow.navigationTaskCount() == 0 && s.flow.liveNavigation().matchStatus == FmmStatus::ExecutionFailed;
        };
        s.push(3, routeLat, 114.3015);
        QVERIFY(await(failed));
        QCOMPARE(calls->load(),1);
        QVERIFY(s.flow.status().contains("总时间预算"));
        s.push(4, routeLat, 114.302);
        QVERIFY(await(failed));
        QCOMPARE(calls->load(),1);
        QTest::qWait(5100);
        s.push(5, routeLat, 114.3025);
        QVERIFY(await(failed));
        QCOMPARE(calls->load(),2);
        s.push(6, routeLat, 114.303);
        QVERIFY(await(failed));
        QVERIFY(s.flow.status().contains("预算已用完"));
        QCOMPARE(calls->load(),2);
        QCOMPARE(readLines(marker).size(),1);
        QCOMPARE(s.flow.liveNavigation().resourceGeneration,generation);
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(1));
        s.flow.stopNavigation();
        s.options.resourceAuditStarted = {};
        s.options.resourceAuditBudgetMs = 30000;
        QVERIFY(s.start());
        s.push(7, routeLat, 114.3035);
        QVERIFY(s.waiting());
        QVERIFY(s.match(8, routeLat, 114.304));
        QCOMPARE(readLines(marker).size(),2);
    }


    void routeGeometry() {
        using algorithms::measureRouteProgress;
        const std::vector<algorithms::model::MetricPoint> route{{0,0},{0,0},{3,0},{3,4}};
        const auto middle = measureRouteProgress(route, {4,2});
        QVERIFY(middle);
        QCOMPARE(middle->distanceM,1.0);
        QCOMPARE(middle->alongM,5.0);
        QCOMPARE(measureRouteProgress(route, {-2,0})->alongM,0.0);
        QCOMPARE(measureRouteProgress(route, {4,9})->alongM,7.0);
        QVERIFY(measureRouteProgress({{0,0},{1e-180,0}}, {1e-181,0})->alongM > 0);
        QVERIFY(!measureRouteProgress({{1,1},{1,1}}, {3,3}));
        QVERIFY(!measureRouteProgress(route, {std::numeric_limits<double>::infinity(), 0}));
        QVERIFY(!measureRouteProgress({{0,0},{std::numeric_limits<double>::quiet_NaN(),0}}, {0,0}));
        // Closest point and direction of travel (DEC-20261203-1-map-matching-01).
        QCOMPARE(middle->x,3.0);
        QCOMPARE(middle->y,2.0);
        QCOMPARE(middle->dirX,0.0);
        QCOMPARE(middle->dirY,1.0);
    }

    // DEC-20261203-1-map-matching-01 combination A: per-window gps_error / radius from accuracy.
    void adaptiveMatchError() {
        using algorithms::adaptiveWindowParameters;
        const algorithms::FmmAdaptiveError a;
        auto w = adaptiveWindowParameters(a, {});
        QCOMPARE(*w.gpsError, 10.0);                       // no accuracy: fallback
        QCOMPARE(*w.radius, 60.0);
        w = adaptiveWindowParameters(a, {4.0, std::nullopt, 12.0, 13.0, -1.0, std::numeric_limits<double>::quiet_NaN()});
        QCOMPARE(*w.gpsError, 12.0);                       // median of the valid values
        QCOMPARE(*w.radius, 72.0);
        QCOMPARE(*adaptiveWindowParameters(a, {2.0, 3.0}).gpsError, 5.0);    // clamped low
        w = adaptiveWindowParameters(a, {80.0});
        QCOMPARE(*w.gpsError, 30.0);                       // clamped high
        QCOMPARE(*w.radius, 180.0);
    }

    // DEC-20261203-1-map-matching-01 combination B: route prior / heading / monotonic / hysteresis.
    void routeSnapPrior() {
        using namespace algorithms;
        // Eastbound route along y = 0; a parallel road at y = 12 m.
        const auto route = buildRouteProgressIndex({{0,0},{500,0}});
        const RouteSnapState none;
        auto input = [](double ox, double oy, double hx, double hy, double mx = 20, double my = 0) {
            return RouteSnapInput{ox, oy, hx, hy, mx, my, 10.0};
        };
        // FMM already on the route: its exact point is kept.
        auto d = applyRouteSnap(*route, input(100, 3, 100, 0), none);
        QVERIFY(d && d->snapped && d->x == 100 && d->y == 0);
        // Observation drifted 7 m toward the parallel road and FMM chose it: snap back.
        d = applyRouteSnap(*route, input(120, 7, 120, 12), none);
        QVERIFY(d && d->snapped);
        QCOMPARE(d->y, 0.0);
        QCOMPARE(d->progress.distanceM, 0.0);
        QCOMPARE(d->progress.alongM, 120.0);
        // Observation right on the parallel road (route 12 m > 1 m + sigma): first rejection held
        // by hysteresis while snapped, the second one leaves the route.
        d = applyRouteSnap(*route, input(140, 12, 140, 12.5), d->next);
        QVERIFY(d && d->snapped && d->next.leaveVotes == 1);
        d = applyRouteSnap(*route, input(160, 12, 160, 12.5), d->next);
        QVERIFY(d && !d->snapped);
        QCOMPARE(d->y, 12.5);
        QCOMPARE(d->progress.distanceM, 12.5);
        // Beyond the gate (2.5 sigma) leaves immediately, even while snapped.
        RouteSnapState snapped{true, 0, 100.0};
        d = applyRouteSnap(*route, input(110, 30, 110, 31), snapped);
        QVERIFY(d && !d->snapped);
        // Moving against the route direction (westbound): no route prior.
        d = applyRouteSnap(*route, input(120, 7, 120, 12, -20, 0), none);
        QVERIFY(d && !d->snapped);
        // Slow motion (< 8 m) ignores heading.
        d = applyRouteSnap(*route, input(120, 7, 120, 12, -3, 0), none);
        QVERIFY(d && d->snapped);
        // Going back along the route by more than sigma + 20 m: no route prior.
        d = applyRouteSnap(*route, input(50, 7, 50, 12), RouteSnapState{false, 0, 100.0});
        QVERIFY(d && !d->snapped);
        // Small adaptive sigma (5 m): the gate still uses sigma >= 8 m (20 m), so a 15 m
        // GPS bias keeps the route while FMM picked a road 2 m from the observation.
        d = applyRouteSnap(*route, RouteSnapInput{200, 15, 200, 17, 20.0, 0.0, 5.0}, RouteSnapState{true, 0, 190.0});
        QVERIFY(d && d->snapped);
        QCOMPARE(d->next.leaveVotes, 1);
        // Invalid sigma or route: nullopt.
        QVERIFY(!applyRouteSnap(*route, RouteSnapInput{0, 0, 0, 0, {}, {}, 0}, none));
        QVERIFY(!applyRouteSnap(*buildRouteProgressIndex({{1,1},{1,1}}), input(1, 1, 1, 1), none));
    }

    void invalidStart() {
        app::NavigationWorkflow flow;
        QVERIFY(!flow.startNavigation());
        QVERIFY(!flow.liveNavigation().active);
        QCOMPARE(flow.navigationTaskCount(),0);
    }

    void replayWindowAndGap() {
        Scenario s;
        QVERIFY2(s.load(), qPrintable(s.flow.status()));
        s.options.windowSize = 3;
        s.options.fixGapMs = 2200;
        navigation::FixedTrack track;
        track.dataVersion = "phase3-replay";
        for (int i = 0; i < 9; ++i) track.frames.push_back(sample(i, i, routeLat, 114.3002 + 0.00035*i));
        navigation::MockLocationSource source;
        QVERIFY(source.setTrack(std::move(track)));
        QVERIFY2(s.start(&source),qPrintable(s.flow.status()));
        const auto session = s.flow.liveNavigation().sessionId;
        source.start();
        QVERIFY(source.pause());
        QVERIFY(source.stepOnce());
        QVERIFY(s.waiting());
        QCOMPARE(s.flow.liveNavigation().windowPoints, std::size_t(1));
        for (quint64 seq = 1; seq <= 3; ++seq) {
            QVERIFY(source.stepOnce());
            QVERIFY2(await([&] {
                const auto& live = s.flow.liveNavigation();
                return live.match && live.match->locationSeq == seq;
            }), qPrintable(s.flow.status()));
        }
        const auto& live = s.flow.liveNavigation();
        QCOMPARE(live.windowPoints, std::size_t(3));
        QVERIFY(live.match->distanceToRouteM && *live.match->distanceToRouteM < 1.0);
        QVERIFY(live.match->alongRouteDistanceM && *live.match->alongRouteDistanceM > 80.0);
        QVERIFY(live.matchedEdge);
        const auto index = quint32(live.matchedEdge->value - 1);
        const auto roads = s.flow.state().network->roads;
        QCOMPARE(roads->wayAt(roads->edgeAt(index).way).id, qint64(100));
        QVERIFY(live.networkVersion.endsWith("/car"));
        QCOMPARE(live.preparationCount,std::size_t(1));
        s.flow.locationUpdated(sample(3, 99, parallelLat, 114.301, source.sessionId()));
        QCOMPARE(live.match->locationSeq, std::uint64_t(3));
        auto stale = sample(2, 99, parallelLat, 114.301, source.sessionId());
        stale.coordinate.longitudeDeg = std::numeric_limits<double>::quiet_NaN();
        s.flow.locationUpdated(stale);
        QCOMPARE(live.match->locationSeq, std::uint64_t(3));
        s.flow.locationUpdated(sample(4, 2, routeLat, 114.301, source.sessionId()));
        QCOMPARE(live.matchStatus, std::optional<FmmStatus>(FmmStatus::InvalidInput));

        s.flow.pauseNavigation();
        QVERIFY(source.stepOnce());
        QVERIFY(live.paused);
        QVERIFY(!live.match);
        s.flow.resumeNavigation();
        QVERIFY(source.stepOnce());
        QVERIFY(s.waiting());
        QVERIFY2(await([&]{return live.locationLost;}, 4200),qPrintable(s.flow.status()));
        QVERIFY(source.stepOnce());
        QVERIFY(s.waiting());
        QVERIFY(source.stepOnce());
        QVERIFY2(await([&]{ return live.match.has_value(); }),qPrintable(s.flow.status()));
        QCOMPARE(live.preparationCount,std::size_t(1));
        s.flow.stopNavigation();
        QCOMPARE(live.matchStatus,std::optional<FmmStatus>(FmmStatus::Cancelled));
        QVERIFY(s.start());
        QVERIFY(live.sessionId > session);
        s.push(1, routeLat, 114.301);
        QVERIFY(s.waiting());
        QVERIFY(!live.match);
    }

    // 1 号：地图页模拟导航全链路——真值 → 模拟 GPS（漂移）→ 真实 FMM 匹配 → 拖离路线偏航 → 重算 → 到达。
    void simulatedDriveMatchesReroutesAndArrives() {
        if (qEnvironmentVariable("P1_FMM_EXECUTABLE").isEmpty() || qEnvironmentVariable("P1_UBODT_EXECUTABLE").isEmpty())
            QSKIP("需要 P1_FMM_EXECUTABLE 与 P1_UBODT_EXECUTABLE");
        Scenario s;
        QVERIFY2(s.load(), qPrintable(s.flow.status()));
        ui::SimulatedDrive drive(&s.flow);
        drive.setAutoTick(false);
        QVERIFY2(drive.start(), qPrintable(drive.lastError()));
        QVERIFY(await([&]{ return !s.flow.liveNavigation().preparing &&
            s.flow.liveNavigation().matchStatus != FmmStatus::ExecutionFailed; }, 30000));
        auto second = [&](int count = 1) {
            for (int i = 0; i < count; ++i) {
                drive.tick(int(1000 / drive.speedMultiplier()));
                await([&]{ return s.flow.navigationTaskCount() == 0; }, 8000);
            }
        };
        QElapsedTimer clock;
        clock.start();
        second(4);
        qInfo() << "first matches" << clock.elapsed() << "ms" << s.flow.status();
        QVERIFY2(drive.matchedPosition(), qPrintable(s.flow.status()));
        QVERIFY(drive.snapshot() && drive.snapshot()->currentPosition);
        QVERIFY(*drive.matchedDistanceToRouteM() < 15.0);
        QVERIFY(std::abs(drive.matchedPosition()->y() - routeLat) < 1e-4);  // snapped onto the route road
        const auto oldRoute = s.flow.state().route;

        drive.beginDrag();
        // East of the connector at 114.303: the one-way parallel road is reachable from the route.
        drive.dragTo({114.3045, parallelLat});
        clock.restart();
        int seconds = 0;
        for (; seconds < 40 && drive.rerouteCount() == 0; ++seconds) second();
        qInfo() << "reroute after" << seconds << "simulated s," << clock.elapsed() << "ms" << s.flow.status()
                << drive.phase();
        QVERIFY2(drive.rerouteCount() >= 1, qPrintable(s.flow.status()));
        QVERIFY(s.flow.state().route != oldRoute);
        QVERIFY(std::abs(s.flow.state().route.first().y() - parallelLat) < 1e-4);
        QVERIFY(std::abs(drive.matchedPosition()->y() - parallelLat) < 1e-4);
        // On the parallel road near the true position. Right after the jump the 16-point window still
        // holds route fixes, so HMM may pick the nearest reachable node (measured: 114.304, ~48 m west).
        QVERIFY(std::abs(drive.matchedPosition()->x() - 114.3045) < 0.0007);
        QVERIFY(!drive.onRoute());  // still held by the mouse
        drive.endDrag();
        QVERIFY(drive.onRoute());   // released after a reroute: drives on along the new route
        QVERIFY(std::abs(drive.truePosition()->y() - parallelLat) < 1e-4);

        drive.setSpeedMultiplier(4.0);
        clock.restart();
        for (seconds = 0; seconds < 600 && !drive.arrived(); ++seconds) second();
        qInfo() << "arrival after" << seconds << "ticks," << clock.elapsed() << "ms" << drive.phase();
        QVERIFY2(drive.arrived(), qPrintable(s.flow.status() + " / " + drive.phase()));
        QCOMPARE(drive.snapshot()->status, contracts::NavigationStatus::Arrived);
        // Voice guidance along the whole drive (DEC-20261202-1-guidance-maneuver-01, B).
        const QStringList spoken = drive.spokenLog();
        qInfo().noquote() << "spoken:" << spoken.join(" / ");
        QVERIFY(spoken.first().startsWith(QStringLiteral("开始导航，全程")));
        QVERIFY(spoken.contains(QStringLiteral("您已偏离路线，正在重新规划")));
        const int replanned = int(std::find_if(spoken.cbegin(), spoken.cend(), [](const QString& t) {
            return t.startsWith(QStringLiteral("已为您重新规划路线")); }) - spoken.cbegin());
        QVERIFY(replanned < spoken.size());
        // New route: east on the one-way road, then right onto the connector at 114.306.
        QVERIFY(std::any_of(spoken.cbegin() + replanned, spoken.cend(), [](const QString& t) {
            return t == QStringLiteral("前方路口右转"); }));
        QVERIFY(spoken.contains(QStringLiteral("即将到达目的地")));
        QCOMPARE(spoken.last(), QStringLiteral("您已到达目的地，本次导航结束"));
        QCOMPARE(drive.guidance().maneuvers.size(), 1);
        QCOMPARE(drive.snapshot()->guidance->kind, contracts::GuidanceKind::ArriveDestination);
        QVERIFY(!s.flow.liveNavigation().active);
        drive.stop();
        QVERIFY(!drive.active());
    }

    // 1 号（2026-12-03）回归：拖到离路线 20–25 m 处松开。模拟器按“离路线 > 20 m 原地等待偏航重算”停住，
    // 而地图匹配稳定层（门限 ≥ 20 m）仍把匹配点吸附在路线上、不会偏航——旧实现在此永久停住。
    void dragJustOffRouteResumes() {
        if (qEnvironmentVariable("P1_FMM_EXECUTABLE").isEmpty() || qEnvironmentVariable("P1_UBODT_EXECUTABLE").isEmpty())
            QSKIP("需要 P1_FMM_EXECUTABLE 与 P1_UBODT_EXECUTABLE");
        Scenario s;
        QVERIFY2(s.load(), qPrintable(s.flow.status()));
        ui::SimulatedDrive drive(&s.flow);
        drive.setAutoTick(false);
        drive.setVoiceEnabled(false);
        QVERIFY2(drive.start(), qPrintable(drive.lastError()));
        QVERIFY(await([&]{ return !s.flow.liveNavigation().preparing && s.flow.liveNavigation().matchStatus; }, 30000));
        auto second = [&](int count = 1) {
            for (int i = 0; i < count; ++i) {
                drive.tick(1000);
                await([&]{ return s.flow.navigationTaskCount() == 0; }, 8000);
            }
        };
        second(8);
        QVERIFY(drive.matchedPosition() && drive.onRoute());
        // 22 m north of the route road (0.0002° latitude), beside it: no other road nearby.
        const auto at = *drive.truePosition();
        drive.beginDrag();
        drive.dragTo({at.x(), routeLat + 0.0002});
        second(3);
        drive.endDrag();
        QVERIFY(!drive.onRoute());  // > 20 m: waits for the off-route decision first
        int seconds = 0;
        for (; seconds < 30 && !drive.onRoute() && drive.rerouteCount() == 0; ++seconds) second();
        qInfo() << "resumed after" << seconds << "s · onRoute" << drive.onRoute() << "reroutes" << drive.rerouteCount()
                << "matched distance" << drive.matchedDistanceToRouteM().value_or(-1) << drive.phase();
        QVERIFY2(drive.onRoute() || drive.rerouteCount() > 0, qPrintable(drive.phase()));
        QVERIFY(seconds <= 10);
        // And the drive carries on to the destination.
        drive.setSpeedMultiplier(4.0);
        for (seconds = 0; seconds < 300 && !drive.arrived(); ++seconds) second();
        QVERIFY2(drive.arrived(), qPrintable(drive.phase()));
    }

    // 1 号（2026-12-03）回归：FMM 单次耗时超过定位间隔时，每个结果到达时都已有更新的定位点，
    // 旧实现只在“结果属于最新定位点”时发布匹配位置，车辆图标永远不出现（匹配轨迹却在增长）。
    void slowMatchingStillShowsVehicle() {
        if (qEnvironmentVariable("P1_FMM_EXECUTABLE").isEmpty() || qEnvironmentVariable("P1_UBODT_EXECUTABLE").isEmpty())
            QSKIP("需要 P1_FMM_EXECUTABLE 与 P1_UBODT_EXECUTABLE");
        Scenario s;
        const auto wrapper = s.dir.filePath("fmm-slow");
        QVERIFY(writeFile(wrapper, "#!/bin/sh\nsleep 1.3\nexec " + shellQuote(s.options.fmmExecutable) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(wrapper, QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        qputenv("P1_FMM_EXECUTABLE", wrapper.toUtf8());
        QVERIFY2(s.load(), qPrintable(s.flow.status()));
        ui::SimulatedDrive drive(&s.flow);   // real-time ticking: one fix per second
        drive.setVoiceEnabled(false);
        const bool started = drive.start();
        // The FMM path is resolved during the (background) preparation: restore afterwards.
        const bool prepared = await([&]{ return !s.flow.liveNavigation().preparing && s.flow.liveNavigation().matchStatus; }, 30000);
        qputenv("P1_FMM_EXECUTABLE", s.options.fmmExecutable.toUtf8());
        QVERIFY2(started, qPrintable(drive.lastError()));
        QVERIFY(prepared);
        QVERIFY2(await([&]{ return s.flow.state().matched.size() >= 2; }, 15000), qPrintable(s.flow.status()));
        // The vehicle icon needs the drive's snapshot at a matched position.
        QVERIFY2(await([&]{ return drive.snapshot() && drive.snapshot()->currentPosition && drive.matchedPosition(); }, 6000),
                 qPrintable(QStringLiteral("trail %1 points, no vehicle · %2").arg(s.flow.state().matched.size()).arg(drive.phase())));
        // And it keeps following the newest results.
        const auto first = *drive.matchedPosition();
        QVERIFY(await([&]{ return drive.matchedPosition() && *drive.matchedPosition() != first; }, 8000));
        // Shown from the display channel; the confirmed match (navigation decisions) still only
        // ever holds a latest-fix result, which with this slow FMM is older or absent.
        const auto& live = s.flow.liveNavigation();
        QVERIFY(live.displayMatch);
        QVERIFY(!live.match || live.match->locationSeq <= live.displayMatch->locationSeq);
        drive.stop();
    }

    // 1 号（2026-12-03）：“定位到我的位置”——系统定位（GeoClue2，此处用同契约的测试源）优先，
    // 被拒/不可用/超时改用 IP 定位；IP 服务用本地 file:// JSON 代替（测试不联网）。
    void currentLocationResponses() {
        using app::CurrentLocation;
        auto p = CurrentLocation::parseIpResponse(R"({"ip":"x","city":"Wuhan","region":"Hubei","country_name":"China","latitude":30.5928,"longitude":114.3055})");
        QVERIFY(p && std::abs(p->latitudeDeg - 30.5928) < 1e-9 && std::abs(p->longitudeDeg - 114.3055) < 1e-9);
        QCOMPARE(p->place, QStringLiteral("Wuhan，Hubei"));
        QVERIFY(p->method == app::LocatedPosition::Method::Ip && *p->accuracyM == CurrentLocation::kIpNominalAccuracyM);
        p = CurrentLocation::parseIpResponse(R"({"ip":"x","city":"Singapore","loc":"1.2897,103.8501"})");
        QVERIFY(p && std::abs(p->longitudeDeg - 103.8501) < 1e-9);
        QVERIFY(CurrentLocation::parseIpResponse(R"({"status":"success","lat":"31.2","lon":"121.4"})"));
        QString error;
        QVERIFY(!CurrentLocation::parseIpResponse(R"({"error":true,"reason":"RateLimited"})", &error));
        QCOMPARE(error, QStringLiteral("RateLimited"));
        QVERIFY(!CurrentLocation::parseIpResponse(R"({"loc":"0,0"})"));
        QVERIFY(!CurrentLocation::parseIpResponse(R"({"latitude":95,"longitude":10})"));
        QVERIFY(!CurrentLocation::parseIpResponse("<html>"));
    }

    void currentLocationFallback() {
        QTemporaryDir dir;
        QVERIFY(writeFile(dir.filePath("ip.json"), R"({"city":"Wuhan","latitude":30.5928,"longitude":114.3055})"));
        const auto good = QUrl::fromLocalFile(dir.filePath("ip.json"));
        const auto missing = QUrl::fromLocalFile(dir.filePath("missing.json"));
        app::CurrentLocation locator;
        ManualLocationSource system;
        locator.setSystemSource(&system);
        locator.setIpProviders({{QStringLiteral("down"), missing}, {QStringLiteral("local"), good}});
        QSignalSpy located(&locator, &app::CurrentLocation::located), failed(&locator, &app::CurrentLocation::failed);
        // System denied (GNOME location off) -> first IP service fails -> second one answers.
        locator.locate();
        QVERIFY(locator.busy());
        QCOMPARE(system.status(), contracts::LocationStatus::Starting);
        system.deny();
        QVERIFY(located.wait(3000));
        auto p = located.last().first().value<app::LocatedPosition>();
        QVERIFY(p.method == app::LocatedPosition::Method::Ip && std::abs(p.latitudeDeg - 30.5928) < 1e-9);
        QVERIFY(locator.systemProblem().contains(QStringLiteral("权限被拒绝")));
        QVERIFY(!locator.busy() && failed.isEmpty());
        // System answers first: no IP lookup, source stopped afterwards.
        locator.locate();
        system.fix(1, 30.6, 114.31, 12.0);
        QCOMPARE(located.size(), 2);
        p = located.last().first().value<app::LocatedPosition>();
        QVERIFY(p.method == app::LocatedPosition::Method::System && *p.accuracyM == 12.0 && p.provider == QStringLiteral("GeoClue2"));
        QCOMPARE(system.status(), contracts::LocationStatus::Stopped);
        QVERIFY(locator.systemProblem().isEmpty());
        // System silent -> timeout -> IP; every IP service failing -> one failure naming both steps.
        locator.setTimeouts(200, 2000);
        locator.setIpProviders({{QStringLiteral("down"), missing}});
        locator.locate();
        system.set(contracts::LocationStatus::NoFix);
        QVERIFY(failed.wait(3000));
        QVERIFY(failed.last().first().toString().contains(QStringLiteral("系统定位超时")));
        QVERIFY(failed.last().first().toString().contains(QStringLiteral("down")));
        QCOMPARE(system.status(), contracts::LocationStatus::Stopped);
        // No system source at all: straight to IP.
        locator.setSystemSource(nullptr);
        locator.setIpProviders({{QStringLiteral("local"), good}});
        locator.locate();
        QVERIFY(located.wait(3000));
        QVERIFY(locator.systemProblem().contains(QStringLiteral("未包含系统定位")));
        // A newer request cancels the older one.
        locator.locate();
        locator.cancel();
        QVERIFY(!locator.busy());
    }

    // 1 号（2026-12-03）：地图页真实定位——外部 LocationSource（应用中为 GeoClue2）代替模拟 GPS，
    // 其余链路（FMM 匹配、引导、到达）相同；无真值/拖动/暂停；权限拒绝与远离路线有明确提示。
    void realLocationDrive() {
        if (qEnvironmentVariable("P1_FMM_EXECUTABLE").isEmpty() || qEnvironmentVariable("P1_UBODT_EXECUTABLE").isEmpty())
            QSKIP("需要 P1_FMM_EXECUTABLE 与 P1_UBODT_EXECUTABLE");
        Scenario s;
        QVERIFY2(s.load(), qPrintable(s.flow.status()));
        ui::SimulatedDrive drive(&s.flow);
        drive.setAutoTick(false);
        ManualLocationSource source;
        QVERIFY(!drive.startReal(nullptr));
        QVERIFY2(drive.startReal(&source), qPrintable(drive.lastError()));
        QVERIFY(drive.real());
        QVERIFY(!drive.truePosition());
        QVERIFY(drive.phase().contains(QStringLiteral("正在启动真实定位")));
        source.set(contracts::LocationStatus::NoFix);
        QVERIFY(drive.phase().contains(QStringLiteral("等待首个真实定位")));
        QVERIFY(await([&]{ return !s.flow.liveNavigation().preparing && s.flow.liveNavigation().matchStatus; }, 30000));
        // Drive east along the route road (~10 m per fix), 5 m reported accuracy.
        int second = 0;
        auto drive10 = [&](double lon) {
            source.fix(++second, routeLat + 0.00003, lon);
            await([&]{ return s.flow.navigationTaskCount() == 0; }, 8000);
        };
        for (double lon = 114.3000; lon < 114.3030; lon += 0.0001) drive10(lon);
        QVERIFY2(drive.matchedPosition(), qPrintable(s.flow.status() + " / " + drive.phase()));
        QVERIFY(std::abs(drive.matchedPosition()->y() - routeLat) < 1e-4);
        QCOMPARE(drive.snapshot()->source, contracts::SourceKind::Real);
        QCOMPARE(drive.snapshot()->currentPosition->speedMps.value_or(-1), 10.0);
        QVERIFY(drive.phase().startsWith(QStringLiteral("导航中 · 真实定位")));
        QVERIFY(!drive.recentFixes().isEmpty());
        drive.setPaused(true);   // no-op: a real vehicle cannot be paused
        QVERIFY(!drive.paused());
        drive.beginDrag();       // no-op: nothing to drag
        QVERIFY(!drive.dragging());
        for (double lon = 114.3030; lon <= 114.3061 && !drive.arrived(); lon += 0.0001) drive10(lon);
        QVERIFY2(drive.arrived(), qPrintable(s.flow.status() + " / " + drive.phase()));
        QCOMPARE(drive.snapshot()->source, contracts::SourceKind::Real);
        QCOMPARE(drive.spokenLog().last(), QStringLiteral("您已到达目的地，本次导航结束"));
        QCOMPARE(source.status(), contracts::LocationStatus::Stopped);

        // Far from the route (the loaded map is elsewhere): explained, not silently unmatched.
        QVERIFY(drive.startReal(&source));
        source.fix(1, routeLat + 0.05, 114.303);
        QVERIFY(drive.phase().contains(QStringLiteral("不在路线附近")));
        QVERIFY(*drive.fixDistanceToRouteM() > 5000);
        // Permission denied (GNOME 定位服务关闭时 GeoClue2 的结果).
        source.deny();
        QVERIFY(drive.phase().contains(QStringLiteral("定位权限被拒绝")));
        QVERIFY(drive.sourceError().contains(QStringLiteral("AccessDenied")));
        drive.stop();
        QVERIFY(!drive.active());
        QCOMPARE(source.status(), contracts::LocationStatus::Stopped);
        // Simulated navigation still works after a real run.
        QVERIFY(drive.start());
        QVERIFY(!drive.real() && drive.truePosition());
        drive.stop();
    }

    // 1 号（2026-12-02）：重算从车辆当前有向边向前接入。车辆在双向的平行路上向西行驶，而到目的地的
    // 最短路向东：旧做法从匹配点最近的节点（车辆前方东侧）出发，新路线首段与车辆方向相反，被
    // “当前位置无法正向接入重算路线”拒绝；现在新路线以车辆所在的西向边开头，立即接入。
    void rerouteStartsOnCurrentEdge() {
        QByteArray xml("<osm version='0.6'>");
        for (int i = 0; i < 7; ++i) {
            xml += QString("<node id='%1' lat='%2' lon='%3'/>").arg(1 + i).arg(routeLat, 0, 'f', 7).arg(114.300 + i * 0.001, 0, 'f', 7).toUtf8();
            xml += QString("<node id='%1' lat='%2' lon='%3'/>").arg(11 + i).arg(parallelLat, 0, 'f', 7).arg(114.300 + i * 0.001, 0, 'f', 7).toUtf8();
        }
        xml += "<way id='100'><nd ref='1'/><nd ref='2'/><nd ref='3'/><nd ref='4'/><nd ref='5'/><nd ref='6'/><nd ref='7'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='101'><nd ref='11'/><nd ref='12'/><nd ref='13'/><nd ref='14'/><nd ref='15'/><nd ref='16'/><nd ref='17'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='103'><nd ref='1'/><nd ref='11'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='104'><nd ref='7'/><nd ref='17'/><tag k='highway' v='residential'/></way></osm>";
        Scenario s;
        QVERIFY2(s.load(xml), qPrintable(s.flow.status()));
        s.options.windowSize = 3;
        QVERIFY2(s.start(), qPrintable(s.flow.status()));
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        s.push(1, routeLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(2, routeLat, 114.3015), qPrintable(s.flow.status()));
        // After a gap (new window): driving west on the parallel road (about 10 m/s), 444 m from the
        // route, then stopping just past node 114.303. The node nearest to the vehicle is now behind
        // it; the old reroute started there (heading east) and could not be entered.
        s.push(10, parallelLat, 114.3034);
        QVERIFY(s.waiting());
        int second = 11;
        for (const double lon : {114.3033, 114.3032, 114.3031, 114.3029}) {
            QVERIFY2(s.match(second++, parallelLat, lon), qPrintable(s.flow.status()));
            if (!requests.isEmpty()) break;
        }
        QCOMPARE(requests.count(), 1);
        QVERIFY2(await([&] { return results.count() == 1; }), qPrintable(s.flow.status()));
        const auto result = qvariant_cast<contracts::RoutePlanResult>(results[0][0]);
        QVERIFY2(result.route.has_value(), qPrintable(results[0][1].toString()));
        const auto& route = s.flow.state().route;
        QVERIFY(std::abs(route.first().y() - parallelLat) < 1e-6);
        QVERIFY2(route.size() >= 2 && route[1].x() < route[0].x(), "the new route continues west, the way the vehicle is heading");
        QVERIFY(std::abs(route.first().x() - 114.3029) < 0.0001);  // starts where the vehicle is
        QCOMPARE(s.flow.liveNavigation().routeRevision, std::uint64_t(2));
    }

    void reroutePublishesCurrentMatchBeforeRequest() {
        QByteArray xml("<osm version='0.6'>");
        for (int i = 0; i < 7; ++i) {
            xml += QString("<node id='%1' lat='%2' lon='%3'/>").arg(1 + i).arg(routeLat, 0, 'f', 7).arg(114.300 + i * 0.001, 0, 'f', 7).toUtf8();
            xml += QString("<node id='%1' lat='%2' lon='%3'/>").arg(11 + i).arg(parallelLat, 0, 'f', 7).arg(114.300 + i * 0.001, 0, 'f', 7).toUtf8();
        }
        xml += "<way id='100'><nd ref='1'/><nd ref='2'/><nd ref='3'/><nd ref='4'/><nd ref='5'/><nd ref='6'/><nd ref='7'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='101'><nd ref='11'/><nd ref='12'/><nd ref='13'/><nd ref='14'/><nd ref='15'/><nd ref='16'/><nd ref='17'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='103'><nd ref='1'/><nd ref='11'/><tag k='highway' v='residential'/></way>";
        xml += "<way id='104'><nd ref='7'/><nd ref='17'/><tag k='highway' v='residential'/></way></osm>";
        Scenario s;
        QVERIFY2(s.load(xml), qPrintable(s.flow.status()));
        s.options.windowSize = 3;
        QVERIFY2(s.start(), qPrintable(s.flow.status()));
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        s.push(1, routeLat, 114.3005);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(2, routeLat, 114.3015), qPrintable(s.flow.status()));
        // After a gap (new window): driving west on the parallel road (about 10 m/s), 444 m from the
        // route, then stopping just past node 114.303. The node nearest to the vehicle is now behind
        // it; the old reroute started there (heading east) and could not be entered.
        s.push(10, parallelLat, 114.3034);
        QVERIFY(s.waiting());
        int second = 11;
        const auto oldRoute=s.flow.liveNavigation().routeId;
        QMap<quint64,quint64> observed;
        int order=0, matchOrder=0, requestOrder=0, resultOrder=0;
        quint64 triggerSeq=0;
        QObject observers;
        QObject::connect(&s.flow,&app::NavigationWorkflow::navigationMatchUpdated,&observers,[&]{
            const auto& live=s.flow.liveNavigation();
            if (live.match && live.routeId==oldRoute) {
                observed.insert(live.match->locationSeq,live.match->requestId);
                matchOrder=++order;
            }
        });
        QObject::connect(&s.flow,&app::NavigationWorkflow::navigationRerouteRequested,&observers,
            [&](const contracts::RerouteRequest&) {requestOrder=++order;});
        QObject::connect(&s.flow,&app::NavigationWorkflow::navigationRerouteFinished,&observers,
            [&](const contracts::RoutePlanResult&,const QString&) {resultOrder=++order;});
        for (const double lon : {114.3033, 114.3032, 114.3031, 114.3029}) {
            triggerSeq=s.seq;
            s.push(second++,parallelLat,lon);
            QVERIFY2(await([&]{return observed.contains(triggerSeq);}),qPrintable(s.flow.status()));
            if (!requests.isEmpty()) break;
        }
        QCOMPARE(requests.count(), 1);
        QVERIFY2(await([&] { return results.count() == 1; }), qPrintable(s.flow.status()));
        const auto result = qvariant_cast<contracts::RoutePlanResult>(results[0][0]);
        QVERIFY2(result.route.has_value(), qPrintable(results[0][1].toString()));
        const auto reroute=qvariant_cast<contracts::RerouteRequest>(requests[0][0]);
        QVERIFY(reroute.locationSeq && *reroute.locationSeq==triggerSeq && observed.contains(triggerSeq));
        QVERIFY(reroute.previousRouteId && *reroute.previousRouteId==oldRoute);
        QCOMPARE(result.requestId,reroute.requestId);
        QCOMPARE(result.route->requestId,reroute.requestId);
        QCOMPARE(result.route->routeId,s.flow.liveNavigation().routeId);
        QVERIFY(matchOrder>0 && matchOrder<requestOrder && requestOrder<resultOrder);
        const auto& route = s.flow.state().route;
        QVERIFY(std::abs(route.first().y() - parallelLat) < 1e-6);
        QVERIFY2(route.size() >= 2 && route[1].x() < route[0].x(), "the new route continues west, the way the vehicle is heading");
        QVERIFY(std::abs(route.first().x() - 114.3029) < 0.0001);  // starts where the vehicle is
        QCOMPARE(s.flow.liveNavigation().routeRevision, std::uint64_t(2));
    }

    void deviationAndReroute() {
        Scenario s;
        QVERIFY2(s.load(),qPrintable(s.flow.status()));
        s.options.windowSize = 3;
        QVERIFY2(s.start(),qPrintable(s.flow.status()));
        QSignalSpy requests(&s.flow, &app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow, &app::NavigationWorkflow::navigationRerouteFinished);
        QTimer heartbeat;
        int ticks = 0;
        connect(&heartbeat, &QTimer::timeout, [&] { ++ticks; });
        heartbeat.start(20);

        s.push(1,routeLat,114.3005);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(2,routeLat,114.3015),qPrintable(s.flow.status()));
        QVERIFY(*s.flow.liveNavigation().match->distanceToRouteM < 1.0);
        QCOMPARE(requests.count(),0);

        // One isolated offset followed by a gap cannot satisfy the confirmed three-second rule.
        s.push(10,parallelLat,114.301);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(11,parallelLat,114.3015),qPrintable(s.flow.status()));
        QCOMPARE(requests.count(),0);
        s.push(20,parallelLat,114.301);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(21,parallelLat,114.30145),qPrintable(s.flow.status()));
        QVERIFY2(s.match(22,parallelLat,114.3019),qPrintable(s.flow.status()));
        QVERIFY2(s.match(23,parallelLat,114.30235),qPrintable(s.flow.status()));
        QCOMPARE(requests.count(),0);
        const auto version = s.flow.liveNavigation().networkVersion;
        const auto oldRoute = s.flow.liveNavigation().routeId;
        s.push(24,parallelLat,114.3028);
        QVERIFY2(await([&]{return results.count() == 1;}),qPrintable(s.flow.status()));
        QCOMPARE(requests.count(),1);
        const auto request = qvariant_cast<contracts::RerouteRequest>(requests[0][0]);
        QCOMPARE(request.destination.longitudeDeg,114.306);
        // Matched point round-trips through the RoadModel tmerc projection (sub-millimetre error).
        QVERIFY(std::abs(request.currentPosition.latitudeDeg-parallelLat)<1e-7);
        const auto result = qvariant_cast<contracts::RoutePlanResult>(results[0][0]);
        QVERIFY2(result.route.has_value(),qPrintable(results[0][1].toString()));
        QCOMPARE(result.requestId,request.requestId);
        QVERIFY(result.route->routeId != oldRoute);
        QCOMPARE(result.route->dataVersion,version);
        QCOMPARE(s.flow.liveNavigation().routeRevision,std::uint64_t(2));
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(1));
        QVERIFY(std::abs(s.flow.state().route.first().y()-parallelLat) < 1e-7);
        QVERIFY(!s.flow.liveNavigation().match);
        showMeasurements(s.flow,ticks);
        QVERIFY(ticks > 0);
    }

    void unreachableCooldown() {
        Scenario s;
        QVERIFY(s.load());
        QVERIFY2(s.start(),qPrintable(s.flow.status()));
        const auto preserved = s.flow.state().route;
        QSignalSpy requests(&s.flow,&app::NavigationWorkflow::navigationRerouteRequested);
        QSignalSpy results(&s.flow,&app::NavigationWorkflow::navigationRerouteFinished);
        s.push(1,isolatedLat,114.301);
        QVERIFY(s.waiting());
        for (int second = 2; second <= 4; ++second)
            QVERIFY2(s.match(second,isolatedLat,114.301 + 0.0002*second),qPrintable(s.flow.status()));
        s.push(5,isolatedLat,114.302);
        QVERIFY2(await([&]{return results.count() == 1;}),qPrintable(s.flow.status()));
        QVERIFY(!qvariant_cast<contracts::RoutePlanResult>(results[0][0]).route);
        QVERIFY(!results[0][1].toString().isEmpty());
        QCOMPARE(s.flow.state().route,preserved);
        for (int second = 6; second <= 14; ++second)
            QVERIFY2(s.match(second,isolatedLat,114.302 + 0.00015*(second-6)),qPrintable(s.flow.status()));
        QCOMPARE(requests.count(),1);
        s.push(15,isolatedLat,114.3034);
        QVERIFY2(await([&]{return results.count() == 2;}),qPrintable(s.flow.status()));
        QCOMPARE(requests.count(),2);
        QCOMPARE(s.flow.state().route,preserved);
    }

    void recoverBackends() {
        Scenario s;
        QVERIFY(s.load());
        const auto route = s.flow.state().route;
        const auto realFmm = s.options.fmmExecutable;
        const auto realGen = s.options.ubodtExecutable;
        const auto mode = s.dir.filePath("mode");
        const auto tablePath = s.dir.filePath("generated-table-path");
        const auto fmm = s.dir.filePath("fmm-wrapper");
        const auto generator = s.dir.filePath("ubodt-wrapper");
        QVERIFY(writeFile(mode,"fail-gen"));
        QVERIFY(writeFile(generator,"#!/bin/sh\n[ \"$(cat " + shellQuote(mode) + ")\" = fail-gen ] && exit 8\nexec " +
            shellQuote(realGen) + " \"$@\"\n"));
        QVERIFY(writeFile(fmm,"#!/bin/sh\nlast=\nfor arg do\n"
            "  if [ \"$last\" = --ubodt ]; then printf '%s\\n' \"$arg\" > " + shellQuote(tablePath) +
            "; break; fi\n  last=$arg\ndone\ncase \"$(cat " + shellQuote(mode) +
            ")\" in fail) exit 9;; timeout) exec sleep 5;; empty) exit 0;; esac\nexec " +
            shellQuote(realFmm) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(generator,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        QVERIFY(QFile::setPermissions(fmm,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.ubodtExecutable = generator;
        s.options.fmmExecutable = fmm;
        s.options.matchTimeoutMs = 1000;
        QVERIFY(s.flow.startNavigation(nullptr,s.options));
        auto has = [&](FmmStatus status) {
            return await([&] { return s.flow.liveNavigation().matchStatus == status && s.flow.navigationTaskCount() == 0; });
        };
        QVERIFY2(has(FmmStatus::ExecutionFailed),qPrintable(s.flow.status()));
        QVERIFY(s.flow.status().contains("UBODT"));
        QVERIFY(writeFile(mode,"ok"));
        QTest::qWait(1080);
        s.push(1,routeLat,114.3005);
        QVERIFY(s.waiting());
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(2));
        QVERIFY(writeFile(mode,"fail"));
        s.push(2,routeLat,114.3010);
        QVERIFY2(has(FmmStatus::ExecutionFailed),qPrintable(s.flow.status()));
        QVERIFY(!s.flow.liveNavigation().match);
        QVERIFY(writeFile(mode,"empty"));
        s.push(3,routeLat,114.3015);
        QVERIFY2(has(FmmStatus::InvalidOutput),qPrintable(s.flow.status()));
        QVERIFY(writeFile(mode,"timeout"));
        s.push(4,routeLat,114.3020);
        QVERIFY2(has(FmmStatus::TimedOut),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.state().route,route);
        QVERIFY(writeFile(mode,"ok"));
        QVERIFY2(s.match(5,routeLat,114.3025),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(2));
        auto invalid = sample(s.seq++,6,routeLat,114.303);
        invalid.coordinate.longitudeDeg = std::numeric_limits<double>::quiet_NaN();
        s.flow.locationUpdated(invalid);
        QVERIFY2(has(FmmStatus::InvalidInput),qPrintable(s.flow.status()));
        s.push(7,0,0);
        QVERIFY(s.waiting());
        s.push(8,0.001,0.001);
        QVERIFY2(has(FmmStatus::NoMatch),qPrintable(s.flow.status()));
        s.push(20,routeLat,114.303);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(21,routeLat,114.3034),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.state().route,route);
        QFile table(tablePath);
        QVERIFY(table.open(QIODevice::ReadOnly));
        QVERIFY(QFile::remove(QString::fromUtf8(table.readAll().trimmed())));
        s.push(22,routeLat,114.3038);
        QVERIFY2(has(FmmStatus::InvalidConfiguration),qPrintable(s.flow.status()));
        QTest::qWait(5150);
        s.push(23,routeLat,114.3040);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(24,routeLat,114.3044),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(3));
    }

    void stopWithWorkInFlight() {
        Scenario s;
        QVERIFY(s.load());
        const auto realFmm = s.options.fmmExecutable;
        const auto gate = s.dir.filePath("gate");
        const auto marker = s.dir.filePath("started");
        const auto wrapper = s.dir.filePath("fmm-gate");
        QVERIFY(writeFile(gate,"slow"));
        QVERIFY(writeFile(wrapper,"#!/bin/sh\nif [ \"$(cat " + shellQuote(gate) +
            ")\" = slow ]; then : > " + shellQuote(marker) + "; exec sleep 5; fi\nexec " +
            shellQuote(realFmm) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(wrapper,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        s.options.fmmExecutable = wrapper;
        QVERIFY(s.start());
        const auto originalSession = s.flow.liveNavigation().sessionId;
        s.push(1,routeLat,114.3005);
        QVERIFY(s.waiting());
        s.push(2,routeLat,114.301);
        QVERIFY(await([&] { return QFileInfo::exists(marker); }));
        for (int i = 0; i < 100; ++i) s.push(3+i,routeLat,114.301+0.00001*i);
        QCOMPARE(s.flow.navigationTaskCount(),1);
        s.flow.pauseNavigation();
        QVERIFY(await([&] { return s.flow.navigationTaskCount() == 0; }));
        QVERIFY(s.flow.liveNavigation().cancellationMs > 0);
        showMeasurements(s.flow,0);
        s.flow.resumeNavigation();
        QVERIFY(QFile::remove(marker));
        s.push(110,routeLat,114.301);
        QVERIFY(s.waiting());
        s.push(111,routeLat,114.3015);
        QVERIFY(await([&] { return QFileInfo::exists(marker); }));
        QVERIFY(writeFile(gate,"ok"));
        s.flow.stopNavigation();
        QVERIFY2(s.start(),qPrintable(s.flow.status()));
        QVERIFY(s.flow.liveNavigation().sessionId > originalSession);
        QVERIFY(!s.flow.liveNavigation().match);
        QCOMPARE(s.flow.liveNavigation().cancellationMs,0.0);
        s.push(1,parallelLat,114.301);
        QVERIFY(s.waiting());

        const auto keptRoute = s.flow.state().route;
        QSignalSpy applied(&s.flow,&app::NavigationWorkflow::navigationRerouteFinished);
        int requests = 0;
        connect(&s.flow,&app::NavigationWorkflow::navigationRerouteRequested,&s.flow,
            [&](const auto&) {
                ++requests;
                for (int i = 0; i < 20; ++i) s.push(6+i,parallelLat,114.3021+0.00001*i);
                s.flow.stopNavigation();
            });
        for (int second=2;second<=4;++second)
            QVERIFY2(s.match(second,parallelLat,114.3005+0.0003*second),qPrintable(s.flow.status()));
        s.push(5,parallelLat,114.302);
        QVERIFY2(await([&]{return requests == 1 && s.flow.navigationTaskCount() == 0;}),qPrintable(s.flow.status()));
        QCOMPARE(applied.count(),0);
        QCOMPARE(s.flow.state().route,keptRoute);
        QCOMPARE(s.flow.liveNavigation().matchStatus,std::optional<FmmStatus>(FmmStatus::Cancelled));
        showMeasurements(s.flow,0);
    }

    void missingBackendRecovers() {
        Scenario s;
        QVERIFY(s.load());
        const auto real = s.options.fmmExecutable;
        s.options.fmmExecutable = s.dir.filePath("available-later");
        QVERIFY(s.flow.startNavigation(nullptr,s.options));
        QVERIFY(await([&] { return s.flow.liveNavigation().matchStatus == FmmStatus::ExecutionFailed; }));
        const auto route = s.flow.state().route;
        QVERIFY(writeFile(s.options.fmmExecutable,"#!/bin/sh\nexec " + shellQuote(real) + " \"$@\"\n"));
        QVERIFY(QFile::setPermissions(s.options.fmmExecutable,
            QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        QTest::qWait(1080);
        s.push(1,routeLat,114.3005);
        QVERIFY(s.waiting());
        QVERIFY2(s.match(2,routeLat,114.3015),qPrintable(s.flow.status()));
        QCOMPARE(s.flow.state().route,route);
        QCOMPARE(s.flow.liveNavigation().preparationCount,std::size_t(2));
    }
};

QTEST_GUILESS_MAIN(LiveNavigationTests)
#include "LiveNavigationTests.moc"
