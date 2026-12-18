#include "app/user/UserDataService.h"

#include "pal/linux/storage/LinuxStorageAdapter.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <boost/geometry.hpp>
#include <boost/geometry/geometries/point.hpp>

#include <cmath>

namespace p1::app {

using namespace p1::contracts;

namespace {

double haversineM(QPointF a, QPointF b) {
    namespace bg = boost::geometry;
    using Point = bg::model::point<double, 2, bg::cs::spherical_equatorial<bg::degree>>;
    // 与 roadmodel / 引导同一地球半径口径（IUGG 平均半径）。
    return bg::distance(Point(a.x(), a.y()), Point(b.x(), b.y()), bg::strategy::distance::haversine<double>(6371008.8));
}

QString squeeze(QString text) {
    text.remove(QRegularExpression(QStringLiteral("[\\s，。！？、,.!?]")));
    return text;
}

QJsonArray point(QPointF geo) { return QJsonArray{geo.y(), geo.x()}; }  // [lat, lon]

std::optional<QPointF> point(const QJsonValue& value) {
    const auto a = value.toArray();
    if (a.size() != 2 || !a[0].isDouble() || !a[1].isDouble()) return std::nullopt;
    const double lat = a[0].toDouble(), lon = a[1].toDouble();
    if (!std::isfinite(lat) || !std::isfinite(lon) || std::abs(lat) > 90 || std::abs(lon) > 180) return std::nullopt;
    return QPointF(lon, lat);
}

}  // namespace

UserDataService::UserDataService(std::unique_ptr<StorageAdapter> adapter, QObject* parent)
    : QObject(parent), adapter_(std::move(adapter)) {
    if (!adapter_) adapter_ = storage::createLinuxStorageAdapter();
    StorageError error;
    available_ = adapter_ && adapter_->open(&error);
    if (!available_) lastError_ = QStringLiteral("本地数据库不可用：%1").arg(error.toString());
}

UserDataService::~UserDataService() {
    if (adapter_) adapter_->close();
}

QString UserDataService::databasePath() const { return adapter_ ? adapter_->paths().databaseFile : QString(); }

bool UserDataService::check(const StorageError& error, const QString& action) const {
    if (error.isOk()) return true;
    lastError_ = QStringLiteral("%1失败：%2").arg(action, error.toString());
    emit const_cast<UserDataService*>(this)->storageError(lastError_);
    return false;
}

QString UserDataService::preference(const char* scope, const char* key, const QString& fallback) const {
    if (!available_) return fallback;
    QString value;
    bool found = false;
    StorageError error;
    if (!adapter_->user().preference(QString::fromLatin1(scope), QString::fromLatin1(key), &value, &found, &error)) {
        check(error, QStringLiteral("读取偏好"));
        return fallback;
    }
    return found ? value : fallback;
}

bool UserDataService::boolPreference(const char* scope, const char* key, bool fallback) const {
    const QString v = preference(scope, key);
    if (v == QLatin1String("1") || v == QLatin1String("true")) return true;
    if (v == QLatin1String("0") || v == QLatin1String("false")) return false;
    return fallback;
}

int UserDataService::intPreference(const char* scope, const char* key, int fallback) const {
    bool ok = false;
    const int v = preference(scope, key).toInt(&ok);
    return ok ? v : fallback;
}

bool UserDataService::setPreference(const char* scope, const char* key, const QString& value) {
    if (!available_) return false;
    const QString s = QString::fromLatin1(scope), k = QString::fromLatin1(key);
    QString old;
    bool found = false;
    adapter_->user().preference(s, k, &old, &found);
    if (found && old == value) return true;  // 未变化不写库，也不发信号
    StorageError error;
    if (!adapter_->user().setPreference(s, k, value, &error)) return check(error, QStringLiteral("保存偏好"));
    emit preferenceChanged(s, k, value);
    return true;
}

bool UserDataService::setBoolPreference(const char* scope, const char* key, bool value) {
    return setPreference(scope, key, value ? QStringLiteral("1") : QStringLiteral("0"));
}

QVector<FavoritePlace> UserDataService::favorites() const {
    if (!available_) return {};
    StorageError error;
    auto all = adapter_->user().favorites(&error);
    check(error, QStringLiteral("读取收藏"));
    return all;
}

qint64 UserDataService::addFavorite(const QString& name, QPointF geo, const QString& address, const QString& note) {
    if (!available_) return -1;
    FavoritePlace place;
    place.name = name.trimmed();
    place.lat = geo.y();
    place.lon = geo.x();
    place.address = address;
    place.note = note;
    StorageError error;
    const qint64 id = adapter_->user().addFavorite(place, &error);
    if (id < 0) {
        check(error, QStringLiteral("添加收藏"));
        return -1;
    }
    emit favoritesChanged();
    return id;
}

bool UserDataService::renameFavorite(qint64 id, const QString& name) {
    if (!available_) return false;
    FavoritePlace place;
    StorageError error;
    if (!adapter_->user().favorite(id, &place, &error)) return check(error, QStringLiteral("读取收藏"));
    place.name = name.trimmed();
    if (!adapter_->user().updateFavorite(place, &error)) return check(error, QStringLiteral("重命名收藏"));
    emit favoritesChanged();
    return true;
}

bool UserDataService::removeFavorite(qint64 id) {
    if (!available_) return false;
    StorageError error;
    if (!adapter_->user().removeFavorite(id, &error)) return check(error, QStringLiteral("删除收藏"));
    emit favoritesChanged();
    return true;
}

std::optional<FavoritePlace> UserDataService::findFavorite(const QString& spokenName) const {
    const QString wanted = squeeze(spokenName);
    if (wanted.isEmpty()) return std::nullopt;
    const auto all = favorites();
    for (const auto& f : all)
        if (squeeze(f.name).compare(wanted, Qt::CaseInsensitive) == 0) return f;
    // “包含”匹配取名称最短者（“导航到公司” → “公司” 优先于 “公司楼下咖啡店”）。
    std::optional<FavoritePlace> best;
    for (const auto& f : all) {
        const QString n = squeeze(f.name);
        if (n.isEmpty()) continue;
        if (n.contains(wanted, Qt::CaseInsensitive) || wanted.contains(n, Qt::CaseInsensitive))
            if (!best || n.size() < squeeze(best->name).size()) best = f;
    }
    return best;
}

std::optional<FavoritePlace> UserDataService::favoriteNear(QPointF geo, double toleranceM) const {
    std::optional<FavoritePlace> best;
    double bestM = toleranceM;
    for (const auto& f : favorites()) {
        const double d = haversineM(geo, QPointF(f.lon, f.lat));
        if (d <= bestM) {
            bestM = d;
            best = f;
        }
    }
    return best;
}

QString UserDataService::formatPoint(QPointF geo) {
    return QStringLiteral("%1, %2").arg(geo.y(), 0, 'f', 5).arg(geo.x(), 0, 'f', 5);
}

qint64 UserDataService::addRouteHistory(RouteHistoryRecord r) {
    if (!available_) return -1;
    QJsonObject payload{{"start", point(r.start)}, {"end", point(r.end)}, {"distanceM", std::round(r.distanceM)},
                        {"mode", r.mode}, {"startName", r.startName}, {"endName", r.endName}};
    HistoryEntry entry;
    entry.kind = QStringLiteral("route");
    const QString from = r.startName.isEmpty() ? formatPoint(r.start) : r.startName;
    const QString to = r.endName.isEmpty() ? formatPoint(r.end) : r.endName;
    entry.label = QStringLiteral("%1 → %2").arg(from, to);
    entry.hasPosition = true;
    entry.lat = r.end.y();
    entry.lon = r.end.x();
    entry.payload = QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    entry.occurredAtMs = r.occurredAtMs > 0 ? r.occurredAtMs : QDateTime::currentMSecsSinceEpoch();
    StorageError error;
    const qint64 id = adapter_->user().addHistory(entry, &error);
    if (id < 0) {
        check(error, QStringLiteral("记录历史"));
        return -1;
    }
    if (const int keep = historyLimit(); keep > 0) adapter_->user().trimHistory(keep, &error);
    emit historyChanged();
    return id;
}

RouteHistoryRecord UserDataService::parseRouteHistory(const HistoryEntry& entry) {
    RouteHistoryRecord r;
    r.id = entry.id;
    r.label = entry.label;
    r.occurredAtMs = entry.occurredAtMs;
    const auto json = QJsonDocument::fromJson(entry.payload.toUtf8()).object();
    if (const auto s = point(json.value("start"))) r.start = *s;
    if (const auto e = point(json.value("end"))) r.end = *e;
    else if (entry.hasPosition) r.end = QPointF(entry.lon, entry.lat);
    r.distanceM = json.value("distanceM").toDouble();
    r.mode = json.value("mode").toString();
    r.startName = json.value("startName").toString();
    r.endName = json.value("endName").toString();
    return r;
}

QVector<RouteHistoryRecord> UserDataService::routeHistory(int limit) const {
    if (!available_) return {};
    StorageError error;
    const auto entries = adapter_->user().history(limit, &error);
    check(error, QStringLiteral("读取历史"));
    QVector<RouteHistoryRecord> out;
    for (const auto& e : entries)
        if (e.kind == QLatin1String("route")) out.append(parseRouteHistory(e));
    return out;
}

bool UserDataService::removeHistory(qint64 id) {
    if (!available_) return false;
    StorageError error;
    if (!adapter_->user().removeHistory(id, &error)) return check(error, QStringLiteral("删除历史"));
    emit historyChanged();
    return true;
}

bool UserDataService::clearHistory() {
    if (!available_) return false;
    StorageError error;
    if (!adapter_->user().clearHistory(&error)) return check(error, QStringLiteral("清空历史"));
    emit historyChanged();
    return true;
}

int UserDataService::historyLimit() const {
    return std::max(0, intPreference(kScopeNavigation, kHistoryLimit, kDefaultHistoryLimit));
}

bool UserDataService::setHistoryLimit(int keep) {
    if (!setPreference(kScopeNavigation, kHistoryLimit, QString::number(std::max(0, keep)))) return false;
    if (keep > 0) {
        StorageError error;
        if (adapter_->user().trimHistory(keep, &error) > 0) emit historyChanged();
    }
    return true;
}

}  // namespace p1::app
