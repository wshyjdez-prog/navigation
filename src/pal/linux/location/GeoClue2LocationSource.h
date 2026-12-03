#pragma once
// 4 号第 3 次作业：GeoClue2 定位适配器（LocationAdapter 的真实源实现，SourceKind::Real）。
//
// 职责（project.md 分工表第 4 行"LocationAdapter/GeoClue2、定位权限"）：
//   - 经 D-Bus（system bus）对接 org.freedesktop.GeoClue2：GetClient → 设 DesktopId /
//     RequestedAccuracyLevel → Start → 监听 Client::LocationUpdated → 读 Location 属性。
//   - 全部 D-Bus 调用走异步（QDBusPendingCallWatcher），回调在收到后经本对象所在线程
//     发出信号（本对象须位于 GUI 线程；D-Bus 回调由 Qt 投递回该线程，满足
//     include/contracts/LocationSource.h 文件头 ① 的线程规则）。
//   - 状态映射：启动请求中 Starting；Start 成功等待首个 fix 为 NoFix（状态机据此启动
//     定位丢失计时）；首个位置到达转 Active；服务不存在/GetClient 失败 → Unavailable；
//     Start 被拒（桌面 ID 未授权等）→ PermissionDenied。均可由测试验证。
//
// 权限模型：GeoClue2 按调用方 DesktopId 授权——桌面会话内由授权代理（如
// gnome-shell）向用户确认；无代理场景需在 /etc/geoclue/geoclue.conf 或
// /etc/geoclue/conf.d/ 加 per-app 配置（样例见 packaging/linux/geoclue/conf.d/）。
// 未授权时 Start 回复 AccessDenied → 本类发 PermissionDenied。
//
// 替换点：实现 contracts::LocationSource，导航状态机经 attachLocationSource() 使用，
// 与 MockLocationSource（回放）可互换，导航层零改动。
// 平台约束由 CMake 门控（src/pal/linux/location 仅在 UNIX 且 Qt6::DBus 可用时构建）。
#include "contracts/LocationSource.h"

#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QString>
#include <QTimer>
#include <QVariant>

namespace p1::pal {

// GeoClue2 Location.Timestamp 属性为 D-Bus 结构体 (tt)：秒 + 微秒。经 GetAll 取回的
// 复合类型在 QVariant 中是 QDBusArgument，直接 .toList() 会得到空表；本函数两种形态
// 都能解析。返回 false 表示缺失/形态不符（调用方退化为墙钟，契约仍满足）。
bool parseGeoClue2Timestamp(const QVariant& value, std::int64_t* outMs);

// 默认 DesktopId：Flatpak 沙箱（存在 /.flatpak-info）内为应用 id cn.p1.Navigation
// （与 packaging/flatpak/cn.p1.Navigation.yml 的 app-id 一致）；原生安装为
// p1-navigation（与 packaging/linux/p1-navigation.desktop 及 geoclue 授权配置一致）。
QString defaultGeoClue2DesktopId();

class GeoClue2LocationSource final : public p1::contracts::LocationSource {
    Q_OBJECT
public:
    static constexpr std::uint32_t kDefaultAccuracyLevel = 8; // GCL_ACCURACY_LEVEL_EXACT

    explicit GeoClue2LocationSource(QObject* parent = nullptr);
    ~GeoClue2LocationSource() override;

    // GeoClue2 客户端标识（DesktopId，须获得 geoclue 授权才能取到位置——
    // 配置方法见 packaging/linux/geoclue/conf.d/50-p1-navigation.conf 与 docs/location-adapter.md）。
    // 默认值经 defaultGeoClue2DesktopId() 按运行环境（原生/Flatpak）解析。
    void setDesktopId(const QString& desktopId) { desktopId_ = desktopId; }
    QString desktopId() const { return desktopId_; }
    // 请求的精度等级（GeoClue2 枚举：1=国家 2=城市 3=街区 4=街道 6=精确）。1..8。
    bool setRequestedAccuracyLevel(std::uint32_t level);
    std::uint32_t requestedAccuracyLevel() const { return accuracyLevel_; }
    // 首个 fix 的等待提示（仅演示输出用）：Start 成功后源处于 NoFix，直到首个位置。

    // ── contracts::LocationSource ────────────────────────────────────────────
    void start() override;
    void stop() override;
    p1::contracts::LocationStatus status() const override { return status_; }
    p1::contracts::SourceKind kind() const override { return p1::contracts::SourceKind::Real; }
    std::uint64_t sessionId() const override { return sessionId_; }

private slots:
    void onGetClientDone(QDBusPendingCallWatcher* watcher);
    void onStartDone(QDBusPendingCallWatcher* watcher);
    void onLocationUpdated(const QDBusObjectPath& oldLocation, const QDBusObjectPath& newLocation);
    void onLocationPropsDone(QDBusPendingCallWatcher* watcher);

private:
    void setStatus(p1::contracts::LocationStatus status);
    void failWith(p1::contracts::LocationErrorCode code, const QString& message);
    // 1 号修正（2026-12-03）：原条件还要求 clientPath_ 非空，而 GetClient 回调里 clientPath_ 在检查之后
    // 才赋值，导致回复总被丢弃、永远不调用 Start（只能 10 s 超时）；stop() 后也未失效。现以
    // “发起调用时的会话号 + 未停止”判定，会话号记在各 D-Bus watcher 的 kSessionProperty 上。
    bool stillCurrent(std::uint64_t session) const {
        return session != 0 && session == sessionId_ && status_ != p1::contracts::LocationStatus::Stopped;
    }
    static std::uint64_t sessionOf(const QObject* watcher);
    QDBusPendingCallWatcher* track(const QDBusPendingCall& call);

    QTimer startTimer_; // start() 超时保护（Starting 状态最长 10 秒）

    QString desktopId_ = defaultGeoClue2DesktopId();
    std::uint32_t accuracyLevel_ = kDefaultAccuracyLevel;
    p1::contracts::LocationStatus status_ = p1::contracts::LocationStatus::Idle;
    std::uint64_t sessionId_ = 0;
    std::uint64_t nextSeq_ = 0;
    QDBusObjectPath clientPath_;
};

} // namespace p1::pal
