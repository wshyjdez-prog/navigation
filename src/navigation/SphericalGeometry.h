#pragma once
// 4 号第 3 次作业（修复轮）：球面几何原语统一入口。
//
// 背景：GuidanceGenerator（段长/方位角）与 RouteTrackBuilder（弧长/帧方向）
// 各自实现过 haversine / 等距圆柱投影，两处口径有漂移风险。本轮把两个原语
// 收敛到一处（DEC-20261202-4-guidance-01 方案 B 的开源原语落点不变）：
//   - haversine：Boost.Geometry（R = 6371008.8 m，IUGG 平均球——与 1 号
//     roadmodel DEC-20261126-1-road-model-01 同口径同库，BSL-1.0，未改源码）；
//   - 球面初始方位角：Boost.Geometry azimuth 算法（2026-12-03 开源口径统一，
//     替代此前参照 aviation formulary 手写的 atan2 公式；同库同坐标系）。
#include "contracts/LocationTypes.h"

namespace p1::navigation {

// a → b 的球面大圆距离（米；Boost.Geometry haversine，R = 6371008.8）。
double haversineM(const p1::contracts::GeoCoordinate& a,
                  const p1::contracts::GeoCoordinate& b);

// a → b 的球面初始方位角（度，[0, 360)；正北 0°、顺时针增；Boost.Geometry azimuth）。
double sphericalBearingDeg(const p1::contracts::GeoCoordinate& a,
                           const p1::contracts::GeoCoordinate& b);

} // namespace p1::navigation
