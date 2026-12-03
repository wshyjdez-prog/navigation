#pragma once
// 1 号（2026-12-03）：地图页“定位到我的位置”的一次性定位。
//
// 顺序：系统定位（4 号 GeoClue2LocationSource，构建含 Qt6::DBus 时）→ 失败、被拒或超时后改用
// IP 定位（HTTPS 查询公网 IP 的地理位置，城市级）。IP 定位会把本机公网 IP 发给所选服务，
// 结果只用于本次居中显示，不写日志、不持久化。
//
// 线程：只在 GUI 线程使用；GeoClue2 与网络请求都是异步的，结果经 located()/failed() 发出。
// 每次 locate() 取消上一次未完成的请求。
#include "contracts/LocationSource.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

namespace p1::app {

struct LocatedPosition {
    enum class Method { System, Ip };
    double latitudeDeg = 0, longitudeDeg = 0;   // WGS84
    std::optional<double> accuracyM;            // system: reported; IP: nominal city level
    Method method = Method::System;
    QString provider;                           // "GeoClue2" or the IP service host
    QString place;                              // IP services: city/region when given
};

struct IpLocationProvider {
    QString name;
    QUrl url;
};

class CurrentLocation final : public QObject {
    Q_OBJECT
public:
    static constexpr int kSystemTimeoutMs = 12000;  // GeoClue2 start (10 s) + first fix
    static constexpr int kIpTimeoutMs = 8000;
    static constexpr double kIpNominalAccuracyM = 5000;  // city level, NOT a measured value

    explicit CurrentLocation(QObject* parent = nullptr);
    ~CurrentLocation() override;

    // System source (not owned). Default: a GeoClue2 source created on first use when built
    // with Qt6::DBus; nullptr disables the system step (IP only).
    void setSystemSource(contracts::LocationSource* source);
    // Defaults: ipapi.co, then ipinfo.io (HTTPS, no key). P1_IP_LOCATION_URL replaces them.
    void setIpProviders(QVector<IpLocationProvider> providers) { providers_ = std::move(providers); }
    const QVector<IpLocationProvider>& ipProviders() const { return providers_; }
    void setTimeouts(int systemMs, int ipMs) { systemTimeoutMs_ = systemMs; ipTimeoutMs_ = ipMs; }

    void locate();
    void cancel();
    bool busy() const { return busy_; }
    // Why the system step was skipped/failed in the last run (empty when it succeeded).
    QString systemProblem() const { return systemProblem_; }

    // Accepts {latitude, longitude} (ipapi.co), {loc: "lat,lon"} (ipinfo.io) or {lat, lon}.
    static std::optional<LocatedPosition> parseIpResponse(const QByteArray& json, QString* error = nullptr);

signals:
    void progress(const QString& text);
    void located(const p1::app::LocatedPosition& position);
    void failed(const QString& reason);

private:
    void startSystem();
    void finishSystem(const QString& problem);
    void startIp(int index);
    void finish();

    QPointer<contracts::LocationSource> system_;
    bool systemSet_ = false, busy_ = false, systemRunning_ = false;
    QVector<QMetaObject::Connection> systemConnections_;
    QVector<IpLocationProvider> providers_;
    QNetworkAccessManager* network_ = nullptr;
    QPointer<QNetworkReply> reply_;
    QTimer systemTimer_;
    int systemTimeoutMs_ = kSystemTimeoutMs, ipTimeoutMs_ = kIpTimeoutMs;
    QString systemProblem_;
    QStringList ipErrors_;
};

} // namespace p1::app

Q_DECLARE_METATYPE(p1::app::LocatedPosition)
