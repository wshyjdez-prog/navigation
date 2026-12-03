// 4 号第 3 次作业：转向引导生成实现。算法与口径见头文件说明。
//
// 几何原语（开源，方案 B 的"开源算法"落点，2026-12-02 修复轮收敛到
// navigation/SphericalGeometry.{h,cpp} 统一入口）：
//   - Boost.Geometry haversine 球面距离（R = 6371008.8 m，与 1 号 roadmodel
//     同口径，BSL-1.0；源码未修改）。
//   - 段方位角：球面初始方位角（initial bearing）标准公式。
#include "navigation/GuidanceGenerator.h"

#include "navigation/SphericalGeometry.h"

#include <cmath>

namespace p1::navigation {

namespace {
using contracts::GeoCoordinate;
using contracts::GuidanceInstruction;
using contracts::GuidanceKind;

// 方位角变化归一化到 (-180, 180]：正值 = 顺时针（右转）。
double normalizedDeltaDeg(double from, double to) {
    double d = to - from;
    while (d > 180.0) d -= 360.0;
    while (d <= -180.0) d += 360.0;
    return d;
}

GuidanceKind classify(double absDeltaDeg, const GuidanceThresholds& t) {
    if (absDeltaDeg < t.continueMaxDeg) return GuidanceKind::ContinueStraight;
    if (absDeltaDeg < t.slightMaxDeg) return GuidanceKind::SlightRight; // 占位，方向由调用方替换
    if (absDeltaDeg < t.turnMaxDeg) return GuidanceKind::TurnRight;
    if (absDeltaDeg < t.sharpMaxDeg) return GuidanceKind::SharpRight;
    return GuidanceKind::UTurn;
}

// 与 GuidanceKind 对应的引导文本（语音/UI 共用，契约字段说明）。
QString guidanceText(GuidanceKind kind) {
    switch (kind) {
    case GuidanceKind::Depart: return QStringLiteral("出发");
    case GuidanceKind::ContinueStraight: return QStringLiteral("沿当前道路直行");
    case GuidanceKind::TurnLeft: return QStringLiteral("左转");
    case GuidanceKind::TurnRight: return QStringLiteral("右转");
    case GuidanceKind::SlightLeft: return QStringLiteral("稍向左");
    case GuidanceKind::SlightRight: return QStringLiteral("稍向右");
    case GuidanceKind::SharpLeft: return QStringLiteral("向左急转");
    case GuidanceKind::SharpRight: return QStringLiteral("向右急转");
    case GuidanceKind::UTurn: return QStringLiteral("掉头");
    case GuidanceKind::ArriveDestination: return QStringLiteral("到达目的地");
    default: return QStringLiteral("沿路线行驶");
    }
}

bool isValidPolyline(const std::vector<GeoCoordinate>& polyline) {
    if (polyline.size() < 2) return false;
    for (const auto& p : polyline) {
        if (p.crs != contracts::CoordinateSystem::WGS84) return false;
        if (!(std::abs(p.latitudeDeg) <= 90.0 && p.longitudeDeg >= -180.0 &&
              p.longitudeDeg <= 180.0))
            return false;
    }
    return true;
}

} // namespace

std::optional<std::vector<GuidanceInstruction>>
GuidanceGenerator::generate(const std::vector<GeoCoordinate>& polyline,
                            const GuidanceThresholds& thresholds) {
    if (!isValidPolyline(polyline)) return std::nullopt;

    const std::size_t n = polyline.size();

    // ── 段长与方位角（Boost.Geometry haversine；方位角标准公式） ────────────────
    std::vector<double> segM(n - 1, 0.0);    // 第 i 段 = 顶点 i → i+1
    std::vector<double> segBearing(n - 1, 0.0);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        segM[i] = haversineM(polyline[i], polyline[i + 1]);
        segBearing[i] = sphericalBearingDeg(polyline[i], polyline[i + 1]);
    }
    // 全长（引导沿程距离口径）。
    std::vector<double> cumulative(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) cumulative[i] = cumulative[i - 1] + segM[i - 1];

    // ── 短段并段（2026-12-02 修复：由"跳过顶点"改为真并段） ─────────────────────
    // 由短段（< minSegmentM）连接的连续顶点归为一个"簇"：真实路网折线在路口
    // 常有米级短段，若直接跳过其顶点会把整个转向一起丢掉（漏报）。并段语义：
    //   - 簇间连接段必为长段（簇在非短段处切开）；
    //   - 内部簇 j 的入方位 = 进入簇的长段方位（segBearing[簇 j-1 出口]）；
    //     出方位 = 离开簇的长段方位（segBearing[簇 j 出口]）；
    //   - 机动点沿程距离 = 簇入口顶点的累计弧长（转角发生在簇内，跨度 ≤ 短段）。
    // 无短段时每个顶点自成簇，行为与逐顶点判定完全一致（既有手算期望不变）。
    std::vector<std::size_t> clusterId(n, 0);
    std::size_t clusters = 1;
    for (std::size_t i = 1; i < n; ++i) {
        if (segM[i - 1] >= thresholds.minSegmentM) ++clusters; // 长段处切簇
        clusterId[i] = clusters - 1;
    }
    std::vector<std::size_t> clusterEntry(clusters, 0);
    std::vector<std::size_t> clusterExit(clusters, 0);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t c = clusterId[i];
        if (i == 0 || clusterId[i - 1] != c) clusterEntry[c] = i; // 簇首
        clusterExit[c] = i;                                        // 簇尾
    }

    // ── 指令序列：出发 → 各机动点 → 到达 ─────────────────────────────────────
    std::vector<GuidanceInstruction> instructions;
    GuidanceInstruction depart;
    depart.kind = GuidanceKind::Depart;
    depart.text = guidanceText(GuidanceKind::Depart);
    depart.distanceToManeuverM = 0.0;
    depart.index = 0;
    instructions.push_back(depart);

    // 内部簇（首/末簇为路线端点）= 潜在机动点。
    for (std::size_t j = 1; j + 1 < clusters; ++j) {
        const double delta =
            normalizedDeltaDeg(segBearing[clusterExit[j - 1]], segBearing[clusterExit[j]]);
        const double absDelta = std::abs(delta);
        if (absDelta < thresholds.straightMaxDeg) continue; // 直行不提示

        GuidanceKind kind = classify(absDelta, thresholds);
        // 方向：Δ > 0 = 顺时针 = 右转；classify 返回的占位 Right 系按左转镜像。
        if (delta < 0.0) {
            switch (kind) {
            case GuidanceKind::SlightRight: kind = GuidanceKind::SlightLeft; break;
            case GuidanceKind::TurnRight: kind = GuidanceKind::TurnLeft; break;
            case GuidanceKind::SharpRight: kind = GuidanceKind::SharpLeft; break;
            default: break; // ContinueStraight / UTurn 无方向镜像
            }
        }
        GuidanceInstruction ins;
        ins.kind = kind;
        ins.text = guidanceText(kind);
        ins.distanceToManeuverM = cumulative[clusterEntry[j]];
        ins.index = static_cast<std::uint32_t>(instructions.size());
        instructions.push_back(ins);
    }

    GuidanceInstruction arrive;
    arrive.kind = GuidanceKind::ArriveDestination;
    arrive.text = guidanceText(GuidanceKind::ArriveDestination);
    arrive.distanceToManeuverM = cumulative.back();
    arrive.index = static_cast<std::uint32_t>(instructions.size());
    instructions.push_back(arrive);

    return instructions;
}

} // namespace p1::navigation
