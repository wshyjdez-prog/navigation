#include "ui/map/NavigationSimulation.h"
#include "navigation/GpsDriftModel.h"
#include "navigation/SimulatedGpsLocationSource.h"

#include <QSignalSpy>

#include <boost/geometry.hpp>
#include <cmath>

#include <QPointF>
#include <QVector>
#include <QtTest>

using namespace p1;

class NavigationSimulationTests : public QObject {
    Q_OBJECT
private:
    static QVector<QPointF> route() {
        return {{114.3000, 30.5900}, {114.3010, 30.5900}, {114.3010, 30.5910}};
    }

private slots:
    void routeProgressPauseAndResume() {
        ui::NavigationSimulation simulation;
        QVERIFY(simulation.setRoute(route(), 10.0));
        QVERIFY(simulation.hasRoute());
        simulation.start();
        QVERIFY(simulation.running());
        QVERIFY(simulation.snapshot());
        QCOMPARE(simulation.snapshot()->source, contracts::SourceKind::Mock);
        QCOMPARE(simulation.snapshot()->guidance->kind, contracts::GuidanceKind::TurnLeft);

        const double initialRemaining = simulation.remainingM();
        simulation.advance(1000);
        QVERIFY(simulation.travelledM() > 9.0);
        QVERIFY(simulation.remainingM() < initialRemaining);

        simulation.pause();
        QVERIFY(simulation.paused());
        QVERIFY(simulation.snapshot()->paused);
        const double pausedTravelled = simulation.travelledM();
        simulation.advance(5000);
        QCOMPARE(simulation.travelledM(), pausedTravelled);

        simulation.resume();
        QVERIFY(!simulation.paused());
        simulation.advance(1000);
        QVERIFY(simulation.travelledM() > pausedTravelled);
    }

    void playbackMultiplierAcceleratesProgress() {
        ui::NavigationSimulation normal;
        ui::NavigationSimulation fast;
        QVERIFY(normal.setRoute(route(), 10.0));
        QVERIFY(fast.setRoute(route(), 10.0));
        fast.setSpeedMultiplier(4.0);
        normal.start();
        fast.start();
        normal.advance(1000);
        fast.advance(1000);
        QVERIFY(qAbs(fast.travelledM() - normal.travelledM() * 4.0) < 0.01);
        QCOMPARE(fast.speedMultiplier(), 4.0);
    }

    void geodesicRouteLengthUsesBoostGeometry() {
        ui::NavigationSimulation simulation;
        QVERIFY(simulation.setRoute(route(), 10.0));
        const double total = simulation.remainingM();
        // Vincenty on the WGS84 spheroid: about 95.8 m east + 111.1 m north.
        QVERIFY2(total > 205.0 && total < 209.0,
                 qPrintable(QString::number(total, 'f', 3)));
    }

    void arrivalProducesTerminalGuidance() {
        ui::NavigationSimulation simulation;
        QVERIFY(simulation.setRoute(route(), 10.0));
        simulation.start();
        simulation.advance(60000);
        QVERIFY(simulation.arrived());
        QVERIFY(!simulation.running());
        QCOMPARE(simulation.remainingM(), 0.0);
        QCOMPARE(simulation.snapshot()->status, contracts::NavigationStatus::Arrived);
        QCOMPARE(simulation.snapshot()->guidance->kind, contracts::GuidanceKind::ArriveDestination);
        QCOMPARE(simulation.snapshot()->currentPosition->speedMps.value_or(-1.0), 0.0);
    }

    void invalidRoutesAreRejected() {
        ui::NavigationSimulation simulation;
        QVERIFY(!simulation.setRoute({{114.3, 30.59}}, 10.0));
        QVERIFY(!simulation.setRoute(route(), 0.0));
        QVERIFY(!simulation.setRoute({{114.3, 30.59}, {181.0, 30.59}}, 10.0));
        QVERIFY(!simulation.hasRoute());
        simulation.start();
        QVERIFY(!simulation.running());
        QVERIFY(!simulation.snapshot());
    }

    // ---- 1 号：拖动当前位置图标（吸附路线）----
    void nearestRoutePointAndSeek() {
        ui::NavigationSimulation simulation;
        QVERIFY(simulation.setRoute(route(), 10.0));
        const double total = simulation.remainingM();
        // Before start() there is nothing to drag.
        QVERIFY(!simulation.seekTo(50.0));
        const auto corner = simulation.nearestTravelledM({114.3010, 30.5900});
        QVERIFY(corner);
        QVERIFY2(std::abs(*corner - 95.8) < 0.5, qPrintable(QString::number(*corner, 'f', 3)));
        // 20 m east of the middle of the northbound leg snaps onto that leg.
        const auto side = simulation.nearestTravelledM({114.3012, 30.5905});
        QVERIFY(side);
        QVERIFY2(std::abs(*side - (95.8 + 55.5)) < 1.5, qPrintable(QString::number(*side, 'f', 3)));
        QVERIFY(!simulation.nearestTravelledM({qInf(), 30.59}));

        simulation.start();
        simulation.pause();
        QVERIFY(simulation.seekTo(*side));
        QVERIFY(std::abs(simulation.travelledM() - *side) < 1e-9);
        const auto& p = simulation.snapshot()->currentPosition->coordinate;
        QVERIFY(std::abs(p.longitudeDeg - 114.3010) < 1e-6);  // on the route, not where the mouse is
        QVERIFY(simulation.paused() && !simulation.arrived());

        QVERIFY(simulation.seekTo(total + 100.0));
        QVERIFY(simulation.arrived());
        QVERIFY(!simulation.running());
        QCOMPARE(simulation.snapshot()->status, contracts::NavigationStatus::Arrived);
        // Dragging back from the destination resumes the navigation, paused.
        QVERIFY(simulation.seekTo(10.0));
        QVERIFY(!simulation.arrived());
        QVERIFY(simulation.running() && simulation.paused());
        QCOMPARE(simulation.snapshot()->status, contracts::NavigationStatus::Navigating);
        simulation.advance(1000);
        QCOMPARE(simulation.travelledM(), 10.0);  // paused: no auto-advance
        simulation.stop();
        QVERIFY(!simulation.seekTo(20.0));
    }

    // ---- 1 号：模拟 GPS 位置源（LocationSource 契约）----
    void simulatedGpsSourceContract() {
        navigation::SimulatedGpsLocationSource source(nullptr, 11);
        QSignalSpy positions(&source, &contracts::LocationSource::positionUpdated);
        QSignalSpy statuses(&source, &contracts::LocationSource::statusChanged);
        QSignalSpy errors(&source, &contracts::LocationSource::errorOccurred);
        QCOMPARE(source.kind(), contracts::SourceKind::Mock);
        QVERIFY(!source.publish(30.593, 114.305, 1000));  // not started
        QCOMPARE(positions.count(), 0);

        source.start();
        QCOMPARE(source.status(), contracts::LocationStatus::Active);
        QCOMPARE(statuses.count(), 2);  // Starting, Active
        QCOMPARE(source.sessionId(), std::uint64_t(1));
        const auto first = source.publish(30.593, 114.305, 1000, 8.0, 90.0);
        QVERIFY(first);
        QVERIFY(!source.publish(30.593, 114.305, 1000));   // timestamp must increase
        QVERIFY(!source.publish(qQNaN(), 114.305, 2000));  // invalid truth
        QVERIFY(source.publish(30.593, 114.3051, 2000, std::nullopt, -90.0));
        QCOMPARE(positions.count(), 2);
        const auto a = qvariant_cast<contracts::PositionSample>(positions[0][0]);
        const auto b = qvariant_cast<contracts::PositionSample>(positions[1][0]);
        QCOMPARE(a.seq, std::uint64_t(0));
        QCOMPARE(b.seq, std::uint64_t(1));
        QCOMPARE(a.sessionId, std::uint64_t(1));
        QCOMPARE(a.source, contracts::SourceKind::Mock);
        QCOMPARE(a.coordinate.crs, contracts::CoordinateSystem::WGS84);
        QCOMPARE(a.coordinate.latitudeDeg, first->latitudeDeg);  // the emitted sample is the drifted fix
        QVERIFY(a.coordinate.latitudeDeg != 30.593 || a.coordinate.longitudeDeg != 114.305);
        QCOMPARE(a.speedMps.value_or(-1), 8.0);
        QCOMPARE(b.bearingDeg.value_or(-1), 270.0);
        QVERIFY(!b.speedMps);
        QVERIFY(a.horizontalAccuracyM.value_or(0) > 0);
        QCOMPARE(a.dataVersion, QString("simulated-gps-drift/1"));

        source.setMaxHorizontalAccuracyM(0.01);
        QVERIFY(source.publish(30.593, 114.3052, 3000));
        QCOMPARE(errors.count(), 1);
        QCOMPARE(qvariant_cast<contracts::LocationError>(errors[0][0]).code, contracts::LocationErrorCode::AccuracyTooLow);

        source.stop();
        QCOMPARE(source.status(), contracts::LocationStatus::Stopped);
        const int afterStop = statuses.count();
        source.stop();
        QCOMPARE(statuses.count(), afterStop);  // repeated stop is a no-op
        QVERIFY(!source.publish(30.593, 114.305, 9000));
        QCOMPARE(positions.count(), 3);

        // A new session restarts seq and the seeded drift: same seed -> same first fix.
        source.start();
        QCOMPARE(source.sessionId(), std::uint64_t(2));
        const auto again = source.publish(30.593, 114.305, 500);
        QVERIFY(again);
        QCOMPARE(again->latitudeDeg, first->latitudeDeg);
        QCOMPARE(qvariant_cast<contracts::PositionSample>(positions.last()[0]).seq, std::uint64_t(0));
    }

    // ---- 1 号：GPS 漂移模型 ----
    void gpsDriftIsDeterministicPerSeed() {
        navigation::GpsDriftModel a(7), b(7), c(8);
        for (int i = 0; i < 200; ++i) {
            navigation::GpsFix fa, fb, fc;
            QVERIFY(a.sample(30.593, 114.305, 1.0, fa));
            QVERIFY(b.sample(30.593, 114.305, 1.0, fb));
            QVERIFY(c.sample(30.593, 114.305, 1.0, fc));
            QCOMPARE(fa.latitudeDeg, fb.latitudeDeg);
            QCOMPARE(fa.longitudeDeg, fb.longitudeDeg);
            QCOMPARE(fa.seq, std::uint64_t(i));
            if (i == 0) QVERIFY(fa.latitudeDeg != fc.latitudeDeg);
        }
        a.reset(7);
        navigation::GpsFix again, first;
        navigation::GpsDriftModel fresh(7);
        QVERIFY(a.sample(30.593, 114.305, 1.0, again));
        QVERIFY(fresh.sample(30.593, 114.305, 1.0, first));
        QCOMPARE(again.latitudeDeg, first.latitudeDeg);
        QCOMPARE(again.seq, std::uint64_t(0));
    }

    void gpsDriftStatisticsAndGeodesicOffset() {
        navigation::GpsDriftParameters parameters;
        parameters.multipathPerMinute = 0.0;
        navigation::GpsDriftModel model(20261202, parameters);
        namespace bg = boost::geometry;
        using Point = bg::model::point<double, 2, bg::cs::geographic<bg::degree>>;
        const bg::strategy::distance::geographic<bg::strategy::vincenty> vincenty(
            bg::srs::spheroid<double>(6378137.0, 6356752.3142451793));
        const Point truth(114.305, 30.593);
        const int count = 20000;
        double sumSquares = 0.0, stepSum = 0.0, previousEast = 0.0, previousNorth = 0.0, maxOffsetMismatch = 0.0;
        for (int i = 0; i < count; ++i) {
            navigation::GpsFix fix;
            QVERIFY(model.sample(30.593, 114.305, 1.0, fix));
            QVERIFY(!fix.multipath);
            sumSquares += fix.errorEastM * fix.errorEastM + fix.errorNorthM * fix.errorNorthM;
            if (i > 0) stepSum += std::hypot(fix.errorEastM - previousEast, fix.errorNorthM - previousNorth);
            previousEast = fix.errorEastM;
            previousNorth = fix.errorNorthM;
            // The geographic offset equals the modelled error (Vincenty direct vs inverse).
            const double moved = bg::distance(truth, Point(fix.longitudeDeg, fix.latitudeDeg), vincenty);
            maxOffsetMismatch = std::max(maxOffsetMismatch, std::abs(moved - std::hypot(fix.errorEastM, fix.errorNorthM)));
        }
        // Per-axis RMS ~ sqrt(4^2 + 1.2^2) = 4.18 m (correlated samples: wide tolerance).
        const double rmsPerAxis = std::sqrt(sumSquares / (2.0 * count));
        QVERIFY2(rmsPerAxis > 3.2 && rmsPerAxis < 5.2, qPrintable(QString::number(rmsPerAxis, 'f', 3)));
        // Drift is slow: consecutive fixes move far less than the total error (white noise would give ~1.4x).
        const double meanStep = stepSum / (count - 1);
        QVERIFY2(meanStep < 0.6 * rmsPerAxis * std::sqrt(2.0), qPrintable(QString::number(meanStep, 'f', 3)));
        QVERIFY2(maxOffsetMismatch < 1e-3, qPrintable(QString::number(maxOffsetMismatch, 'g', 6)));
    }

    void gpsMultipathJumpsAndInvalidInput() {
        navigation::GpsDriftParameters parameters = navigation::GpsDriftParameters::openSky();
        parameters.multipathPerMinute = 6.0;
        navigation::GpsDriftModel model(3, parameters);
        int jumps = 0;
        double largest = 0.0;
        for (int i = 0; i < 1200; ++i) {
            navigation::GpsFix fix;
            QVERIFY(model.sample(30.593, 114.305, 1.0, fix));
            if (fix.multipath) {
                ++jumps;
                largest = std::max(largest, std::hypot(fix.errorEastM, fix.errorNorthM));
            }
        }
        QVERIFY2(jumps > 60, qPrintable(QString::number(jumps)));  // ~120 events x 2-6 s expected
        QVERIFY(largest > parameters.multipathMinM);

        navigation::GpsFix fix;
        QVERIFY(!model.sample(qQNaN(), 114.305, 1.0, fix));
        QVERIFY(!model.sample(30.593, 200.0, 1.0, fix));
        QVERIFY(!model.sample(30.593, 114.305, -1.0, fix));
        navigation::GpsDriftParameters bad;
        bad.biasTauSec = 0.0;
        QVERIFY(!model.setParameters(bad));
        QVERIFY(navigation::GpsDriftParameters::urbanCanyon().valid());
    }
};

QTEST_GUILESS_MAIN(NavigationSimulationTests)
#include "NavigationSimulationTests.moc"
