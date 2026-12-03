#include "app/location/CurrentLocation.h"

#ifdef P1_GEOCLUE2_AVAILABLE
#include "pal/linux/location/GeoClue2LocationSource.h"
#endif

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <cmath>

namespace p1::app {

namespace {
bool validCoordinate(double lat, double lon) {
    return std::isfinite(lat) && std::isfinite(lon) && std::abs(lat) <= 90 && std::abs(lon) <= 180 &&
           !(lat == 0 && lon == 0);
}
double number(const QJsonValue& value, bool* ok) {
    if (value.isDouble()) { *ok = true; return value.toDouble(); }
    if (value.isString()) return value.toString().toDouble(ok);
    *ok = false;
    return 0;
}
} // namespace

CurrentLocation::CurrentLocation(QObject* parent) : QObject(parent) {
    qRegisterMetaType<LocatedPosition>();
    systemTimer_.setSingleShot(true);
    connect(&systemTimer_, &QTimer::timeout, this, [this] {
        finishSystem(QStringLiteral("系统定位超时（%1 s 内没有位置）").arg(systemTimeoutMs_ / 1000));
    });
    const auto custom = qEnvironmentVariable("P1_IP_LOCATION_URL");
    if (!custom.isEmpty()) providers_ = {{QStringLiteral("custom"), QUrl(custom)}};
    else providers_ = {{QStringLiteral("ipapi.co"), QUrl(QStringLiteral("https://ipapi.co/json/"))},
                       {QStringLiteral("ipinfo.io"), QUrl(QStringLiteral("https://ipinfo.io/json"))}};
}

CurrentLocation::~CurrentLocation() { cancel(); }

void CurrentLocation::setSystemSource(contracts::LocationSource* source) {
    cancel();
    system_ = source;
    systemSet_ = true;
}

std::optional<LocatedPosition> CurrentLocation::parseIpResponse(const QByteArray& json, QString* error) {
    auto fail = [error](const QString& why) -> std::optional<LocatedPosition> {
        if (error) *error = why;
        return std::nullopt;
    };
    QJsonParseError parse{};
    const auto doc = QJsonDocument::fromJson(json, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) return fail(QStringLiteral("响应不是 JSON 对象"));
    const auto o = doc.object();
    if (o.value("error").toBool() || o.value("status").toString() == QLatin1String("fail"))
        return fail(o.value("reason").toString(o.value("message").toString(QStringLiteral("服务返回错误"))));
    LocatedPosition p;
    p.method = LocatedPosition::Method::Ip;
    p.accuracyM = kIpNominalAccuracyM;
    bool okLat = false, okLon = false;
    if (o.contains("latitude")) {
        p.latitudeDeg = number(o.value("latitude"), &okLat);
        p.longitudeDeg = number(o.value("longitude"), &okLon);
    } else if (o.contains("lat")) {
        p.latitudeDeg = number(o.value("lat"), &okLat);
        p.longitudeDeg = number(o.value("lon"), &okLon);
    } else if (o.value("loc").isString()) {
        const auto parts = o.value("loc").toString().split(',');
        if (parts.size() == 2) {
            p.latitudeDeg = parts[0].trimmed().toDouble(&okLat);
            p.longitudeDeg = parts[1].trimmed().toDouble(&okLon);
        }
    }
    if (!okLat || !okLon || !validCoordinate(p.latitudeDeg, p.longitudeDeg))
        return fail(QStringLiteral("响应中没有有效经纬度"));
    QStringList place;
    for (const char* key : {"city", "region", "country_name", "country"}) {
        const auto value = o.value(key).toString();
        if (!value.isEmpty() && !place.contains(value)) place.append(value);
        if (place.size() == 2) break;
    }
    p.place = place.join(QStringLiteral("，"));
    return p;
}

void CurrentLocation::cancel() {
    systemTimer_.stop();
    for (const auto& c : systemConnections_) disconnect(c);
    systemConnections_.clear();
    if (systemRunning_ && system_) system_->stop();
    systemRunning_ = false;
    if (reply_) {
        auto* reply = reply_.data();
        reply_ = nullptr;
        reply->abort();
        reply->deleteLater();
    }
    busy_ = false;
}

void CurrentLocation::locate() {
    cancel();
    busy_ = true;
    systemProblem_.clear();
    ipErrors_.clear();
#ifdef P1_GEOCLUE2_AVAILABLE
    if (!systemSet_) {
        auto* source = new pal::GeoClue2LocationSource(this);
        source->setObjectName(QStringLiteral("currentLocationGeoClue2"));
        system_ = source;
        systemSet_ = true;
    }
#endif
    startSystem();
}

void CurrentLocation::startSystem() {
    if (!system_) {
        finishSystem(QStringLiteral("本程序未包含系统定位（GeoClue2）"));
        return;
    }
    emit progress(QStringLiteral("正在获取系统定位（GeoClue2）…"));
    auto* source = system_.data();
    systemConnections_.append(connect(source, &contracts::LocationSource::positionUpdated, this,
        [this, source](const contracts::PositionSample& sample) {
            if (!systemRunning_ || sample.sessionId != source->sessionId() ||
                sample.coordinate.crs != contracts::CoordinateSystem::WGS84 ||
                !validCoordinate(sample.coordinate.latitudeDeg, sample.coordinate.longitudeDeg)) return;
            LocatedPosition p;
            p.latitudeDeg = sample.coordinate.latitudeDeg;
            p.longitudeDeg = sample.coordinate.longitudeDeg;
            p.accuracyM = sample.horizontalAccuracyM;
            p.method = LocatedPosition::Method::System;
            p.provider = QStringLiteral("GeoClue2");
            cancel();  // stops the source, keeps nothing running
            emit located(p);
        }));
    systemConnections_.append(connect(source, &contracts::LocationSource::statusChanged, this,
        [this](contracts::LocationStatus status) {
            using contracts::LocationStatus;
            if (status == LocationStatus::PermissionDenied)
                finishSystem(QStringLiteral("系统定位权限被拒绝（系统设置 → 隐私 → 定位服务）"));
            else if (status == LocationStatus::Unavailable)
                finishSystem(QStringLiteral("系统定位服务不可用"));
        }));
    systemRunning_ = true;
    systemTimer_.start(systemTimeoutMs_);
    source->start();  // may report Unavailable synchronously (no system bus)
}

void CurrentLocation::finishSystem(const QString& problem) {
    if (!busy_) return;
    systemTimer_.stop();
    for (const auto& c : systemConnections_) disconnect(c);
    systemConnections_.clear();
    if (systemRunning_ && system_) system_->stop();
    systemRunning_ = false;
    systemProblem_ = problem;
    startIp(0);
}

void CurrentLocation::startIp(int index) {
    if (!busy_) return;
    if (index >= providers_.size()) {
        const auto reason = QStringLiteral("无法定位：%1；IP 定位失败（%2）")
            .arg(systemProblem_, ipErrors_.isEmpty() ? QStringLiteral("未配置服务") : ipErrors_.join(QStringLiteral("；")));
        busy_ = false;
        emit failed(reason);
        return;
    }
    if (!network_) network_ = new QNetworkAccessManager(this);
    const auto provider = providers_[index];
    emit progress(QStringLiteral("系统定位不可用，正在用 IP 定位（%1）…").arg(provider.name));
    QNetworkRequest request(provider.url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("p1-navigation"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(ipTimeoutMs_);
    auto* reply = network_->get(request);
    reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, provider, index] {
        reply->deleteLater();
        if (reply_ != reply) return;  // cancelled or superseded
        reply_ = nullptr;
        const auto body = reply->readAll();
        QString error;
        std::optional<LocatedPosition> p;
        if (reply->error() != QNetworkReply::NoError) error = reply->errorString();
        else p = parseIpResponse(body, &error);
        if (!p) {
            ipErrors_.append(QStringLiteral("%1：%2").arg(provider.name, error));
            startIp(index + 1);
            return;
        }
        p->provider = provider.url.host().isEmpty() ? provider.name : provider.url.host();
        busy_ = false;
        emit located(*p);
    });
}

} // namespace p1::app
