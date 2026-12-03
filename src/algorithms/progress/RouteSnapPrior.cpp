#include "progress/RouteSnapPrior.h"
#include <algorithm>
#include <cmath>

namespace p1::algorithms {

std::optional<RouteSnapDecision> applyRouteSnap(const RouteProgressIndex& route,
                                                const RouteSnapInput& in,
                                                const RouteSnapState& state) {
    const auto hmm = measureRouteProgress(route, in.hmmX, in.hmmY);
    if (!hmm || !(in.sigmaM > 0)) return std::nullopt;
    auto keepHmm = [&](bool snapped) {
        RouteSnapDecision d;
        d.snapped = snapped;
        d.x = in.hmmX;
        d.y = in.hmmY;
        d.progress = *hmm;
        d.next = {snapped, 0, hmm->alongM};
        return d;
    };
    // FMM already on the route: keep its exact point.
    if (hmm->distanceM <= 0.5) return keepHmm(true);
    const auto obs = measureRouteProgress(route, in.obsX, in.obsY);
    if (!obs) return keepHmm(false);
    // The reported accuracy (and so FMM's adaptive sigma) can be 4-5 m while the real
    // error is 10-15 m; the gate must stay above the 15 m off-route rule.
    const double sigma = std::max(in.sigmaM, kRouteSnapMinSigmaM);
    const double gate = kRouteSnapGateSigma * sigma;
    const double obsToHmm = std::hypot(in.obsX - in.hmmX, in.obsY - in.hmmY);
    bool accept = obs->distanceM <= gate && obs->distanceM <= obsToHmm + sigma;
    if (accept && in.motionX && in.motionY) {
        const double len = std::hypot(*in.motionX, *in.motionY);
        if (len >= kRouteSnapMinMotionM) {
            const double cosine = (*in.motionX * obs->dirX + *in.motionY * obs->dirY) / len;
            accept = cosine >= std::cos(kRouteSnapMaxHeadingDeg * M_PI / 180.0);
        }
    }
    if (accept && state.alongM && obs->alongM < *state.alongM - (sigma + 20.0)) accept = false;
    auto snap = [&](int votes) {
        RouteSnapDecision d;
        d.snapped = true;
        d.x = obs->x;
        d.y = obs->y;
        d.progress = *obs;
        d.progress.distanceM = 0;
        d.next = {true, votes, obs->alongM};
        return d;
    };
    if (accept) return snap(0);
    // Hysteresis: the first rejection inside the gate keeps the route point.
    if (state.snapped && state.leaveVotes == 0 && obs->distanceM <= gate) return snap(1);
    return keepHmm(false);
}

} // namespace p1::algorithms
