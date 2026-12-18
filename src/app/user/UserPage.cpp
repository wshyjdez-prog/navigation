#include "app/user/UserPage.h"

#include "app/user/UserDataService.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace p1::app {

using namespace ui;

namespace {
constexpr int kIdRole = Qt::UserRole;
constexpr int kStartRole = Qt::UserRole + 1;
constexpr int kEndRole = Qt::UserRole + 2;
constexpr int kNameRole = Qt::UserRole + 3;
constexpr int kStartNameRole = Qt::UserRole + 4;

QString when(qint64 ms) {
    const auto t = QDateTime::fromMSecsSinceEpoch(ms);
    const auto today = QDate::currentDate();
    if (t.date() == today) return QStringLiteral("今天 ") + t.toString("HH:mm");
    if (t.date() == today.addDays(-1)) return QStringLiteral("昨天 ") + t.toString("HH:mm");
    return t.toString("yyyy-MM-dd HH:mm");
}

QString distanceText(double m) {
    if (m <= 0) return {};
    return m >= 1000 ? QStringLiteral("%1 km").arg(m / 1000.0, 0, 'f', 1) : QStringLiteral("%1 m").arg(qRound(m));
}

QString modeText(const QString& mode) {
    return mode == QLatin1String("driving") ? QStringLiteral("行车") : QStringLiteral("一般");
}
}  // namespace

UserPage::UserPage(Theme& theme, UserDataService* data, QWidget* parent) : QWidget(parent), theme_(theme), data_(data) {
    setObjectName("userPage");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 0, 6, 12);
    outer->setSpacing(24);

    auto* top = new QHBoxLayout;
    top->setSpacing(16);
    filter_ = new QLineEdit;
    filter_->setObjectName("userFilter");
    filter_->setPlaceholderText(QStringLiteral("搜索收藏或历史路线"));
    filter_->setAccessibleName(QStringLiteral("搜索收藏或历史路线"));
    filter_->setClearButtonEnabled(true);
    top->addWidget(filter_, 1);
    status_ = badge(data_->available() ? QStringLiteral("✓  本地 SQLite · 重启后保留") : data_->lastError(),
                    data_->available() ? "success" : "error");
    status_->setObjectName("userStorageStatus");
    top->addWidget(status_);
    outer->addLayout(top);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(24);

    // ---- 收藏地点 ----
    auto* fav = new Card(theme_);
    fav->body()->addWidget(label(QStringLiteral("收藏地点"), "sectionTitle"));
    fav->body()->addWidget(label(QStringLiteral("在地图上右键“收藏此地点”，或收藏当前起终点。语音可说“导航到 + 收藏名称”。"), "secondary"));
    auto* addRow = new QHBoxLayout;
    addEnd_ = button(QStringLiteral("收藏当前终点"));
    addEnd_->setObjectName("favoriteAddEnd");
    addStart_ = button(QStringLiteral("收藏当前起点"));
    addStart_->setObjectName("favoriteAddStart");
    addRow->addWidget(addEnd_);
    addRow->addWidget(addStart_);
    addRow->addStretch();
    fav->body()->addLayout(addRow);
    favorites_ = new QListWidget;
    favorites_->setObjectName("favoriteList");
    favorites_->setAccessibleName(QStringLiteral("收藏地点列表"));
    favorites_->setMinimumHeight(260);
    fav->body()->addWidget(favorites_, 1);
    favoritesEmpty_ = label(QStringLiteral("还没有收藏。打开地图，右键任意位置选择“收藏此地点”。"), "secondary");
    favoritesEmpty_->setObjectName("favoriteEmpty");
    fav->body()->addWidget(favoritesEmpty_);
    auto* favActions = new QHBoxLayout;
    goFavorite_ = button(QStringLiteral("导航到这里"), true);
    goFavorite_->setObjectName("favoriteNavigate");
    startFavorite_ = button(QStringLiteral("设为起点"));
    startFavorite_->setObjectName("favoriteSetStart");
    renameFavorite_ = button(QStringLiteral("重命名"));
    renameFavorite_->setObjectName("favoriteRename");
    removeFavorite_ = button(QStringLiteral("删除收藏"));
    removeFavorite_->setObjectName("favoriteRemove");
    removeFavorite_->setProperty("variant", "danger");
    favActions->addWidget(goFavorite_);
    favActions->addWidget(startFavorite_);
    favActions->addWidget(renameFavorite_);
    favActions->addStretch();
    favActions->addWidget(removeFavorite_);
    fav->body()->addLayout(favActions);
    columns->addWidget(fav, 1);

    // ---- 历史路线 ----
    auto* his = new Card(theme_);
    his->body()->addWidget(label(QStringLiteral("最近路线"), "sectionTitle"));
    his->body()->addWidget(label(QStringLiteral("每次规划成功自动记录起终点、距离和路线模式；保留条数可在“设置与帮助”中调整。"), "secondary"));
    history_ = new QListWidget;
    history_->setObjectName("historyList");
    history_->setAccessibleName(QStringLiteral("历史路线列表"));
    history_->setMinimumHeight(260);
    his->body()->addWidget(history_, 1);
    historyEmpty_ = label(QStringLiteral("暂无历史。在地图上设置起终点并计算路线后会出现在这里。"), "secondary");
    historyEmpty_->setObjectName("historyEmpty");
    his->body()->addWidget(historyEmpty_);
    auto* hisActions = new QHBoxLayout;
    routeAgain_ = button(QStringLiteral("再次导航"), true);
    routeAgain_->setObjectName("historyRouteAgain");
    removeHistory_ = button(QStringLiteral("删除记录"));
    removeHistory_->setObjectName("historyRemove");
    clearHistory_ = button(QStringLiteral("清空历史"));
    clearHistory_->setObjectName("historyClear");
    clearHistory_->setProperty("variant", "danger");
    hisActions->addWidget(routeAgain_);
    hisActions->addWidget(removeHistory_);
    hisActions->addStretch();
    hisActions->addWidget(clearHistory_);
    his->body()->addLayout(hisActions);
    columns->addWidget(his, 1);
    outer->addLayout(columns, 1);

    connect(filter_, &QLineEdit::textChanged, this, &UserPage::reload);
    connect(favorites_, &QListWidget::itemSelectionChanged, this, &UserPage::updateActions);
    connect(history_, &QListWidget::itemSelectionChanged, this, &UserPage::updateActions);
    connect(data_, &UserDataService::favoritesChanged, this, &UserPage::reloadFavorites);
    connect(data_, &UserDataService::historyChanged, this, &UserPage::reloadHistory);
    connect(data_, &UserDataService::storageError, this, [this](const QString& message) {
        status_->setText(message);
        status_->setProperty("badge", "error");
        status_->style()->unpolish(status_);
        status_->style()->polish(status_);
    });

    auto favoriteAt = [this](QListWidgetItem* item, bool asStart) {
        if (!item) return;
        const QPointF geo = item->data(kEndRole).toPointF();
        const QString name = item->data(kNameRole).toString();
        if (asStart) emit setStartRequested(geo, name);
        else emit navigateToRequested(geo, name);
    };
    connect(goFavorite_, &QPushButton::clicked, this, [this, favoriteAt] { favoriteAt(favorites_->currentItem(), false); });
    connect(favorites_, &QListWidget::itemActivated, this, [favoriteAt](QListWidgetItem* item) { favoriteAt(item, false); });
    connect(startFavorite_, &QPushButton::clicked, this, [this, favoriteAt] { favoriteAt(favorites_->currentItem(), true); });
    connect(renameFavorite_, &QPushButton::clicked, this, [this] {
        const qint64 id = selectedFavorite();
        if (id <= 0) return;
        auto* dialog = new QInputDialog(this);
        dialog->setObjectName("favoriteRenameDialog");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("重命名收藏"));
        dialog->setLabelText(QStringLiteral("收藏名称"));
        dialog->setTextValue(favorites_->currentItem()->data(kNameRole).toString());
        connect(dialog, &QInputDialog::textValueSelected, this, [this, id](const QString& name) {
            if (!name.trimmed().isEmpty()) data_->renameFavorite(id, name);
        });
        dialog->open();
    });
    connect(removeFavorite_, &QPushButton::clicked, this, [this] {
        const qint64 id = selectedFavorite();
        if (id <= 0) return;
        const QString name = favorites_->currentItem()->data(kNameRole).toString();
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("删除收藏"),
                                    QStringLiteral("删除收藏“%1”？此操作不能撤销。").arg(name), QMessageBox::Cancel, this);
        box->setObjectName("favoriteRemoveConfirm");
        box->setAttribute(Qt::WA_DeleteOnClose);
        auto* confirm = box->addButton(QStringLiteral("删除"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, [this, id] { data_->removeFavorite(id); });
        box->open();
    });
    connect(addEnd_, &QPushButton::clicked, this, [this] { if (end_) requestAddFavorite(*end_, QStringLiteral("终点")); });
    connect(addStart_, &QPushButton::clicked, this, [this] { if (start_) requestAddFavorite(*start_, QStringLiteral("起点")); });

    auto routeAgain = [this](QListWidgetItem* item) {
        if (!item) return;
        emit routeAgainRequested(item->data(kStartRole).toPointF(), item->data(kEndRole).toPointF(),
                                 item->data(kStartNameRole).toString(), item->data(kNameRole).toString());
    };
    connect(routeAgain_, &QPushButton::clicked, this, [this, routeAgain] { routeAgain(history_->currentItem()); });
    connect(history_, &QListWidget::itemActivated, this, routeAgain);
    connect(removeHistory_, &QPushButton::clicked, this, [this] {
        if (const qint64 id = selectedHistory(); id > 0) data_->removeHistory(id);
    });
    connect(clearHistory_, &QPushButton::clicked, this, [this] {
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("清空历史"),
                                    QStringLiteral("清空全部 %1 条路线历史？此操作不能撤销。").arg(history_->count()),
                                    QMessageBox::Cancel, this);
        box->setObjectName("historyClearConfirm");
        box->setAttribute(Qt::WA_DeleteOnClose);
        auto* confirm = box->addButton(QStringLiteral("清空"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, [this] { data_->clearHistory(); });
        box->open();
    });
    reload();
}

void UserPage::setCurrentEndpoints(std::optional<QPointF> start, std::optional<QPointF> end) {
    start_ = start;
    end_ = end;
    updateActions();
}

void UserPage::requestAddFavorite(QPointF geo, const QString& suggestedName) {
    if (!data_->available()) return;
    auto* dialog = new QInputDialog(this);
    dialog->setObjectName("favoriteAddDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("收藏地点"));
    dialog->setLabelText(QStringLiteral("名称（%1）").arg(UserDataService::formatPoint(geo)));
    dialog->setTextValue(suggestedName.trimmed().isEmpty() ? QStringLiteral("收藏地点 %1").arg(favorites_->count() + 1)
                                                           : suggestedName.trimmed());
    connect(dialog, &QInputDialog::textValueSelected, this, [this, geo](const QString& name) {
        if (!name.trimmed().isEmpty()) data_->addFavorite(name, geo);
    });
    dialog->open();
}

void UserPage::reload() {
    reloadFavorites();
    reloadHistory();
}

void UserPage::reloadFavorites() {
    const QString filter = filter_->text().trimmed();
    const qint64 keep = selectedFavorite();
    favorites_->clear();
    for (const auto& f : data_->favorites()) {
        const QString coord = UserDataService::formatPoint(QPointF(f.lon, f.lat));
        if (!filter.isEmpty() && !f.name.contains(filter, Qt::CaseInsensitive) && !f.address.contains(filter, Qt::CaseInsensitive))
            continue;
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(f.name, f.address.isEmpty() ? coord : f.address + QStringLiteral(" · ") + coord));
        item->setData(kIdRole, f.id);
        item->setData(kEndRole, QPointF(f.lon, f.lat));
        item->setData(kNameRole, f.name);
        item->setSizeHint(QSize(0, 64));
        favorites_->addItem(item);
        if (f.id == keep) favorites_->setCurrentItem(item);
    }
    favoritesEmpty_->setVisible(favorites_->count() == 0);
    favoritesEmpty_->setText(filter.isEmpty() ? QStringLiteral("还没有收藏。打开地图，右键任意位置选择“收藏此地点”。")
                                              : QStringLiteral("没有名称包含“%1”的收藏。").arg(filter));
    updateActions();
}

void UserPage::reloadHistory() {
    const QString filter = filter_->text().trimmed();
    const qint64 keep = selectedHistory();
    history_->clear();
    for (const auto& r : data_->routeHistory(data_->historyLimit())) {
        if (!filter.isEmpty() && !r.label.contains(filter, Qt::CaseInsensitive)) continue;
        QStringList meta{when(r.occurredAtMs), modeText(r.mode)};
        if (const auto d = distanceText(r.distanceM); !d.isEmpty()) meta.append(d);
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(r.label, meta.join(QStringLiteral(" · "))));
        item->setData(kIdRole, r.id);
        item->setData(kStartRole, r.start);
        item->setData(kEndRole, r.end);
        item->setData(kStartNameRole, r.startName);
        item->setData(kNameRole, r.endName);
        item->setSizeHint(QSize(0, 64));
        history_->addItem(item);
        if (r.id == keep) history_->setCurrentItem(item);
    }
    historyEmpty_->setVisible(history_->count() == 0);
    historyEmpty_->setText(filter.isEmpty() ? QStringLiteral("暂无历史。在地图上设置起终点并计算路线后会出现在这里。")
                                            : QStringLiteral("没有包含“%1”的历史路线。").arg(filter));
    updateActions();
}

void UserPage::updateActions() {
    const bool ok = data_->available();
    const bool fav = ok && favorites_->currentItem() && favorites_->currentItem()->isSelected();
    goFavorite_->setEnabled(fav);
    startFavorite_->setEnabled(fav);
    renameFavorite_->setEnabled(fav);
    removeFavorite_->setEnabled(fav);
    addEnd_->setEnabled(ok && end_.has_value());
    addStart_->setEnabled(ok && start_.has_value());
    addEnd_->setToolTip(end_ ? UserDataService::formatPoint(*end_) : QStringLiteral("先在地图上右键设置终点"));
    addStart_->setToolTip(start_ ? UserDataService::formatPoint(*start_) : QStringLiteral("先在地图上右键设置起点"));
    const bool his = ok && history_->currentItem() && history_->currentItem()->isSelected();
    routeAgain_->setEnabled(his);
    removeHistory_->setEnabled(his);
    clearHistory_->setEnabled(ok && history_->count() > 0);
}

qint64 UserPage::selectedFavorite() const {
    auto* item = favorites_ ? favorites_->currentItem() : nullptr;
    return item ? item->data(kIdRole).toLongLong() : 0;
}

qint64 UserPage::selectedHistory() const {
    auto* item = history_ ? history_->currentItem() : nullptr;
    return item ? item->data(kIdRole).toLongLong() : 0;
}

}  // namespace p1::app
