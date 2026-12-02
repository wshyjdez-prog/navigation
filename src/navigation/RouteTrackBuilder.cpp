// 4 号第 3 次作业（修复轮）：规划路线折线 → 模拟回放轨迹（见头文件说明）。
//
// 2026-12-02 修复（第三方核对项）：
//   - 累计弧长改用 Boost.Geometry haversine（经 SphericalGeometry 统一入口，
//     R = 6371008.8，与 GuidanceGenerator/1 号 roadmodel 同口径），去掉自写的
//     等距圆柱投影；段内插值在度空间线性（米级演示段长下误差可忽略）。
//   - 每帧填写 speedMps（恒 = options.speedMps）与 bearingDeg（所在段方位角），
//     供 5 号仪表盘消费（此前两字段为空）。
//   - 帧时间戳按弧长/速度折算（t = start + s / speed * 1000），末帧间隔随实际
//     剩余距离缩短（此前固定整步长，末段隐含速度偏低）。
#include "navigation/RouteTrackBuilder.h"

#include "navigation/SphericalGeometry.h"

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
        options.startTimestampMs <= 0) {
        return std::nullopt;
    }
    for (const auto& coordinate : polylineWGS84) {
        if (coordinate.crs != CoordinateSystem::WGS84) return std::nullopt;
        if (!std::isfinite(coordinate.latitudeDeg) || !std::isfinite(coordinate.longitudeDeg))
            return std::nullopt;
        if (std::abs(coordinate.latitudeDeg) > 90.0 || std::abs(coordinate.longitudeDeg) > 180.0)
            return std::nullopt;
    }

    // ── 段方位角（帧方向字段）与累计弧长（Boost.Geometry haversine） ─────────
    const std::size_t n = polylineWGS84.size();
    std::vector<double> segBearing(n - 1, 0.0);
    std::vector<double> cumulative(n, 0.0);
    for (std::size_t i = 0; i + 1 < n; ++i) {
        segBearing[i] = sphericalBearingDeg(polylineWGS84[i], polylineWGS84[i + 1]);
        cumulative[i + 1] = cumulative[i] +
                            haversineM(polylineWGS84[i], polylineWGS84[i + 1]);
    }
    if (!(cumulative.back() > 0.0)) return std::nullopt; // 全部顶点重合

    FixedTrack track;
    track.sourceName = sourceName;
    track.dataVersion = options.dataVersion;
    track.crs = CoordinateSystem::WGS84;

    // ── 全局弧长等距采样（位置恒为 step 的整数倍，帧距处处均匀） ────────────
    const double total = cumulative.back();
    const double step = options.stepM;
    // 帧时间戳 = 首帧时间 + 弧长 / 速度（毫秒，四舍五入）；弧长严格递增保证
    // 时间戳严格递增，末帧（不足一步的剩余弧长）间隔按实际距离折算。
    auto timestampFor = [&](double arcM) {
        return options.startTimestampMs +
               static_cast<qint64>(std::llround(arcM / options.speedMps * 1000.0));
    };
    // 在段 (seg-1 → seg) 上按弧长比例线性插值（度空间）；bearing 取该段方位角。
    auto emitFrame = [&](double target) {
        std::size_t seg = 1;
        while (seg + 1 < cumulative.size() && cumulative[seg] < target) ++seg;
        const double segStart = cumulative[seg - 1];
        const double segEnd = cumulative[seg];
        const double denom = segEnd - segStart;
        double lat, lon;
        if (denom < 1e-12) { // 目标恰落在零长段（重复顶点）上：直接取该顶点
            lat = polylineWGS84[seg].latitudeDeg;
            lon = polylineWGS84[seg].longitudeDeg;
        } else {
            const double ratio = (target - segStart) / denom;
            lat = polylineWGS84[seg - 1].latitudeDeg +
                  (polylineWGS84[seg].latitudeDeg - polylineWGS84[seg - 1].latitudeDeg) * ratio;
            lon = polylineWGS84[seg - 1].longitudeDeg +
                  (polylineWGS84[seg].longitudeDeg - polylineWGS84[seg - 1].longitudeDeg) * ratio;
        }
        PositionSample sample;
        sample.coordinate = GeoCoordinate{CoordinateSystem::WGS84, lat, lon, {}};
        sample.timestampMs = timestampFor(target);
        sample.speedMps = options.speedMps;            // 回放匀速口径
        sample.bearingDeg = segBearing[seg - 1];       // 所在段方位角
        sample.horizontalAccuracyM = options.horizontalAccuracyM;
        sample.source = SourceKind::Mock;
        sample.dataVersion = options.dataVersion;
        track.frames.push_back(std::move(sample));
    };

    emitFrame(0.0); // 首帧（0 m，方向 = 首段）
    for (double target = step; target < total - 1e-9; target += step) emitFrame(target);
    emitFrame(total); // 末点强制包含（总长恰为步长整数倍时与上一帧重合，跳过）
    if (track.frames.size() >= 2 &&
        track.frames.back().coordinate.latitudeDeg ==
            track.frames[track.frames.size() - 2].coordinate.latitudeDeg &&
        track.frames.back().coordinate.longitudeDeg ==
            track.frames[track.frames.size() - 2].coordinate.longitudeDeg) {
        track.frames.pop_back();
    }

    // 时间戳严格递增守卫（极端弧长间隙下 llround 可能取等；FixedTrack 契约）。
    for (std::size_t i = 1; i < track.frames.size(); ++i) {
        if (track.frames[i].timestampMs <= track.frames[i - 1].timestampMs)
            track.frames[i].timestampMs = track.frames[i - 1].timestampMs + 1;
    }

    // 回放要求 ≥2 帧（全部顶点重合的退化已拒绝）。
    if (track.frames.size() < 2) return std::nullopt;
    return track;
}

} // namespace p1::navigation
