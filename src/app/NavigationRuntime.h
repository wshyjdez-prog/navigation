#pragma once

#include "algorithms/core/BoostAStar.h"
#include "algorithms/fmm/FmmClient.h"
#include <QPointF>
#include <QDeadlineTimer>
#include <algorithm>
#include <QTemporaryDir>
#include <stdexcept>

namespace p1::app {

struct RoadNetwork;
enum class RouteMode;

struct MatchingNetwork {
    std::shared_ptr<QTemporaryDir> files;
    algorithms::FmmConfig config;
    double exportMs{};
    double ubodtMs{};
};

class MatchingNetworkError : public std::runtime_error {
public:
    MatchingNetworkError(algorithms::FmmStatus status, const QString& message)
        : std::runtime_error(message.toStdString()), status(status) {}
    const algorithms::FmmStatus status;
};

struct MatchingPreparation {
    explicit MatchingPreparation(const algorithms::Cancellation& cancel, int timeoutMs) : token(cancel), deadline(timeoutMs, Qt::PreciseTimer) {}
    algorithms::Cancellation token;
    QDeadlineTimer deadline;

    void check() const {
        if (token && token->load()) throw MatchingNetworkError(algorithms::FmmStatus::Cancelled, "已取消");
        if (deadline.hasExpired()) throw MatchingNetworkError(algorithms::FmmStatus::TimedOut, "匹配资源准备超时");
    }
    int interval(int max) const { return int(std::clamp(deadline.remainingTime(),qint64(0),qint64(max))); }
};

MatchingNetwork prepareMatchingNetwork(const RoadNetwork&, const algorithms::model::GraphData&,
    const QString& version, const algorithms::Cancellation&, const QString& fmm = {},
    const QString& ubodt = {}, int timeoutMs = 30000, int ubodtDeltaM = 2000);

algorithms::RoutePath planOnSnapshot(const RoadNetwork&, const algorithms::model::GraphData&,
    RouteMode, QPointF start, QPointF end, const algorithms::Cancellation&);

// Same as planOnSnapshot, but from a given network node (node index) instead of a snapped point.
algorithms::RoutePath planFromNode(const RoadNetwork&, const algorithms::model::GraphData&,
    RouteMode, quint32 startNode, QPointF end, const algorithms::Cancellation&);

QVector<QPointF> geographicRoute(const RoadNetwork&, const std::vector<algorithms::model::MetricPoint>&);

}
