#pragma once
// 4 号第 3 次作业：偏航判定去抖器（include/contracts/NavigationController.h 第 ⑥ 节
// 已确认策略"候选 2"的实现，用户 2026-10-28 选定）。
//
// 策略（契约原文，本类只实现阈值与持续时间，不计算偏离量）：
//   · 偏航判定：横向偏离路线 **> 15 米** 且 **持续 ≥ 3 秒**（至少 3 个连续帧）才判定偏航；
//     单次超阈值不判定，避免 GNSS 抖动误判。
//   · 回归判定（契约【OffRoute】行 locationUpdated "回归判定由第 3 次实现"）：
//     对称处理——偏离 ≤ 15 米持续 ≥ 3 秒（≥ 3 帧）视为回归路线。
//   · 实现：阶段转换表见 navigation/fsm/NavigationFsm.h（OffRouteFsm），由 Boost.MSM
//     驱动（DEC-20261201-1-nav-fsm-01）；本类只把偏离量映射为 Over/Within/NoEvidence 事件。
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

#include "navigation/fsm/NavigationFsm.h"
#include <QObject>
#include <cmath>
#include <optional>

namespace p1::navigation {

class OffRouteDetector final : public QObject {
    Q_OBJECT
public:
    static constexpr double kThresholdM = 15.0;
    static constexpr qint64 kMinDurationMs = 3000;
    static constexpr int kMinFrames = 3;
    explicit OffRouteDetector(QObject* parent = nullptr) : QObject(parent) {}
signals:
    void offRouteConfirmed(std::uint64_t locationSeq);
    void backOnRouteConfirmed(std::uint64_t locationSeq);
public:
    void feed(const p1::contracts::PositionSample& sample, std::optional<double> deviationM, bool paused) {
        if (paused) return; // 暂停冻结：不推进、不复位
        const auto deviation = !deviationM.has_value() || !std::isfinite(*deviationM)
                                   ? fsm::Deviation::NoEvidence
                                   : (*deviationM > kThresholdM ? fsm::Deviation::Over : fsm::Deviation::Within);
        switch (fsm_.feed(deviation, sample.timestampMs)) {
        case fsm::DebounceOutcome::OffRouteConfirmed: emit offRouteConfirmed(sample.seq); break;
        case fsm::DebounceOutcome::BackOnRouteConfirmed: emit backOnRouteConfirmed(sample.seq); break;
        case fsm::DebounceOutcome::None: break;
        }
    }
    void reset() { fsm_.reset(); }

private:
    fsm::OffRouteFsm fsm_{kMinFrames, kMinDurationMs};
};

} // namespace p1::navigation
