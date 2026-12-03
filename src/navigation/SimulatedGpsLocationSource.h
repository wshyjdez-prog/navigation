#pragma once
// 模拟 GPS 位置源（1 号实现，SourceKind::Mock）：调用方给出“真实位置”，本源用 GpsDriftModel
// 加上漂移误差后，按 contracts::LocationSource 契约发出 positionUpdated。
// 用途：在电脑上把“真值 → 带误差的 GPS 点 → 地图匹配 → 偏航/重算”整条链路跑起来
// （地图页“导航”按钮把它接到 NavigationWorkflow::startNavigation()）。
// 不得作为真实定位、GeoClue2 适配或 G6 联调的验收证据。
//
// 与 MockLocationSource 的区别：后者回放固定轨迹文件；本源由调用方逐点推送真值
// （沿路线行驶或鼠标拖动的位置），误差在运行时生成，可用同一种子复现。
//
// 契约（见 contracts/LocationSource.h）：
//   - 只在所属线程（GUI 线程）调用；信号在该线程同步发出。
//   - start()：sessionId 递增、seq 从 0 重新开始、漂移状态按种子重置；Idle/Stopped → Starting → Active。
//   - publish()：仅 Active 时生效；timestampMs 必须严格递增。同一次调用内的信号顺序：
//     positionUpdated →（报告精度超过阈值时）errorOccurred(AccuracyTooLow)。
//   - stop()：同步；若当前不是 Stopped，发出且仅发出一次 statusChanged(Stopped)，之后不再发任何信号。
//   - 析构等价于 stop()，但不发 statusChanged。
#include "contracts/LocationSource.h"
#include "navigation/GpsDriftModel.h"

#include <cstdint>
#include <optional>

namespace p1::navigation {

class SimulatedGpsLocationSource final : public contracts::LocationSource {
    Q_OBJECT
public:
    explicit SimulatedGpsLocationSource(QObject* parent = nullptr,
                                        std::uint64_t seed = GpsDriftModel::kDefaultSeed,
                                        GpsDriftParameters parameters = {});
    ~SimulatedGpsLocationSource() override;

    void start() override;
    void stop() override;
    contracts::LocationStatus status() const override { return status_; }
    contracts::SourceKind kind() const override { return contracts::SourceKind::Mock; }
    std::uint64_t sessionId() const override { return sessionId_; }

    // 下一次 start() 使用的种子（当前会话不受影响）。
    void setSeed(std::uint64_t seed) { seed_ = seed; }
    std::uint64_t seed() const { return seed_; }
    bool setParameters(const GpsDriftParameters& parameters) { return model_.setParameters(parameters); }
    // 报告精度阈值（米）：超过时样本照常发出，并追加 AccuracyTooLow 错误。空表示不检查。
    void setMaxHorizontalAccuracyM(std::optional<double> meters) { maxAccuracyM_ = meters; }

    // 由真值生成并发出一个模拟定位点；返回误差详情（供界面绘制/测试）。
    // 非 Active、非有限/越界真值或时间戳未递增时返回空且不发信号。
    // speedMps/bearingDeg 为真值的速度/方向，原样写入样本（接收机多普勒测速的近似）。
    std::optional<GpsFix> publish(double trueLatitudeDeg, double trueLongitudeDeg,
                                  std::int64_t timestampMs,
                                  std::optional<double> speedMps = std::nullopt,
                                  std::optional<double> bearingDeg = std::nullopt);

    static constexpr const char* kDataVersion = "simulated-gps-drift/1";

private:
    void setStatus(contracts::LocationStatus status);

    GpsDriftModel model_;
    std::uint64_t seed_;
    contracts::LocationStatus status_ = contracts::LocationStatus::Idle;
    std::uint64_t sessionId_ = 0;
    std::uint64_t nextSeq_ = 0;
    std::optional<std::int64_t> lastTimestampMs_;
    std::optional<double> maxAccuracyM_;
};

} // namespace p1::navigation
