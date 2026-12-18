#include "UserDataStore.h"

#include "StorageIo.h"

#include <QByteArray>
#include <QStringList>

#include <cmath>
#include <limits>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

constexpr int kMaxPreferenceScopeBytes = 64;
constexpr int kMaxPreferenceKeyBytes = 128;
constexpr int kMaxPreferenceValueBytes = 1024 * 1024;
constexpr int kMaxFavoriteNameBytes = 200;
constexpr int kMaxFavoriteAddressBytes = 512;
constexpr int kMaxFavoriteNoteBytes = 4096;
constexpr int kMaxHistoryKindBytes = 64;
constexpr int kMaxHistoryLabelBytes = 512;
constexpr int kMaxHistoryPayloadBytes = 64 * 1024;

bool fail(contracts::StorageError* error, contracts::StorageErrorCode code, const QString& message,
          const QString& path = QString()) {
    if (error) *error = contracts::makeStorageError(code, message, path);
    return false;
}

bool validateText(const QString& text, int maxUtf8Bytes, const QString& field, bool allowEmpty,
                  contracts::StorageError* error) {
    if (!allowEmpty && text.isEmpty()) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("%1 不能为空").arg(field));
    }
    if (text.contains(QChar(0))) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("%1 包含 NUL 字符").arg(field));
    }
    if (text.toUtf8().size() > maxUtf8Bytes) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("%1 超过 %2 字节").arg(field).arg(maxUtf8Bytes));
    }
    return true;
}

bool validateCoordinate(double lat, double lon, contracts::StorageError* error) {
    if (!std::isfinite(lat) || !std::isfinite(lon) || lat < -90.0 || lat > 90.0 ||
        lon < -180.0 || lon > 180.0) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("坐标不是合法 WGS84 值（lat=%1, lon=%2）").arg(lat).arg(lon));
    }
    return true;
}

bool stepDone(SqliteStatement& statement, contracts::StorageError* error) {
    bool row = false;
    if (!statement.step(&row, error)) return false;
    if (row) {
        return fail(error, contracts::StorageErrorCode::DatabaseError,
                    QStringLiteral("写入语句意外返回了结果行"));
    }
    return true;
}

bool createSchema(SqliteDatabase& database, contracts::StorageError* error) {
    const char* statements[] = {
        "CREATE TABLE IF NOT EXISTS preferences ("
        " scope TEXT NOT NULL,"
        " \"key\" TEXT NOT NULL,"
        " value TEXT NOT NULL,"
        " updated_at INTEGER NOT NULL,"
        " PRIMARY KEY(scope, \"key\"))",
        "CREATE TABLE IF NOT EXISTS favorites ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT NOT NULL,"
        " address TEXT NOT NULL DEFAULT '',"
        " lat REAL NOT NULL,"
        " lon REAL NOT NULL,"
        " note TEXT NOT NULL DEFAULT '',"
        " created_at INTEGER NOT NULL,"
        " updated_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS history ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " kind TEXT NOT NULL,"
        " label TEXT NOT NULL,"
        " has_position INTEGER NOT NULL DEFAULT 0,"
        " lat REAL,"
        " lon REAL,"
        " payload TEXT NOT NULL DEFAULT '',"
        " occurred_at INTEGER NOT NULL,"
        " CHECK(has_position IN (0, 1)),"
        " CHECK((has_position = 0 AND lat IS NULL AND lon IS NULL)"
        " OR (has_position = 1 AND lat BETWEEN -90 AND 90 AND lon BETWEEN -180 AND 180)))",
        "CREATE INDEX IF NOT EXISTS idx_history_time ON history(occurred_at DESC, id DESC)"};
    for (const char* sql : statements) {
        if (!database.exec(QString::fromLatin1(sql), error)) return false;
    }
    return true;
}

} // namespace

UserDataStore::UserDataStore(SqliteDatabase& database) : database_(database) {}

bool UserDataStore::initialize(contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    if (!database_.isOpen()) {
        return fail(error, contracts::StorageErrorCode::NotOpen,
                    QStringLiteral("SQLite 连接未打开"), database_.path());
    }
    int version = 0;
    if (!database_.userVersion(&version, error)) return false;
    if (version > kUserDataSchemaVersion) {
        return fail(error, contracts::StorageErrorCode::UnsupportedVersion,
                    QStringLiteral("数据库 schema %1 高于本程序支持的 %2；请升级应用，禁止降级写入")
                        .arg(version)
                        .arg(kUserDataSchemaVersion),
                    database_.path());
    }
    if (version == kUserDataSchemaVersion) return true;

    SqliteTransaction transaction(database_);
    if (!transaction.begin(error)) return false;
    if (version < 1) {
        if (!createSchema(database_, error)) return false;
    }
    // 后续 schema 升级在此按 version 递增追加迁移，不得跳过中间版本。
    if (!database_.setUserVersion(kUserDataSchemaVersion, error)) return false;
    return transaction.commit(error);
}

int UserDataStore::schemaVersion(contracts::StorageError* error) const {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    int version = 0;
    if (!database_.userVersion(&version, error)) return -1;
    return version;
}

bool UserDataStore::setPreference(const QString& scope, const QString& key, const QString& value,
                                  contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    if (!validateText(scope, kMaxPreferenceScopeBytes, QStringLiteral("scope"), false, error) ||
        !validateText(key, kMaxPreferenceKeyBytes, QStringLiteral("key"), false, error) ||
        !validateText(value, kMaxPreferenceValueBytes, QStringLiteral("value"), true, error)) {
        return false;
    }
    SqliteStatement statement(
        database_,
        "INSERT OR REPLACE INTO preferences(scope, \"key\", value, updated_at) VALUES(?, ?, ?, ?)",
        error);
    if (!statement.isValid()) return false;
    if (!statement.bindText(1, scope, error) || !statement.bindText(2, key, error) ||
        !statement.bindText(3, value, error) || !statement.bindInt64(4, currentTimeMs(), error)) {
        return false;
    }
    return stepDone(statement, error);
}

bool UserDataStore::preference(const QString& scope, const QString& key, QString* value,
                               bool* found, contracts::StorageError* error) const {
    if (error) error->clear();
    if (value) value->clear();
    if (found) *found = false;
    if (scope.isEmpty() || key.isEmpty()) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("scope/key 不能为空"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(database_,
                              "SELECT value FROM preferences WHERE scope = ? AND \"key\" = ?", error);
    if (!statement.isValid()) return false;
    if (!statement.bindText(1, scope, error) || !statement.bindText(2, key, error)) return false;
    bool row = false;
    if (!statement.step(&row, error)) return false;
    if (row) {
        if (value) *value = statement.columnText(0);
        if (found) *found = true;
    }
    return true;
}

QVector<contracts::PreferenceEntry> UserDataStore::preferences(
    const QString& scope, contracts::StorageError* error) const {
    if (error) error->clear();
    QVector<contracts::PreferenceEntry> result;
    std::lock_guard<std::mutex> lock(mutex_);
    QString sql = QStringLiteral("SELECT scope, \"key\", value, updated_at FROM preferences");
    if (!scope.isEmpty()) sql += QStringLiteral(" WHERE scope = ?");
    sql += QStringLiteral(" ORDER BY scope, \"key\"");
    const QByteArray utf8 = sql.toUtf8();
    SqliteStatement statement(database_, utf8.constData(), error);
    if (!statement.isValid()) return result;
    if (!scope.isEmpty() && !statement.bindText(1, scope, error)) return result;
    bool row = false;
    while (true) {
        if (!statement.step(&row, error)) return QVector<contracts::PreferenceEntry>();
        if (!row) break;
        contracts::PreferenceEntry entry;
        entry.scope = statement.columnText(0);
        entry.key = statement.columnText(1);
        entry.value = statement.columnText(2);
        entry.updatedAtMs = statement.columnInt64(3);
        result.append(entry);
    }
    return result;
}

bool UserDataStore::removePreference(const QString& scope, const QString& key,
                                     contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    if (!validateText(scope, kMaxPreferenceScopeBytes, QStringLiteral("scope"), false, error) ||
        !validateText(key, kMaxPreferenceKeyBytes, QStringLiteral("key"), false, error)) {
        return false;
    }
    SqliteStatement statement(database_, "DELETE FROM preferences WHERE scope = ? AND \"key\" = ?",
                              error);
    if (!statement.isValid()) return false;
    if (!statement.bindText(1, scope, error) || !statement.bindText(2, key, error)) return false;
    return stepDone(statement, error);
}

qint64 UserDataStore::addFavorite(const contracts::FavoritePlace& place,
                                  contracts::StorageError* error) {
    if (error) error->clear();
    if (!validateText(place.name, kMaxFavoriteNameBytes, QStringLiteral("name"), false, error) ||
        !validateText(place.address, kMaxFavoriteAddressBytes, QStringLiteral("address"), true, error) ||
        !validateText(place.note, kMaxFavoriteNoteBytes, QStringLiteral("note"), true, error) ||
        !validateCoordinate(place.lat, place.lon, error)) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const qint64 now = currentTimeMs();
    SqliteStatement statement(
        database_,
        "INSERT INTO favorites(name, address, lat, lon, note, created_at, updated_at)"
        " VALUES(?, ?, ?, ?, ?, ?, ?)",
        error);
    if (!statement.isValid()) return -1;
    if (!statement.bindText(1, place.name, error) || !statement.bindText(2, place.address, error) ||
        !statement.bindDouble(3, place.lat, error) || !statement.bindDouble(4, place.lon, error) ||
        !statement.bindText(5, place.note, error) || !statement.bindInt64(6, now, error) ||
        !statement.bindInt64(7, now, error)) {
        return -1;
    }
    if (!stepDone(statement, error)) return -1;
    const qint64 id = database_.lastInsertRowId();
    if (id <= 0) {
        fail(error, contracts::StorageErrorCode::DatabaseError, QStringLiteral("收藏写入后未获得 ID"));
        return -1;
    }
    return id;
}

bool UserDataStore::updateFavorite(const contracts::FavoritePlace& place,
                                   contracts::StorageError* error) {
    if (error) error->clear();
    if (place.id <= 0) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument, QStringLiteral("收藏 ID 必须大于 0"));
    }
    if (!validateText(place.name, kMaxFavoriteNameBytes, QStringLiteral("name"), false, error) ||
        !validateText(place.address, kMaxFavoriteAddressBytes, QStringLiteral("address"), true, error) ||
        !validateText(place.note, kMaxFavoriteNoteBytes, QStringLiteral("note"), true, error) ||
        !validateCoordinate(place.lat, place.lon, error)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(
        database_,
        "UPDATE favorites SET name = ?, address = ?, lat = ?, lon = ?, note = ?, updated_at = ?"
        " WHERE id = ?",
        error);
    if (!statement.isValid()) return false;
    if (!statement.bindText(1, place.name, error) || !statement.bindText(2, place.address, error) ||
        !statement.bindDouble(3, place.lat, error) || !statement.bindDouble(4, place.lon, error) ||
        !statement.bindText(5, place.note, error) || !statement.bindInt64(6, currentTimeMs(), error) ||
        !statement.bindInt64(7, place.id, error)) {
        return false;
    }
    if (!stepDone(statement, error)) return false;
    if (database_.changes() == 0) {
        return fail(error, contracts::StorageErrorCode::NotFound,
                    QStringLiteral("收藏不存在"), QString::number(place.id));
    }
    return true;
}

bool UserDataStore::removeFavorite(qint64 id, contracts::StorageError* error) {
    if (error) error->clear();
    if (id <= 0) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument, QStringLiteral("收藏 ID 必须大于 0"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(database_, "DELETE FROM favorites WHERE id = ?", error);
    if (!statement.isValid()) return false;
    if (!statement.bindInt64(1, id, error)) return false;
    if (!stepDone(statement, error)) return false;
    if (database_.changes() == 0) {
        return fail(error, contracts::StorageErrorCode::NotFound,
                    QStringLiteral("收藏不存在"), QString::number(id));
    }
    return true;
}

QVector<contracts::FavoritePlace> UserDataStore::favorites(contracts::StorageError* error) const {
    if (error) error->clear();
    QVector<contracts::FavoritePlace> result;
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(
        database_,
        "SELECT id, name, address, lat, lon, note, created_at, updated_at"
        " FROM favorites ORDER BY updated_at DESC, id DESC",
        error);
    if (!statement.isValid()) return result;
    bool row = false;
    while (true) {
        if (!statement.step(&row, error)) return QVector<contracts::FavoritePlace>();
        if (!row) break;
        contracts::FavoritePlace place;
        place.id = statement.columnInt64(0);
        place.name = statement.columnText(1);
        place.address = statement.columnText(2);
        place.lat = statement.columnDouble(3);
        place.lon = statement.columnDouble(4);
        place.note = statement.columnText(5);
        place.createdAtMs = statement.columnInt64(6);
        place.updatedAtMs = statement.columnInt64(7);
        result.append(place);
    }
    return result;
}

bool UserDataStore::favorite(qint64 id, contracts::FavoritePlace* place,
                             contracts::StorageError* error) const {
    if (error) error->clear();
    if (!place) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("输出参数为空"));
    }
    if (id <= 0) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("收藏 ID 必须大于 0"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(
        database_,
        "SELECT id, name, address, lat, lon, note, created_at, updated_at"
        " FROM favorites WHERE id = ?",
        error);
    if (!statement.isValid()) return false;
    if (!statement.bindInt64(1, id, error)) return false;
    bool row = false;
    if (!statement.step(&row, error)) return false;
    if (!row) {
        return fail(error, contracts::StorageErrorCode::NotFound, QStringLiteral("收藏不存在"),
                    QString::number(id));
    }
    contracts::FavoritePlace found;
    found.id = statement.columnInt64(0);
    found.name = statement.columnText(1);
    found.address = statement.columnText(2);
    found.lat = statement.columnDouble(3);
    found.lon = statement.columnDouble(4);
    found.note = statement.columnText(5);
    found.createdAtMs = statement.columnInt64(6);
    found.updatedAtMs = statement.columnInt64(7);
    *place = found;
    return true;
}

qint64 UserDataStore::addHistory(const contracts::HistoryEntry& entry,
                                 contracts::StorageError* error) {
    if (error) error->clear();
    if (!validateText(entry.kind, kMaxHistoryKindBytes, QStringLiteral("kind"), false, error) ||
        !validateText(entry.label, kMaxHistoryLabelBytes, QStringLiteral("label"), false, error) ||
        !validateText(entry.payload, kMaxHistoryPayloadBytes, QStringLiteral("payload"), true, error)) {
        return -1;
    }
    if (entry.hasPosition && !validateCoordinate(entry.lat, entry.lon, error)) return -1;
    std::lock_guard<std::mutex> lock(mutex_);
    const qint64 occurredAt = entry.occurredAtMs > 0 ? entry.occurredAtMs : currentTimeMs();
    SqliteStatement statement(
        database_,
        "INSERT INTO history(kind, label, has_position, lat, lon, payload, occurred_at)"
        " VALUES(?, ?, ?, ?, ?, ?, ?)",
        error);
    if (!statement.isValid()) return -1;
    if (!statement.bindText(1, entry.kind, error) || !statement.bindText(2, entry.label, error) ||
        !statement.bindInt64(3, entry.hasPosition ? 1 : 0, error) ||
        !statement.bindInt64(7, occurredAt, error) || !statement.bindText(6, entry.payload, error)) {
        return -1;
    }
    if (entry.hasPosition) {
        if (!statement.bindDouble(4, entry.lat, error) || !statement.bindDouble(5, entry.lon, error)) {
            return -1;
        }
    } else if (!statement.bindNull(4, error) || !statement.bindNull(5, error)) {
        return -1;
    }
    if (!stepDone(statement, error)) return -1;
    const qint64 id = database_.lastInsertRowId();
    if (id <= 0) {
        fail(error, contracts::StorageErrorCode::DatabaseError, QStringLiteral("历史写入后未获得 ID"));
        return -1;
    }
    return id;
}

QVector<contracts::HistoryEntry> UserDataStore::history(int limit,
                                                        contracts::StorageError* error) const {
    if (error) error->clear();
    QVector<contracts::HistoryEntry> result;
    std::lock_guard<std::mutex> lock(mutex_);
    QString sql = QStringLiteral(
        "SELECT id, kind, label, has_position, lat, lon, payload, occurred_at"
        " FROM history ORDER BY occurred_at DESC, id DESC");
    if (limit > 0) sql += QStringLiteral(" LIMIT ?");
    const QByteArray utf8 = sql.toUtf8();
    SqliteStatement statement(database_, utf8.constData(), error);
    if (!statement.isValid()) return result;
    if (limit > 0 && !statement.bindInt64(1, limit, error)) return result;
    bool row = false;
    while (true) {
        if (!statement.step(&row, error)) return QVector<contracts::HistoryEntry>();
        if (!row) break;
        contracts::HistoryEntry entry;
        entry.id = statement.columnInt64(0);
        entry.kind = statement.columnText(1);
        entry.label = statement.columnText(2);
        entry.hasPosition = statement.columnInt64(3) != 0;
        entry.lat = entry.hasPosition ? statement.columnDouble(4) : 0.0;
        entry.lon = entry.hasPosition ? statement.columnDouble(5) : 0.0;
        entry.payload = statement.columnText(6);
        entry.occurredAtMs = statement.columnInt64(7);
        result.append(entry);
    }
    return result;
}

int UserDataStore::trimHistory(int keep, contracts::StorageError* error) {
    if (keep <= 0) {
        if (!clearHistory(error)) return -1;
        return 0;
    }
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteTransaction transaction(database_);
    if (!transaction.begin(error)) return -1;
    SqliteStatement statement(
        database_,
        "DELETE FROM history WHERE id NOT IN"
        " (SELECT id FROM history ORDER BY occurred_at DESC, id DESC LIMIT ?)",
        error);
    if (!statement.isValid() || !statement.bindInt64(1, keep, error)) {
        transaction.rollback();
        return -1;
    }
    if (!stepDone(statement, error)) {
        transaction.rollback();
        return -1;
    }
    const int removed = database_.changes();
    if (!transaction.commit(error)) return -1;
    return removed;
}

bool UserDataStore::clearHistory(contracts::StorageError* error) {
    if (error) error->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    return database_.exec(QStringLiteral("DELETE FROM history"), error);
}

bool UserDataStore::removeHistory(qint64 id, contracts::StorageError* error) {
    if (error) error->clear();
    if (id <= 0) {
        return fail(error, contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("历史记录 ID 必须大于 0"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    SqliteStatement statement(database_, "DELETE FROM history WHERE id = ?", error);
    if (!statement.isValid()) return false;
    if (!statement.bindInt64(1, id, error)) return false;
    if (!stepDone(statement, error)) return false;
    if (database_.changes() == 0) {
        return fail(error, contracts::StorageErrorCode::NotFound, QStringLiteral("历史记录不存在"),
                    QString::number(id));
    }
    return true;
}

} // namespace p1::storage
