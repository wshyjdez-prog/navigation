// 4 号第 3 次作业：引导注入规划装饰器实现。设计与线程约束见头文件。
#include "navigation/GuidanceRoutePlanner.h"

#include "navigation/SphericalGeometry.h"

#include <cmath>

namespace p1::navigation {

using p1::contracts::NavigationErrorCode;
using p1::contracts::RoutePlanRequest;
using p1::contracts::RoutePlanResult;

GuidanceRoutePlanner::GuidanceRoutePlanner(p1::contracts::RoutePlanner* inner,
                                           QObject* parent)
    : RoutePlanner(parent), inner_(inner) {
    Q_ASSERT(inner_ != nullptr);
    inner_->setParent(this); // 随本类移线程/析构（QObject 子对象）

    // 内层与本类位于同一线程（工作线程）：直连拦截，不额外跳线程。
    connect(inner_, &p1::contracts::RoutePlanner::routeReady, this,
            &GuidanceRoutePlanner::onInnerRouteReady, Qt::DirectConnection);
    connect(inner_, &p1::contracts::RoutePlanner::routeFailed, this,
            &GuidanceRoutePlanner::onInnerRouteFailed, Qt::DirectConnection);
}

GuidanceRoutePlanner::~GuidanceRoutePlanner() = default;

std::uint64_t GuidanceRoutePlanner::requestRoute(const RoutePlanRequest& request) {
    return inner_->requestRoute(request);
}

void GuidanceRoutePlanner::cancel(std::uint64_t requestId) { inner_->cancel(requestId); }

void GuidanceRoutePlanner::setPolyline(
    const std::vector<p1::contracts::GeoCoordinate>& polyline) {
    QMutexLocker lock(&polylineMutex_);
    if (polyline.empty()) {
        polyline_.reset();
        return;
    }
    polyline_ = polyline;
}

void GuidanceRoutePlanner::clearPolyline() {
    QMutexLocker lock(&polylineMutex_);
    polyline_.reset();
}

double GuidanceRoutePlanner::polylineArcM(
    const std::vector<p1::contracts::GeoCoordinate>& polyline) {
    double arcM = 0.0;
    for (std::size_t i = 0; i + 1 < polyline.size(); ++i) {
        arcM += haversineM(polyline[i], polyline[i + 1]);
    }
    return arcM;
}

void GuidanceRoutePlanner::onInnerRouteReady(const RoutePlanResult& result) {
    std::optional<std::vector<p1::contracts::GeoCoordinate>> polyline;
    {
        QMutexLocker lock(&polylineMutex_);
        polyline = polyline_; // 拷贝后立刻解锁，生成为纯函数不持锁
    }

    if (polyline.has_value() && result.route.has_value()) {
        // 路线距离字段（totalDistanceM 等）由内层规划器给出；引导沿程距离按折线
        // 累计弧长生成——注入生效时把 totalDistanceM 也统一到折线弧长，与
        // instructions.distanceToManeuverM 及会话内置沿程推进同一基准（沿程口径
        // 统一，2026-12-03 二次修复）。
        if (const auto generated = GuidanceGenerator::generate(*polyline)) {
            RoutePlanResult enriched = result;
            enriched.instructions = std::move(*generated);
            const double arcM = polylineArcM(*polyline);
            if (arcM > 0.0) {
                const double innerM = enriched.route->totalDistanceM;
                if (innerM > 1e-9) {
                    enriched.route->totalDurationSec *= arcM / innerM; // 保留速度口径
                }
                enriched.route->totalDistanceM = arcM;
            }
            {
                QMutexLocker lock(&polylineMutex_);
                // 一次性注入（2026-12-02 修复）：折线消费即失效，偏航重算/下一次
                // start() 会产生新路线，继续按旧折线注入会得到与路线错配的引导
                // 与从旧起点起算的距离；调用方（装配层）须随新路线重新 setPolyline。
                polyline_.reset();
            }
            emit routeReady(enriched);
            return;
        }
        // 折线非法：保留内层 instructions，不静默丢结果（如实策略）；
        // 非法折线同样一次性失效（重试同一折线无意义）。
        {
            QMutexLocker lock(&polylineMutex_);
            polyline_.reset();
        }
    }
    emit routeReady(result);
}

void GuidanceRoutePlanner::onInnerRouteFailed(std::uint64_t requestId,
                                              NavigationErrorCode code,
                                              const QString& message) {
    emit routeFailed(requestId, code, message);
}

} // namespace p1::navigation
