#pragma once
// 4 号第 3 次作业：偏航判定去抖器（include/contracts/NavigationController.h 第 ⑥ 节
// 已确认策略"候选 2"的实现，用户 2026-10-28 选定）。
//
// 策略（契约原文，本类只实现阈值与持续时间，不计算偏离量）：
//   · 偏航判定：横向偏离路线 **> 15 米** 且 **持续 ≥ 3 秒**（至少 3 个连续帧）才判定偏航；
//     单次超阈值不判定，避免 GNSS 抖动误判。
//   · 回归判定（契约【OffRoute】行 locationUpdated "回归判定由第 3 次实现"）：
//     对称处理——偏离 ≤ 15 米持续 ≥ 3 秒（≥ 3 帧）视为回归路线。
//   · 时间基准：定位样本时间戳（第 ⑥ 节：间隔按样本时间戳计算，不按墙钟，保证回放确定性）。
//
// 输入约定：deviationM 来自 3 号 MapMatcher 的 MapMatchResult::distanceToRouteM
// （NavigationTypes.h 文件头 ⑦：米值由 3 号在其坐标框架内算好，4 号不二次换算）。
// deviationM 为空（匹配失败）或样本精度过低（调用方过滤后不喂入）时视为"无证据"：
// 进行中的连续计数复位，但不改变已锁存的状态（见下）。
//
// 锁存语义：一旦发出 offRouteConfirmed，后续样本不再重复确认偏航（控制器侧
// "already off-route" 丢弃不产生事件噪音），直到回归确认或 reset()。状态机：
//   Idle →（>15m 起）OverRunning →（≥3s 且 ≥3 帧）OffRouteLatched 发 offRouteConfirmed
//        →（≤15m 起）BackRunning →（≥3s 且 ≥3 帧）发 backOnRouteConfirmed → Idle
// 连续性：OverRunning 期间出现 ≤15m 帧则复位回 Idle；BackRunning 期间出现 >15m 帧则退回 OffRouteLatched。
// paused=true 时整体跳过（暂停不推进偏航/回归计时，契约【Navigating】行"paused 只更新位置不推进"）。
#include "contracts/LocationTypes.h"

#include <QObject>
#include <cmath>
#include <optional>

namespace p1::navigation {

class OffRouteDetector final : public QObject {
    Q_OBJECT
public:
    // 契约第 ⑥ 节固定阈值（不属于可调参数；如需变更须走契约变更流程）。
    static constexpr double kThresholdM = 15.0;
    static constexpr qint64 kMinDurationMs = 3000;
    static constexpr int kMinFrames = 3;

    explicit OffRouteDetector(QObject* parent = nullptr) : QObject(parent) {}

signals:
    // 偏航确认：偏离 >15 m 持续 ≥3 s（≥3 连续帧）达成，携带触发的定位样本 seq。
    void offRouteConfirmed(std::uint64_t locationSeq);
    // 回归确认：偏航锁存后偏离 ≤15 m 持续 ≥3 s（≥3 帧）达成。
    void backOnRouteConfirmed(std::uint64_t locationSeq);

public:
    // 喂入一个样本及其偏离距离（空 = 匹配失败/精度过滤，无证据）。
    void feed(const p1::contracts::PositionSample& sample, std::optional<double> deviationM, bool paused) {
        if (paused) return; // 暂停冻结：不推进、不复位
        if (!deviationM.has_value() || !std::isfinite(*deviationM)) {
            // 无证据：连续性中断。进行中的计数复位；锁存态保持（不因缺数据而确认任何方向）。
            if (phase_ == Phase::OverRunning) phase_ = Phase::Idle;
            if (phase_ == Phase::BackRunning) phase_ = Phase::OffRouteLatched;
            return;
        }
        const bool over = *deviationM > kThresholdM;
        switch (phase_) {
        case Phase::Idle:
            if (over) startRun(sample);
            break;
        case Phase::OverRunning:
            if (over) {
                ++frames_;
                if (confirmDue(sample)) {
                    emit offRouteConfirmed(sample.seq);
                    phase_ = Phase::OffRouteLatched;
                }
            } else {
                phase_ = Phase::Idle; // 连续性中断
            }
            break;
        case Phase::OffRouteLatched:
            if (!over) startRun(sample); // 进入回归观察
            break;
        case Phase::BackRunning:
            if (!over) {
                ++frames_;
                if (confirmDue(sample)) {
                    emit backOnRouteConfirmed(sample.seq);
                    phase_ = Phase::Idle;
                }
            } else {
                phase_ = Phase::OffRouteLatched; // 回归连续性中断
            }
            break;
        }
    }

    // 新路线生效 / 回归被采纳 / 重新导航时复位（回到 Idle 观察态）。
    void reset() { phase_ = Phase::Idle; }

private:
    enum class Phase : std::uint8_t { Idle, OverRunning, OffRouteLatched, BackRunning };

    void startRun(const p1::contracts::PositionSample& sample) {
        firstMs_ = sample.timestampMs;
        frames_ = 1;
        phase_ = (phase_ == Phase::OffRouteLatched) ? Phase::BackRunning : Phase::OverRunning;
    }
    bool confirmDue(const p1::contracts::PositionSample& sample) const {
        return frames_ >= kMinFrames && sample.timestampMs - firstMs_ >= kMinDurationMs;
    }

    Phase phase_ = Phase::Idle;
    qint64 firstMs_ = 0;
    int frames_ = 0;
};

} // namespace p1::navigation
