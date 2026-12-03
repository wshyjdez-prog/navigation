#pragma once
// 4 号：偏离量/沿程距离计算（方案 B 过渡实现，Boost.Geometry）。
//
// 背景与边界（docs/navigation-session-integration.md 第 4 节）：
//   - 偏离量与沿程距离按既定分工归 3 号（MapMatchResult::distanceToRouteM /
//     alongRouteDistanceM，OffRouteDetector.h 与状态机推进的输入约定）；3 号
//     FMM 实现明确不填这两个值，且单次约 47 s 不适合逐帧调用。
//   - 经用户 2026-12-03 指示采用方案 B（过渡）：4 号侧用 Boost.Geometry 计算
//     "当前定位点到当前路线折线"的投影——横向偏离（偏航/回归判定证据）与
//     沿程距离（引导推进/剩余距离/到达判定证据，2026-12-03 二次修复补齐）。
//     判定逻辑与阈值仍在 OffRouteDetector / NavigationStateMachine，本类只提供证据。
//   - 3 号提供方案 A 快速"点到路线投影"接口后，替换本类（契约入口不变：
//     仍是 mapMatchReady 的两个字段）。
//
// 口径：与 SphericalGeometry / 1 号 roadmodel 同库同半径——Boost.Geometry
// haversine/cross_track/azimuth，R = 6371008.8 m（IUGG 平均球，BSL-1.0，未改源码）。
//
// 语义（点到折线投影）：
//   - 横向距离 = 各段"点到段"距离的最小值；cross_track 为球面点到大圆弧段的
//     垂距（垂足在段外时取到较近端点的距离）。定位点恰在平行于段的纬线上时
//     与大圆弧存在毫米级差异（60°N、0.01° 段实测约 12 mm），远小于 15 m 判定阈值。
//   - 沿程距离 = 路线起点沿折线累计弧长到垂足（垂足在段外时取段端点）；
//     垂足在段内时按球面三角精确换算（aviation formulary：
//     along = R·acos(cos(d13/R)/cos(cross/R))），与横向垂距正交分解自洽。
//   - 垂足点（footPoint）：折线上的最近点（段内球面线性插值，段外取端点），
//     供重算回连折线合成（rerouteConnectBackPolyline）。
//
// 确定性：纯函数、无状态副作用，同一输入恒得同一输出（回放与测试可复算）。
// 线程：只读计算，可在任意线程调用（当前仅在会话/控制器线程与规划工作线程使用）。
#include "contracts/LocationTypes.h"

#include <optional>
#include <vector>

namespace p1::navigation {

// 点到折线的投影结果（全部证据一次给出，见文件头语义说明）。
struct RouteProjection {
    double deviationM = 0.0;          // 横向：点到折线的最近距离（米）
    double alongRouteDistanceM = 0.0; // 沿程：路线起点到垂足的累计弧长（米）
    p1::contracts::GeoCoordinate footPoint{}; // 折线上的最近点（垂足或端点）
    std::size_t segmentIndex = 0;     // 最近段下标（footPoint 所在段）
};

// 无状态投影：任意折线 + 定位点（会话内置源与重算合成共用）。
// 折线 <2 点 / 含非 WGS84 / 含非有限值，或定位点非法 → nullopt。
std::optional<RouteProjection> projectOntoPolyline(
    const std::vector<p1::contracts::GeoCoordinate>& polyline,
    const p1::contracts::GeoCoordinate& position);

// 重算回连折线合成（桩/演示路径用，2026-12-03 二次修复）：偏航重算的新路线
// 无几何时，按"偏航点 → 投影垂足（回连）→ 原路线剩余顶点"合成一条几何，
// 使重算后偏离量/沿程证据连续（偏航可再次触发、引导可继续推进）。
// 原路线非法 / 投影失败 → 空（调用方按"无几何"处理）。
std::vector<p1::contracts::GeoCoordinate> rerouteConnectBackPolyline(
    const std::vector<p1::contracts::GeoCoordinate>& route,
    const p1::contracts::GeoCoordinate& origin);

class RouteDeviationCalculator final {
public:
    // 设置当前路线折线（WGS84 顶点）。非法输入（<2 点 / 含非 WGS84 / 含非有限值）
    // 一律视为"无路线"：清除并返回 false，不静默降级为部分可用。
    bool setRoute(const std::vector<p1::contracts::GeoCoordinate>& polyline);

    // 清除路线（新开程 / 重算后的新路线无几何 / 停止导航时调用）。
    void clearRoute();

    bool hasRoute() const { return route_.has_value(); }

    // 定位点（须 WGS84 且有限）到当前路线折线的投影（横向 + 沿程 + 垂足）。
    // 无路线或输入非法返回空（调用方按"无证据"处理，不参与偏航/推进判定）。
    std::optional<RouteProjection> projectOntoRoute(
        const p1::contracts::GeoCoordinate& position) const;

    // 横向偏离（米）：projectOntoRoute 的单字段便捷入口（语义同上）。
    std::optional<double> deviationM(const p1::contracts::GeoCoordinate& position) const;

private:
    // 经 setRoute 校验后恒为"≥2 个合法 WGS84 顶点"。
    std::optional<std::vector<p1::contracts::GeoCoordinate>> route_;
};

} // namespace p1::navigation
