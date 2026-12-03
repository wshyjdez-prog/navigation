#pragma once
// 4 号第 3 次作业：引导注入规划装饰器（GuidanceGenerator 的接线落点）。
//
// 职责：包装任意 contracts::RoutePlanner（默认包 StubRoutePlanner；3 号真实规划器
// 经 NavigationSession::usePlanner() 注入时同样可包）。拦截内层 routeReady：
// 已设置路线折线且结果含路线时，用 GuidanceGenerator 重新生成 instructions
// （3 号真实规划器不产引导；契约替换点清单第 5 项"正式引导生成模块，4 号主责"），
// 其余字段原样透传；routeFailed 原样转发。生成失败（折线非法）时保留内层结果
// 的 instructions，不静默丢结果。
//
// 折线一次性注入（2026-12-02 修复）：折线在首次 routeReady 消费后即失效——
// 偏航重算/下一次 start() 产生的是新路线，继续按旧折线注入会得到与路线错配的
// 引导和从旧起点起算的距离。装配层须随每条新路线重新 setPolyline（会话的
// 折线重载 startSimulated 即此口径）。clearPolyline 供开程前显式清除。
//
// 沿程口径统一（2026-12-03 二次修复）：注入生效时，路线 totalDistanceM 按折线
// 累计弧长重算（totalDurationSec 同比例折算，保留内层速度口径）——与
// instructions.distanceToManeuverM（弧长累计）及会话内置沿程推进同一基准；
// 此前透传内层 stub 的起终点直线距离，与弧长沿程混用会导致剩余距离/到达
// 判定失真。
//
// 线程：随 AsyncPlannerBridge::attachPlanner() 移入工作线程（内层规划器为子对象
// 一并移入）。setPolyline/clearPolyline 可由 GUI 线程调用，内部互斥锁保护折线；
// 工作线程在结果回流时读取。会话层仅在无在途请求时允许 setPolyline，竞态窗口
// 最坏为"新折线作用于下一次结果"，不破坏正确性。
#include "contracts/NavigationController.h"
#include "navigation/GuidanceGenerator.h"

#include <QMutex>

#include <optional>
#include <vector>

namespace p1::navigation {

class GuidanceRoutePlanner final : public p1::contracts::RoutePlanner {
    Q_OBJECT
public:
    // inner 的所有权归本类（作为子对象随本类移线程/析构）。
    explicit GuidanceRoutePlanner(p1::contracts::RoutePlanner* inner,
                                  QObject* parent = nullptr);
    ~GuidanceRoutePlanner() override;

    std::uint64_t requestRoute(const p1::contracts::RoutePlanRequest& request) override;
    void cancel(std::uint64_t requestId) override;

    // 设置/清除路线折线（WGS84 顶点，调用方提供——本类不读 3 号内部实现）。
    // 无在途请求时调用（会话层守卫）；空向量等效清除。
    void setPolyline(const std::vector<p1::contracts::GeoCoordinate>& polyline);
    void clearPolyline();

private slots:
    void onInnerRouteReady(const p1::contracts::RoutePlanResult& result);
    void onInnerRouteFailed(std::uint64_t requestId, p1::contracts::NavigationErrorCode code,
                            const QString& message);

private:
    // 折线累计弧长（米）；与 SphericalGeometry 同口径 haversine。
    static double polylineArcM(const std::vector<p1::contracts::GeoCoordinate>& polyline);

    p1::contracts::RoutePlanner* inner_ = nullptr; // 子对象，所有权随本类
    QMutex polylineMutex_;
    std::optional<std::vector<p1::contracts::GeoCoordinate>> polyline_; // 一次性注入
};

} // namespace p1::navigation
