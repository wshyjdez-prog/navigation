#include "app/MainWindow.h"
#include "app/ImportFactory.h"
#include "app/ImportPage.h"
#include "app/NavigationWorkflow.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoicePage.h"
#include "app/voice/VoiceService.h"
#endif
#include "ui/common/Components.h"
#include "ui/common/Theme.h"
#include "ui/map/MapPage.h"
#include "ui/map/SimulatedDrive.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QScreen>
#include <QSpinBox>
#include <QStackedWidget>
#include <QThread>

namespace p1::app {
using namespace ui;
MainWindow::MainWindow(Theme& theme, QWidget* parent, const QString& importCacheDirectory) : QMainWindow(parent), theme_(theme) {
    setWindowTitle("P1 导航 · Linux");
    setObjectName("p1MainWindow");
    setMinimumSize(1024,720);
    const auto* screen = QGuiApplication::primaryScreen();
    resize(screen ? QSize(1440,900).boundedTo(screen->availableGeometry().size())
                  : QSize(1440,900));
    auto* canvas = new QWidget;
    canvas->setObjectName("canvas");
    setCentralWidget(canvas);
    shell_ = new QHBoxLayout(canvas);
    shell_->setContentsMargins(24,24,24,24); shell_->setSpacing(24);
    sidebar_ = new QFrame;
    sidebar_->setObjectName("sidebar"); sidebar_->setFixedWidth(192);
    auto* sidebarLayout = new QVBoxLayout(sidebar_);
    sidebarLayout->setContentsMargins(12,24,12,20); sidebarLayout->setSpacing(12);
    logo_ = label("P1 导航", "sectionTitle");
    logo_->setAlignment(Qt::AlignCenter);
    sidebarLayout->addWidget(logo_);
    navigation_ = new QVBoxLayout;
    navigation_->setSpacing(8);
    sidebarLayout->addLayout(navigation_);
    addNavigation("import","数据导入","upload",true);
    addNavigation("map","地图导航","map",true);
#ifdef P1_VOICE_AVAILABLE
    addNavigation("voice","语音助手","mic",true);
#else
    addNavigation("voice","语音助手","mic",false);
#endif
    addNavigation("algorithms","算法实验","code",false);
    addNavigation("offline","离线数据","folder",false);
    addNavigation("history","收藏历史","clock",false);
    sidebarLayout->addStretch();
    toolsLabel_ = label("公共工具", "caption");
    sidebarLayout->addWidget(toolsLabel_);
    addNavigation("components","组件预览","grid",true);
    // Move the remaining navigation buttons to the bottom without making another registry.
    sidebarLayout->addWidget(buttons_["components"]);
    addNavigation("settings","设置与帮助","settings",true);
    sidebarLayout->addWidget(buttons_["settings"]);
    sidebarFoot_ = label("LINUX DESKTOP\n本地 · 离线优先", "caption");
    sidebarFoot_->setAlignment(Qt::AlignCenter);
    sidebarLayout->addWidget(sidebarFoot_);
    shell_->addWidget(sidebar_);

    auto* workspace = new QWidget;
    auto* work = new QVBoxLayout(workspace);
    work->setContentsMargins(0,0,0,0); work->setSpacing(24);
    header_=new QWidget;header_->setObjectName("workspaceHeader");
    auto* header = new QHBoxLayout(header_);header->setContentsMargins(0,0,0,0);
    auto* headings = new QVBoxLayout;
    headings->setSpacing(8);
    title_ = label({},"pageTitle"); title_->setObjectName("pageTitle");
    description_ = label({},"secondary");
    headings->addWidget(title_); headings->addWidget(description_);
    header->addLayout(headings,1);
    auto* phase = badge("第 3 次作业");
    header->addWidget(phase,0,Qt::AlignTop);
    themeButton_ = button("深色主题");
    themeButton_->setObjectName("themeButton");
    themeButton_->setCheckable(true);
    themeButton_->setAccessibleName("切换浅色或深色主题");
    header->addWidget(themeButton_,0,Qt::AlignTop);
    connect(themeButton_, &QPushButton::clicked, &theme_, &Theme::setDark);
    work->addWidget(header_);
    pages_ = new QStackedWidget;
    pages_->setObjectName("pageStack");
    work->addWidget(pages_,1);
    status_=new QWidget;status_->setObjectName("workspaceStatus");
    auto* status = new QHBoxLayout(status_);status->setContentsMargins(0,0,0,0);
    status->addWidget(label("●  本地会话", "caption"));
    status->addStretch();
#ifdef P1_VOICE_AVAILABLE
    auto* serviceStatus = label("真实路网 / A* / FMM  ·  本地中文语音 TTS/ASR", "caption");
#else
    auto* serviceStatus = label("真实路网 / A* / FMM  ·  本次构建未包含语音模块", "caption");
#endif
    serviceStatus->setWordWrap(false);
    status->addWidget(serviceStatus);
    work->addWidget(status_);
    shell_->addWidget(workspace,1);

    registerPage(ImportFactory::pageId(),ImportFactory::pageTitle(),ImportFactory::pageDescription(),ImportFactory::createImportPage(theme,nullptr,importCacheDirectory));
    auto* workflow = new NavigationWorkflow(this);
    workflow->setObjectName("navigationWorkflow");
    connect(workflow,&NavigationWorkflow::mapPickRequested,this,[this]{setCurrentPage("map");});
    auto* map=createMapPage(theme,workflow,importCacheDirectory);
    registerPage("map","地图导航","拖动自动加载本地地图，右键设置起终点。",map);
    connect(map,SIGNAL(pageRequested(QString)),this,SLOT(openPage(QString)));
    connect(map,SIGNAL(toggleMapOnlyRequested()),this,SLOT(toggleMapOnly()));
#ifdef P1_VOICE_AVAILABLE
    // 1 号：LinuxVoiceAdapter。语音服务按需启动；4 号导航控制器就绪后经 bridge->attach() 接入引导与语音控制。
    auto* voice = new VoiceService(this);
    voice->setObjectName("voiceService");
    auto* voiceBridge = new VoiceNavigationBridge(voice, this);
    voiceBridge->setObjectName("voiceNavigationBridge");
    registerPage("voice","语音助手","本地离线中文播报与语音指令，回调经 FFI 返回导航核心。",createVoicePage(theme,voice,voiceBridge));
    // 语音服务已启用时播报规划结果（不因规划而强制加载语音模型）。
    connect(workflow,&NavigationWorkflow::completed,voiceBridge,[voice,voiceBridge](const QString& kind,bool ok){
        if(kind==QStringLiteral("A* 规划") && voice->running())
            voiceBridge->announce(ok?QStringLiteral("路线规划完成"):QStringLiteral("路线规划失败，请调整起终点"),false);
    });
    connect(voiceBridge,&VoiceNavigationBridge::zoomRequested,this,[this]{setCurrentPage("map");});
    // 地图页模拟导航的引导播报（转弯前后、限速、即将到达/到达、偏航重算）。
    if(auto* drive=map->findChild<ui::SimulatedDrive*>("simulatedDrive"))
        connect(drive,&ui::SimulatedDrive::announcement,voiceBridge,[voiceBridge](const QString& text,bool urgent){voiceBridge->announce(text,urgent);});
#endif
    registerPage("algorithms","算法实验","真实路网上的 A* 路径规划与 FMM/HMM 轨迹匹配。",createAlgorithmsPage(theme,workflow,importCacheDirectory));
    connect(qobject_cast<ImportPage*>(registry_["import"].widget), &ImportPage::importFinished, this,
        [this,workflow](const ImportResult& result) { if(result.ok) {
            // 武汉演示点只在其附近确有道路时使用；否则按道路实际分布取中心，
            // 不用文件头范围的中心（远处的航线/边界会把它拉到海上）。
            const bool wuhan=result.hasBounds && result.minLat<=30.593 && result.maxLat>=30.593 &&
                result.minLon<=114.305 && result.maxLon>=114.305;
            QVector<QPointF> candidates; if(wuhan) candidates.append(QPointF(114.305,30.593));
            workflow->loadNearRoads(result,candidates,1.0); setCurrentPage("map"); } });
    registerPage("components","组件预览","检查公共控件与交互状态。此页为独立演示，不导入业务数据。",makeGallery());
    registerPage("settings","设置与帮助","让工作台适合你。偏好仅在本次会话中保留。",makeSettings());
    connect(&theme_, &Theme::changed, this, &MainWindow::refreshNavigation);
    auto* help = new QShortcut(QKeySequence::HelpContents,this);
    connect(help,&QShortcut::activated,this,&MainWindow::showHelp);
    auto* importShortcut = new QShortcut(QKeySequence("Ctrl+1"),this);
    connect(importShortcut,&QShortcut::activated,this,[this]{setCurrentPage("import");});
    auto* settingsShortcut = new QShortcut(QKeySequence("Ctrl+,"),this);
    connect(settingsShortcut,&QShortcut::activated,this,[this]{setCurrentPage("settings");});
    auto* mapShortcut=new QShortcut(QKeySequence("Ctrl+M"),this);
    connect(mapShortcut,&QShortcut::activated,this,&MainWindow::toggleMapOnly);
    setCurrentPage("import");
    refreshNavigation();
}

QPushButton* MainWindow::addNavigation(const QString& id, const QString& text, const QString& icon, bool enabled) {
    auto* result = button(text);
    result->setObjectName("nav_" + id);
    result->setProperty("nav",true);
    result->setProperty("fullText",text);
    result->setProperty("iconName",icon);
    result->setAccessibleName(text);
    result->setIconSize(QSize(20,20));
    result->setCheckable(true); result->setEnabled(enabled);
    result->setToolTip(enabled ? text : text + "：后续作业接入");
    connect(result,&QPushButton::clicked,this,[this,id]{setCurrentPage(id);});
    buttons_.insert(id,result); navigation_->addWidget(result);
    return result;
}

bool MainWindow::registerPage(const QString& id, const QString& title, const QString& description, QWidget* page) {
    if (QThread::currentThread() != thread() || !page || !buttons_.contains(id)) return false;
    // Reject reparenting cycles and sharing a page between two navigation entries.
    // A failed registration must not remove the old page or take caller ownership.
    if (page->thread() != thread() || page == pages_ || page->isAncestorOf(pages_)) return false;
    for (auto it = registry_.cbegin(); it != registry_.cend(); ++it) {
        if (it.key() != id && (it->widget == page || it->widget->isAncestorOf(page))) return false;
    }
    if (registry_.contains(id)) {
        auto* previous = registry_[id].widget;
        if (previous != page) {
            // A child of the page being replaced would otherwise die with its parent.
            if (previous->isAncestorOf(page)) return false;
            pages_->removeWidget(previous);
            previous->deleteLater();
        }
    }
    if (pages_->indexOf(page) < 0) pages_->addWidget(page);
    registry_.insert(id,Page{title,description,page});
    buttons_[id]->setEnabled(true);
    buttons_[id]->setToolTip(title);
    if (currentId_ == id) setCurrentPage(id);
    return true;
}

bool MainWindow::setCurrentPage(const QString& id) {
    const auto found = registry_.constFind(id);
    if (found == registry_.cend()) return false;
    currentId_ = id;
    pages_->setCurrentWidget(found->widget);
    title_->setText(found->title); description_->setText(found->description);
    for (auto it=buttons_.begin();it!=buttons_.end();++it) it.value()->setChecked(it.key()==id);
    applyMapLayout();
    return true;
}

void MainWindow::toggleMapOnly() {
    if(currentId_!="map") return;
    mapOnly_=!mapOnly_;applyMapLayout();
}
void MainWindow::applyMapLayout() {
    const bool onlyMap=currentId_=="map"&&mapOnly_;
    setProperty("mapOnly",onlyMap);
    sidebar_->setVisible(!onlyMap);header_->setVisible(!onlyMap);status_->setVisible(!onlyMap);
    const int margin=onlyMap?0:(compact_?16:24);
    shell_->setContentsMargins(margin,margin,margin,margin);shell_->setSpacing(margin);
}

void MainWindow::refreshNavigation() {
    for (auto* b : buttons_) {
        b->setIcon(theme_.icon(b->property("iconName").toString()));
        b->setText(compact_ ? QString() : b->property("fullText").toString());
    }
    logo_->setText(compact_ ? "P1" : "P1 导航");
    toolsLabel_->setVisible(!compact_);
    sidebarFoot_->setVisible(!compact_);
    themeButton_->setChecked(theme_.isDark());
    themeButton_->setText(theme_.isDark() ? "浅色主题" : "深色主题");
    themeButton_->setIcon(theme_.icon("sun"));
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    compact_ = width() < 1280;
    sidebar_->setFixedWidth(compact_ ? 72 : 192);
    applyMapLayout();
    refreshNavigation();
}

QWidget* MainWindow::makeGallery() {
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(6,0,6,12); layout->setSpacing(24);
    auto* notice = badge("i  组件演示 · 所有数值由你手动调整");
    layout->addWidget(notice);
    auto* card = new Card(theme_);
    card->body()->addWidget(label("表单与进度", "sectionTitle"));
    auto* form = new QFormLayout;
    form->setSpacing(16);
    auto* name = new QLineEdit;
    name->setObjectName("demoName"); name->setPlaceholderText("例如：校园周边数据");
    name->setAccessibleName("演示数据集名称");
    form->addRow("数据集名称",name);
    auto* progressValue = new QSpinBox;
    progressValue->setObjectName("demoProgressValue");
    progressValue->setButtonSymbols(QAbstractSpinBox::NoButtons);
    progressValue->setRange(0,100); progressValue->setSuffix(" %"); progressValue->setValue(40);
    progressValue->setAccessibleName("手动设置演示进度");
    form->addRow("演示进度",progressValue);
    card->body()->addLayout(form);
    auto* progressText = label("演示进度：40%", "secondary");
    auto* progress = new QProgressBar;
    progress->setObjectName("demoProgress"); progress->setValue(40); progress->setTextVisible(false);
    progress->setAccessibleName("组件演示进度条");
    card->body()->addWidget(progressText); card->body()->addWidget(progress);
    auto* unknown = new QCheckBox("总量未知：展示不定进度");
    unknown->setObjectName("demoIndeterminate");
    card->body()->addWidget(unknown);
    connect(progressValue,&QSpinBox::valueChanged,card,[progress,progressText](int value) {
        progress->setValue(value); progressText->setText(QString("演示进度：%1%").arg(value));
    });
    connect(unknown,&QCheckBox::toggled,card,[progress,progressValue,progressText](bool checked) {
        progressValue->setEnabled(!checked);
        progress->setRange(0,checked ? 0 : 100);
        if (!checked) progress->setValue(progressValue->value());
        progressText->setText(checked ? "演示：总量未知，等待任务返回进度" : QString("演示进度：%1%").arg(progressValue->value()));
    });
    auto* actions = new QHBoxLayout;
    auto* dialogButton = button("打开演示对话框",true);
    dialogButton->setObjectName("demoDialogButton");
    connect(dialogButton,&QPushButton::clicked,this,[this] {
        auto* dialog = new QDialog(this);
        dialog->setObjectName("demoDialog");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle("组件演示"); dialog->setMinimumWidth(480);
        auto* body = new QVBoxLayout(dialog);
        body->setContentsMargins(24,24,24,24); body->setSpacing(24);
        body->addWidget(label("准备好开始了吗？","sectionTitle"));
        body->addWidget(label("此对话框演示确认、取消和键盘焦点。确认后只关闭窗口，不会修改数据。","secondary"));
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(16);
        auto* cancel = button("取消");
        auto* confirm = button("确认",true);
        buttons->addStretch();
        buttons->addWidget(cancel);
        buttons->addWidget(confirm);
        connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
        connect(confirm,&QPushButton::clicked,dialog,&QDialog::accept);
        body->addLayout(buttons);
        dialog->setWindowModality(Qt::WindowModal);
        dialog->open(); cancel->setFocus();
    });
    actions->addWidget(dialogButton);
    auto* disabled = button("不可用操作"); disabled->setEnabled(false);
    disabled->setToolTip("此按钮用于展示禁用状态");
    actions->addWidget(disabled); actions->addStretch();
    card->body()->addLayout(actions);
    layout->addWidget(card);
    auto* listCard = new Card(theme_);
    listCard->body()->addWidget(label("列表与状态", "sectionTitle"));
    auto* stateRow = new QHBoxLayout;
    stateRow->addWidget(badge("✓  可用","success"));
    stateRow->addWidget(badge("!  等待接入","warning"));
    stateRow->addStretch(); listCard->body()->addLayout(stateRow);
    auto* list = new QListWidget;
    list->setObjectName("demoList"); list->setAccessibleName("公共组件演示列表");
    list->addItems({"卡片  /  统一容器、圆角与阴影", "表单  /  标签、输入与键盘焦点", "进度  /  确定进度与不定进度"});
    list->setCurrentRow(0); list->setMinimumHeight(180);
    listCard->body()->addWidget(list); layout->addWidget(listCard);
    layout->addStretch();
    return scrollable(content);
}

QWidget* MainWindow::makeSettings() {
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(6,0,6,12); layout->setSpacing(24);
    auto* appearance = new Card(theme_);
    appearance->body()->addWidget(label("外观", "sectionTitle"));
    appearance->body()->addWidget(label("使用淡紫色工作台，或切换至适合低光环境的深色主题。", "secondary"));
    auto* form = new QFormLayout;
    auto* mode = new QComboBox;
    mode->setObjectName("themeCombo"); mode->setAccessibleName("界面主题");
    mode->addItems({"浅色","深色"});
    form->addRow("界面主题",mode);
    appearance->body()->addLayout(form);
    appearance->body()->addWidget(badge("i  仅本次会话 · 本地偏好存储待接入"));
    connect(mode,&QComboBox::currentIndexChanged,this,[this](int index){ theme_.setDark(index==1); });
    connect(&theme_,&Theme::changed,mode,[this,mode]{
        const QSignalBlocker block(mode); mode->setCurrentIndex(theme_.isDark()?1:0);
    });
    layout->addWidget(appearance);
    auto* help = new Card(theme_);
    help->body()->addWidget(label("从这里开始", "sectionTitle"));
    help->body()->addWidget(label("Ctrl+1  返回数据导入\nCtrl+,  打开设置\nTab / Shift+Tab  移动焦点\nF1  查看帮助\nEsc  关闭对话框", "secondary"));
    auto* helpButton = button("关于当前版本");
    connect(helpButton,&QPushButton::clicked,this,&MainWindow::showHelp);
    help->body()->addWidget(helpButton);
    layout->addWidget(help); layout->addStretch();
    return scrollable(content);
}

void MainWindow::showHelp() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("关于 P1 导航"); dialog->setMinimumWidth(480);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24,24,24,24); layout->setSpacing(24);
    layout->addWidget(label("P1 导航 · 0.2.0", "sectionTitle"));
    layout->addWidget(label("导入 OSMX、PBF、OSM XML 或 gzip/bzip2 压缩的 OSM 数据，然后在地图页加载工作区域。拖动平移、滚轮缩放；在路线页选起终点并计算 A*。\n\n轨迹 CSV 首行为 latitude,longitude，使用 WGS84 度，支持 2–256 点。也可先导出路线为合成测试轨迹，再运行真实 FMM/HMM。性能面板显示耗时、应用进程内存和线程状态。\n\n路线限当前已加载的通用路网，可包含步行/骑行道路；不是汽车专用路径，不含转向限制和实时路况。定位导航、语音属于后续作业。", "secondary"));
    auto* close = button("知道了",true);
    connect(close,&QPushButton::clicked,dialog,&QDialog::accept);
    layout->addWidget(close); dialog->open(); close->setFocus();
}
}
