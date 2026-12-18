#pragma once
// 1 号（第 4 次作业）：“收藏历史”页面——收藏地点与路线历史（本地 SQLite，经 2 号 StorageAdapter）。
// 页面只发出意图信号（导航到、再次导航、设为起点），由 MainWindow 交给 NavigationWorkflow / 地图页，
// 不直接操作导航或存储内部状态。只在 GUI 线程创建和使用。
#include <QPointF>
#include <QWidget>

#include <optional>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace p1::ui { class Theme; }

namespace p1::app {

class UserDataService;

class UserPage final : public QWidget {
    Q_OBJECT
public:
    UserPage(ui::Theme& theme, UserDataService* data, QWidget* parent = nullptr);

    // 地图上的当前起终点（x=经度, y=纬度），决定“收藏当前终点/起点”是否可用。
    void setCurrentEndpoints(std::optional<QPointF> start, std::optional<QPointF> end);

signals:
    void navigateToRequested(QPointF destination, const QString& name);
    void setStartRequested(QPointF start, const QString& name);
    void routeAgainRequested(QPointF start, QPointF end, const QString& startName, const QString& endName);

public slots:
    void reload();
    // 打开命名对话框后收藏（地图右键“收藏此地点”也走这里）。
    void requestAddFavorite(QPointF geo, const QString& suggestedName);

private:
    void reloadFavorites();
    void reloadHistory();
    void updateActions();
    qint64 selectedFavorite() const;
    qint64 selectedHistory() const;

    ui::Theme& theme_;
    UserDataService* data_;
    QLineEdit* filter_ = nullptr;
    QListWidget* favorites_ = nullptr;
    QListWidget* history_ = nullptr;
    QLabel* favoritesEmpty_ = nullptr;
    QLabel* historyEmpty_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton *goFavorite_ = nullptr, *startFavorite_ = nullptr, *renameFavorite_ = nullptr, *removeFavorite_ = nullptr;
    QPushButton *addEnd_ = nullptr, *addStart_ = nullptr;
    QPushButton *routeAgain_ = nullptr, *removeHistory_ = nullptr, *clearHistory_ = nullptr;
    std::optional<QPointF> start_, end_;
};

}  // namespace p1::app
