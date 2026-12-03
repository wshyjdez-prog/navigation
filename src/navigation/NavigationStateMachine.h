#pragma once
// 4 号第 3 次作业：导航状态机（NavigationController 契约的正式实现）。
//
// 实现依据（照抄编码，不自创行为）：
//   - 状态转换表：include/contracts/NavigationController.h 第 ⑤ 节（逐条实现，测试逐条覆盖）；
//   - 偏航判定与重算去重：同文件第 ⑥ 节（候选 2）：>15m 且 ≥3s（≥3 帧）判偏航；
//     重算最小间隔 10 秒；在途 requestId 未回流前不发新请求；间隔按定位样本时间戳计算；
//   - 线程/所有权/停止/陈旧结果四条硬性规则：同文件文件头 ①②③④。
//
// 第 3 次作业补定的阈值（此前契约标注"尚未确定"，本次按 DEC-20261126-4-state-machine-01
// 确定并记录，均可经 setter 覆盖以便测试）：
//   · 到达半径 25 米：沿路线剩余距离 ≤ 25 米判到达（arrived）；
//   · 定位丢失阈值 30 秒：Planning/Navigating/OffRoute 下连续 30 秒无有效定位 → 中止；
//   · 精度过低阈值 50 米：水平精度 > 50 米的样本只更新位置，不参与偏航/到达判定；
//   · 回归判定：偏航态下偏离 ≤15 米持续 ≥3 秒（≥3 帧）→ 视为回归，回 Navigating
//     （事件映射为 RouteUpdated + reason="定位回归路线"，契约无专用事件种类）。
//
// 协作边界（project.md 交接边界）：3 号 MapMatcher 给出偏离量/沿路线距离（米），
// 本状态机只做阈值判定、去重与状态推进；RoutePlanner 结果经 requestId 采纳。
// 匹配链路：locationUpdated 采纳后发 mapMatchRequested，消费方（1 号装配层/测试）
// 把 MapMatchResult 经 mapMatchReady() 送回；未接匹配器时状态机仍可运行（仅不判偏航/不推进引导）。
//
// 定位源接线：attachLocationSource() 连接位置源信号（位置→locationUpdated、错误→
// 权限拒绝/服务不可用在导航中按 AbortedByLocationLost 中止、NoFix→丢失计时）。
// 控制器不持有源（契约 ②），stop() 不停止源——定位源可与导航解耦常开（转换表【Idle】行）。
#include "contracts/LocationSource.h"
#include "contracts/NavigationController.h"
#include "navigation/OffRouteDetector.h"

#include <QDateTime>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <optional>
#include <vector>

namespace p1::navigation {

class NavigationStateMachine final : public p1::contracts::NavigationController {
    Q_OBJECT
public:
    // 契约第 ⑥ 节固定策略（不可调）。
    static constexpr double kOffRouteThresholdM = OffRouteDetector::kThresholdM; // 15 米
    static constexpr qint64 kRerouteMinIntervalMs = 10000;                       // 重算最小间隔 10 秒

    explicit NavigationStateMachine(QObject* parent = nullptr);
    ~NavigationStateMachine() override;

    // ── 可选装配（第 3 次作业新增的接线点） ─────────────────────────────────
    // 连接位置源（不取得所有权）。重复调用以最后一次为准；传 nullptr 解除接线。
    // 位置样本→locationUpdated；错误/状态→权限拒绝、服务不可用、定位丢失处理。
    void attachLocationSource(p1::contracts::LocationSource* source);
    // 匹配结果回流入口（对应契约信号 mapMatchRequested 的应答；实现层方法，非契约方法）。
    void mapMatchReady(const p1::contracts::MapMatchResult& result);

    // ── 阈值配置（DEC-20261126-4-state-machine-01，默认值即决策值；越界不修改） ──
    bool setArrivalRadiusM(double meters);            // 默认 25；>0 有效
    bool setLocationLostTimeoutMs(qint64 ms);         // 默认 30000；>0 有效
    bool setMaxHorizontalAccuracyM(double meters);    // 默认 50；>0 有效；精度低于阈值的样本不参与判定
    double arrivalRadiusM() const { return arrivalRadiusM_; }
    qint64 locationLostTimeoutMs() const { return locationLostTimeoutMs_; }
    double maxHorizontalAccuracyM() const { return maxHorizontalAccuracyM_; }

    // 测试注入时钟（返回 Unix 毫秒）；默认 QDateTime::currentMSecsSinceEpoch。
    // 仅用于定位丢失阈值等墙钟逻辑的确定性测试；偏航/重算去重按样本时间戳，不受影响。
    void setClockForTest(std::function<qint64()> clock) { clock_ = std::move(clock); }

    // 测试观察：全部事件（含被丢弃的），与 RecordingController 同构。
    const std::vector<p1::contracts::NavigationEvent>& events() const { return events_; }
    void clearEvents() { events_.clear(); }
    // 最近一次结果回流是否发生在构造线程（回归守护：队列连接生效证明）。
    bool lastCallbackOnControllerThread() const { return lastCallbackOnControllerThread_; }

    // ── contracts::NavigationController（转换表第 ⑤ 节逐条实现） ─────────────
    p1::contracts::NavigationSnapshot snapshot() const override;
    p1::contracts::NavigationStatus status() const override { return fsm_.status(); }
    bool paused() const override { return paused_; }
    std::uint64_t navigationId() const override { return navigationId_; }
    std::uint64_t currentRequestId() const override { return currentRequestId_; }

    std::uint64_t start(const p1::contracts::RoutePlanRequest& request) override;
    bool pause() override;
    bool resume() override;
    void stop() override;
    void locationUpdated(const p1::contracts::PositionSample& sample) override;
    std::uint64_t requestReroute(const p1::contracts::RerouteRequest& request) override;
    void routeResultReady(const p1::contracts::RoutePlanResult& result) override;
    void routeFailed(std::uint64_t requestId, p1::contracts::NavigationErrorCode code,
                     const QString& message) override;
    void arrived(std::uint64_t locationSeq) override;
    void offRoute(std::uint64_t locationSeq) override;

private:
    // 事件/错误/状态发射辅助（与 RecordingController 同构；kind→reason 由调用点写明）。
    void emitEvent(p1::contracts::NavigationEventKind kind, const QString& reason,
                   std::uint64_t requestId = 0, std::optional<std::uint64_t> locationSeq = {});
    void emitError(p1::contracts::NavigationErrorCode code, const QString& message,
                   std::uint64_t requestId = 0);
    void emitStatusChanged();
    void emitSnapshot();

    // 偏航判定与重算去重（第 ⑥ 节策略）。
    void applyRoute(const p1::contracts::RoutePlanRef& route,
                    const std::vector<p1::contracts::GuidanceInstruction>& instructions,
                    p1::contracts::NavigationEventKind kind, const QString& reason);
    void advanceGuidanceAndProgress(double alongRouteM, std::uint64_t locationSeq);
    void handleOffRouteConfirmed(std::uint64_t locationSeq);
    void handleBackOnRouteConfirmed(std::uint64_t locationSeq);
    void maybeIssueAutoReroute();                          // 在途/10 秒间隔去重后发起重算
    std::uint64_t issueReroutePlan(const p1::contracts::GeoCoordinate& origin,
                                   const std::optional<QString>& previousRouteId,
                                   std::optional<std::uint64_t> locationSeq);
    // 定位丢失（NoFix 超时）检测：QTimer 周期检查，超时中止。
    void checkLocationLost();
    void noteLocationError(const p1::contracts::LocationError& error);
    // 中止 → Idle（错误 + NavigationAborted + statusChanged）。
    void abortToIdle(p1::contracts::NavigationErrorCode code, const QString& message,
                     std::uint64_t requestId = 0);
    bool acceptingSamples() const {
        return status() == p1::contracts::NavigationStatus::Navigating ||
               status() == p1::contracts::NavigationStatus::OffRoute;
    }
    qint64 now() const { return clock_ ? clock_() : QDateTime::currentMSecsSinceEpoch(); }

    // ── 状态 ────────────────────────────────────────────────────────────────
    // 五态由 Boost.MSM 驱动（转换表见 navigation/fsm/NavigationFsm.h）。
    fsm::NavigationFsm fsm_;
    void transition(fsm::NavEvent event);
    bool paused_ = false;
    bool silent_ = false; // stop() 后到下次 start() 前静默（契约 ③）
    std::uint64_t navigationId_ = 0;
    std::uint64_t currentRequestId_ = 0;
    std::uint64_t generatedRequestId_ = 0;
    std::uint64_t generatedMatchId_ = 0;
    p1::contracts::GeoCoordinate destination_;
    QString dataVersion_;
    std::optional<p1::contracts::RoutePlanRef> route_;
    std::vector<p1::contracts::GuidanceInstruction> instructions_;
    std::size_t guidanceIndex_ = 0;
    // 当前已沿路线行驶的距离（最近一次匹配回流的 alongRouteDistanceM）。引导
    // 展示用：快照的 guidance 放下一条未执行指令，其 distanceToManeuverM 动态
    // 换算为"下一条动作点沿程位置 − 已走距离"（契约第 113 行相对距离口径，
    // 2026-12-03 再修）。
    std::optional<double> alongRouteDistanceM_;
    std::optional<double> remainingDistanceM_;
    std::optional<double> remainingDurationSec_;
    std::optional<p1::contracts::PositionSample> position_;
    std::uint64_t activeSessionId_ = 0;      // 已采纳样本的最大 sessionId；更旧会话的样本丢弃
    std::optional<qint64> lastRerouteSampleMs_; // 上次自动重算的样本时间戳（第 ⑥ 节：按样本时间戳）
    std::optional<qint64> locationLostSinceMs_; // NoFix 起始墙钟时刻
    std::vector<p1::contracts::NavigationEvent> events_;
    bool lastCallbackOnControllerThread_ = false;

    // 配置（默认值即 DEC-20261126-4-state-machine-01 决策值）。
    double arrivalRadiusM_ = 25.0;
    qint64 locationLostTimeoutMs_ = 30000;
    double maxHorizontalAccuracyM_ = 50.0;
    std::function<qint64()> clock_;

    // 接线。
    QPointer<p1::contracts::LocationSource> source_;
    OffRouteDetector detector_;
    QTimer lostTimer_; // 500ms 周期检查定位丢失；仅导航相关状态运行
};

} // namespace p1::navigation
