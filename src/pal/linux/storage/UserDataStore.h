#pragma once
// SQLite 用户本地数据仓库：偏好、收藏、历史。
// 所有公开方法内部加锁，可被多线程调用；单连接由 SqliteDatabase 管理。

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include "SqliteDatabase.h"

#include <mutex>

namespace p1::storage {

inline constexpr int kUserDataSchemaVersion = 1;

class UserDataStore final : public p1::contracts::UserStore {
public:
    explicit UserDataStore(SqliteDatabase& database);

    // 创建/升级 schema；由 LinuxStorageAdapter::open() 调用，可重复执行。
    bool initialize(p1::contracts::StorageError* error = nullptr);
    int schemaVersion(p1::contracts::StorageError* error = nullptr) const;

    bool setPreference(const QString& scope, const QString& key, const QString& value,
                       p1::contracts::StorageError* error = nullptr) override;
    bool preference(const QString& scope, const QString& key, QString* value, bool* found = nullptr,
                    p1::contracts::StorageError* error = nullptr) const override;
    QVector<p1::contracts::PreferenceEntry> preferences(
        const QString& scope, p1::contracts::StorageError* error = nullptr) const override;
    bool removePreference(const QString& scope, const QString& key,
                          p1::contracts::StorageError* error = nullptr) override;

    qint64 addFavorite(const p1::contracts::FavoritePlace& place,
                       p1::contracts::StorageError* error = nullptr) override;
    bool updateFavorite(const p1::contracts::FavoritePlace& place,
                        p1::contracts::StorageError* error = nullptr) override;
    bool removeFavorite(qint64 id, p1::contracts::StorageError* error = nullptr) override;
    QVector<p1::contracts::FavoritePlace> favorites(p1::contracts::StorageError* error = nullptr) const override;
    bool favorite(qint64 id, p1::contracts::FavoritePlace* place,
                  p1::contracts::StorageError* error = nullptr) const override;

    qint64 addHistory(const p1::contracts::HistoryEntry& entry,
                      p1::contracts::StorageError* error = nullptr) override;
    QVector<p1::contracts::HistoryEntry> history(int limit = 100,
                                             p1::contracts::StorageError* error = nullptr) const override;
    int trimHistory(int keep, p1::contracts::StorageError* error = nullptr) override;
    bool clearHistory(p1::contracts::StorageError* error = nullptr) override;
    bool removeHistory(qint64 id, p1::contracts::StorageError* error = nullptr) override;

private:
    SqliteDatabase& database_;
    mutable std::mutex mutex_;
};

} // namespace p1::storage
