#include "SqliteDatabase.h"

#include <QDir>
#include <QFileInfo>

#include <sqlite3.h>

#include <limits>

namespace p1::storage {
namespace {

StorageError statementError(sqlite3* database, int rc, const QString& context) {
    const QString detail = database ? QString::fromUtf8(sqlite3_errmsg(database)) : QStringLiteral("未知 SQLite 错误");
    StorageError error;
    error.code = sqliteErrorCode(rc);
    error.message = context.isEmpty() ? detail : QStringLiteral("%1: %2").arg(context, detail);
    if (database) {
        const char* name = sqlite3_db_filename(database, "main");
        if (name) error.path = QString::fromUtf8(name);
    }
    return error;
}

} // namespace

StorageErrorCode sqliteErrorCode(int sqliteResult) {
    switch (sqliteResult & 0xff) {
    case SQLITE_OK:
    case SQLITE_ROW:
    case SQLITE_DONE:
        return StorageErrorCode::None;
    case SQLITE_BUSY:
    case SQLITE_LOCKED:
        return StorageErrorCode::Busy;
    case SQLITE_CORRUPT:
    case SQLITE_NOTADB:
        return StorageErrorCode::CorruptData;
    case SQLITE_READONLY:
    case SQLITE_PERM:
    case SQLITE_AUTH:
        return StorageErrorCode::PermissionDenied;
    case SQLITE_CANTOPEN:
    case SQLITE_IOERR:
    case SQLITE_FULL:
    case SQLITE_NOMEM:
    case SQLITE_PROTOCOL:
        return StorageErrorCode::IoError;
    case SQLITE_MISUSE:
    case SQLITE_RANGE:
    case SQLITE_MISMATCH:
    case SQLITE_CONSTRAINT:
        return StorageErrorCode::InvalidArgument;
    default:
        return StorageErrorCode::DatabaseError;
    }
}

SqliteStatement::SqliteStatement(SqliteDatabase& database, const char* sql, StorageError* error) {
    database_ = database.handle();
    if (!database_) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::NotOpen, QStringLiteral("SQLite 连接未打开"));
        }
        return;
    }
    const int rc = sqlite3_prepare_v2(database_, sql, -1, &statement_, nullptr);
    if (rc != SQLITE_OK) {
        statement_ = nullptr;
        if (error) *error = statementError(database_, rc, QStringLiteral("准备 SQL 失败"));
    }
}

SqliteStatement::~SqliteStatement() {
    if (statement_) sqlite3_finalize(statement_);
}

bool SqliteStatement::bindNull(int index, StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const int rc = sqlite3_bind_null(statement_, index);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("绑定 NULL 失败"));
        return false;
    }
    return true;
}

bool SqliteStatement::bindInt64(int index, qint64 value, StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const int rc = sqlite3_bind_int64(statement_, index, value);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("绑定整数失败"));
        return false;
    }
    return true;
}

bool SqliteStatement::bindDouble(int index, double value, StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const int rc = sqlite3_bind_double(statement_, index, value);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("绑定浮点数失败"));
        return false;
    }
    return true;
}

bool SqliteStatement::bindText(int index, const QString& value, StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const QByteArray bytes = value.toUtf8();
    const int rc = sqlite3_bind_text(statement_, index, bytes.constData(), bytes.size(), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("绑定文本失败"));
        return false;
    }
    return true;
}

bool SqliteStatement::bindBlob(int index, const QByteArray& value, StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    if (value.size() > std::numeric_limits<int>::max()) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("BLOB 过大"));
        return false;
    }
    const int rc = sqlite3_bind_blob(statement_, index, value.constData(), value.size(), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("绑定 BLOB 失败"));
        return false;
    }
    return true;
}

bool SqliteStatement::step(bool* hasRow, StorageError* error) {
    if (hasRow) *hasRow = false;
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const int rc = sqlite3_step(statement_);
    if (rc == SQLITE_ROW) {
        if (hasRow) *hasRow = true;
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    if (error) *error = statementError(database_, rc, QStringLiteral("执行 SQL 失败"));
    return false;
}

bool SqliteStatement::reset(StorageError* error) {
    if (!statement_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("SQL 语句无效"));
        return false;
    }
    const int rc = sqlite3_reset(statement_);
    if (rc != SQLITE_OK) {
        if (error) *error = statementError(database_, rc, QStringLiteral("重置 SQL 失败"));
        return false;
    }
    sqlite3_clear_bindings(statement_);
    return true;
}

qint64 SqliteStatement::columnInt64(int index) const {
    return statement_ ? sqlite3_column_int64(statement_, index) : 0;
}

double SqliteStatement::columnDouble(int index) const {
    return statement_ ? sqlite3_column_double(statement_, index) : 0.0;
}

QString SqliteStatement::columnText(int index) const {
    if (!statement_) return QString();
    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement_, index));
    const int bytes = sqlite3_column_bytes(statement_, index);
    if (!text) return QString();
    return QString::fromUtf8(text, bytes);
}

QByteArray SqliteStatement::columnBlob(int index) const {
    if (!statement_) return QByteArray();
    const auto* data = static_cast<const char*>(sqlite3_column_blob(statement_, index));
    const int bytes = sqlite3_column_bytes(statement_, index);
    if (!data || bytes <= 0) return QByteArray();
    return QByteArray(data, bytes);
}

bool SqliteStatement::columnIsNull(int index) const {
    return !statement_ || sqlite3_column_type(statement_, index) == SQLITE_NULL;
}

SqliteTransaction::SqliteTransaction(SqliteDatabase& database) : database_(database) {}

SqliteTransaction::~SqliteTransaction() {
    if (active_) rollback();
}

bool SqliteTransaction::begin(StorageError* error) {
    if (active_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("事务已开始"));
        return false;
    }
    if (!database_.exec(QStringLiteral("BEGIN IMMEDIATE"), error)) return false;
    active_ = true;
    return true;
}

bool SqliteTransaction::commit(StorageError* error) {
    if (!active_) {
        if (error) *error = makeStorageError(StorageErrorCode::DatabaseError, QStringLiteral("没有活动事务"));
        return false;
    }
    StorageError failure;
    if (!database_.exec(QStringLiteral("COMMIT"), &failure)) {
        // COMMIT 失败时事务可能仍处于活动状态，保留 active_ 让析构回滚。
        if (error) *error = failure;
        return false;
    }
    active_ = false;
    return true;
}

void SqliteTransaction::rollback() {
    if (!active_) return;
    StorageError ignored;
    database_.exec(QStringLiteral("ROLLBACK"), &ignored);
    active_ = false;
}

SqliteDatabase::~SqliteDatabase() {
    close();
}

QString SqliteDatabase::libraryVersion() {
    return QString::fromLatin1(sqlite3_libversion());
}

bool SqliteDatabase::open(const QString& path, StorageError* error) {
    if (path.isEmpty()) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("数据库路径为空"));
        return false;
    }
    close();
    const QString directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法创建数据库目录"), directory);
        }
        return false;
    }
    sqlite3* database = nullptr;
    const QByteArray utf8Path = path.toUtf8();
    const int rc = sqlite3_open_v2(
        utf8Path.constData(), &database,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        const QString detail = database ? QString::fromUtf8(sqlite3_errmsg(database))
                                        : QStringLiteral("无法分配 SQLite 连接");
        if (database) sqlite3_close(database);
        if (error) *error = makeStorageError(sqliteErrorCode(rc), detail, path);
        return false;
    }
    database_ = database;
    path_ = path;
    sqlite3_extended_result_codes(database_, 1);
    sqlite3_busy_timeout(database_, 5000);

    StorageError pragmaError;
    if (!exec(QStringLiteral("PRAGMA foreign_keys=ON"), &pragmaError)) {
        if (error) *error = pragmaError;
        close();
        return false;
    }
    // WAL 在个别网络/特殊文件系统上不可用；退回默认 journal 仍可工作，不把打开判为失败。
    StorageError ignored;
    if (!exec(QStringLiteral("PRAGMA journal_mode=WAL"), &ignored)) {
        StorageError ignoredFallback;
        exec(QStringLiteral("PRAGMA journal_mode=DELETE"), &ignoredFallback);
    }
    if (!exec(QStringLiteral("PRAGMA synchronous=NORMAL"), &pragmaError) ||
        !exec(QStringLiteral("PRAGMA temp_store=MEMORY"), &pragmaError)) {
        if (error) *error = pragmaError;
        close();
        return false;
    }
    return true;
}

void SqliteDatabase::close() {
    if (!database_) return;
    sqlite3_close_v2(database_);
    database_ = nullptr;
    path_.clear();
}

bool SqliteDatabase::exec(const QString& sql, StorageError* error) {
    if (!database_) {
        if (error) *error = makeStorageError(StorageErrorCode::NotOpen, QStringLiteral("SQLite 连接未打开"));
        return false;
    }
    char* message = nullptr;
    const QByteArray utf8 = sql.toUtf8();
    const int rc = sqlite3_exec(database_, utf8.constData(), nullptr, nullptr, &message);
    if (rc != SQLITE_OK) {
        const QString detail = message ? QString::fromUtf8(message)
                                       : QString::fromUtf8(sqlite3_errmsg(database_));
        sqlite3_free(message);
        if (error) {
            StorageError failure;
            failure.code = sqliteErrorCode(rc);
            failure.message = QStringLiteral("执行 SQL 失败: %1").arg(detail);
            failure.path = path_;
            *error = failure;
        }
        return false;
    }
    return true;
}

bool SqliteDatabase::userVersion(int* version, StorageError* error) {
    if (version) *version = 0;
    StorageError local;
    SqliteStatement statement(*this, "PRAGMA user_version", &local);
    if (!statement.isValid()) {
        if (error) *error = local;
        return false;
    }
    bool row = false;
    if (!statement.step(&row, &local)) {
        if (error) *error = local;
        return false;
    }
    if (row && version) *version = static_cast<int>(statement.columnInt64(0));
    return true;
}

bool SqliteDatabase::setUserVersion(int version, StorageError* error) {
    if (version < 0 || version > 1000000) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("schema 版本越界"));
        return false;
    }
    return exec(QStringLiteral("PRAGMA user_version=%1").arg(version), error);
}

bool SqliteDatabase::integrityCheck(QString* report, bool quick, StorageError* error) {
    if (report) report->clear();
    StorageError local;
    SqliteStatement statement(*this, quick ? "PRAGMA quick_check" : "PRAGMA integrity_check", &local);
    if (!statement.isValid()) {
        if (error) *error = local;
        return false;
    }
    QStringList lines;
    bool row = false;
    while (true) {
        if (!statement.step(&row, &local)) {
            if (error) *error = local;
            return false;
        }
        if (!row) break;
        lines.append(statement.columnText(0));
    }
    if (report) *report = lines.join(QStringLiteral("; "));
    if (lines.size() == 1 && lines.first().compare(QLatin1String("ok"), Qt::CaseInsensitive) == 0) {
        return true;
    }
    if (error) {
        *error = makeStorageError(StorageErrorCode::CorruptData,
                                  QStringLiteral("SQLite 完整性检查失败: %1").arg(lines.join(QStringLiteral("; "))),
                                  path_);
    }
    return false;
}

qint64 SqliteDatabase::lastInsertRowId() const {
    return database_ ? sqlite3_last_insert_rowid(database_) : 0;
}

int SqliteDatabase::changes() const {
    return database_ ? sqlite3_changes(database_) : 0;
}

StorageError SqliteDatabase::errorFor(int sqliteResult, const QString& context) const {
    return statementError(database_, sqliteResult, context);
}

} // namespace p1::storage
