// DEC-20261201-1-nav-fsm-01 (B1): Boost.MSM (Boost 1.83, BSL-1.0),
// functor front-end transition tables, back-end state_machine.
#include "navigation/fsm/NavigationFsm.h"

#include <boost/msm/back/state_machine.hpp>
#include <boost/msm/front/functor_row.hpp>
#include <boost/msm/front/state_machine_def.hpp>

namespace p1::navigation::fsm {
namespace {
namespace msm = boost::msm;
namespace mpl = boost::mpl;
using msm::front::none;
using msm::front::Row;
using p1::contracts::NavigationStatus;

// ── Navigation phases ────────────────────────────────────────────────────────
struct EvStart {};
struct EvRouteApplied {};
struct EvPlanCancelled {};
struct EvOffRouteConfirmed {};
struct EvBackOnRoute {};
struct EvRerouteApplied {};
struct EvArrived {};
struct EvStop {};
struct EvAbort {};

template <NavigationStatus S>
struct Phase : msm::front::state<> {
    template <class Event, class Fsm>
    void on_entry(const Event&, Fsm& fsm) { fsm.status = S; }
};
using Idle = Phase<NavigationStatus::Idle>;
using Planning = Phase<NavigationStatus::Planning>;
using Navigating = Phase<NavigationStatus::Navigating>;
using OffRoute = Phase<NavigationStatus::OffRoute>;
using Arrived = Phase<NavigationStatus::Arrived>;

struct NavFront : msm::front::state_machine_def<NavFront> {
    NavigationStatus status = NavigationStatus::Idle;
    bool rejected = false;
    using initial_state = Idle;
    struct transition_table : mpl::vector<
        //   Start        Event                 Next        Action Guard
        Row<Idle,       EvStart,              Planning,   none,  none>,
        Row<Planning,   EvStart,              Planning,   none,  none>,
        Row<Planning,   EvRouteApplied,       Navigating, none,  none>,
        Row<Planning,   EvPlanCancelled,      Idle,       none,  none>,
        Row<Planning,   EvStop,               Idle,       none,  none>,
        Row<Planning,   EvAbort,              Idle,       none,  none>,
        Row<Navigating, EvOffRouteConfirmed,  OffRoute,   none,  none>,
        Row<Navigating, EvRerouteApplied,     Navigating, none,  none>,
        Row<Navigating, EvArrived,            Arrived,    none,  none>,
        Row<Navigating, EvStop,               Idle,       none,  none>,
        Row<Navigating, EvAbort,              Idle,       none,  none>,
        Row<OffRoute,   EvBackOnRoute,        Navigating, none,  none>,
        Row<OffRoute,   EvRerouteApplied,     Navigating, none,  none>,
        Row<OffRoute,   EvArrived,            Arrived,    none,  none>,
        Row<OffRoute,   EvStop,               Idle,       none,  none>,
        Row<OffRoute,   EvAbort,              Idle,       none,  none>,
        Row<Arrived,    EvStop,               Idle,       none,  none>
    > {};
    template <class Fsm, class Event>
    void no_transition(const Event&, Fsm&, int) { rejected = true; }
};
using NavMachine = msm::back::state_machine<NavFront>;

// ── Off-route debounce ───────────────────────────────────────────────────────
struct EvOver { qint64 t; };
struct EvWithin { qint64 t; };
struct EvNoEvidence { qint64 t; };
struct EvReset {};

struct DIdle : msm::front::state<> {};
struct DOverRunning : msm::front::state<> {};
struct DLatched : msm::front::state<> {};
struct DBackRunning : msm::front::state<> {};

struct StartRun {
    template <class E, class F, class S, class T>
    void operator()(const E& e, F& f, S&, T&) const { f.runStartMs = e.t; f.frames = 1; }
};
struct Count {
    template <class E, class F, class S, class T>
    void operator()(const E&, F& f, S&, T&) const { ++f.frames; }
};
struct ConfirmOff {
    template <class E, class F, class S, class T>
    void operator()(const E&, F& f, S&, T&) const { ++f.frames; f.outcome = DebounceOutcome::OffRouteConfirmed; }
};
struct ConfirmBack {
    template <class E, class F, class S, class T>
    void operator()(const E&, F& f, S&, T&) const { ++f.frames; f.outcome = DebounceOutcome::BackOnRouteConfirmed; }
};
struct Due {
    template <class E, class F, class S, class T>
    bool operator()(const E& e, F& f, S&, T&) const {
        return f.frames + 1 >= f.minFrames && e.t - f.runStartMs >= f.minDurationMs;
    }
};
struct NotDue {
    template <class E, class F, class S, class T>
    bool operator()(const E& e, F& f, S& s, T& t) const { return !Due{}(e, f, s, t); }
};

struct DebounceFront : msm::front::state_machine_def<DebounceFront> {
    int minFrames = 3;
    qint64 minDurationMs = 3000;
    qint64 runStartMs = 0;
    int frames = 0;
    DebounceOutcome outcome = DebounceOutcome::None;
    using initial_state = DIdle;
    struct transition_table : mpl::vector<
        Row<DIdle,        EvOver,       DOverRunning, StartRun,    none>,
        Row<DIdle,        EvWithin,     none,         none,        none>,
        Row<DIdle,        EvNoEvidence, none,         none,        none>,
        Row<DOverRunning, EvOver,       DLatched,     ConfirmOff,  Due>,
        Row<DOverRunning, EvOver,       none,         Count,       NotDue>,
        Row<DOverRunning, EvWithin,     DIdle,        none,        none>,
        Row<DOverRunning, EvNoEvidence, DIdle,        none,        none>,
        Row<DLatched,     EvWithin,     DBackRunning, StartRun,    none>,
        Row<DLatched,     EvOver,       none,         none,        none>,
        Row<DLatched,     EvNoEvidence, none,         none,        none>,
        Row<DBackRunning, EvWithin,     DIdle,        ConfirmBack, Due>,
        Row<DBackRunning, EvWithin,     none,         Count,       NotDue>,
        Row<DBackRunning, EvOver,       DLatched,     none,        none>,
        Row<DBackRunning, EvNoEvidence, DLatched,     none,        none>,
        Row<DIdle,        EvReset,      DIdle,        none,        none>,
        Row<DOverRunning, EvReset,      DIdle,        none,        none>,
        Row<DLatched,     EvReset,      DIdle,        none,        none>,
        Row<DBackRunning, EvReset,      DIdle,        none,        none>
    > {};
    template <class Fsm, class Event>
    void no_transition(const Event&, Fsm&, int) {}
};
using DebounceMachine = msm::back::state_machine<DebounceFront>;

template <class Machine, class Event>
bool fire(Machine& m, const Event& e) {
    m.rejected = false;
    m.process_event(e);
    return !m.rejected;
}
} // namespace

struct NavigationFsm::Impl {
    NavMachine machine;
};

NavigationFsm::NavigationFsm() : impl_(std::make_unique<Impl>()) { impl_->machine.start(); }
NavigationFsm::~NavigationFsm() = default;

p1::contracts::NavigationStatus NavigationFsm::status() const { return impl_->machine.status; }

bool NavigationFsm::process(NavEvent event) {
    auto& m = impl_->machine;
    switch (event) {
    case NavEvent::Start: return fire(m, EvStart{});
    case NavEvent::RouteApplied: return fire(m, EvRouteApplied{});
    case NavEvent::PlanCancelled: return fire(m, EvPlanCancelled{});
    case NavEvent::OffRouteConfirmed: return fire(m, EvOffRouteConfirmed{});
    case NavEvent::BackOnRoute: return fire(m, EvBackOnRoute{});
    case NavEvent::RerouteApplied: return fire(m, EvRerouteApplied{});
    case NavEvent::Arrived: return fire(m, EvArrived{});
    case NavEvent::Stop: return fire(m, EvStop{});
    case NavEvent::Abort: return fire(m, EvAbort{});
    }
    return false;
}

struct OffRouteFsm::Impl {
    DebounceMachine machine;
};

OffRouteFsm::OffRouteFsm(int minFrames, qint64 minDurationMs) : impl_(std::make_unique<Impl>()) {
    impl_->machine.minFrames = minFrames;
    impl_->machine.minDurationMs = minDurationMs;
    impl_->machine.start();
}
OffRouteFsm::~OffRouteFsm() = default;

DebounceOutcome OffRouteFsm::feed(Deviation deviation, qint64 timestampMs) {
    auto& m = impl_->machine;
    m.outcome = DebounceOutcome::None;
    switch (deviation) {
    case Deviation::Over: m.process_event(EvOver{timestampMs}); break;
    case Deviation::Within: m.process_event(EvWithin{timestampMs}); break;
    case Deviation::NoEvidence: m.process_event(EvNoEvidence{timestampMs}); break;
    }
    return m.outcome;
}

void OffRouteFsm::reset() {
    impl_->machine.process_event(EvReset{});
    impl_->machine.frames = 0;
}

} // namespace p1::navigation::fsm
