#pragma once
// 1 号：导航语音播报调度。输入引导计划（RouteGuidance）与当前沿线里程（地图匹配位置），
// 输出要播报的中文句子；同一提示只播一次。纯逻辑，不依赖语音引擎，可单独测试。
//
// 规则（全部以沿线里程计，单位米）：
//   · 开始/重算：“开始导航，全程 X” 或 “已为您重新规划路线，全程 X”，并接一句当前要做的事；
//   · 转弯前：距下一机动点 ≤ 500、≤ 200 时各播一次“前方 X 米左转，进入某路”，≤ 50 时播
//     “前方路口左转”（紧急，可打断）；两机动点相距 ≤ 120 m 时追加“随后右转”；
//   · 转弯后：驶过机动点 15 m，若下一机动点还远（≥ 300）播“沿某路行驶 X 米后右转”，
//     没有后续机动点则播“沿当前道路行驶 X 后到达目的地”；
//   · 终点前：剩余 ≤ 100 时播“即将到达目的地”（全程 ≥ 150 时）；到达时播“您已到达目的地，本次导航结束”；
//   · 限速（仅行车模式）：将进入（≤ 150）或已处于 maxspeed 区间且与当前限速不同时播
//     “前方路段限速 X 公里”/“当前道路限速 X 公里”；短于 50 m 的区间不播；同一限速在中断不足
//     300 m（如短的未标注连接段）后继续时不重复播。未标注的道路不推测。
#include "app/guidance/RouteGuidance.h"

#include <QSet>
#include <QString>
#include <QVector>

namespace p1::app::guidance {

struct Announcement {
    QString text;
    bool urgent = false;
};

class GuidanceAnnouncer final {
public:
    static constexpr double kTierFarM = 500.0;
    static constexpr double kTierNearM = 200.0;
    static constexpr double kTierNowM = 50.0;
    static constexpr double kPassedM = 15.0;
    static constexpr double kAfterTurnMinM = 300.0;
    static constexpr double kThenM = 120.0;
    static constexpr double kApproachM = 100.0;
    static constexpr double kLimitLookAheadM = 150.0;
    static constexpr double kLimitMinSpanM = 50.0;
    static constexpr double kLimitRepeatGapM = 300.0;  // same limit resuming within this distance is not repeated

    void reset(RouteGuidance plan, bool driving, bool rerouted = false);
    void clear();
    bool active() const { return active_; }
    const RouteGuidance& plan() const { return plan_; }

    // Announcements due at this route distance (in speaking order).
    QVector<Announcement> update(double alongM);
    QVector<Announcement> arrived();
    // Next instruction for the turn card (distance from alongM).
    contracts::GuidanceInstruction instruction(double alongM) const;

    static QString lengthPhrase(double metres);  // “800米”“2.3公里”（< 200 m 取整到 10 m，否则 50 m）
    static QString aheadPhrase(double metres);   // “前方500米”“前方1.2公里”

private:
    QString maneuverText(int index, double distanceM, bool now) const;
    QString onwardText(int fromManeuver, double alongM) const;

    RouteGuidance plan_;
    bool active_ = false, driving_ = false, rerouted_ = false, started_ = false;
    bool approachSaid_ = false, arrivedSaid_ = false;
    int next_ = 0;
    QVector<double> tierSaid_;  // per maneuver: smallest tier already spoken
    QSet<int> limitSaid_;
    int lastLimitKmh_ = 0;
    double lastLimitEndM_ = -1e9;
};

} // namespace p1::app::guidance
