#pragma once
// StorageAdapter 内部 SQLite 封装：连接、预编译语句、事务与 schema 版本。
// 只在本模块与测试中使用；公共契约不暴露 sqlite3 类型。

#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QString>

#include <cstdint>

struct sqlite3;
struct sqlite3_stmt;

namespace p1::storage {

using p1::contracts::StorageError;
using p1::contracts::StorageErrorCode;
using p1::contracts::makeStorageError;

// SQLite 主错误码到 StorageErrorCode 的稳定映射（扩展码先 & 0xff）。
StorageErrorCode sqliteErrorCode(int sqliteResult);

class SqliteDatabase;

// 一条预编译语句；构造失败时 stmt 为空，后续方法返回 false 并写 error。
// 非线程安全：调用方（UserDataStore）负责串行化。
class SqliteStatement {
public:
    SqliteStatement(SqliteDatabase& database, const char* sql, StorageError* error = nullptr);
    ~SqliteStatement();
    SqliteStatement(const SqliteStatement&) = delete;
    SqliteStatement& operator=(const SqliteStatement&) = delete;

    bool isValid() const { return statement_ != nullptr; }

    bool bindNull(int index, StorageError* error = nullptr);
    bool bindInt64(int index, qint64 value, StorageError* error = nullptr);
    bool bindDouble(int index, double value, StorageError* error = nullptr);
    bool bindText(int index, const QString& value, StorageError* error = nullptr);
    bool bindBlob(int index, const QByteArray& value, StorageError* error = nullptr);

    // 成功时 hasRow 表示 SQLITE_ROW 还是 SQLITE_DONE。
    bool step(bool* hasRow, StorageError* error = nullptr);
    bool reset(StorageError* error = nullptr);

    qint64 columnInt64(int index) const;
    double columnDouble(int index) const;
    QString columnText(int index) const;
    QByteArray columnBlob(int index) const;
    bool columnIsNull(int index) const;

private:
    sqlite3* database_ = nullptr;
    sqlite3_stmt* statement_ = nullptr;
};

// BEGIN IMMEDIATE 事务；析构时未 commit 自动 rollback。
class SqliteTransaction {
public:
    explicit SqliteTransaction(SqliteDatabase& database);
    ~SqliteTransaction();
    SqliteTransaction(const SqliteTransaction&) = delete;
    SqliteTransaction& operator=(const SqliteTransaction&) = delete;

    bool begin(StorageError* error = nullptr);
    bool commit(StorageError* error = nullptr);
    void rollback();
    bool isActive() const { return active_; }

private:
    SqliteDatabase& database_;
    bool active_ = false;
};

class SqliteDatabase {
public:
    SqliteDatabase() = default;
    ~SqliteDatabase();
    SqliteDatabase(const SqliteDatabase&) = delete;
    SqliteDatabase& operator=(const SqliteDatabase&) = delete;

    // 链接到的 SQLite 运行库版本（诊断用）。
    static QString libraryVersion();

    // READWRITE|CREATE|FULLMUTEX；成功后设置 busy_timeout=5000、WAL、NORMAL。
    bool open(const QString& path, StorageError* error = nullptr);
    void close();
    bool isOpen() const { return database_ != nullptr; }
    QString path() const { return path_; }

    bool exec(const QString& sql, StorageError* error = nullptr);
    bool userVersion(int* version, StorageError* error = nullptr);
    bool setUserVersion(int version, StorageError* error = nullptr);
    // quick=true 使用 PRAGMA quick_check，否则 integrity_check；结果写入 report。
    bool integrityCheck(QString* report, bool quick = false, StorageError* error = nullptr);
    qint64 lastInsertRowId() const;
    int changes() const;

    sqlite3* handle() const { return database_; }
    StorageError errorFor(int sqliteResult, const QString& context) const;

private:
    sqlite3* database_ = nullptr;
    QString path_;
};

} // namespace p1::storage
