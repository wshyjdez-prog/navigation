#include "app/guidance/GuidanceAnnouncer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace p1::app::guidance {

using contracts::GuidanceKind;

QString GuidanceAnnouncer::lengthPhrase(double m) {
    if (!std::isfinite(m) || m < 0.0) m = 0.0;
    if (m < 1000.0) {
        const int step = m < 200.0 ? 10 : 50;  // 487 m → “500米”，143 m → “140米”
        return QStringLiteral("%1米").arg(std::max(step, int(std::lround(m / step)) * step));
    }
    const double km = std::round(m / 100.0) / 10.0;
    return QStringLiteral("%1公里").arg(QString::number(km, 'f', km == std::floor(km) ? 0 : 1));
}

QString GuidanceAnnouncer::aheadPhrase(double m) { return QStringLiteral("前方") + lengthPhrase(m); }

void GuidanceAnnouncer::reset(RouteGuidance plan, bool driving, bool rerouted) {
    plan_ = std::move(plan);
    active_ = plan_.totalM > 0.0;
    driving_ = driving;
    rerouted_ = rerouted;
    started_ = approachSaid_ = arrivedSaid_ = false;
    next_ = 0;
    tierSaid_.fill(std::numeric_limits<double>::infinity(), plan_.maneuvers.size());
    limitSaid_.clear();
    lastLimitKmh_ = 0;
    lastLimitEndM_ = -1e9;
}

void GuidanceAnnouncer::clear() {
    plan_ = {};
    active_ = false;
    tierSaid_.clear();
    limitSaid_.clear();
}

QString GuidanceAnnouncer::maneuverText(int i, double d, bool now) const {
    const auto& m = plan_.maneuvers[i];
    QString text = (now ? QStringLiteral("前方路口") : aheadPhrase(d)) + maneuverAction(m.kind);
    if (!m.roadName.isEmpty()) text += QStringLiteral("，进入") + m.roadName;
    if (i + 1 < plan_.maneuvers.size() && plan_.maneuvers[i + 1].atM - m.atM <= kThenM)
        text += QStringLiteral("，随后") + maneuverAction(plan_.maneuvers[i + 1].kind);
    return text;
}

// “沿某路行驶 X 米后右转” / “沿当前道路行驶 X 后到达目的地”.
QString GuidanceAnnouncer::onwardText(int fromManeuver, double along) const {
    const QString road = fromManeuver >= 0 && !plan_.maneuvers[fromManeuver].roadName.isEmpty()
        ? plan_.maneuvers[fromManeuver].roadName : QStringLiteral("当前道路");
    if (next_ < plan_.maneuvers.size()) {
        const auto& m = plan_.maneuvers[next_];
        return QStringLiteral("沿%1行驶%2后%3").arg(road, lengthPhrase(m.atM - along), maneuverAction(m.kind));
    }
    return QStringLiteral("沿%1行驶%2后到达目的地").arg(road, lengthPhrase(plan_.totalM - along));
}

QVector<Announcement> GuidanceAnnouncer::update(double along) {
    QVector<Announcement> out;
    if (!active_ || arrivedSaid_ || !std::isfinite(along)) return out;
    along = std::clamp(along, 0.0, plan_.totalM);
    const double remaining = plan_.totalM - along;
    while (next_ < plan_.maneuvers.size() && plan_.maneuvers[next_].atM <= along - kPassedM) {
        ++next_;
        if (!started_) continue;
        // Just completed maneuver next_-1: say what comes next when it is far.
        const double gap = next_ < plan_.maneuvers.size() ? plan_.maneuvers[next_].atM - along : remaining;
        if (gap >= kAfterTurnMinM) out.append({onwardText(next_ - 1, along), false});
    }

    if (!started_) {
        started_ = true;
        QString text = (rerouted_ ? QStringLiteral("已为您重新规划路线，全程") : QStringLiteral("开始导航，全程")) +
                       lengthPhrase(plan_.totalM);
        const double gap = next_ < plan_.maneuvers.size() ? plan_.maneuvers[next_].atM - along : remaining;
        if (gap >= kAfterTurnMinM) {
            text += QStringLiteral("，") + onwardText(-1, along);
            // The onward sentence already covers the far tier.
            if (next_ < plan_.maneuvers.size() && gap <= kTierFarM) tierSaid_[next_] = kTierFarM;
        }
        out.append({text, rerouted_});
    }

    if (next_ < plan_.maneuvers.size()) {
        const double d = plan_.maneuvers[next_].atM - along;
        double tier = 0.0;
        for (double t : {kTierNowM, kTierNearM, kTierFarM}) {
            if (d <= t) { tier = t; break; }
        }
        if (tier > 0.0 && tier < tierSaid_[next_]) {
            tierSaid_[next_] = tier;
            const bool now = tier == kTierNowM;
            out.append({maneuverText(next_, std::max(0.0, d), now), now});
        }
    }

    if (driving_) {
        int current = 0;
        for (const auto& s : plan_.speedLimits)
            if (along >= s.fromM && along < s.toM) current = s.kmh;
        for (int k = 0; k < plan_.speedLimits.size(); ++k) {
            const auto& s = plan_.speedLimits[k];
            if (limitSaid_.contains(k) || s.toM - s.fromM < kLimitMinSpanM) continue;
            if (along < s.fromM - kLimitLookAheadM || along >= s.toM) continue;
            limitSaid_.insert(k);
            const bool inside = along >= s.fromM;
            const bool resumes = s.kmh == lastLimitKmh_ && s.fromM - lastLimitEndM_ < kLimitRepeatGapM;
            lastLimitKmh_ = s.kmh;
            lastLimitEndM_ = s.toM;
            if ((!inside && s.kmh == current) || resumes) continue;
            out.append({(inside ? QStringLiteral("当前道路限速%1公里") : QStringLiteral("前方路段限速%1公里")).arg(s.kmh),
                        false});
        }
    }

    if (!approachSaid_ && remaining <= kApproachM && plan_.totalM >= 150.0) {
        approachSaid_ = true;
        out.append({QStringLiteral("即将到达目的地"), false});
    }
    return out;
}

QVector<Announcement> GuidanceAnnouncer::arrived() {
    if (!active_ || arrivedSaid_) return {};
    arrivedSaid_ = true;
    return {{QStringLiteral("您已到达目的地，本次导航结束"), true}};
}

contracts::GuidanceInstruction GuidanceAnnouncer::instruction(double along) const {
    contracts::GuidanceInstruction g;
    if (!active_) return g;
    along = std::clamp(along, 0.0, plan_.totalM);
    int i = 0;
    while (i < plan_.maneuvers.size() && plan_.maneuvers[i].atM <= along - kPassedM) ++i;
    if (arrivedSaid_ || along >= plan_.totalM) {
        g.kind = GuidanceKind::ArriveDestination;
        g.text = QStringLiteral("已到达目的地");
        g.index = std::uint32_t(plan_.maneuvers.size() + 1);
        return g;
    }
    if (i < plan_.maneuvers.size()) {
        const auto& m = plan_.maneuvers[i];
        g.kind = m.kind;
        g.distanceToManeuverM = std::max(0.0, m.atM - along);
        g.index = std::uint32_t(i);
        g.text = aheadPhrase(g.distanceToManeuverM) + maneuverAction(m.kind) +
                 (m.roadName.isEmpty() ? QString() : QStringLiteral("进入") + m.roadName);
        return g;
    }
    g.kind = GuidanceKind::ContinueStraight;
    g.distanceToManeuverM = plan_.totalM - along;
    g.index = std::uint32_t(plan_.maneuvers.size());
    g.text = g.distanceToManeuverM <= kApproachM ? QStringLiteral("即将到达目的地")
                                                 : QStringLiteral("沿当前道路直行") + lengthPhrase(g.distanceToManeuverM);
    return g;
}

} // namespace p1::app::guidance
