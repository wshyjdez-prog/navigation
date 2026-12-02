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
// 弧长与插值口径（2026-12-02 修复轮）：
//   - 段长/累计弧长：Boost.Geometry haversine（R = 6371008.8 m，与
//     GuidanceGenerator、1 号 roadmodel 同口径，经 SphericalGeometry 统一入口）；
//   - 段内插值：度空间线性（演示段长米级，误差可忽略）；
//   - 与 3 号路网节点的 1e-6 m 精确匹配口径无关——回放样本不需落在图节点上。
//
// 帧字段：每帧携带 speedMps（恒 = options.speedMps，匀速回放口径）与
// bearingDeg（所在段球面方位角，正北 0° 顺时针增），供 5 号仪表盘消费；
// 时间戳 = 首帧时间 + 弧长/速度（末帧间隔随实际剩余距离折算）。
#include "contracts/LocationTypes.h"
#include "navigation/FixedTrackLoader.h"

#include <QString>
#include <vector>

namespace p1::navigation {

struct RouteTrackOptions {
    double stepM = 15.0;        // 沿线采样步长（米，>0）；末点强制包含
    double speedMps = 8.33;     // 回放匀速（米/秒，>0）；帧时间戳 = 弧长 / 速度
    qint64 startTimestampMs = 1767225600000LL; // 首帧时间戳（>0，帧间严格递增）
    double horizontalAccuracyM = 5.0;          // 每帧水平精度（须 ≤ 状态机 50 m 阈值才参与判定）
    QString dataVersion = QStringLiteral("v1");
};

class RouteTrackBuilder final {
public:
    // WGS84 折线（≥2 个有限顶点）→ 沿线等距采样的回放轨迹。
    // 非法输入返回 std::nullopt（不抛异常、不静默裁剪）：顶点数 <2、坐标非法/
    // 越界（|lat|>90、|lon|>180）、stepM/speedMps ≤ 0。
    static std::optional<FixedTrack> buildFromPolyline(
        const std::vector<p1::contracts::GeoCoordinate>& polylineWGS84,
        const RouteTrackOptions& options,
        const QString& sourceName);
};

} // namespace p1::navigation
