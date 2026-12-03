// 4 号：偏离量/沿程距离计算（方案 B 过渡，Boost.Geometry）单元测试。
// 覆盖：无路线/非法折线/非法定位点的"无证据"路径；沿线点零级距离；横向偏移
// 20 m 的量值（偏航判定阈值 15 m 之上）；段外取端点距离（oracle：与
// SphericalGeometry::haversineM 点到端点距离一致）；多段折线取最近段；
// 确定性（同输入恒同输出）。口径断言容差 1 m（cross_track 为大圆弧段垂距，
// 与平行线偏移存在毫米级差异，见 RouteDeviationCalculator.h）。
// 2026-12-03 二次修复增：projectOntoPolyline 沿程/垂足（段内/段外/线前/
// 求沿线 oracle）与 rerouteConnectBackPolyline 回连合成（偏航可再触发的
// 几何基础，见 GuidanceRoutePlanner/NavigationSession 同批修复）。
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

    // ── projectOntoPolyline：沿程距离与垂足（2026-12-03 二次修复） ──────────

    // 段内投影：横向 20 m 偏移点，沿程 ≈ 路线中点（oracle：haversine 起点到
    // 垂足的弧长），垂足 ≈ (39.9000, 116.4050)（正下/上方）。
    void projectionAlongAndFootInSegment() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        const auto p = calc.projectOntoRoute(wgs(39.9000 + 20.0 / 111195.0, 116.4050));
        QVERIFY(p.has_value());
        const double expectedAlong = p1::navigation::haversineM(
            wgs(39.9000, 116.4000), wgs(39.9000, 116.4050));
        QVERIFY(std::fabs(p->alongRouteDistanceM - expectedAlong) < 1.0);
        QVERIFY(std::fabs(p->footPoint.latitudeDeg - 39.9000) < 1e-6);
        QVERIFY(std::fabs(p->footPoint.longitudeDeg - 116.4050) < 1e-6);
        QVERIFY(std::fabs(p->deviationM - 20.0) < 1.0);
        QCOMPARE(p->segmentIndex, std::size_t{0});
    }

    // 线前/线后（垂足在段外）：沿程取 0 / 全长，垂足取起点 / 终点——
    // 与 cross_track 段外端点退化语义一致（到不了"到达"的反向保护：沿程
    // 不得越过全长，剩余距离不为负）。
    void projectionClampsToPolylineEnds() {
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(eastWestRoute()));
        // 线前：起点正西 0.002°（~171 m）。
        const auto before = calc.projectOntoRoute(wgs(39.9000, 116.3980));
        QVERIFY(before.has_value());
        QCOMPARE(before->alongRouteDistanceM, 0.0);
        QVERIFY(std::fabs(before->footPoint.longitudeDeg - 116.4000) < 1e-9);
        // 线后：终点正东 0.002°（~171 m）。
        const auto after = calc.projectOntoRoute(wgs(39.9000, 116.4120));
        QVERIFY(after.has_value());
        const double total = p1::navigation::haversineM(wgs(39.9000, 116.4000),
                                                        wgs(39.9000, 116.4100));
        QVERIFY(std::fabs(after->alongRouteDistanceM - total) < 1.0);
        QVERIFY(std::fabs(after->footPoint.longitudeDeg - 116.4100) < 1e-9);
    }

    // 无路线/非法输入与 deviationM 同口径（投影整体无证据）。
    void projectionInvalidYieldsNoEvidence() {
        RouteDeviationCalculator calc;
        QVERIFY(!calc.projectOntoRoute(wgs(39.9002, 116.4050)).has_value());
        QVERIFY(calc.setRoute(eastWestRoute()));
        GeoCoordinate gcj = wgs(39.9002, 116.4050);
        gcj.crs = CoordinateSystem::GCJ02;
        QVERIFY(!calc.projectOntoRoute(gcj).has_value());
    }

    // 多段折线沿程：L 形拐点后的点，沿程 = 东向段全长 + 北向段内弧长（oracle：
    // 逐段 haversine 累计）；垂足在北向段上。测试点横向偏移取北向段东侧 ~5 m
    // （0.00006° 经度），对东向段（其终点在 116.4100，测试点在其东侧仅 ~5 m
    // 的沿线延伸方向）仍明显更近北向段——沿程应落在北向段内（> 东向段全长）。
    void projectionAlongOnMultiSegment() {
        RouteDeviationCalculator calc;
        const std::vector<GeoCoordinate> route = {wgs(39.9000, 116.4000),
                                                  wgs(39.9000, 116.4100),
                                                  wgs(39.9010, 116.4100)};
        QVERIFY(calc.setRoute(route));
        const auto p = calc.projectOntoRoute(wgs(39.9005, 116.41006));
        QVERIFY(p.has_value());
        const double leg1 = p1::navigation::haversineM(wgs(39.9000, 116.4000),
                                                        wgs(39.9000, 116.4100));
        const double leg2 = p1::navigation::haversineM(wgs(39.9000, 116.4100),
                                                        wgs(39.9005, 116.4100));
        QVERIFY(p->alongRouteDistanceM > leg1); // 沿程越过东向段进入北向段
        QVERIFY(std::fabs(p->alongRouteDistanceM - (leg1 + leg2)) < 1.0);
        QVERIFY(std::fabs(p->footPoint.latitudeDeg - 39.9005) < 1e-6);
        QVERIFY(std::fabs(p->footPoint.longitudeDeg - 116.4100) < 1e-6);
        QCOMPARE(p->segmentIndex, std::size_t{1});
    }

    // ── rerouteConnectBackPolyline：重算回连合成（2026-12-03 二次修复） ──────

    // 合成形状：[偏航点, 垂足(回连), 原路线剩余顶点]——首点即偏航点，末点
    // 即原路线终点（剩余部分不丢），中间垂足落回原折线。
    void connectBackPolylineShape() {
        const std::vector<GeoCoordinate> route = {wgs(39.9000, 116.4000),
                                                  wgs(39.9005, 116.4000),
                                                  wgs(39.9010, 116.4000)};
        // 偏航点：路线中段东侧 ~25.6 m（0.0003° 经度）。
        const auto polyline = p1::navigation::rerouteConnectBackPolyline(
            route, wgs(39.90025, 116.4003));
        QVERIFY(polyline.size() >= 3);
        QVERIFY(std::fabs(polyline.front().latitudeDeg - 39.90025) < 1e-9);
        QVERIFY(std::fabs(polyline.front().longitudeDeg - 116.4003) < 1e-9);
        // 垂足回到原折线经度 116.4000。
        QVERIFY(std::fabs(polyline[1].longitudeDeg - 116.4000) < 1e-6);
        // 末点 = 原路线终点。
        QVERIFY(std::fabs(polyline.back().latitudeDeg - 39.9010) < 1e-9);
        // 合成折线可作为投影路线（证据连续）：沿线点零偏离。
        RouteDeviationCalculator calc;
        QVERIFY(calc.setRoute(polyline));
        const auto dev = calc.deviationM(wgs(39.9008, 116.4000));
        QVERIFY(dev.has_value());
        QVERIFY(*dev < 0.05);
    }

    // 非法输入：折线非法 / 偏航点非法 → 空（调用方按"无几何"处理）。
    void connectBackPolylineInvalid() {
        QVERIFY(p1::navigation::rerouteConnectBackPolyline({}, wgs(39.9, 116.4)).empty());
        QVERIFY(p1::navigation::rerouteConnectBackPolyline({wgs(39.9, 116.4)},
                                                           wgs(39.9, 116.4))
                    .empty());
        GeoCoordinate gcj = wgs(39.90025, 116.4003);
        gcj.crs = CoordinateSystem::GCJ02;
        QVERIFY(p1::navigation::rerouteConnectBackPolyline(
                    {wgs(39.9000, 116.4000), wgs(39.9010, 116.4000)}, gcj)
                    .empty());
    }
};

QTEST_MAIN(RouteDeviationCalculatorTests)
#include "RouteDeviationCalculatorTests.moc"
