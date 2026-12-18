#include "app/user/OfflinePage.h"

#include "pal/linux/storage/AsyncStorageService.h"
#include "pal/linux/storage/PackageSource.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

namespace p1::app {

using namespace p1::contracts;
using namespace ui;

namespace {
QString bytesText(qint64 bytes) { return QLocale(QLocale::Chinese).formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat); }

QString sourceText(PackageSource source) {
    switch (source) {
    case PackageSource::Bundled: return QStringLiteral("随应用分发（只读）");
    case PackageSource::Installed: return QStringLiteral("用户安装");
    case PackageSource::Remote: return QStringLiteral("来源候选");
    }
    return {};
}

QString packageText(const OfflinePackageInfo& p) {
    QStringList meta{sourceText(p.source), bytesText(p.totalBytes), QStringLiteral("%1 个文件").arg(p.files.size())};
    if (!p.format.isEmpty()) meta.append(p.format);
    if (p.hasBounds)
        meta.append(QStringLiteral("%1,%2 – %3,%4").arg(p.minLat, 0, 'f', 2).arg(p.minLon, 0, 'f', 2).arg(p.maxLat, 0, 'f', 2).arg(p.maxLon, 0, 'f', 2));
    return QStringLiteral("%1（%2） v%3\n%4").arg(p.name.isEmpty() ? p.id : p.name, p.id, p.version, meta.join(QStringLiteral(" · ")));
}
}  // namespace

OfflinePage::OfflinePage(Theme& theme, StorageAdapter* storage, QWidget* parent)
    : QWidget(parent), theme_(theme), storage_(storage) {
    setObjectName("offlinePage");
    qRegisterMetaType<p1::contracts::StorageError>("p1::contracts::StorageError");
    qRegisterMetaType<p1::contracts::PackageUpdatePlan>("p1::contracts::PackageUpdatePlan");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 0, 6, 12);
    outer->setSpacing(24);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(24);

    // ---- 本机离线包 ----
    auto* local = new Card(theme_);
    local->body()->addWidget(label(QStringLiteral("本机离线包"), "sectionTitle"));
    summary_ = label(QStringLiteral("正在读取…"), "secondary");
    summary_->setObjectName("offlineSummary");
    local->body()->addWidget(summary_);
    packages_ = new QListWidget;
    packages_->setObjectName("offlinePackageList");
    packages_->setAccessibleName(QStringLiteral("本机离线包列表"));
    packages_->setMinimumHeight(240);
    local->body()->addWidget(packages_, 1);
    auto* localActions = new QHBoxLayout;
    install_ = button(QStringLiteral("从目录安装…"));
    install_->setObjectName("offlineInstall");
    verify_ = button(QStringLiteral("校验完整性"));
    verify_->setObjectName("offlineVerify");
    refresh_ = button(QStringLiteral("刷新"));
    refresh_->setObjectName("offlineRefresh");
    remove_ = button(QStringLiteral("删除离线包"));
    remove_->setObjectName("offlineRemove");
    remove_->setProperty("variant", "danger");
    localActions->addWidget(install_);
    localActions->addWidget(verify_);
    localActions->addWidget(refresh_);
    localActions->addStretch();
    localActions->addWidget(remove_);
    local->body()->addLayout(localActions);
    paths_ = label({}, "caption");
    paths_->setObjectName("offlinePaths");
    paths_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (storage_) {
        const auto& p = storage_->paths();
        paths_->setText(QStringLiteral("安装目录：%1\n随应用分发：%2").arg(p.userPackageRoot, p.bundledPackageRoots.join(QStringLiteral("；"))));
    }
    local->body()->addWidget(paths_);
    columns->addWidget(local, 1);

    // ---- 下载 / 更新 ----
    auto* remote = new Card(theme_);
    remote->body()->addWidget(label(QStringLiteral("下载与更新"), "sectionTitle"));
    remote->body()->addWidget(label(QStringLiteral("选择离线包仓库（本地目录或 file:// 地址，例如 U 盘或共享目录）。只传输新增和修改的文件，中断后可续传，失败保留旧版本。"), "secondary"));
    auto* sourceRow = new QHBoxLayout;
    sourceInput_ = new QLineEdit;
    sourceInput_->setObjectName("offlineSourceInput");
    sourceInput_->setPlaceholderText(QStringLiteral("离线包仓库目录或 file:// 地址"));
    sourceInput_->setAccessibleName(QStringLiteral("离线包仓库位置"));
    browseSource_ = button(QStringLiteral("浏览…"));
    browseSource_->setObjectName("offlineBrowseSource");
    openSource_ = button(QStringLiteral("检查更新"), true);
    openSource_->setObjectName("offlineCheckUpdates");
    sourceRow->addWidget(sourceInput_, 1);
    sourceRow->addWidget(browseSource_);
    sourceRow->addWidget(openSource_);
    remote->body()->addLayout(sourceRow);
    sourceLabel_ = label(QStringLiteral("尚未选择仓库。"), "caption");
    sourceLabel_->setObjectName("offlineSourceLabel");
    remote->body()->addWidget(sourceLabel_);
    sourceList_ = new QListWidget;
    sourceList_->setObjectName("offlineCandidateList");
    sourceList_->setAccessibleName(QStringLiteral("仓库中的候选离线包"));
    sourceList_->setMinimumHeight(180);
    remote->body()->addWidget(sourceList_, 1);
    update_ = button(QStringLiteral("下载 / 更新所选"));
    update_->setObjectName("offlineUpdate");
    auto* remoteActions = new QHBoxLayout;
    remoteActions->addWidget(update_);
    remoteActions->addStretch();
    remote->body()->addLayout(remoteActions);
    columns->addWidget(remote, 1);
    outer->addLayout(columns, 1);

    // ---- 任务进度（条外显示阶段与取消，design.md 进度条规则） ----
    auto* progressRow = new QHBoxLayout;
    stage_ = label(QStringLiteral("空闲"), "secondary");
    stage_->setObjectName("offlineStage");
    progress_ = new QProgressBar;
    progress_->setObjectName("offlineProgress");
    progress_->setTextVisible(false);
    progress_->setRange(0, 100);
    progress_->setValue(0);
    progress_->setAccessibleName(QStringLiteral("离线包任务进度"));
    cancel_ = button(QStringLiteral("取消任务"));
    cancel_->setObjectName("offlineCancel");
    progressRow->addWidget(stage_, 1);
    progressRow->addWidget(progress_, 2);
    progressRow->addWidget(cancel_);
    outer->addLayout(progressRow);

    if (storage_ && storage_->isOpen()) {
        tasks_ = new storage::AsyncStorageService(storage_, this);
        connect(tasks_, &storage::AsyncStorageService::taskProgress, this, [this](qint64 id, int percent, const QString& stage) {
            if (id != taskId_) return;
            progress_->setRange(0, 100);
            progress_->setValue(percent);
            stage_->setText(QStringLiteral("%1：%2").arg(taskKind_, stage));
        });
        connect(tasks_, &storage::AsyncStorageService::taskPlanned, this, [this](qint64 id, const PackageUpdatePlan& plan) {
            if (id == taskId_) stage_->setText(QStringLiteral("%1：%2").arg(taskKind_, plan.summary()));
        });
        connect(tasks_, &storage::AsyncStorageService::taskFinished, this, [this](qint64 id, bool ok, const StorageError& error) {
            if (id != taskId_) return;
            finishTask(ok, ok ? QString() : error.toString());
        });
    }

    connect(refresh_, &QPushButton::clicked, this, &OfflinePage::refresh);
    connect(verify_, &QPushButton::clicked, this, &OfflinePage::verifySelected);
    connect(remove_, &QPushButton::clicked, this, [this] {
        const QString id = selectedInstalledId();
        if (id.isEmpty()) return;
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("删除离线包"),
                                    QStringLiteral("删除用户安装的离线包“%1”？删除后需重新下载。").arg(id), QMessageBox::Cancel, this);
        box->setObjectName("offlineRemoveConfirm");
        box->setAttribute(Qt::WA_DeleteOnClose);
        auto* confirm = box->addButton(QStringLiteral("删除"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, &OfflinePage::removeSelected);
        box->open();
    });
    connect(install_, &QPushButton::clicked, this, [this] {
        auto* dialog = new QFileDialog(this, QStringLiteral("选择含 manifest.json 的离线包目录"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::Directory);
        dialog->setOption(QFileDialog::ShowDirsOnly);
        connect(dialog, &QFileDialog::fileSelected, this, &OfflinePage::installFromDirectory);
        dialog->open();
    });
    connect(browseSource_, &QPushButton::clicked, this, [this] {
        auto* dialog = new QFileDialog(this, QStringLiteral("选择离线包仓库目录"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::Directory);
        dialog->setOption(QFileDialog::ShowDirsOnly);
        connect(dialog, &QFileDialog::fileSelected, this, [this](const QString& dir) {
            sourceInput_->setText(dir);
            openSource(dir);
        });
        dialog->open();
    });
    connect(openSource_, &QPushButton::clicked, this, [this] { openSource(sourceInput_->text().trimmed()); });
    connect(sourceInput_, &QLineEdit::returnPressed, this, [this] { openSource(sourceInput_->text().trimmed()); });
    connect(update_, &QPushButton::clicked, this, &OfflinePage::updateSelectedCandidate);
    connect(cancel_, &QPushButton::clicked, this, &OfflinePage::cancelTask);
    connect(packages_, &QListWidget::itemSelectionChanged, this, &OfflinePage::updateActions);
    connect(sourceList_, &QListWidget::itemSelectionChanged, this, &OfflinePage::updateActions);

    if (!storage_ || !storage_->isOpen()) {
        summary_->setText(QStringLiteral("本地存储不可用，无法管理离线包。"));
        updateActions();
        return;
    }
    refresh();
}

OfflinePage::~OfflinePage() {
    // 先停后台任务队列（等待正在执行的 IO 结束），再等列表/计划工作线程。
    delete tasks_;
    tasks_ = nullptr;
    if (listing_) listing_->waitForFinished();
    if (planning_) planning_->waitForFinished();
}

void OfflinePage::refresh() {
    if (!storage_ || !storage_->isOpen() || taskId_ != 0 || listing_) return;
    summary_->setText(QStringLiteral("正在读取…"));
    auto* watcher = new QFutureWatcher<std::pair<QVector<OfflinePackageInfo>, QStringList>>(this);
    listing_ = watcher;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto [packages, problems] = watcher->result();
        listing_ = nullptr;
        watcher->deleteLater();
        showInstalled(packages, problems);
    });
    auto* storage = storage_;
    watcher->setFuture(QtConcurrent::run([storage] {
        QStringList problems;
        StorageError error;
        auto packages = storage->offline().listPackages(&problems, &error);
        if (!error.isOk()) problems.prepend(error.toString());
        return std::make_pair(packages, problems);
    }));
    updateActions();
}

void OfflinePage::showInstalled(const QVector<OfflinePackageInfo>& packages, const QStringList& problems) {
    const QString keep = selectedInstalledId();
    installed_ = packages;
    packages_->clear();
    qint64 total = 0;
    for (const auto& p : packages) {
        total += p.totalBytes;
        auto* item = new QListWidgetItem(packageText(p));
        item->setData(Qt::UserRole, p.id);
        item->setSizeHint(QSize(0, 64));
        packages_->addItem(item);
        if (p.id == keep) packages_->setCurrentItem(item);
    }
    QString text = packages.isEmpty() ? QStringLiteral("没有离线包。可从目录安装，或在右侧选择仓库下载。")
                                      : QStringLiteral("%1 个离线包，共 %2。").arg(packages.size()).arg(bytesText(total));
    if (!problems.isEmpty()) text += QStringLiteral("\n已跳过 %1 个损坏条目：%2").arg(problems.size()).arg(problems.first());
    summary_->setText(text);
    updateActions();
}

void OfflinePage::openSource(const QString& location) {
    if (!storage_ || !storage_->isOpen() || taskId_ != 0 || planning_) return;
    if (location.isEmpty()) {
        sourceLabel_->setText(QStringLiteral("请先输入或选择离线包仓库目录。"));
        return;
    }
    StorageError error;
    auto source = storage::LocalMirrorPackageSource::fromLocation(location, &error);
    if (!source) {
        source_.reset();
        candidates_.clear();
        showCandidates();
        sourceLabel_->setText(QStringLiteral("无法打开仓库：%1").arg(error.toString()));
        return;
    }
    source_ = source;
    sourceLabel_->setText(QStringLiteral("正在比较 %1 …").arg(source->describe()));
    auto* watcher = new QFutureWatcher<QVector<CandidateRow>>(this);
    planning_ = watcher;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        candidates_ = watcher->result();
        planning_ = nullptr;
        watcher->deleteLater();
        showCandidates();
    });
    auto* storage = storage_;
    watcher->setFuture(QtConcurrent::run([storage, source] {
        QVector<CandidateRow> rows;
        QStringList problems;
        for (const auto& info : source->listPackages(&problems)) {
            CandidateRow row;
            row.info = info;
            StorageError planError;
            row.planned = storage->offline().planUpdate(*source, info.id, PackageUpdateOptions(), &row.plan, &planError);
            if (!row.planned) row.planError = planError.toString();
            rows.append(row);
        }
        return rows;
    }));
    updateActions();
}

void OfflinePage::showCandidates() {
    const int keep = selectedCandidate();
    sourceList_->clear();
    int actionable = 0;
    for (int i = 0; i < candidates_.size(); ++i) {
        const auto& row = candidates_[i];
        QString state;
        if (!row.planned) state = QStringLiteral("无法比较：") + row.planError;
        else if (row.plan.action == PackageUpdateAction::UpToDate) state = QStringLiteral("已是最新");
        else {
            state = row.plan.summary();
            if (row.plan.action != PackageUpdateAction::Blocked) ++actionable;
        }
        auto* item = new QListWidgetItem(QStringLiteral("%1（%2） v%3\n%4").arg(row.info.name.isEmpty() ? row.info.id : row.info.name, row.info.id, row.info.version, state));
        item->setData(Qt::UserRole, i);
        item->setSizeHint(QSize(0, 64));
        sourceList_->addItem(item);
        if (i == keep) sourceList_->setCurrentItem(item);
    }
    if (source_)
        sourceLabel_->setText(candidates_.isEmpty() ? QStringLiteral("%1 中没有离线包。").arg(source_->describe())
                                                    : QStringLiteral("%1：%2 个候选，%3 个可下载/更新。").arg(source_->describe()).arg(candidates_.size()).arg(actionable));
    updateActions();
}

void OfflinePage::installFromDirectory(const QString& directory) {
    if (!tasks_ || busy() || directory.isEmpty()) return;
    startTask(tasks_->installPackage(directory), QStringLiteral("安装"));
}

void OfflinePage::verifySelected() {
    const QString id = selectedInstalledId();
    if (!tasks_ || busy() || id.isEmpty()) return;
    startTask(tasks_->verifyPackage(id), QStringLiteral("校验 ") + id);
}

void OfflinePage::removeSelected() {
    const QString id = selectedInstalledId();
    if (!tasks_ || busy() || id.isEmpty()) return;
    startTask(tasks_->removePackage(id), QStringLiteral("删除 ") + id);
}

void OfflinePage::updateSelectedCandidate() {
    const int i = selectedCandidate();
    if (!tasks_ || busy() || !source_ || i < 0 || i >= candidates_.size()) return;
    // source_ 在任务结束前保持存活（AsyncStorageService 不拥有来源读取器）。
    startTask(tasks_->updateFromSource(source_.get(), candidates_[i].info.id), QStringLiteral("下载/更新 ") + candidates_[i].info.id);
}

void OfflinePage::cancelTask() {
    if (tasks_ && taskId_ != 0 && tasks_->cancel(taskId_)) stage_->setText(QStringLiteral("%1：正在取消…").arg(taskKind_));
}

void OfflinePage::startTask(qint64 id, const QString& kind) {
    if (id <= 0) {
        stage_->setText(QStringLiteral("%1：无法提交任务").arg(kind));
        return;
    }
    taskId_ = id;
    taskKind_ = kind;
    progress_->setRange(0, 0);  // 总量未知，等首个进度
    stage_->setText(QStringLiteral("%1：排队中…").arg(kind));
    updateActions();
}

void OfflinePage::finishTask(bool ok, const QString& message) {
    const QString kind = taskKind_;
    taskId_ = 0;
    taskKind_.clear();
    progress_->setRange(0, 100);
    progress_->setValue(ok ? 100 : 0);
    stage_->setText(ok ? QStringLiteral("%1：完成").arg(kind) : QStringLiteral("%1：失败 · %2").arg(kind, message));
    emit taskCompleted(kind, ok, message);
    refresh();
    if (source_) openSource(source_->rootDirectory());
    updateActions();
}

void OfflinePage::updateActions() {
    const bool ready = tasks_ != nullptr;
    const bool idle = ready && !busy();
    const QString id = selectedInstalledId();
    bool bundled = true;
    for (const auto& p : installed_)
        if (p.id == id) bundled = p.source == PackageSource::Bundled;
    refresh_->setEnabled(idle);
    install_->setEnabled(idle);
    verify_->setEnabled(idle && !id.isEmpty());
    remove_->setEnabled(idle && !id.isEmpty() && !bundled);
    remove_->setToolTip(bundled ? QStringLiteral("随应用分发的离线包只读，不能删除") : QStringLiteral("删除用户安装的离线包"));
    openSource_->setEnabled(idle);
    browseSource_->setEnabled(idle);
    const int c = selectedCandidate();
    bool actionable = false;
    if (c >= 0 && c < candidates_.size()) {
        const auto& row = candidates_[c];
        actionable = row.planned && row.plan.action != PackageUpdateAction::UpToDate && row.plan.action != PackageUpdateAction::Blocked;
    }
    update_->setEnabled(idle && actionable);
    cancel_->setEnabled(taskId_ != 0);
}

QString OfflinePage::selectedInstalledId() const {
    auto* item = packages_ ? packages_->currentItem() : nullptr;
    return item && item->isSelected() ? item->data(Qt::UserRole).toString() : QString();
}

int OfflinePage::selectedCandidate() const {
    auto* item = sourceList_ ? sourceList_->currentItem() : nullptr;
    return item && item->isSelected() ? item->data(Qt::UserRole).toInt() : -1;
}

}  // namespace p1::app
