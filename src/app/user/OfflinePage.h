#pragma once
// 1 号（第 4 次作业，用户授权跨模块接入 2 号能力）：“离线数据”页面。
//
// 只经 2 号公共契约与 AsyncStorageService 工作：
//   - 列表 / 增量计划：OfflineStore::listPackages()/planUpdate() 放到 QtConcurrent 工作线程；
//   - 安装 / 下载更新 / 校验 / 删除：AsyncStorageService（2 号后台串行队列，Qt 排队信号回 GUI）；
//   - 来源：LocalMirrorPackageSource（本地目录或 file://，X07 方案 A；http(s) 由 2 号明确拒绝）。
// 契约约束“读取接口与 removePackage()/updateFromSource() 不可并发”：任务进行中禁用刷新与再次提交，
// 任务结束后再重新列目录。页面不读写存储内部文件或表。
#include "contracts/StorageAdapter.h"

#include <QFutureWatcher>
#include <QVector>
#include <QWidget>

#include <memory>

class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;

namespace p1::storage { class AsyncStorageService; class LocalMirrorPackageSource; }
namespace p1::ui { class Theme; }

namespace p1::app {

class OfflinePage final : public QWidget {
    Q_OBJECT
public:
    OfflinePage(ui::Theme& theme, contracts::StorageAdapter* storage, QWidget* parent = nullptr);
    ~OfflinePage() override;

    bool busy() const { return taskId_ != 0 || listing_ != nullptr || planning_ != nullptr; }
    int packageCount() const { return int(installed_.size()); }
    int candidateCount() const { return int(candidates_.size()); }

public slots:
    void refresh();
    // 打开本地镜像目录（或 file:// URL）并比较候选包与本地版本。
    void openSource(const QString& location);
    void installFromDirectory(const QString& directory);
    void verifySelected();
    void removeSelected();
    void updateSelectedCandidate();
    void cancelTask();

signals:
    void taskCompleted(const QString& kind, bool ok, const QString& message);

private:
    struct CandidateRow {
        contracts::OfflinePackageInfo info;
        contracts::PackageUpdatePlan plan;
        bool planned = false;
        QString planError;
    };
    void showInstalled(const QVector<contracts::OfflinePackageInfo>& packages, const QStringList& problems);
    void showCandidates();
    void startTask(qint64 id, const QString& kind);
    void finishTask(bool ok, const QString& message);
    void updateActions();
    QString selectedInstalledId() const;
    int selectedCandidate() const;

    ui::Theme& theme_;
    contracts::StorageAdapter* storage_;
    storage::AsyncStorageService* tasks_ = nullptr;
    std::shared_ptr<storage::LocalMirrorPackageSource> source_;
    QVector<contracts::OfflinePackageInfo> installed_;
    QVector<CandidateRow> candidates_;
    qint64 taskId_ = 0;
    QString taskKind_;
    QFutureWatcher<std::pair<QVector<contracts::OfflinePackageInfo>, QStringList>>* listing_ = nullptr;
    QFutureWatcher<QVector<CandidateRow>>* planning_ = nullptr;

    QListWidget* packages_ = nullptr;
    QListWidget* sourceList_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* sourceLabel_ = nullptr;
    QLabel* stage_ = nullptr;
    QLabel* paths_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLineEdit* sourceInput_ = nullptr;
    QPushButton *refresh_ = nullptr, *verify_ = nullptr, *remove_ = nullptr, *install_ = nullptr;
    QPushButton *openSource_ = nullptr, *browseSource_ = nullptr, *update_ = nullptr, *cancel_ = nullptr;
};

}  // namespace p1::app
