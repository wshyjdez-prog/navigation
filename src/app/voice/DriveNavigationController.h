#pragma once
// 1 号（第 4 次作业）：把地图页导航（ui::SimulatedDrive）以 4 号 NavigationController 契约暴露给
// VoiceNavigationBridge，使“暂停 / 继续 / 停止 / 还有多远”等语音指令作用于用户正在看的那次导航。
//
// 这是只读+控制命令的门面（facade），不是第二个状态机：
//   - snapshot()/status()/paused()/navigationId() 直接取自 SimulatedDrive（其快照来自 FMM 匹配位置）；
//   - pause()/resume()/stop() 调用 SimulatedDrive 的同名操作，并补发 NavigationPaused/Resumed/Stopped
//     事件（桥接据此播报“导航已暂停”等确认语）；
//   - start()/locationUpdated()/requestReroute()/routeResultReady()… 属于 4 号状态机与 3 号算法的输入，
//     地图页由 NavigationWorkflow 驱动，这里一律拒绝（返回 0 / 忽略）。开始导航与重算由桥接的
//     startNavigationRequested()/rerouteRequested() 信号交给地图页处理。
//   - 不转发引导（guidanceUpdated）：地图页的转向播报已经由 SimulatedDrive::announcement() 送达桥接，
//     再转发会重复播报。
// 线程：GUI 线程。drive 由地图页拥有，可能先于本对象销毁（QPointer 保护）。
#include "contracts/NavigationController.h"

#include <QPointer>

namespace p1::ui { class SimulatedDrive; }

namespace p1::app {

class DriveNavigationController final : public contracts::NavigationController {
    Q_OBJECT
public:
    explicit DriveNavigationController(ui::SimulatedDrive* drive, QObject* parent = nullptr);

    contracts::NavigationSnapshot snapshot() const override;
    contracts::NavigationStatus status() const override;
    bool paused() const override;
    std::uint64_t navigationId() const override { return navigationId_; }
    std::uint64_t currentRequestId() const override { return 0; }

    std::uint64_t start(const contracts::RoutePlanRequest&) override { return 0; }
    bool pause() override;
    bool resume() override;
    void stop() override;
    void locationUpdated(const contracts::PositionSample&) override {}
    std::uint64_t requestReroute(const contracts::RerouteRequest&) override { return 0; }
    void routeResultReady(const contracts::RoutePlanResult&) override {}
    void routeFailed(std::uint64_t, contracts::NavigationErrorCode, const QString&) override {}
    void arrived(std::uint64_t) override {}
    void offRoute(std::uint64_t) override {}

private:
    void onDriveChanged();
    void emitEvent(contracts::NavigationEventKind kind);

    QPointer<ui::SimulatedDrive> drive_;
    std::uint64_t navigationId_ = 0;
    bool wasActive_ = false;
};

}  // namespace p1::app
