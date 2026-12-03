#pragma once
// 地图页模拟导航（1 号）：真值 → 模拟 GPS 点 → 地图匹配 → 显示位置 / 偏航重算。
//
//   真值（模拟车辆真实所在）
//     · 沿当前路线按 NavigationSimulation 行驶（可暂停、倍速），或
//     · 被鼠标拖到任意位置（free_：可离开道路，用于模拟偏航）；
//   每个模拟秒把真值交给 SimulatedGpsLocationSource，加上 GpsDriftModel 漂移后发出 PositionSample；
//   样本经 NavigationWorkflow::startNavigation() 进入 3/4 号既有的连续导航：
//     16 点窗口 FMM/HMM 匹配 → 偏离路线 > 15 m 且持续 ≥ 3 s → 从匹配点重算 → 发布新路线；
//   地图上的车辆图标与仪表盘只使用 FMM 匹配后的位置（snapshot()），不直接使用真值。
//
// 新路线发布后：未在拖动时，真值吸附到新路线上离它最近的点继续行驶；拖动中则仍跟随鼠标，
// 松开时吸附到新路线。没有新路线时，松开处离路线 ≤ 20 m 则回到路线行驶，否则原地等待
// （GPS 与匹配持续进行，等待偏航重算）；等待期间若地图匹配连续 kSettleOnRouteFixes 次仍判定在
// 路线上（≤ 15 m，且无重算进行中），说明不会偏航，车辆回到路线最近点继续行驶（2026-12-03 修复：
// 匹配稳定层门限 ≥ 20 m，落点离路线 20–25 m 时原先会永久停住）。
// 到达：真值走到路线终点，且匹配位置的剩余距离 ≤ 25 m（与 4 号状态机到达阈值一致）。
//
// 语音引导：每条路线（开始与每次重算）用 guidance::buildRouteGuidance 生成机动点与限速区间，
// 匹配位置每更新一次交给 GuidanceAnnouncer，需要播报的句子经 announcement() 发出（转向卡同源）。
// 数据标记：GPS 样本与快照均为 SourceKind::Mock（输入为模拟定位）；匹配与重算是真实 FMM / A*。
//
// 真实定位（2026-12-03，1 号接入 4 号 GeoClue2）：startReal(source) 用外部 LocationSource
// （地图页传入 pal::GeoClue2LocationSource）代替“真值 → 模拟 GPS”；其余链路相同（FMM 匹配、
// 偏航重算、引导播报）。没有真值、不能拖动、暂停与倍速无效；到达只看匹配位置剩余 ≤ 25 m；
// 快照与定位点标为 SourceKind::Real。定位源由调用方拥有，本对象只负责 start()/stop() 与断开连接。
// 线程：只在 GUI 线程使用；内部 QTimer 与本对象同线程。
#include "app/guidance/GuidanceAnnouncer.h"
#include "contracts/LocationSource.h"
#include "contracts/NavigationTypes.h"
#include "navigation/GpsDriftModel.h"
#include "ui/map/NavigationSimulation.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QTimer>
#include <QVector>

#include <cstdint>
#include <optional>

namespace p1::app { class NavigationWorkflow; }
namespace p1::navigation { class SimulatedGpsLocationSource; }

namespace p1::ui {

class SimulatedDrive final : public QObject {
    Q_OBJECT
public:
    static constexpr int kGpsIntervalMs = 1000;  // simulated receiver: 1 Hz at 1×; 1 fix per real second when faster (spacing ≤ 4 s)
    static constexpr int kFixHistory = 24;       // fixes kept for drawing
    static constexpr double kRejoinRouteM = 20.0;
    static constexpr double kFarFromRouteM = 1000.0;
    static constexpr int kSettleOnRouteFixes = 4;     // > the 3 s off-route confirmation window  // real fix this far from the route: explain why nothing matches
    static constexpr double kArrivalM = 25.0;
    static constexpr int kTickMs = 100;

    explicit SimulatedDrive(app::NavigationWorkflow* flow, QObject* parent = nullptr);
    ~SimulatedDrive() override;

    // Starts on the workflow's current route. False (see lastError()) without a
    // loaded network/route or when the continuous navigation cannot start.
    bool start();
    // Real positioning from an external source (not owned; must outlive the run or be stopped first).
    bool startReal(contracts::LocationSource* source);
    void stop();
    bool real() const { return active_ && external_; }
    // Real mode: last status of the source, and how far the latest fix is from the route (metres).
    std::optional<contracts::LocationStatus> sourceStatus() const { return sourceStatus_; }
    QString sourceError() const { return sourceError_; }
    std::optional<double> fixDistanceToRouteM() const { return fixToRouteM_; }
    bool active() const { return active_; }
    bool arrived() const { return arrived_; }

    // Paused = the vehicle stops; GPS fixes and matching continue (static drift).
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    void setSpeedMultiplier(double multiplier);
    double speedMultiplier() const { return multiplier_; }
    // Tests turn the internal timer off and call tick() themselves.
    void setAutoTick(bool enabled);
    void tick(int wallElapsedMs);

    // Dragging moves the true position anywhere (x=longitude, y=latitude).
    void beginDrag();
    void dragTo(QPointF geo);
    void endDrag();
    bool dragging() const { return dragging_; }
    bool onRoute() const { return active_ && !free_; }

    std::optional<QPointF> truePosition() const;
    std::optional<QPointF> matchedPosition() const { return matched_; }
    const QVector<navigation::GpsFix>& recentFixes() const { return fixes_; }
    // Navigation snapshot at the FMM-matched position; empty before the first match.
    const std::optional<contracts::NavigationSnapshot>& snapshot() const { return snapshot_; }
    std::optional<double> matchedDistanceToRouteM() const { return matchedDistanceM_; }
    int rerouteCount() const { return reroutes_; }
    quint64 fixCount() const { return published_; }
    QString phase() const;
    QString lastError() const { return error_; }
    // Non-empty when the FMM programs were not found at start (map matching cannot run).
    QString matchingProblem() const { return backendProblem_; }
    // Voice guidance (announcement() is not emitted while disabled).
    void setVoiceEnabled(bool enabled) { voiceEnabled_ = enabled; }
    bool voiceEnabled() const { return voiceEnabled_; }
    const app::guidance::RouteGuidance& guidance() const { return announcer_.plan(); }
    QStringList spokenLog() const { return spoken_; }

signals:
    void changed();
    void announcement(const QString& text, bool urgent);

private:
    void onFlowChanged();
    void onMatchUpdated();
    bool publishFix();
    bool begin(contracts::LocationSource* source);
    void onExternalFix(const contracts::PositionSample& sample);
    void adoptRoute(const QVector<QPointF>& route);
    void arrive();
    bool liveIsOurs() const;
    void resetGuidance(bool rerouted);
    void say(const QVector<app::guidance::Announcement>& items);

    QPointer<app::NavigationWorkflow> flow_;  // owned elsewhere; may be destroyed first
    NavigationSimulation truth_, display_;
    QVector<QPointF> route_;
    std::optional<QPointF> free_, matched_;
    std::optional<double> matchedDistanceM_;
    navigation::SimulatedGpsLocationSource* source_ = nullptr;
    QPointer<contracts::LocationSource> external_;   // real mode, not owned
    QVector<QMetaObject::Connection> externalConnections_;
    std::optional<contracts::LocationStatus> sourceStatus_;
    QString sourceError_;
    std::optional<double> fixToRouteM_, externalSpeedMps_;
    QVector<navigation::GpsFix> fixes_;
    std::optional<contracts::NavigationSnapshot> snapshot_;
    QTimer timer_;
    QElapsedTimer clock_;
    bool autoTick_ = true;
    double multiplier_ = 1.0, simClockMs_ = 0.0;
    std::int64_t epochMs_ = 0, simTimeMs_ = 0;
    std::uint64_t liveSession_ = 0, lastMatchSeq_ = 0;
    bool haveMatch_ = false;
    quint64 runs_ = 0, published_ = 0;
    bool active_ = false, arrived_ = false, paused_ = false, dragging_ = false;
    bool reroutedDuringDrag_ = false;
    bool voiceEnabled_ = true, offRouteSaid_ = false;
    app::guidance::GuidanceAnnouncer announcer_;
    QStringList spoken_;  // everything announced in this run (tests, diagnostics)
    int reroutes_ = 0;
    int settledOnRoute_ = 0;  // consecutive on-route matches while waiting off the route
    QString error_, backendProblem_;
};

} // namespace p1::ui
