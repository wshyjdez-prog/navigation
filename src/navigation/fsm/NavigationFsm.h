#pragma once
// Navigation phase machines on Boost.MSM (Boost 1.83, BSL-1.0;
// DEC-20261201-1-nav-fsm-01). The transition tables below are the contract
// tables of NavigationController.h section 5 and of the off-route debounce of
// section 6; the business rules (stale request ids, events, reroute
// de-duplication) stay in NavigationStateMachine.
//
// NavigationFsm
//   Idle       --Start-->              Planning
//   Planning   --Start-->              Planning   (restart; old request cancelled by caller)
//   Planning   --RouteApplied-->       Navigating
//   Planning   --PlanCancelled-->      Idle
//   Navigating --OffRouteConfirmed-->  OffRoute
//   OffRoute   --BackOnRoute-->        Navigating
//   Navigating|OffRoute --RerouteApplied--> Navigating
//   Navigating|OffRoute --Arrived-->   Arrived
//   Planning|Navigating|OffRoute|Arrived --Stop--> Idle
//   Planning|Navigating|OffRoute --Abort-->        Idle
//   anything else: no transition (process() returns false, state unchanged)
//
// OffRouteFsm (feed per accepted match result; nothing while paused)
//   Idle            --Over-->                     OverRunning      / start run
//   OverRunning     --Over [due]-->               OffRouteLatched  / OffRouteConfirmed
//   OverRunning     --Over [!due]-->              OverRunning      / count
//   OverRunning     --Within|NoEvidence-->        Idle
//   OffRouteLatched --Within-->                   BackRunning      / start run
//   BackRunning     --Within [due]-->             Idle             / BackOnRouteConfirmed
//   BackRunning     --Within [!due]-->            BackRunning      / count
//   BackRunning     --Over|NoEvidence-->          OffRouteLatched
//   due = frames + 1 >= minFrames && timestamp - runStart >= minDuration
#include "contracts/NavigationTypes.h"
#include <QtGlobal>
#include <cstdint>
#include <memory>

namespace p1::navigation::fsm {

enum class NavEvent : std::uint8_t {
    Start, RouteApplied, PlanCancelled, OffRouteConfirmed, BackOnRoute,
    RerouteApplied, Arrived, Stop, Abort
};

class NavigationFsm {
public:
    NavigationFsm();
    ~NavigationFsm();
    NavigationFsm(const NavigationFsm&) = delete;
    NavigationFsm& operator=(const NavigationFsm&) = delete;
    p1::contracts::NavigationStatus status() const;
    // True when the table has a transition for the event in the current state.
    bool process(NavEvent event);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

enum class Deviation : std::uint8_t { Over, Within, NoEvidence };
enum class DebounceOutcome : std::uint8_t { None, OffRouteConfirmed, BackOnRouteConfirmed };

class OffRouteFsm {
public:
    OffRouteFsm(int minFrames, qint64 minDurationMs);
    ~OffRouteFsm();
    OffRouteFsm(const OffRouteFsm&) = delete;
    OffRouteFsm& operator=(const OffRouteFsm&) = delete;
    DebounceOutcome feed(Deviation deviation, qint64 timestampMs);
    void reset();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace p1::navigation::fsm
