// 4 号第 3 次作业：GeoClue2 定位适配器实现（设计说明见 GeoClue2LocationSource.h）。
// GeoClue2 D-Bus 细节：
//   Manager: /org/freedesktop/GeoClue2/Manager, org.freedesktop.GeoClue2.Manager, GetClient() → (o)
//   Client:  org.freedesktop.GeoClue2.Client, 属性 DesktopId(s)/RequestedAccuracyLevel(u)，
//            方法 Start()/Stop()，信号 LocationUpdated(o old, o new)
//   Location: org.freedesktop.GeoClue2.Location, 属性 Latitude(d) Longitude(d) Accuracy(d)
//             Altitude(d) Speed(d) Heading(d) Timestamp((tt) 秒+微秒)
#include "pal/linux/location/GeoClue2LocationSource.h"

#include <QDBusConnection>
#include <QDBusArgument>
#include <QDBusError>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDateTime>
#include <QFileInfo>
#include <limits>

namespace p1::pal {

using p1::contracts::LocationError;
using p1::contracts::LocationErrorCode;
using p1::contracts::LocationStatus;
using p1::contracts::PositionSample;
using p1::contracts::SourceKind;

namespace {
constexpr const char* kManagerService = "org.freedesktop.GeoClue2";
constexpr const char* kManagerPath = "/org/freedesktop/GeoClue2/Manager";
constexpr const char* kManagerInterface = "org.freedesktop.GeoClue2.Manager";
constexpr const char* kClientInterface = "org.freedesktop.GeoClue2.Client";
constexpr const char* kLocationInterface = "org.freedesktop.GeoClue2.Location";
constexpr const char* kSessionProperty = "p1Session";
} // namespace

std::uint64_t GeoClue2LocationSource::sessionOf(const QObject* watcher) {
    return watcher->property(kSessionProperty).toULongLong();
}

QDBusPendingCallWatcher* GeoClue2LocationSource::track(const QDBusPendingCall& call) {
    auto* watcher = new QDBusPendingCallWatcher(call, this);
    watcher->setProperty(kSessionProperty, QVariant::fromValue<qulonglong>(sessionId_));
    return watcher;
}

bool parseGeoClue2Timestamp(const QVariant& value, std::int64_t* outMs) {
    if (outMs == nullptr) return false;
    // quint64 与 QDBusArgument::operator>> 的 (unsigned long long) 重载精确匹配。
    quint64 sec = 0;
    quint64 usec = 0;
    if (value.canConvert<QDBusArgument>()) {
        // GetAll 对结构体 (tt) 返回 QDBusArgument，需手工拆包（.toList() 恒为空表）。
        QDBusArgument arg = value.value<QDBusArgument>();
        arg.beginStructure();
        arg >> sec >> usec;
        arg.endStructure();
        if (!arg.atEnd()) return false; // 形态不符：不是二元 (tt)
    } else {
        // 兼容个别绑定直接给 QVariantList 的形态。
        const QList<QVariant> list = value.toList();
        if (list.size() != 2) return false;
        bool okSec = false;
        bool okUsec = false;
        sec = list[0].toULongLong(&okSec);
        usec = list[1].toULongLong(&okUsec);
        if (!okSec || !okUsec) return false;
    }
    *outMs = static_cast<std::int64_t>(sec) * 1000 +
             static_cast<std::int64_t>(usec / 1000);
    return true;
}

QString defaultGeoClue2DesktopId() {
    // Flatpak 沙箱内 .desktop 文件被重命名为 app-id（cn.p1.Navigation.desktop），
    // GeoClue2 按该 desktop id 授权；原生安装则为 p1-navigation.desktop。
    if (QFileInfo::exists(QStringLiteral("/.flatpak-info")))
        return QStringLiteral("cn.p1.Navigation");
    return QStringLiteral("p1-navigation");
}

GeoClue2LocationSource::GeoClue2LocationSource(QObject* parent) : LocationSource(parent) {
    // 启动超时：Starting 超过 10 秒未收敛 → 服务不可用（实测无 agent 的虚拟机
    // GetClient 可挂 20+ 秒后 NoReply，必须给用户可观测的失败而不是无限等待）。
    startTimer_.setSingleShot(true);
    connect(&startTimer_, &QTimer::timeout, this, [this] {
        if (status_ == LocationStatus::Starting) {
            setStatus(LocationStatus::Unavailable);
            failWith(LocationErrorCode::ServiceUnavailable,
                     QStringLiteral("GeoClue2 启动超时（服务无响应或 agent 缺失）"));
        }
    });
}

GeoClue2LocationSource::~GeoClue2LocationSource() {
    // 契约 ②：析构等价于 stop() 但不再发任何信号——sessionId 清零使 stillCurrent() 失效，
    // 残留异步回调（onGetClientDone/onStartDone/onLocationPropsDone）入口即被丢弃。
    sessionId_ = 0;
    if (!clientPath_.path().isEmpty() && status_ != LocationStatus::Stopped &&
        status_ != LocationStatus::Idle) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            kManagerService, clientPath_.path(), kClientInterface, QStringLiteral("Stop"));
        QDBusConnection::systemBus().asyncCall(call); // fire-and-forget
        QDBusConnection::systemBus().disconnect(
            kManagerService, clientPath_.path(), kClientInterface,
            QStringLiteral("LocationUpdated"), this,
            SLOT(onLocationUpdated(QDBusObjectPath, QDBusObjectPath)));
    }
}

bool GeoClue2LocationSource::setRequestedAccuracyLevel(std::uint32_t level) {
    if (level < 1 || level > 8) return false;
    accuracyLevel_ = level;
    return true;
}

void GeoClue2LocationSource::setStatus(LocationStatus status) {
    if (status_ == status) return;
    status_ = status;
    emit statusChanged(status_);
}

void GeoClue2LocationSource::failWith(LocationErrorCode code, const QString& message) {
    LocationError error;
    error.code = code;
    error.message = message;
    error.timestampMs = QDateTime::currentMSecsSinceEpoch();
    error.sessionId = sessionId_;
    error.source = SourceKind::Real;
    emit errorOccurred(error);
}

// ── start：Idle/Stopped/PermissionDenied/Unavailable 均可再次 start（契约 ②）────
void GeoClue2LocationSource::start() {
    if (status_ == LocationStatus::Starting || status_ == LocationStatus::Active ||
        status_ == LocationStatus::NoFix) {
        return; // 运行中空操作（契约 ②）
    }
    ++sessionId_;
    nextSeq_ = 0;
    setStatus(LocationStatus::Starting);
    startTimer_.start(10000);

    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected()) {
        // 无 system bus（容器/无桌面服务环境）：服务不可用，可验证。
        setStatus(LocationStatus::Unavailable);
        failWith(LocationErrorCode::ServiceUnavailable,
                 QStringLiteral("D-Bus system bus 不可用，无法访问 GeoClue2"));
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(kManagerService, kManagerPath,
                                                       kManagerInterface, QStringLiteral("GetClient"));
    QDBusPendingCallWatcher* watcher = track(bus.asyncCall(call));
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            &GeoClue2LocationSource::onGetClientDone);
}

void GeoClue2LocationSource::onGetClientDone(QDBusPendingCallWatcher* watcher) {
    const std::uint64_t session = sessionOf(watcher);
    watcher->deleteLater();
    if (!stillCurrent(session)) return;
    QDBusPendingReply<QDBusObjectPath> reply = *watcher;
    if (reply.isError()) {
        const QDBusError err = reply.error();
        setStatus(LocationStatus::Unavailable);
        failWith(LocationErrorCode::ServiceUnavailable,
                 QStringLiteral("GeoClue2 GetClient 失败（服务未运行？）：%1")
                     .arg(err.name()));
        return;
    }
    clientPath_ = reply.value();

    // 设置客户端属性（服务已证明可达，同步短超时可接受）。
    QDBusConnection bus = QDBusConnection::systemBus();
    QDBusInterface client(kManagerService, clientPath_.path(), kClientInterface, bus, this);
    client.setTimeout(2000);
    client.setProperty("DesktopId", desktopId_);
    client.setProperty("RequestedAccuracyLevel", accuracyLevel_);

    // 订阅 LocationUpdated（system bus 上的服务信号，转投本线程）。
    bus.disconnect(kManagerService, clientPath_.path(), kClientInterface,
                   QStringLiteral("LocationUpdated"), this,
                   SLOT(onLocationUpdated(QDBusObjectPath, QDBusObjectPath)));
    bus.connect(kManagerService, clientPath_.path(), kClientInterface,
                QStringLiteral("LocationUpdated"), this,
                SLOT(onLocationUpdated(QDBusObjectPath, QDBusObjectPath)));

    QDBusMessage startCall = QDBusMessage::createMethodCall(
        kManagerService, clientPath_.path(), kClientInterface, QStringLiteral("Start"));
    QDBusPendingCallWatcher* startWatcher =
        track(bus.asyncCall(startCall));
    connect(startWatcher, &QDBusPendingCallWatcher::finished, this,
            &GeoClue2LocationSource::onStartDone);
}

void GeoClue2LocationSource::onStartDone(QDBusPendingCallWatcher* watcher) {
    const std::uint64_t session = sessionOf(watcher);
    watcher->deleteLater();
    if (!stillCurrent(session)) return;
    QDBusPendingReply<> reply = *watcher;
    if (reply.isError()) {
        const QString name = reply.error().name();
        // GeoClue2 按桌面 ID 授权；未授权/被拒绝 → PermissionDenied，可验证。
        const bool denied = name.contains(QLatin1String("AccessDenied"), Qt::CaseInsensitive) ||
                            name.contains(QLatin1String("Authentication"), Qt::CaseInsensitive) ||
                            name.contains(QLatin1String("Authorization"), Qt::CaseInsensitive);
        setStatus(denied ? LocationStatus::PermissionDenied : LocationStatus::Unavailable);
        failWith(denied ? LocationErrorCode::PermissionDenied : LocationErrorCode::ServiceUnavailable,
                 QStringLiteral("GeoClue2 Start 被拒：%1").arg(name));
        return;
    }
    // Start 成功：等待首个 fix（NoFix），首个位置到达转 Active；状态机据此启动丢失计时。
    setStatus(LocationStatus::NoFix);
}

void GeoClue2LocationSource::onLocationUpdated(const QDBusObjectPath& oldLocation,
                                               const QDBusObjectPath& newLocation) {
    Q_UNUSED(oldLocation);
    const std::uint64_t session = sessionId_;
    if (!stillCurrent(session)) return;
    if (newLocation.path().isEmpty()) return;

    // 异步读取位置属性（org.freedesktop.DBus.Properties.GetAll）。
    QDBusMessage call = QDBusMessage::createMethodCall(
        kManagerService, newLocation.path(), QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("GetAll"));
    call << QString::fromLatin1(kLocationInterface);
    QDBusPendingCallWatcher* watcher =
        track(QDBusConnection::systemBus().asyncCall(call));
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            &GeoClue2LocationSource::onLocationPropsDone);
}

void GeoClue2LocationSource::onLocationPropsDone(QDBusPendingCallWatcher* watcher) {
    const std::uint64_t session = sessionOf(watcher);
    watcher->deleteLater();
    if (!stillCurrent(session)) return;
    QDBusPendingReply<QVariantMap> reply = *watcher;
    if (reply.isError()) return;
    const QVariantMap props = reply.value();

    const double lat = props.value(QStringLiteral("Latitude")).toDouble();
    const double lon = props.value(QStringLiteral("Longitude")).toDouble();
    if (lat == 0.0 && lon == 0.0) return; // 无有效位置

    PositionSample sample;
    sample.coordinate.latitudeDeg = lat;
    sample.coordinate.longitudeDeg = lon;
    sample.coordinate.crs = p1::contracts::CoordinateSystem::WGS84;
    // Timestamp 属性为 (tt)：秒 + 微秒（GetAll 返回 QDBusArgument，parseGeoClue2Timestamp
    // 同时兼容 list 形态）；缺失/形态不符时退化为墙钟。
    std::int64_t tsMs = 0;
    if (!parseGeoClue2Timestamp(props.value(QStringLiteral("Timestamp")), &tsMs))
        tsMs = QDateTime::currentMSecsSinceEpoch();
    sample.timestampMs = tsMs;
    const double accuracy = props.value(QStringLiteral("Accuracy")).toDouble();
    if (accuracy > 0.0) sample.horizontalAccuracyM = accuracy;
    // GeoClue2 约定：Altitude 未知时为 -DBL_MAX（不是 0）；Speed/Heading 未知时为 -1。
    // GeoClue2 不提供独立的垂直精度字段，verticalAccuracyM 保持空（契约允许缺省）。
    const double altitude = props.value(QStringLiteral("Altitude")).toDouble();
    if (altitude > -std::numeric_limits<double>::max())
        sample.coordinate.altitudeM = altitude;
    const double speed = props.value(QStringLiteral("Speed")).toDouble();
    if (speed >= 0.0) sample.speedMps = speed;
    const double heading = props.value(QStringLiteral("Heading")).toDouble();
    if (heading >= 0.0) sample.bearingDeg = heading;
    sample.source = SourceKind::Real;
    sample.seq = ++nextSeq_;
    sample.sessionId = session;

    if (status_ != LocationStatus::Active) setStatus(LocationStatus::Active);
    emit positionUpdated(sample);
}

void GeoClue2LocationSource::stop() {
    if (status_ == LocationStatus::Stopped) return; // 重复 stop() 空操作（契约 ③）
    if (!clientPath_.path().isEmpty()) {
        QDBusMessage call = QDBusMessage::createMethodCall(kManagerService, clientPath_.path(),
                                                           kClientInterface, QStringLiteral("Stop"));
        QDBusConnection::systemBus().asyncCall(call); // fire-and-forget
        QDBusConnection::systemBus().disconnect(
            kManagerService, clientPath_.path(), kClientInterface,
            QStringLiteral("LocationUpdated"), this,
            SLOT(onLocationUpdated(QDBusObjectPath, QDBusObjectPath)));
        clientPath_ = QDBusObjectPath(); // next start() asks for a new client
    }
    startTimer_.stop();
    setStatus(LocationStatus::Stopped);
    // 契约 ③：stop() 返回后不再发出任何信号——stillCurrent() 校验在每次回调入口兜底。
}

} // namespace p1::pal
