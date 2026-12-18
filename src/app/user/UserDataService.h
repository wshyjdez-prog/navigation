#pragma once
// 1 号（第 4 次作业）：用户系统的应用侧服务——收藏地点、历史记录、偏好设置。
//
// 数据全部经 2 号 StorageAdapter 契约（include/contracts/StorageAdapter.h 的 UserStore）
// 写入本地 SQLite；本类不读写数据库表，也不了解 schema。
//
// 线程：只在 GUI 线程使用。收藏/历史/偏好都是单行 SQLite 事务（实测亚毫秒到数毫秒，
// 见 docs/assignment-4-member1-final.md），直接在调用线程执行；离线包等大 IO 不经过本类，
// 由 OfflinePage 交给 2 号 AsyncStorageService 的工作线程。
//
// 所有权：本对象独占 StorageAdapter；析构时 close()。open() 失败时 available()=false，
// 各接口返回失败/空集合并通过 lastError() 说明，应用其余功能照常可用（偏好退回会话内默认值）。
#include "contracts/StorageAdapter.h"

#include <QObject>
#include <QPointF>
#include <QVector>

#include <memory>
#include <optional>

namespace p1::app {

// 一次路线记录（历史 kind="route"），payload 为 JSON，存储层不解释。
struct RouteHistoryRecord {
    qint64 id = 0;
    QPointF start, end;  // x=经度, y=纬度（WGS84）
    QString startName, endName;
    double distanceM = 0;
    QString mode;        // "general" | "driving"
    qint64 occurredAtMs = 0;
    QString label;
};

class UserDataService final : public QObject {
    Q_OBJECT
public:
    // 偏好的 scope/key（集中定义，避免散落的字符串）。
    static constexpr const char* kScopeApp = "app";
    static constexpr const char* kScopeNavigation = "navigation";
    static constexpr const char* kThemeDark = "theme.dark";              // "1" / "0"
    static constexpr const char* kRestoreLastMap = "startup.restoreMap"; // "1" / "0"
    static constexpr const char* kLastDataset = "startup.lastDataset";   // 导入缓存路径
    static constexpr const char* kRouteMode = "route.mode";              // "general" / "driving"
    static constexpr const char* kVoiceGuidance = "voice.guidance";      // "1" / "0"
    static constexpr const char* kHistoryLimit = "history.limit";        // 整数，0 = 不限制
    static constexpr int kDefaultHistoryLimit = 200;

    // adapter 为空时使用 2 号默认路径（P1_STORAGE_DATA_DIR / QStandardPaths）。
    explicit UserDataService(std::unique_ptr<contracts::StorageAdapter> adapter = {}, QObject* parent = nullptr);
    ~UserDataService() override;

    bool available() const { return available_; }
    QString lastError() const { return lastError_; }
    contracts::StorageAdapter* adapter() const { return adapter_.get(); }
    QString databasePath() const;

    // --- 偏好 ---
    QString preference(const char* scope, const char* key, const QString& fallback = {}) const;
    bool boolPreference(const char* scope, const char* key, bool fallback) const;
    int intPreference(const char* scope, const char* key, int fallback) const;
    bool setPreference(const char* scope, const char* key, const QString& value);
    bool setBoolPreference(const char* scope, const char* key, bool value);

    // --- 收藏 ---
    QVector<contracts::FavoritePlace> favorites() const;
    // geo: x=经度, y=纬度。成功返回 ID，失败 -1。
    qint64 addFavorite(const QString& name, QPointF geo, const QString& address = {}, const QString& note = {});
    bool renameFavorite(qint64 id, const QString& name);
    bool removeFavorite(qint64 id);
    // 名称匹配：完全相同优先，其次“包含”（忽略空白）；用于语音“导航到 X”。
    std::optional<contracts::FavoritePlace> findFavorite(const QString& spokenName) const;
    // 与 geo 距离不超过 toleranceM 的收藏（用于历史记录显示收藏名）。
    std::optional<contracts::FavoritePlace> favoriteNear(QPointF geo, double toleranceM = 15.0) const;

    // --- 历史 ---
    qint64 addRouteHistory(RouteHistoryRecord record);
    QVector<RouteHistoryRecord> routeHistory(int limit = 0) const;
    bool removeHistory(qint64 id);
    bool clearHistory();
    int historyLimit() const;
    bool setHistoryLimit(int keep);

    static RouteHistoryRecord parseRouteHistory(const contracts::HistoryEntry& entry);
    static QString formatPoint(QPointF geo);

signals:
    void favoritesChanged();
    void historyChanged();
    void preferenceChanged(const QString& scope, const QString& key, const QString& value);
    void storageError(const QString& message);

private:
    bool check(const contracts::StorageError& error, const QString& action) const;

    std::unique_ptr<contracts::StorageAdapter> adapter_;
    bool available_ = false;
    mutable QString lastError_;
};

}  // namespace p1::app
