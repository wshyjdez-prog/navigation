#pragma once
#include <QMainWindow>
#include <QMap>
#include <QPointF>
#include <QPointer>
#include <QVector>

#include <functional>

#include <optional>
#include <atomic>
#include <memory>

class QLabel;
class QPushButton;
class QStackedWidget;
class QHBoxLayout;
class QVBoxLayout;
class QFrame;
namespace p1::ui { class Theme; }
namespace p1::app {
class NavigationWorkflow;
class UserDataService;
class UserPage;
class VoiceNavigationBridge;
struct VoiceCommand;
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    // userData: 1 号用户系统服务（收藏/历史/偏好，经 2 号 StorageAdapter）。为空时窗口自建一个
    // 使用默认存储路径（P1_STORAGE_DATA_DIR 或 QStandardPaths）的实例并持有。
    explicit MainWindow(ui::Theme& theme, QWidget* parent = nullptr, const QString& importCacheDirectory = {},
                        UserDataService* userData = nullptr);
    // GUI thread only. On success, transfers ownership to this window; on failure,
    // ownership stays unchanged. One widget may belong to only one route.
    // Replacement keeps the current route; re-registering the same widget updates metadata.
    // Intended for independently built module QWidget factories, not database access.
    bool registerPage(const QString& id, const QString& title,
                      const QString& description, QWidget* page);
    // 首次打开时才调用 factory 创建的页面（启动优化：非默认、构造较重的页面延后创建）。
    // 导航按钮立即可用；之后对同一 id 的 registerPage() 取代尚未创建的工厂。GUI 线程。
    bool registerLazyPage(const QString& id, const QString& title, const QString& description,
                          std::function<QWidget*()> factory);
    bool setCurrentPage(const QString& id);
    QString currentPageId() const { return currentId_; }
    bool isCompact() const { return compact_; }
    UserDataService* userData() const { return userData_; }
    // 构造各阶段耗时（毫秒），供 --startup-report 输出。
    const QVector<QPair<QString, double>>& constructionTrace() const { return constructionTrace_; }
    NavigationWorkflow* workflow() const { return workflow_; }
    // 启动恢复：偏好开启且上次地图仍在导入缓存中时，后台读取摘要后加载上次区域并打开地图页。
    // 返回 true 表示已开始恢复（结果经 restoreFinished 报告）。
    bool restoreLastMap();
    // 收藏/历史/语音的统一入口：设置终点（及可选起点）后打开地图页并开始导航。
    bool navigateTo(QPointF destination, const QString& name, std::optional<QPointF> start = std::nullopt,
                    const QString& startName = {});
signals:
    void restoreFinished(bool ok, const QString& message);
    // 地图页每发布一帧转发一次（启动计时与自动化用；帧内容见地图画布的诊断属性）。
    void mapFramePublished();
public slots:
    void toggleMapOnly();
    void openPage(const QString& id) { setCurrentPage(id); }
    // 地图页语音按钮：开始/结束一次语音输入（构建不含语音时为空操作）。
    void toggleMapVoiceControl();
private slots:
    // 地图页 locateMeNow(true) 的结果（语音“定位我的位置”）。
    void voiceLocationFound(QPointF geo, bool startSet, bool approximate);
    void voiceLocationFailed(const QString& reason);
protected:
    void resizeEvent(QResizeEvent* event) override;
private:
    struct Page { QString title, description; QWidget* widget; };
    QWidget* makeGallery();
    QWidget* makeSettings();
    QPushButton* addNavigation(const QString& id, const QString& text, const QString& icon, bool enabled);
    void refreshNavigation();
    void showHelp();
    void applyMapLayout();
    void wireUserSystem(QWidget* map);
    void recordRouteHistory();
    void notify(const QString& message);
    // 语音地点/起终点/地图操作（MainWindowVoice.cpp，构建含语音时定义）。
    void handleVoiceAppCommand(const VoiceCommand& command);
    void voiceReply(const QString& text, bool urgent = false);
    void applyVoiceEndpoint(bool start, QPointF geo, const QString& name, bool navigate, const QString& detail);
    void resolveVoicePlace(bool start, const QString& spoken, bool navigate, bool nearestOnly);
    ui::Theme& theme_;
    QFrame* sidebar_;
    QWidget *header_,*status_;
    QVBoxLayout* navigation_;
    QHBoxLayout* shell_;
    QStackedWidget* pages_;
    QLabel* title_;
    QLabel* description_;
    QLabel* logo_;
    QLabel* toolsLabel_;
    QLabel* sidebarFoot_;
    QPushButton* themeButton_;
    QMap<QString, Page> registry_;
    struct LazyPage { QString title, description; std::function<QWidget*()> factory; };
    QMap<QString, LazyPage> lazy_;
    QMap<QString, QPushButton*> buttons_;
    QString currentId_;
    quint64 mapListenId_ = 0;  // 地图语音按钮发起的最近一次 listen
    VoiceNavigationBridge* voiceBridge_ = nullptr;
    std::shared_ptr<std::atomic_bool> voicePlaceCancel_;  // 最近一次语音地点查找；新请求使旧结果作废
    bool voiceLocatePending_ = false;
    UserDataService* userData_ = nullptr;  // 由 main（QApplication）或本窗口持有，存活期不短于窗口
    NavigationWorkflow* workflow_ = nullptr;
    QWidget* map_ = nullptr;
    UserPage* userPage_ = nullptr;
    QLabel* notice_ = nullptr;
    // 应用层给端点起的名称（收藏/历史/兴趣点）；端点被改到别处后失效。
    std::optional<std::pair<QPointF, QString>> startName_, endName_;
    std::optional<std::pair<QPointF, QPointF>> lastRecorded_;
    quint64 lastSavedDataset_ = 0;
    bool restoring_ = false;
    QVector<QPair<QString, double>> constructionTrace_;
    bool compact_ = false;
    bool mapOnly_ = true;
};
}
