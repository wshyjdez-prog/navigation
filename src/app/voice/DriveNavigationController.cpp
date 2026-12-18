#include "app/voice/DriveNavigationController.h"

#include "ui/map/SimulatedDrive.h"

#include <QDateTime>

namespace p1::app {

using namespace p1::contracts;

DriveNavigationController::DriveNavigationController(ui::SimulatedDrive* drive, QObject* parent)
    : NavigationController(parent), drive_(drive) {
    if (drive_) connect(drive_, &ui::SimulatedDrive::changed, this, &DriveNavigationController::onDriveChanged);
    onDriveChanged();
}

void DriveNavigationController::onDriveChanged() {
    const bool active = drive_ && drive_->active();
    if (active && !wasActive_) ++navigationId_;  // 每次开始导航是一个新会话（桥接据此重置引导去重）
    wasActive_ = active;
}

NavigationStatus DriveNavigationController::status() const {
    if (!drive_ || !drive_->active()) return NavigationStatus::Idle;
    if (drive_->arrived()) return NavigationStatus::Arrived;
    const auto& s = drive_->snapshot();
    return s ? s->status : NavigationStatus::Navigating;
}

bool DriveNavigationController::paused() const { return drive_ && drive_->paused(); }

NavigationSnapshot DriveNavigationController::snapshot() const {
    NavigationSnapshot s;
    if (drive_ && drive_->active() && drive_->snapshot()) s = *drive_->snapshot();
    s.status = status();
    s.paused = paused();
    s.navigationId = navigationId_;
    return s;
}

bool DriveNavigationController::pause() {
    // 真实定位不能暂停车辆（与地图页“暂停”按钮的可用条件一致）。
    if (!drive_ || !drive_->active() || drive_->arrived() || drive_->real() || drive_->paused()) return false;
    drive_->setPaused(true);
    if (!drive_->paused()) return false;
    emitEvent(NavigationEventKind::NavigationPaused);
    return true;
}

bool DriveNavigationController::resume() {
    if (!drive_ || !drive_->paused()) return false;
    drive_->setPaused(false);
    if (drive_->paused()) return false;
    emitEvent(NavigationEventKind::NavigationResumed);
    return true;
}

void DriveNavigationController::stop() {
    if (!drive_ || !drive_->active()) return;
    drive_->stop();
    emitEvent(NavigationEventKind::NavigationStopped);
}

void DriveNavigationController::emitEvent(NavigationEventKind kind) {
    NavigationEvent e;
    e.kind = kind;
    e.status = status();
    e.paused = paused();
    e.timestampMs = QDateTime::currentMSecsSinceEpoch();
    e.navigationId = navigationId_;
    e.source = drive_ && drive_->real() ? SourceKind::Real : SourceKind::Mock;
    emit navigationEventOccurred(e);
    emit statusChanged(e.status, e.paused);
}

}  // namespace p1::app
