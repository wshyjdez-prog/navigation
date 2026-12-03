#pragma once
// 4 号：WGS84(度) → 米制平面坐标 的投影器（3 号 BoostRoutePlanner 的
// CoordinateProjector 契约在演示/测试侧的实现，见 src/algorithms/qt/BoostRoutePlanner.h）。
//
// 开源口径统一（2026-12-03 收尾）：原第 2 次作业自写的等距圆柱投影（手写比例
// 因子 111320 / cos 缩放）已替换为 1 号 roadmodel 同款 Boost.Geometry srs 投影
// （PROJ 移植，proj4 语法，横轴墨卡托 tmerc，WGS84 椭球，原点即构造参数，
// BSL-1.0，未改源码）。主流程（1 号路网建模）本就不经本类；现仅
// RealPlannerBridgeDemo/Tests 为样例图提供投影。真实数据集的投影参数仍由
// 2/3 号按数据集提供（ASTAR_INTEGRATION.md：CoordinateProjector 的职责边界）。
//
// 精度：tmerc 正逆投影往返实测误差 ~1e-9 m 量级（60°N 样例图节点），远小于
// 3 号 locateNode 的 1e-6 m 吸附容差（tests/RealPlannerBridgeTests 覆盖）。
//
// 契约约束（文件头 ①：投影在 3 号 worker 线程执行）：
//   - 纯函数语义：forward/inverse 均为 const、无共享可变状态，线程安全
//     （可被多 worker 并发调用；proj 内部实现为只读参数计算）；
//   - 确定性：同一输入恒得同一输出；
//   - ⚠️ 调用方须保证请求起终点的投影恰好落在路网节点上（样例图节点坐标
//     经本类 inverse() 构造，保证与投影同源）。
#include "contracts/NavigationTypes.h"
#include "model/Types.h"

#include <boost/geometry.hpp>
#include <boost/geometry/srs/projection.hpp>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace p1::navigation {

namespace bg = boost::geometry;

class GeoProjector final {
public:
    // 原点（WGS84 度）作为 tmerc 的 lat_0/lon_0；椭球与比例由投影定义固定
    // （WGS84 椭球、k=1、x_0=y_0=0），不再需要调用方手传米/度比例因子。
    explicit GeoProjector(double originLatDeg, double originLonDeg)
        : definition_(makeDefinition(originLatDeg, originLonDeg)),
          projection_(bg::srs::proj4(definition_)) {}

    // WGS84 → 米制平面（tmerc 正投影）。非法输入（非 WGS84 / 非有限值）返回
    // 空，交由 3 号按 InvalidNode 处理（契约错误路径）。
    std::optional<p1::algorithms::model::MetricPoint> operator()(
        const p1::contracts::GeoCoordinate& coordinate) const {
        if (coordinate.crs != p1::contracts::CoordinateSystem::WGS84 ||
            !std::isfinite(coordinate.latitudeDeg) || !std::isfinite(coordinate.longitudeDeg)) {
            return std::nullopt;
        }
        bg::model::point<double, 2, bg::cs::cartesian> xy;
        projection_.forward(
            LonLat{coordinate.longitudeDeg, coordinate.latitudeDeg}, xy);
        return p1::algorithms::model::MetricPoint{bg::get<0>(xy), bg::get<1>(xy)};
    }

    // 米制平面 → WGS84（样例图节点坐标构造用；与 operator() 同一投影的逆变换，
    // 保证节点坐标与投影同源——往返误差见文件头）。
    std::optional<p1::contracts::GeoCoordinate> inverse(double xM, double yM) const {
        if (!std::isfinite(xM) || !std::isfinite(yM)) return std::nullopt;
        LonLat ll;
        bg::model::point<double, 2, bg::cs::cartesian> xy{xM, yM};
        projection_.inverse(xy, ll);
        p1::contracts::GeoCoordinate coordinate;
        coordinate.crs = p1::contracts::CoordinateSystem::WGS84;
        coordinate.latitudeDeg = bg::get<1>(ll);
        coordinate.longitudeDeg = bg::get<0>(ll);
        return coordinate;
    }

    // 投影定义（诊断/日志用，与 1 号 roadmodel 的 definition() 同格式）。
    const std::string& definition() const { return definition_; }

private:
    using LonLat = bg::model::point<double, 2, bg::cs::geographic<bg::degree>>;

    static std::string makeDefinition(double originLatDeg, double originLonDeg) {
        char text[160];
        std::snprintf(text, sizeof text,
                      "+proj=tmerc +ellps=WGS84 +lat_0=%.12f +lon_0=%.12f "
                      "+k=1 +x_0=0 +y_0=0 +units=m",
                      originLatDeg, originLonDeg);
        return text;
    }

    std::string definition_;
    bg::srs::projection<> projection_;
};

} // namespace p1::navigation
