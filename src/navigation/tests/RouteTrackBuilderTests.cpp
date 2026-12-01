// 4 号第 3 次作业：RouteTrackBuilder（规划路线折线 → 模拟回放轨迹）测试。
// 覆盖：直线/折线等距采样、末点强制包含与整除不重复、时间戳严格递增、
// 参数/坐标非法拒绝、经度方向米/度换算，以及与会话（NavigationSession）
// 的联通：路线轨迹 → startSimulated → 沿线回放推进。
#include "navigation/NavigationSession.h"
#include "navigation/RouteTrackBuilder.h"

#include <QtTest>

#include <QEventLoop>
#include <QTimer>

#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::FixedTrack;
using p1::navigation::RouteTrackBuilder;
using p1::navigation::RouteTrackOptions;
using p1::navigation::NavigationSession;

GeoCoordinate wgs84(double latDeg, double lonDeg) {
    return GeoCoordinate{CoordinateSystem::WGS84, latDeg, lonDeg, {}};
}

// 纬度方向：0.002° ≈ 222.64 m（WGS84 米/度纬度 111320 近似口径，期望值可手算）。
class RouteTrackBuilderTests : public QObject {
    Q_OBJECT

private slots:
    // 直线（纯纬度方向）：等距采样 + 末点强制包含 + 时间戳严格递增。
    void straightLineSampling() {
        RouteTrackOptions options;
        options.stepM = 15.0;
        options.speedMps = 8.33;
        options.startTimestampMs = 1767225600000LL;
        const auto track = RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.900, 116.400), wgs84(39.902, 116.400)}, options,
            QStringLiteral("straight"));
        QVERIFY(track.has_value());

        // 总长 ≈ 222.64 m：整步 15 m 采样 0..210（15 帧）+ 末点 222.64 → 16 帧。
        QCOMPARE(track->frames.size(), std::size_t{16});
        // 首帧 = 起点，末帧 = 终点（纬度方向往返换算守恒）。
        QVERIFY(qFuzzyCompare(track->frames.front().coordinate.latitudeDeg, 39.900));
        QVERIFY(qFuzzyCompare(track->frames.back().coordinate.latitudeDeg, 39.902));
        QVERIFY(qFuzzyCompare(track->frames.front().coordinate.longitudeDeg, 116.400));
        // 帧间沿程距离 ≈ 15 m（经度不变，只比纬度差）。
        const double metresPerDegLat = options.metresPerDegLat;
        for (std::size_t i = 1; i + 1 < track->frames.size(); ++i) {
            const double deltaM = (track->frames[i].coordinate.latitudeDeg -
                                   track->frames[i - 1].coordinate.latitudeDeg) *
                                  metresPerDegLat;
            QVERIFY(std::abs(deltaM - 15.0) < 1e-6);
        }
        // 时间戳严格递增；步长 = llround(15/8.33*1000) = 1801 ms。
        for (std::size_t i = 1; i < track->frames.size(); ++i) {
            QVERIFY(track->frames[i].timestampMs > track->frames[i - 1].timestampMs);
            QCOMPARE(track->frames[i].timestampMs - track->frames[i - 1].timestampMs,
                     qint64{1801});
        }
        QCOMPARE(track->frames.front().timestampMs, 1767225600000LL);
        // 样本元数据：Mock 来源、精度、数据版本。
        QCOMPARE(track->frames.front().source, SourceKind::Mock);
        QCOMPARE(track->frames.front().horizontalAccuracyM, 5.0);
        QCOMPARE(track->dataVersion, QStringLiteral("v1"));
    }

    // 折线（L 形，经度方向）：跨段插值正确、末点 = 终点、整除时末点不重复。
    void polylineAcrossSegments() {
        // L 形：先纯经度 0.002°（≈170.8 m @39.9°），再纯纬度 0.002°（≈222.6 m）。
        const double metresPerDegLon = 111320.0 * std::cos(39.9 * M_PI / 180.0);
        const auto track = RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.900, 116.400), wgs84(39.900, 116.402), wgs84(39.902, 116.402)},
            RouteTrackOptions{}, QStringLiteral("l-shape"));
        QVERIFY(track.has_value());
        QVERIFY(track->frames.size() >= 2);
        // 末帧 = 终点；首帧 = 起点。
        QVERIFY(qFuzzyCompare(track->frames.back().coordinate.latitudeDeg, 39.902));
        QVERIFY(qFuzzyCompare(track->frames.back().coordinate.longitudeDeg, 116.402));
        // 整步长度：步长 15 m 是否整除总长（≈393.4 m）都不应产生重复末帧——
        // 相邻两帧位置不重合（末帧守卫）。
        for (std::size_t i = 1; i < track->frames.size(); ++i) {
            const double dLat = (track->frames[i].coordinate.latitudeDeg -
                                 track->frames[i - 1].coordinate.latitudeDeg) * 111320.0;
            const double dLon = (track->frames[i].coordinate.longitudeDeg -
                                 track->frames[i - 1].coordinate.longitudeDeg) *
                                metresPerDegLon;
            QVERIFY(std::sqrt(dLat * dLat + dLon * dLon) > 1e-9);
        }
        // 每帧弧长位置恒为 step 的整数倍（全局等距采样）；相邻帧的直线弦长
        // 在拐角处自然 < step（跨角弦长），故只断言弦长 ≤ step、且不重合。
        for (std::size_t i = 1; i < track->frames.size(); ++i) {
            const double dLat = (track->frames[i].coordinate.latitudeDeg -
                                 track->frames[i - 1].coordinate.latitudeDeg) * 111320.0;
            const double dLon = (track->frames[i].coordinate.longitudeDeg -
                                 track->frames[i - 1].coordinate.longitudeDeg) *
                                metresPerDegLon;
            const double segM = std::sqrt(dLat * dLat + dLon * dLon);
            QVERIFY2(segM > 1e-9 && segM <= 15.0 + 1e-6,
                     qPrintable(QStringLiteral("frame %1: %2 m").arg(i).arg(segM, 0, 'f', 12)));
        }
    }

    // 非法输入拒绝：顶点不足、坐标非法/越界、参数越界、坐标系不符、重合折线。
    void inputValidation() {
        const RouteTrackOptions defaults;
        QVERIFY(!RouteTrackBuilder::buildFromPolyline({}, defaults, QStringLiteral("x")));
        QVERIFY(!RouteTrackBuilder::buildFromPolyline({wgs84(39.9, 116.4)}, defaults,
                                                      QStringLiteral("x")));
        // 非有限/越界坐标。
        GeoCoordinate bad = wgs84(std::numeric_limits<double>::quiet_NaN(), 116.4);
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), bad}, defaults, QStringLiteral("x")));
        bad = wgs84(95.0, 116.4);
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), bad}, defaults, QStringLiteral("x")));
        // 坐标系不符。
        GeoCoordinate wrongCrs = wgs84(39.9, 116.5);
        wrongCrs.crs = CoordinateSystem::GCJ02;
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), wrongCrs}, defaults, QStringLiteral("x")));
        // 参数越界。
        RouteTrackOptions badStep;
        badStep.stepM = 0.0;
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), wgs84(39.9, 116.5)}, badStep, QStringLiteral("x")));
        RouteTrackOptions badSpeed;
        badSpeed.speedMps = -1.0;
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), wgs84(39.9, 116.5)}, badSpeed, QStringLiteral("x")));
        // 全部顶点重合（总长 0）。
        QVERIFY(!RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.9, 116.4), wgs84(39.9, 116.4)}, defaults, QStringLiteral("x")));
    }

    // 与会话联通：路线轨迹 → startSimulated → 沿线回放（首帧 = 路线起点）。
    void integratesWithSession() {
        NavigationSession session;
        // 脚本化匹配：沿线行驶（偏离 0、沿程按帧推进）。
        QObject::connect(&session, &NavigationSession::mapMatchRequested,
                         [&session](const MapMatchRequest& m) {
                             MapMatchResult r;
                             r.requestId = m.requestId;
                             r.locationSeq = m.locationSeq;
                             r.distanceToRouteM = 0.5;
                             session.mapMatchReady(r);
                         });

        const auto built = RouteTrackBuilder::buildFromPolyline(
            {wgs84(39.900, 116.400), wgs84(39.902, 116.400)}, RouteTrackOptions{},
            QStringLiteral("route-track"));
        QVERIFY(built.has_value());

        session.mockSource()->setStepIntervalMs(50); // 16 帧 × 50 ms ≈ 0.8 s 回放完
        QVERIFY(session.startSimulated(makeRequest(), *built) != 0);
        QVERIFY(waitFor([&] { return session.status() == NavigationStatus::Navigating; }));
        // 回放推进：快照当前位置逐步接近终点（最后一帧 = 39.902）。
        QVERIFY(waitFor([&] {
            const auto s = session.snapshot();
            return s.currentPosition.has_value() &&
                   s.currentPosition->coordinate.latitudeDeg > 39.9019;
        }, 8000));
        session.stop();
    }

private:
    static RoutePlanRequest makeRequest() {
        RoutePlanRequest request;
        request.origin = wgs84(39.900, 116.400);
        request.destination = wgs84(39.902, 116.400);
        request.dataVersion = QStringLiteral("v1");
        return request;
    }

    template <typename Pred>
    static bool waitFor(const Pred& pred, int timeoutMs = 5000) {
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
};

} // namespace

QTEST_MAIN(RouteTrackBuilderTests)
#include "RouteTrackBuilderTests.moc"
