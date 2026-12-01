#pragma once
// 4 号第 3 次作业：规划路线折线 → 模拟回放轨迹（RouteTrackBuilder）。
//
// 用途：把"沿规划路线行驶"接到 NavigationSession 的模拟导航上——
// 5 号界面/1 号装配层拿到 3 号 RoutePlanner 的路线几何（折线顶点）后，
// 经本构造器转成 FixedTrack，即可 startSimulated() 全链路驱动状态机。
// 折线来源由调用方决定（真实 A* 结果、样例路网、手工构造均可），本类不关心。
//
// 确定性：同一输入恒得同一输出（无随机数、无墙钟），期望值可手算；
// seq/sessionId/trackFrame 仍由 MockLocationSource 回放时填写（FixedTrack 约定）。
//
// 投影口径：等距圆柱（复用 GeoProjector 的形状，原点取折线首点）。
// 这是模拟回放用途的近似投影（全程 ≤ 数公里的演示场景），与 3 号
// 路网节点的 1e-6 m 精确匹配口径无关——回放样本不需要落在图节点上。
// 米/度比例显式可配（缺省 WGS84 常用近似值），不做隐含投影。
#include "contracts/LocationTypes.h"
#include "navigation/FixedTrackLoader.h"

#include <QString>
#include <vector>

namespace p1::navigation {

struct RouteTrackOptions {
    double stepM = 15.0;        // 沿线采样步长（米，>0）；末点强制包含
    double speedMps = 8.33;     // 时间戳步长 = stepM / speedMps（>0）
    qint64 startTimestampMs = 1767225600000LL; // 首帧时间戳（>0，帧间严格递增）
    double horizontalAccuracyM = 5.0;          // 每帧水平精度（须 ≤ 状态机 50 m 阈值才参与判定）
    double metresPerDegLat = 111320.0;         // 米/度纬度（>0）
    QString dataVersion = QStringLiteral("v1");
};

class RouteTrackBuilder final {
public:
    // WGS84 折线（≥2 个有限顶点）→ 沿线等距采样的回放轨迹。
    // 非法输入返回 std::nullopt（不抛异常、不静默裁剪）：顶点数 <2、坐标非法/
    // 越界（|lat|>90、|lon|>180）、stepM/speedMps/metresPerDegLat ≤ 0。
    static std::optional<FixedTrack> buildFromPolyline(
        const std::vector<p1::contracts::GeoCoordinate>& polylineWGS84,
        const RouteTrackOptions& options,
        const QString& sourceName);
};

} // namespace p1::navigation
