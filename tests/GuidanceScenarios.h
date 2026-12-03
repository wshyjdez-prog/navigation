#pragma once
// 1 号：转弯识别的带标注合成场景（DEC-20261202-1-guidance-maneuver-01 试验数据，现作回归测试）。
// 坐标为原点 (30.5°N, 114.3°E) 处的局部米制偏移，按球面近似换算为经纬度——仅用于构造测试数据，
// 不参与被测算法。每个场景给出 OSM 路网、起终点与期望机动点（沿线里程、动作）。
#include "contracts/NavigationTypes.h"

#include <QByteArray>
#include <QPointF>
#include <QString>
#include <QVector>

#include <cmath>
#include <initializer_list>
#include <utility>

namespace p1::test {

struct ExpectedManeuver {
    double atM;  // approximate route distance of the maneuver
    contracts::GuidanceKind kind;
};

struct GuidanceScenario {
    QString name;
    QByteArray osm;
    QPointF start, end;  // x=longitude, y=latitude
    QVector<ExpectedManeuver> expected;
};

class OsmBuilder {
public:
    static constexpr double lat0 = 30.5, lon0 = 114.3;
    static QPointF geo(double xM, double yM) {
        const double lat = lat0 + yM / 111320.0;
        return {lon0 + xM / (111320.0 * std::cos(lat0 * 3.14159265358979323846 / 180.0)), lat};
    }
    int node(double xM, double yM) {
        const auto g = geo(xM, yM);
        nodes_ += QString("<node id='%1' lat='%2' lon='%3'/>").arg(++lastNode_).arg(g.y(), 0, 'f', 9).arg(g.x(), 0, 'f', 9).toUtf8();
        return lastNode_;
    }
    void way(std::initializer_list<int> refs, const char* name, bool oneway = false, const char* highway = "residential",
             const char* maxspeed = nullptr) {
        ways_ += "<way id='" + QByteArray::number(++lastWay_) + "'>";
        for (int r : refs) ways_ += "<nd ref='" + QByteArray::number(r) + "'/>";
        ways_ += "<tag k='highway' v='" + QByteArray(highway) + "'/><tag k='name' v='" + QByteArray(name) + "'/>";
        if (oneway) ways_ += "<tag k='oneway' v='yes'/>";
        if (maxspeed) ways_ += "<tag k='maxspeed' v='" + QByteArray(maxspeed) + "'/>";
        ways_ += "</way>";
    }
    void way(const QVector<int>& refs, const char* name, bool oneway = false) {
        ways_ += "<way id='" + QByteArray::number(++lastWay_) + "'>";
        for (int r : refs) ways_ += "<nd ref='" + QByteArray::number(r) + "'/>";
        ways_ += "<tag k='highway' v='residential'/><tag k='name' v='" + QByteArray(name) + "'/>";
        if (oneway) ways_ += "<tag k='oneway' v='yes'/>";
        ways_ += "</way>";
    }
    QByteArray xml() const { return "<osm version='0.6'>" + nodes_ + ways_ + "</osm>"; }

private:
    QByteArray nodes_, ways_;
    int lastNode_ = 0, lastWay_ = 100;
};

inline QVector<GuidanceScenario> guidanceScenarios() {
    using K = contracts::GuidanceKind;
    QVector<GuidanceScenario> all;
    {   // S1 grid: east 300 m, left (north) 300 m, right (east) 200 m; all 4-way junctions.
        OsmBuilder b;
        const int a0 = b.node(0, 0), a1 = b.node(300, 0), a2 = b.node(600, 0);
        const int s1 = b.node(300, -150), m1 = b.node(300, 300), n1 = b.node(300, 450);
        const int w2 = b.node(150, 300), e2 = b.node(500, 300), e3 = b.node(700, 300);
        b.way({a0, a1, a2}, "东西一路");
        b.way({s1, a1, m1, n1}, "南北路");
        b.way({w2, m1, e2, e3}, "东西二路");
        all.append({"S1 网格左转再右转", b.xml(), b.geo(0, 0), b.geo(500, 300),
                    {{300, K::TurnLeft}, {600, K::TurnRight}}});
    }
    {   // S2 winding road, no junction: ±35° bends every 40 m.
        OsmBuilder b;
        QVector<int> refs;
        double x = 0, y = 0, heading = 90;  // degrees, 0 = north
        refs.append(b.node(x, y));
        for (int i = 0; i < 15; ++i) {
            heading += (i % 2 ? -35.0 : 35.0);
            x += 40 * std::sin(heading * 3.14159265358979323846 / 180.0);
            y += 40 * std::cos(heading * 3.14159265358979323846 / 180.0);
            refs.append(b.node(x, y));
        }
        b.way(refs, "盘山路");
        all.append({"S2 弯曲道路无路口", b.xml(), b.geo(0, 0), b.geo(x, y), {}});
    }
    {   // S3 straight through three 4-way junctions.
        OsmBuilder b;
        QVector<int> main;
        for (int i = 0; i <= 4; ++i) main.append(b.node(i * 150.0, 0));
        b.way(main, "直行大道");
        for (int i = 1; i <= 3; ++i) b.way({b.node(i * 150.0, -100), main[i], b.node(i * 150.0, 100)}, "横街");
        all.append({"S3 直行穿过路口", b.xml(), b.geo(0, 0), b.geo(600, 0), {}});
    }
    {   // S4 Y-fork: branches at +25° (right) and -25° (left); the route takes the right one.
        OsmBuilder b;
        const int a = b.node(0, 0), f = b.node(300, 0);
        const double r = 25 * 3.14159265358979323846 / 180.0;
        const int right = b.node(300 + 300 * std::cos(r), -300 * std::sin(r));
        const int left = b.node(300 + 300 * std::cos(r), 300 * std::sin(r));
        b.way({a, f}, "主干路");
        b.way({f, right}, "右支路");
        b.way({f, left}, "左支路");
        all.append({"S4 Y 形岔路靠右", b.xml(), b.geo(0, 0), b.geo(300 + 300 * std::cos(r), -300 * std::sin(r)),
                    {{300, K::SlightRight}}});
    }
    {   // S5 left turn onto a divided road: two one-way carriageways 12 m apart.
        OsmBuilder b;
        const int a = b.node(0, 0), near = b.node(300, 0), far = b.node(312, 0);
        const int nearS = b.node(300, -200), nearN = b.node(300, 200), farS = b.node(312, -200), farN = b.node(312, 300);
        b.way({a, near, far}, "进场路");
        b.way({nearN, near, nearS}, "滨江大道", true);  // southbound
        b.way({farS, far, farN}, "滨江大道", true);     // northbound
        all.append({"S5 分隔道路左转", b.xml(), b.geo(0, 0), b.geo(312, 300), {{300, K::TurnLeft}}});
    }
    {   // S6 sharp right: 140° back to the south-west at a 3-way junction.
        OsmBuilder b;
        const int a = b.node(0, 0), j = b.node(300, 0), c = b.node(500, 0);
        const double t = 140 * 3.14159265358979323846 / 180.0;  // heading change to the right
        const double heading = (90 + 140) * 3.14159265358979323846 / 180.0;
        const int s = b.node(300 + 250 * std::sin(heading), 250 * std::cos(heading));
        Q_UNUSED(t);
        b.way({a, j, c}, "东路");
        b.way({j, s}, "折返路");
        all.append({"S6 向右急转", b.xml(), b.geo(0, 0), b.geo(300 + 250 * std::sin(heading), 250 * std::cos(heading)),
                    {{300, K::SharpRight}}});
    }
    {   // S7 winding road with side streets at the bends; the route stays on the winding road.
        OsmBuilder b;
        QVector<int> refs;
        double x = 0, y = 0, heading = 90;
        refs.append(b.node(x, y));
        for (int i = 0; i < 10; ++i) {
            heading += (i % 2 ? -30.0 : 30.0);
            x += 60 * std::sin(heading * 3.14159265358979323846 / 180.0);
            y += 60 * std::cos(heading * 3.14159265358979323846 / 180.0);
            refs.append(b.node(x, y));
            if (i % 2 == 0 && i < 9) b.way({refs.back(), b.node(x + 40, y + 70)}, "支巷");
        }
        b.way(refs, "沿河路");
        all.append({"S7 弯路带支巷（不应播转弯）", b.xml(), b.geo(0, 0), b.geo(x, y), {}});
    }
    return all;
}

} // namespace p1::test
