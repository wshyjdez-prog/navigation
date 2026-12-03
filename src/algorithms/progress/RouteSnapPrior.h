#pragma once
// DEC-20261203-1-map-matching-01 combination B: output stabiliser after FMM/HMM.
//
// FMM matches each sliding window independently and the reported position is the
// window's LAST observation, which has no later evidence. On dense networks (two-way
// two-point edges, parallel service roads) that point can land on a neighbouring road
// and alternate between windows. While navigating, the planned route is a strong prior:
//   1. route prior   - the observation is within a gate (2.5 sigma, sigma >= 8 m) of the
//                      route and the route fits it nearly as well as the HMM road
//                      (|obs-route| <= |obs-hmm| + sigma);
//   2. heading       - the recent motion is not against the route direction (> 100 deg);
//   3. monotonic     - the route point does not go back along the route by > sigma + 20 m;
//   4. hysteresis    - leaving the route needs two consecutive rejections unless the
//                      observation is already beyond the gate (real deviations still pass
//                      the 15 m / 3 s off-route rule; at most one extra fix of delay).
// Otherwise the HMM point is kept, so real deviations and reroutes are unchanged.
// Pure function, no Qt; thread-safe on an immutable RouteProgressIndex.
#include "progress/RouteProgress.h"
#include <optional>

namespace p1::algorithms {

struct RouteSnapState {
    bool snapped = false;        // last output was on the route
    int leaveVotes = 0;          // consecutive rejections while snapped
    std::optional<double> alongM;  // route position of the last output
};

struct RouteSnapInput {
    double obsX{}, obsY{};       // latest observation, network metres
    double hmmX{}, hmmY{};       // FMM projected point of that observation
    std::optional<double> motionX, motionY;  // displacement over the last fixes
    double sigmaM = 10;          // GPS error used by FMM
};

struct RouteSnapDecision {
    bool snapped = false;        // output point is on the route
    double x{}, y{};
    RouteProgress progress;      // of the output point
    RouteSnapState next;
};

constexpr double kRouteSnapGateSigma = 2.5;
constexpr double kRouteSnapMinSigmaM = 8.0;  // gate >= 20 m (> the 15 m off-route rule)
constexpr double kRouteSnapMinMotionM = 8.0;
constexpr double kRouteSnapMaxHeadingDeg = 100.0;

// nullopt when the route index cannot measure the HMM point (no route / invalid).
std::optional<RouteSnapDecision> applyRouteSnap(const RouteProgressIndex& route,
                                                const RouteSnapInput& input,
                                                const RouteSnapState& state);

} // namespace p1::algorithms
