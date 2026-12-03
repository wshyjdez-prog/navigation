#pragma once
// 4 号：偏离量计算（方案 B 过渡实现，Boost.Geometry）。
//
// 背景与边界（docs/navigation-session-integration.md 第 4 节）：
//   - 偏离量计算按既定分工归 3 号（MapMatchResult::distanceToRouteM，OffRouteDetector.h
//     输入约定）；3 号 FMM 实现明确不填该值，且单次约 47 s 不适合逐帧调用。
//   - 经用户 2026-12-03 指示采用方案 B（过渡）：4 号侧用 Boost.Geometry 计算
//     "当前定位点到当前路线折线"的最近距离，交状态机判定偏航/回归（判定逻辑
//     与阈值仍在 OffRouteDetector，本类只提供证据）。
//   - 3 号提供方案 A 快速"点到路线距离"接口后，替换本类（契约入口不变：
//     仍是 mapMatchReady 的 distanceToRouteM 字段）。
//
// 口径：与 SphericalGeometry / 1 号 roadmodel 同库同半径——Boost.Geometry
// haversine/cross_track 策略，R = 6371008.8 m（IUGG 平均球，BSL-1.0，未改源码）。
//
// 语义：点到折线的距离 = 各段"点到段"距离的最小值；cross_track 为球面点到大圆
// 弧段的垂距（垂足在段外时取到较近端点的距离）。定位点恰在平行于段的纬线上时
// 与大圆弧存在毫米级差异（60°N、0.01° 段实测约 12 mm），远小于 15 m 判定阈值。
//
// 确定性：纯函数、无状态副作用，同一输入恒得同一输出（回放与测试可复算）。
// 线程：只读计算，可在任意线程调用（当前仅在会话/控制器线程使用）。
#include "contracts/LocationTypes.h"

#include <optional>
#include <vector>

namespace p1::navigation {

class RouteDeviationCalculator final {
public:
    // 设置当前路线折线（WGS84 顶点）。非法输入（<2 点 / 含非 WGS84 / 含非有限值）
    // 一律视为"无路线"：清除并返回 false，不静默降级为部分可用。
    bool setRoute(const std::vector<p1::contracts::GeoCoordinate>& polyline);

    // 清除路线（新开程 / 重算后的新路线无几何 / 停止导航时调用）。
    void clearRoute();

    bool hasRoute() const { return route_.has_value(); }

    // 定位点（须 WGS84 且有限）到当前路线折线的最近距离（米）。
    // 无路线或输入非法返回空（调用方按"无证据"处理，不参与偏航判定）。
    std::optional<double> deviationM(const p1::contracts::GeoCoordinate& position) const;

private:
    // 经 setRoute 校验后恒为"≥2 个合法 WGS84 顶点"。
    std::optional<std::vector<p1::contracts::GeoCoordinate>> route_;
};

} // namespace p1::navigation
