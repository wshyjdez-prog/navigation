// 4 号第 3 次作业：规划路线折线 → 模拟回放轨迹（见头文件说明）。
#include "navigation/RouteTrackBuilder.h"

#include <cmath>
#include <cstdint>
#include <utility>

namespace p1::navigation {

using p1::contracts::CoordinateSystem;
using p1::contracts::GeoCoordinate;
using p1::contracts::PositionSample;
using p1::contracts::SourceKind;

std::optional<FixedTrack> RouteTrackBuilder::buildFromPolyline(
    const std::vector<GeoCoordinate>& polylineWGS84,
    const RouteTrackOptions& options,
    const QString& sourceName) {
    // ── 参数校验（失败返回 nullopt，不静默） ─────────────────────────────────
    if (polylineWGS84.size() < 2) return std::nullopt;
    if (!(options.stepM > 0.0) || !(options.speedMps > 0.0) ||
        !(options.metresPerDegLat > 0.0) || options.startTimestampMs <= 0) {
        return std::nullopt;
    }
    for (const auto& coordinate : polylineWGS84) {
        if (coordinate.crs != CoordinateSystem::WGS84) return std::nullopt;
        if (!std::isfinite(coordinate.latitudeDeg) || !std::isfinite(coordinate.longitudeDeg))
            return std::nullopt;
        if (std::abs(coordinate.latitudeDeg) > 90.0 || std::abs(coordinate.longitudeDeg) > 180.0)
            return std::nullopt;
    }

    // ── 投影到米制平面（原点取首点；模拟用途的近似口径，见头文件说明） ────────
    const double lat0 = polylineWGS84.front().latitudeDeg;
    const double lon0 = polylineWGS84.front().longitudeDeg;
    const double metresPerDegLon =
        options.metresPerDegLat * std::cos(lat0 * 3.14159265358979323846 / 180.0);
    if (!(metresPerDegLon > 0.0)) return std::nullopt; // 极区（cos≈0）拒绝

    std::vector<GeoCoordinate> metric; // (xM=经度向, yM=纬度向)，单位米
    metric.reserve(polylineWGS84.size());
    for (const auto& coordinate : polylineWGS84) {
        metric.push_back(GeoCoordinate{
            CoordinateSystem::WGS84,
            (coordinate.latitudeDeg - lat0) * options.metresPerDegLat,
            (coordinate.longitudeDeg - lon0) * metresPerDegLon,
            {}});
    }

    // ── 累计弧长 ─────────────────────────────────────────────────────────────
    std::vector<double> cumulative(metric.size(), 0.0);
    for (std::size_t i = 1; i < metric.size(); ++i) {
        const double dLat = metric[i].latitudeDeg - metric[i - 1].latitudeDeg;
        const double dLon = metric[i].longitudeDeg - metric[i - 1].longitudeDeg;
        cumulative[i] = cumulative[i - 1] + std::sqrt(dLat * dLat + dLon * dLon);
    }
    if (!(cumulative.back() > 0.0)) return std::nullopt; // 全部顶点重合

    FixedTrack track;
    track.sourceName = sourceName;
    track.dataVersion = options.dataVersion;
    track.crs = CoordinateSystem::WGS84;

    // ── 全局弧长等距采样（位置恒为 step 的整数倍，帧距处处均匀） ────────────
    const double total = cumulative.back();
    const double step = options.stepM;
    const qint64 stepMs = static_cast<qint64>(std::llround(step / options.speedMps * 1000.0));
    qint64 timestampMs = options.startTimestampMs;
    auto emitFrame = [&](double yM, double xM) {
        PositionSample sample;
        sample.coordinate = GeoCoordinate{
            CoordinateSystem::WGS84,
            lat0 + yM / options.metresPerDegLat,   // 米 → 度
            lon0 + xM / metresPerDegLon,
            {}};
        sample.timestampMs = timestampMs;
        sample.horizontalAccuracyM = options.horizontalAccuracyM;
        sample.source = SourceKind::Mock;
        sample.dataVersion = options.dataVersion;
        track.frames.push_back(std::move(sample));
        timestampMs += stepMs;
    };

    emitFrame(metric.front().latitudeDeg, metric.front().longitudeDeg); // 首帧（0 m）
    double lastEmitted = 0.0; // 最近一次发帧处的沿程位置（米），用于末点守卫
    for (double target = step; target < total - 1e-9; target += step) {
        std::size_t seg = 1;
        while (seg + 1 < cumulative.size() && cumulative[seg] < target) ++seg;
        const double segStart = cumulative[seg - 1];
        const double segEnd = cumulative[seg];
        const double denom = segEnd - segStart;
        if (denom < 1e-12) { // 目标恰落在零长段（重复顶点）上：直接取该顶点
            emitFrame(metric[seg].latitudeDeg, metric[seg].longitudeDeg);
        } else {
            const double ratio = (target - segStart) / denom;
            emitFrame(metric[seg - 1].latitudeDeg +
                          (metric[seg].latitudeDeg - metric[seg - 1].latitudeDeg) * ratio,
                      metric[seg - 1].longitudeDeg +
                          (metric[seg].longitudeDeg - metric[seg - 1].longitudeDeg) * ratio);
        }
        lastEmitted = target;
    }
    // 末点强制包含；仅当终点未发过帧（总长不是步长整数倍）才补末帧。
    if (lastEmitted < total - 1e-9)
        emitFrame(metric.back().latitudeDeg, metric.back().longitudeDeg);

    // 回放要求 ≥2 帧（全部顶点重合的退化已拒绝）。
    if (track.frames.size() < 2) return std::nullopt;
    return track;
}

} // namespace p1::navigation
