// 4 号：偏离量计算（方案 B 过渡，Boost.Geometry）单元测试。
// 覆盖：无路线/非法折线/非法定位点的"无证据"路径；沿线点零级距离；横向偏移
// 20 m 的量值（偏航判定阈值 15 m 之上）；段外取端点距离（oracle：与
// SphericalGeometry::haversineM 点到端点距离一致）；多段折线取最近段；
// 确定性（同输入恒同输出）。口径断言容差 1 m（cross_track 为大圆弧段垂距，
// 与平行线偏移存在毫米级差异，见 RouteDeviationCalculator.h）。
#include "navigation/RouteDeviationCalculator.h"
#include "navigation/SphericalGeometry.h"

#include <QtTest>

#include <cmath>
#include <vector>

namespace {

using namespace p1::contracts;
using p1::navigation::RouteDeviationCalculator;

GeoCoordinate wgs(double latDeg, double lonDeg) {
    return GeoCoordinate{CoordinateSystem::WGS84, latDeg, lonDeg, {}};
}

// 东西向直线折线：(39.9000, 116.4000) → (39.9000, 116.4100)，长约 853 m。
std::vector<GeoCoordinate> eastWestRoute() {
    return {wgs(39.9000, 116.4000), wgs(39.9000, 116.4100)};
}

} // namespace

class RouteDeviationCalculatorTests final : public QObject {
    Q_OBJECT

private slots:
    // 无路线 → 无证据（不应答，状态机按"无证据"处理）。
    void noRouteYieldsNoEvidence() {
        RouteDeviationCalculator calc;
        QVERIFY(!calc.hasRoute());
        QVERIFY(!calc.deviationM(wgs(39.9002, 116.4050)).has_value());
    }

    // 非法折线（空/单点/含非 WGS84/含非有限值）拒绝并清除，不静默降级。
    void invalidPolylineIsRejected() {
        RouteDeviationCalculator calc;
        QVERIFY(!calc.setRoute({}));
        QVERIFY(!calc.setRoute({wgs(39.9, 116.4)}));
        GeoCoordinate gcj = wgs(39.9, 116.4);
        gcj.crs = CoordinateSystem::GCJ02;
        QVERIFY(!calc.setRoute({wgs(39.9, 116.4), gcj}));
        GeoCoordinate nonFinite = wgs(39.9, 116.4);
        nonFinite.latitudeDeg = std::nan("");
        QVERIFY(!calc.setRoute({wgs(39.9, 116.4), nonFinite}));
        QVERIFY(!calc.hasRoute());

        // 合法设置后再设非法 → 旧路线同样被清除（不残留伪证据）。
        QVERIFY(calc.setRoute(eastWestRoute()));
        QVERIFY(!calc.setRoute({wgs(39.9, 116.4)}));
        QVERIFY(!calc.hasRoute());
        QVERIFY(!calc.deviationM(wgs(39.9002, 116.4050)).has_value());
    }

    // 非法定位点（非 WGS84 / 非有限值）→ 无证据。
    void invalidPositionYieldsNoEvidence() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        GeoCoordinate gcj = wgs(39.9002, 116.4050);
        gcj.crs = CoordinateSystem::GCJ02;
        QVERIFY(!calc.deviationM(gcj).has_value());
        GeoCoordinate nonFinite = wgs(39.9002, 116.4050);
        nonFinite.longitudeDeg = std::nan("");
        QVERIFY(!calc.deviationM(nonFinite).has_value());
    }

    // 沿线点：与大圆弧段存在毫米级差异，远小于任何判定阈值。
    void onRoutePointIsNearZero() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        const auto deviation = calc.deviationM(wgs(39.9000, 116.4050));
        QVERIFY(deviation.has_value());
        QVERIFY(*deviation < 0.05);
    }

    // 横向偏移 20 m（1° 纬度 ≈ 111195 m）：最近距离 ≈ 20 m，且 > 15 m 阈值。
    void lateralOffsetTwentyMetres() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        const auto deviation = calc.deviationM(wgs(39.9000 + 20.0 / 111195.0, 116.4050));
        QVERIFY(deviation.has_value());
        QVERIFY(std::fabs(*deviation - 20.0) < 1.0);
        QVERIFY(*deviation > 15.0); // 偏航判定阈值之上（>15 m 判超限）
    }

    // 段外点：垂足在段外，距离取到较近端点——与点到端点的 haversine 一致。
    void beyondEndpointMeasuresToEndpoint() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        // 东端点 (39.9000, 116.4100) 外正东 0.002°（约 171 m）。
        const auto deviation = calc.deviationM(wgs(39.9000, 116.4120));
        QVERIFY(deviation.has_value());
        const double expected = p1::navigation::haversineM(wgs(39.9000, 116.4120),
                                                           wgs(39.9000, 116.4100));
        QVERIFY(std::fabs(*deviation - expected) < 1.0);
    }

    // 多段折线（L 形）：取各段最近距离的最小值。
    void multiSegmentRouteTakesMinimum() {
        RouteDeviationCalculator calc;
        // L 形：东向段 (39.9000,116.4000)→(39.9000,116.4100)，再北向段到
        // (39.9010,116.4100)。测试点在北向段东侧 ~25.6 m（0.0003° 经度），
        // 对东向段偏离 ~55 m+ —— 最近距离必须来自北向段。
        const std::vector<GeoCoordinate> route = {wgs(39.9000, 116.4000),
                                                  wgs(39.9000, 116.4100),
                                                  wgs(39.9010, 116.4100)};
        QVERIFY(calc.setRoute(route));
        const auto deviation = calc.deviationM(wgs(39.9005, 116.4103));
        QVERIFY(deviation.has_value());
        const double expected = p1::navigation::haversineM(
            wgs(39.9005, 116.4103), wgs(39.9005, 116.4100));
        QVERIFY(std::fabs(*deviation - expected) < 1.0);
        QVERIFY(*deviation < 30.0); // 来自北向段（东向段会给出 >55 m）
    }

    // 确定性：纯函数，同一输入恒得同一输出（回放/测试可复算）。
    void deterministicForSameInput() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        const auto first = calc.deviationM(wgs(39.9002, 116.4050));
        const auto second = calc.deviationM(wgs(39.9002, 116.4050));
        QVERIFY(first.has_value() && second.has_value());
        QCOMPARE(*first, *second);
    }
};

QTEST_MAIN(RouteDeviationCalculatorTests)
#include "RouteDeviationCalculatorTests.moc"
