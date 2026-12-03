#pragma once
// 4 号：WGS84(度) ⇄ 米制平面坐标 的确定性投影器。
// 对接 3 号 BoostRoutePlanner 的 CoordinateProjector（见 src/algorithms/qt/BoostRoutePlanner.h）。
//
// 投影：以构造时固定的原点 (lat0, lon0) 为中心的 WGS84 横轴墨卡托（k0=1，
// x_0=y_0=0，单位米），与 1 号 RoadModel 的 "+proj=tmerc +ellps=WGS84 +lat_0 +lon_0"
// 同一定义；由 Boost.Geometry srs 实现（DEC-20261201-1-geo-projector-01），
// 不再手写等距圆柱公式。
//
// 契约约束（文件头 ①：投影在 3 号 worker 线程执行）：
//   - 无 GUI 依赖、线程安全（不可变内部状态，可被多 worker 并发调用、按值复制）；
//   - 确定性：同一输入恒得同一输出；
//   - 精度：3 号 locateNode 以 endpoint_tolerance_m(1e-6 m) 精确匹配图节点、
//     无最近邻吸附，故往返误差必须远小于 1e-6 m（tests/RealPlannerBridgeTests 覆盖）。
//
// ⚠️ 调用方须保证请求起终点的投影恰好落在路网节点上：样例/测试用 inverse() 由节点
// 米制坐标生成 WGS84 坐标，真实 OSM 图由 GraphData 构建器保证同源。
#include "contracts/NavigationTypes.h"
#include "model/Types.h"
#include <memory>
#include <optional>

namespace p1::navigation {

class GeoProjector final {
public:
    // 投影原点（WGS84 度）显式传入，不设隐含缺省（3 号契约："No implicit projection"）。
    GeoProjector(double originLatDeg, double originLonDeg);

    // WGS84 → 米；非 WGS84 / 非有限 / 越界输入 → nullopt（交由 3 号按 InvalidNode 处理）。
    std::optional<p1::algorithms::model::MetricPoint> operator()(
        const p1::contracts::GeoCoordinate& coordinate) const;

    // 米 → WGS84；非有限输入 → nullopt。
    std::optional<p1::contracts::GeoCoordinate> inverse(p1::algorithms::model::MetricPoint point) const;
    // 同上，按分量传入（4 号 main 分支的调用形式，合并时保留）。
    std::optional<p1::contracts::GeoCoordinate> inverse(double xM, double yM) const { return inverse({xM, yM}); }

    // 投影定义与实现库，供日志/文档。
    const char* definition() const;

    struct Impl;

private:
    std::shared_ptr<const Impl> impl_;
};

} // namespace p1::navigation
