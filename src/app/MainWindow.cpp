#include "app/MainWindow.h"
#include "app/ImportFactory.h"
#include "app/ImportPage.h"
#include "app/NavigationWorkflow.h"
#include "app/user/OfflinePage.h"
#include "app/user/UserDataService.h"
#include "app/user/UserPage.h"
#include "contracts/ImportedDataset.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/DriveNavigationController.h"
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
#include <QElapsedTimer>
#include <utility>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QLine>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QScreen>
#include <QSpinBox>
#include <QStackedWidget>
#include <QThread>
#include <QTimer>
#include <QtConcurrent/QtConcurrent>

namespace p1::app {
using namespace ui;
MainWindow::MainWindow(Theme& theme, QWidget* parent, const QString& importCacheDirectory, UserDataService* userData)
    : QMainWindow(parent), theme_(theme), userData_(userData ? userData : new UserDataService({}, this)) {
    // 构造分段计时（--startup-report 输出 windowTrace，用于定位启动耗时；开销为几次时钟读取）。
    QElapsedTimer clock; clock.start(); double last=0;
    auto trace=[this,&clock,&last](const char* phase){const double now=clock.nsecsElapsed()/1e6;constructionTrace_.append({QString::fromLatin1(phase),now-last});last=now;};
    // 偏好在建页面前应用，避免先按默认主题绘制再切换（main.cpp 已在建窗前应用时这里是空操作）。
    theme_.setDark(userData_->boolPreference(UserDataService::kScopeApp, UserDataService::kThemeDark, theme_.isDark()));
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
    addNavigation("history","收藏历史","clock",false);
    addNavigation("offline","离线数据","folder",false);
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
    auto* phase = badge("第 4 次作业 · 完整版");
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
    status->addWidget(label(userData_->available() ? "●  本地数据已连接" : "●  本地数据不可用（仅本次会话）", "caption"));
    notice_ = label({}, "caption");
    notice_->setObjectName("workspaceNotice");
    notice_->setWordWrap(false);
    status->addSpacing(24);
    status->addWidget(notice_);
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

    trace("shell");
    registerPage(ImportFactory::pageId(),ImportFactory::pageTitle(),ImportFactory::pageDescription(),ImportFactory::createImportPage(theme,nullptr,importCacheDirectory));
    trace("importPage");
    auto* workflow = new NavigationWorkflow(this);
    workflow->setObjectName("navigationWorkflow");
    workflow_ = workflow;
    // 默认路线模式（偏好，地图菜单改动后随时保存）；在地图页创建前设置，菜单勾选与之一致。
    workflow->setRouteMode(userData_->preference(UserDataService::kScopeNavigation, UserDataService::kRouteMode)
                               == QLatin1String("driving") ? RouteMode::Driving : RouteMode::General);
    connect(workflow,&NavigationWorkflow::mapPickRequested,this,[this]{setCurrentPage("map");});
    trace("workflow");
    auto* map=createMapPage(theme,workflow,importCacheDirectory);
    registerPage("map","地图导航","拖动自动加载本地地图，右键设置起终点。",map);
    connect(map,SIGNAL(pageRequested(QString)),this,SLOT(openPage(QString)));
    trace("mapPage");
    connect(map,SIGNAL(toggleMapOnlyRequested()),this,SLOT(toggleMapOnly()));
    map_ = map;
    connect(map,SIGNAL(framePublished()),this,SIGNAL(mapFramePublished()));
    wireUserSystem(map);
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
    // 地图页模拟导航的引导播报（转弯前后、限速、即将到达/到达、偏航重算）。
    if(auto* drive=map->findChild<ui::SimulatedDrive*>("simulatedDrive")) {
        connect(drive,&ui::SimulatedDrive::announcement,voiceBridge,[voiceBridge](const QString& text,bool urgent){voiceBridge->announce(text,urgent);});
        // 第 4 次作业：语音控制作用于地图页正在进行的导航（暂停/继续/停止/还有多远）。
        auto* controller=new DriveNavigationController(drive,this);
        controller->setObjectName("driveNavigationController");
        voiceBridge->attach(controller);
    }
    // 需要业务数据的指令：开始导航、重新规划、导航到收藏地点、缩放。
    auto mapCall=[map](const char* method){bool ok=false;QMetaObject::invokeMethod(map,method,Q_RETURN_ARG(bool,ok));return ok;};
    connect(voiceBridge,&VoiceNavigationBridge::startNavigationRequested,this,[this,voiceBridge,mapCall]{
        setCurrentPage("map");
        if(!mapCall("navigateNow")) voiceBridge->announce(QStringLiteral("请先在地图上设置起点和终点"),true);
    });
    connect(voiceBridge,&VoiceNavigationBridge::rerouteRequested,this,[this,voiceBridge,mapCall]{
        setCurrentPage("map");
        lastRecorded_.reset();
        if(mapCall("rerouteNow")) voiceBridge->announce(QStringLiteral("正在重新规划路线"),false);
        else voiceBridge->announce(QStringLiteral("当前没有可以重新规划的路线"),true);
    });
    // 导航到 X：收藏优先，其次最近的同名兴趣点或该类地点；地点、起终点与地图操作类指令见 MainWindowVoice.cpp。
    voiceBridge_=voiceBridge;
    connect(voiceBridge,&VoiceNavigationBridge::navigateToRequested,this,[this](const QString& name){
        VoiceCommand c;c.kind=VoiceCommandKind::NavigateTo;c.argument=name;handleVoiceAppCommand(c);});
    connect(voiceBridge,&VoiceNavigationBridge::applicationCommandRequested,this,&MainWindow::handleVoiceAppCommand);
    connect(map,SIGNAL(myLocationFound(QPointF,bool,bool)),this,SLOT(voiceLocationFound(QPointF,bool,bool)));
    connect(map,SIGNAL(myLocationFailed(QString)),this,SLOT(voiceLocationFailed(QString)));
    // 地图页语音按钮：点一下开始聆听，再点结束；首次使用征得麦克风同意（与语音助手页共用）。
    // 识别结果经 VoiceService::listenResult → 桥接解析指令，与语音助手页走同一路径。
    QMetaObject::invokeMethod(map,"setVoiceControlAvailable",Q_ARG(bool,true),Q_ARG(QString,QString()));
    auto mapVoiceStatus=[map](const QString& text){QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,text));};
    connect(map,SIGNAL(voiceControlRequested()),this,SLOT(toggleMapVoiceControl()));
    connect(voice,&VoiceService::listeningChanged,map,[map](bool on){QMetaObject::invokeMethod(map,"setVoiceListening",Q_ARG(bool,on));});
    connect(voice,&VoiceService::listenStarted,map,[mapVoiceStatus]{mapVoiceStatus(QStringLiteral("正在聆听…请说出指令，如“开始导航”“导航到公司”"));});
    connect(voice,&VoiceService::listenPartial,map,[mapVoiceStatus](std::uint64_t,const QString& t){mapVoiceStatus(QStringLiteral("听到：%1 …").arg(t));});
    connect(voiceBridge,&VoiceNavigationBridge::commandRecognized,map,[mapVoiceStatus](const VoiceCommand& c){
        QString name=voiceCommandName(c.kind);
        if(!c.argument.isEmpty()) name+=QStringLiteral("：")+c.argument;
        mapVoiceStatus(c.kind==VoiceCommandKind::None?QStringLiteral("没有听懂“%1”，可以说“开始导航”“导航到公司”“放大”").arg(c.heard)
                                                     :QStringLiteral("语音指令：%1（“%2”）").arg(name,c.heard));
    });
    // 只显示由地图按钮发起的那次 listen 的错误（无语音、超时、麦克风不可用等），播报错误不在此提示。
    connect(voice,&VoiceService::errorOccurred,map,[this,mapVoiceStatus](std::uint64_t id,int,const QString& message){
        if(id!=0&&id==mapListenId_) mapVoiceStatus(QStringLiteral("语音输入：")+message);});
    connect(voiceBridge,&VoiceNavigationBridge::zoomRequested,this,[this,map](bool in){
        setCurrentPage("map");QMetaObject::invokeMethod(map,in?"zoomIn":"zoomOut");});
    // 语音“打开/关闭语音播报”与地图页“播报”按钮、偏好三者一致。
    auto* navVoice=map->findChild<QPushButton*>("navigationVoice");
    const bool guidance=userData_->boolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,true);
    voiceBridge->setGuidanceEnabled(guidance);
    if(navVoice) navVoice->setChecked(guidance);
    connect(voiceBridge,&VoiceNavigationBridge::commandRecognized,this,[this,navVoice](const VoiceCommand& c){
        if(c.kind!=VoiceCommandKind::VoiceGuidanceOn&&c.kind!=VoiceCommandKind::VoiceGuidanceOff) return;
        const bool on=c.kind==VoiceCommandKind::VoiceGuidanceOn;
        if(navVoice) {const QSignalBlocker block(navVoice);navVoice->setChecked(on);navVoice->setText(on?QStringLiteral("播报：开"):QStringLiteral("播报：关"));}
        if(auto* drive=findChild<ui::SimulatedDrive*>("simulatedDrive")) drive->setVoiceEnabled(on);
        userData_->setBoolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,on);
    });
    if(navVoice) connect(navVoice,&QPushButton::toggled,this,[this,voiceBridge](bool on){
        voiceBridge->setGuidanceEnabled(on);
        userData_->setBoolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,on);
    });
#endif
    trace("voice");
    // 启动优化（第 4 次作业）：算法页构造约 13 ms 且会在后台扫描全部导入缓存，改为首次打开时创建。
    registerLazyPage("algorithms","算法实验","真实路网上的 A* 路径规划与 FMM/HMM 轨迹匹配。",
                     [this,workflow,importCacheDirectory]{return createAlgorithmsPage(theme_,workflow,importCacheDirectory);});
    trace("algorithmsLazy");
    connect(qobject_cast<ImportPage*>(registry_["import"].widget), &ImportPage::importFinished, this,
        [this,workflow](const ImportResult& result) { if(result.ok) {
            // 武汉演示点只在其附近确有道路时使用；否则按道路实际分布取中心，
            // 不用文件头范围的中心（远处的航线/边界会把它拉到海上）。
            const bool wuhan=result.hasBounds && result.minLat<=30.593 && result.maxLat>=30.593 &&
                result.minLon<=114.305 && result.maxLon>=114.305;
            QVector<QPointF> candidates; if(wuhan) candidates.append(QPointF(114.305,30.593));
            workflow->loadNearRoads(result,candidates,1.0); setCurrentPage("map"); } });
    userPage_ = new UserPage(theme,userData_);
    registerPage("history","收藏历史","收藏地点与最近路线，保存在本机 SQLite，重启后仍在。",userPage_);
    connect(userPage_,&UserPage::navigateToRequested,this,[this](QPointF geo,const QString& name){navigateTo(geo,name);});
    connect(userPage_,&UserPage::setStartRequested,this,[this](QPointF geo,const QString& name){
        workflow_->setEndpoint(true,geo);startName_=std::make_pair(geo,name);setCurrentPage("map");
        notify(QStringLiteral("起点：%1").arg(name));});
    connect(userPage_,&UserPage::routeAgainRequested,this,[this](QPointF start,QPointF end,const QString& startName,const QString& endName){
        navigateTo(end,endName,start,startName);});
    connect(map,SIGNAL(favoriteRequested(QPointF,QString)),userPage_,SLOT(requestAddFavorite(QPointF,QString)));
    trace("userPage");
    registerPage("offline","离线数据","离线地图包：随应用分发、安装、校验，以及从本地仓库增量下载更新。",
                 new OfflinePage(theme,userData_->available()?userData_->adapter():nullptr));
    trace("offlinePage");
    registerLazyPage("components","组件预览","检查公共控件与交互状态。此页为独立演示，不导入业务数据。",[this]{return makeGallery();});
    registerPage("settings","设置与帮助",userData_->available()?"让工作台适合你。偏好保存在本机，重启后保留。":"让工作台适合你。本地数据不可用，偏好仅在本次会话中保留。",makeSettings());
    trace("galleryAndSettings");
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
    trace("finish");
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
    lazy_.remove(id);  // 外部注册取代尚未创建的延迟页面
    buttons_[id]->setEnabled(true);
    buttons_[id]->setToolTip(title);
    if (currentId_ == id) setCurrentPage(id);
    return true;
}

bool MainWindow::registerLazyPage(const QString& id, const QString& title, const QString& description,
                                  std::function<QWidget*()> factory) {
    if (QThread::currentThread() != thread() || !factory || !buttons_.contains(id) || registry_.contains(id)) return false;
    lazy_.insert(id, LazyPage{title, description, std::move(factory)});
    buttons_[id]->setEnabled(true);
    buttons_[id]->setToolTip(title);
    return true;
}

bool MainWindow::setCurrentPage(const QString& id) {
    if (!registry_.contains(id) && lazy_.contains(id)) {
        const LazyPage lazy = lazy_.take(id);
        if (!registerPage(id, lazy.title, lazy.description, lazy.factory())) return false;
    }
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

void MainWindow::notify(const QString& message) {
    if(!notice_) return;
    notice_->setText(message);
    QTimer::singleShot(8000,notice_,[n=QPointer<QLabel>(notice_),message]{if(n&&n->text()==message)n->clear();});
}

void MainWindow::wireUserSystem(QWidget* map) {
    // 端点变化：同步“收藏当前起终点”按钮；改到别处的端点名称失效；路线模式变化即保存。
    connect(workflow_,&NavigationWorkflow::changed,this,[this]{
        if(userPage_) userPage_->setCurrentEndpoints(workflow_->startPoint(),workflow_->endPoint());
        auto stale=[](const std::optional<std::pair<QPointF,QString>>& named,const std::optional<QPointF>& now){
            return named&&(!now||QLineF(named->first,*now).length()>1e-7);};
        if(stale(startName_,workflow_->startPoint())) startName_.reset();
        if(stale(endName_,workflow_->endPoint())) endName_.reset();
        userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kRouteMode,
            workflow_->routeMode()==RouteMode::Driving?QStringLiteral("driving"):QStringLiteral("general"));
        // 记住最近使用的标准 OSM 地图（启动恢复用），只在数据集切换时写一次。
        if(workflow_->datasetRevision()!=lastSavedDataset_&&workflow_->activeDataset()&&workflow_->state().network) {
            lastSavedDataset_=workflow_->datasetRevision();
            const auto& d=*workflow_->activeDataset();
            if(d.cachePath.endsWith(QLatin1String(".sqlite"))) {
                userData_->setPreference(UserDataService::kScopeApp,UserDataService::kLastDataset,d.cachePath);
                const auto& a=workflow_->state().loadedArea;
                userData_->setPreference(UserDataService::kScopeApp,"startup.lastCenter",
                    QStringLiteral("%1,%2").arg((a.minLon+a.maxLon)/2,0,'f',6).arg((a.minLat+a.maxLat)/2,0,'f',6));
            }
        }
    });
    connect(workflow_,&NavigationWorkflow::completed,this,[this](const QString& kind,bool ok){
        if(kind==QStringLiteral("A* 规划")&&ok) recordRouteHistory();
    });
    Q_UNUSED(map);
}

void MainWindow::recordRouteHistory() {
    const auto start=workflow_->startPoint(),end=workflow_->endPoint();
    if(!start||!end||!userData_->available()) return;
    // 同一对起终点重复规划（模式切换、地图按钮再点一次）只记一次。
    if(lastRecorded_&&QLineF(lastRecorded_->first,*start).length()<1e-7&&QLineF(lastRecorded_->second,*end).length()<1e-7) return;
    lastRecorded_=std::make_pair(*start,*end);
    RouteHistoryRecord r;
    r.start=*start;r.end=*end;
    r.distanceM=workflow_->lastResult().distanceM;
    r.mode=workflow_->routeMode()==RouteMode::Driving?QStringLiteral("driving"):QStringLiteral("general");
    auto nameFor=[this](const std::optional<std::pair<QPointF,QString>>& named,QPointF geo){
        if(named&&!named->second.isEmpty()) return named->second;
        const auto f=userData_->favoriteNear(geo);return f?f->name:QString();};
    r.startName=nameFor(startName_,*start);r.endName=nameFor(endName_,*end);
    userData_->addRouteHistory(r);
}

bool MainWindow::navigateTo(QPointF destination,const QString& name,std::optional<QPointF> start,const QString& startName) {
    if(start) {workflow_->setEndpoint(true,*start);startName_=std::make_pair(*start,startName);}
    workflow_->setEndpoint(false,destination);endName_=std::make_pair(destination,name);
    setCurrentPage("map");
    bool hasMap=false;QMetaObject::invokeMethod(map_,"hasMap",Q_RETURN_ARG(bool,hasMap));
    if(!hasMap) {notify(QStringLiteral("请先在“数据导入”或地图菜单中加载地图，再导航到 %1").arg(name));return false;}
    if(!workflow_->startPoint()) {notify(QStringLiteral("终点：%1。请在地图上右键设置起点").arg(name));return false;}
    bool ok=false;QMetaObject::invokeMethod(map_,"navigateNow",Q_RETURN_ARG(bool,ok));
    if(ok) notify(QStringLiteral("正在规划到 %1 的路线").arg(name));
    return ok;
}

void MainWindow::voiceLocationFound(QPointF geo,bool startSet,bool approximate) {
#ifdef P1_VOICE_AVAILABLE
    if(!std::exchange(voiceLocatePending_,false)) return;
    if(!startSet) {voiceReply(QStringLiteral("已定位到你的位置；导航中不修改起点"));return;}
    startName_=std::make_pair(geo,QStringLiteral("我的位置"));
    QString text=QStringLiteral("已将你的位置设为起点");
    if(approximate) text+=QStringLiteral("，系统定位不可用，使用的是城市级网络定位，误差可能有几公里");
    bool planned=false;
    if(workflow_->endPoint()) QMetaObject::invokeMethod(map_,"planNow",Q_RETURN_ARG(bool,planned));
    voiceReply(planned?text+QStringLiteral("，正在规划路线"):text);
#else
    Q_UNUSED(geo);Q_UNUSED(startSet);Q_UNUSED(approximate);
#endif
}

void MainWindow::voiceLocationFailed(const QString& reason) {
#ifdef P1_VOICE_AVAILABLE
    if(std::exchange(voiceLocatePending_,false)) voiceReply(QStringLiteral("定位失败：")+reason,true);
#else
    Q_UNUSED(reason);
#endif
}

void MainWindow::toggleMapVoiceControl() {
#ifdef P1_VOICE_AVAILABLE
    auto* voice=findChild<VoiceService*>("voiceService");
    auto* map=registry_.contains("map")?registry_.value("map").widget:nullptr;
    if(!voice||!map) return;
    if(voice->listening()) {voice->stopListening();return;}
    if(!confirmMicrophoneUse(this,voice)) {
        QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,QStringLiteral("未允许使用麦克风，语音控制未开始")));
        return;
    }
    if(!voice->running()) voice->start(voice->options());
    mapListenId_=voice->listen(8000);
    if(mapListenId_==0)
        QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,QStringLiteral("语音服务未就绪，请稍后再试或在“语音助手”页检查麦克风")));
#endif
}

bool MainWindow::restoreLastMap() {
    if(restoring_||!userData_->boolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,true)) return false;
    const QString path=userData_->preference(UserDataService::kScopeApp,UserDataService::kLastDataset);
    if(path.isEmpty()||!QFileInfo::exists(path)) return false;
    QPointF center;bool haveCenter=false;
    const auto parts=userData_->preference(UserDataService::kScopeApp,"startup.lastCenter").split(',');
    if(parts.size()==2) {bool a=false,b=false;center=QPointF(parts[0].toDouble(&a),parts[1].toDouble(&b));haveCenter=a&&b;}
    restoring_=true;
    notify(QStringLiteral("正在恢复上次地图…"));
    auto* watcher=new QFutureWatcher<std::optional<ImportResult>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,center,haveCenter]{
        const auto entry=watcher->result();watcher->deleteLater();restoring_=false;
        if(!entry) {notify(QStringLiteral("上次地图无法打开，请重新选择"));emit restoreFinished(false,QStringLiteral("summary failed"));return;}
        QVector<QPointF> candidates;if(haveCenter) candidates.append(center);
        workflow_->loadNearRoads(*entry,candidates,1.0);
        setCurrentPage("map");
        notify(QStringLiteral("已恢复上次地图：%1").arg(entry->fileName));
        emit restoreFinished(true,entry->fileName);
    });
    watcher->setFuture(QtConcurrent::run([path]()->std::optional<ImportResult>{
        try {return data::ImportedDataset(path).summary();} catch(const std::exception&) {return std::nullopt;}
    }));
    return true;
}

QWidget* MainWindow::makeSettings() {
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(6,0,6,12); layout->setSpacing(24);
    const bool persistent = userData_->available();
    auto* appearance = new Card(theme_);
    appearance->body()->addWidget(label("外观与启动", "sectionTitle"));
    appearance->body()->addWidget(label("使用淡紫色工作台，或切换至适合低光环境的深色主题。", "secondary"));
    auto* form = new QFormLayout;
    form->setSpacing(16);
    auto* mode = new QComboBox;
    mode->setObjectName("themeCombo"); mode->setAccessibleName("界面主题");
    mode->addItems({"浅色","深色"});
    mode->setCurrentIndex(theme_.isDark()?1:0);
    form->addRow("界面主题",mode);
    auto* restore = new QCheckBox("启动时恢复上次使用的地图与区域");
    restore->setObjectName("restoreMapCheck");
    restore->setChecked(userData_->boolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,true));
    form->addRow("启动",restore);
    appearance->body()->addLayout(form);
    appearance->body()->addWidget(persistent ? badge("✓  偏好保存在本机 SQLite，重启后保留","success")
                                             : badge("!  本地数据不可用：偏好仅在本次会话中保留","warning"));
    connect(mode,&QComboBox::currentIndexChanged,this,[this](int index){ theme_.setDark(index==1); });
    connect(&theme_,&Theme::changed,mode,[this,mode]{
        const QSignalBlocker block(mode); mode->setCurrentIndex(theme_.isDark()?1:0);
        userData_->setBoolPreference(UserDataService::kScopeApp,UserDataService::kThemeDark,theme_.isDark());
    });
    connect(restore,&QCheckBox::toggled,this,[this](bool on){
        userData_->setBoolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,on);});
    layout->addWidget(appearance);

    auto* navigation = new Card(theme_);
    navigation->body()->addWidget(label("导航偏好", "sectionTitle"));
    auto* navForm = new QFormLayout;
    navForm->setSpacing(16);
    auto* routeMode = new QComboBox;
    routeMode->setObjectName("routeModeCombo"); routeMode->setAccessibleName("默认路线模式");
    routeMode->addItems({"一般模式（所有道路）","行车模式（仅机动车道）"});
    routeMode->setCurrentIndex(workflow_&&workflow_->routeMode()==RouteMode::Driving?1:0);
    navForm->addRow("路线模式",routeMode);
    auto* guidance = new QCheckBox("导航时语音播报转向与提示");
    guidance->setObjectName("voiceGuidanceCheck");
    guidance->setChecked(userData_->boolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,true));
    navForm->addRow("语音引导",guidance);
    auto* keep = new QComboBox;
    keep->setObjectName("historyLimitCombo"); keep->setAccessibleName("历史记录保留条数");
    for(int n:{50,200,1000,0}) keep->addItem(n?QStringLiteral("最近 %1 条").arg(n):QStringLiteral("不限制"),n);
    keep->setCurrentIndex(std::max(0,keep->findData(userData_->historyLimit())));
    navForm->addRow("历史记录",keep);
    navigation->body()->addLayout(navForm);
    if(persistent) {
        auto* where=label(QStringLiteral("数据位置：%1").arg(userData_->databasePath()),"caption");
        where->setObjectName("userDatabasePath");where->setTextInteractionFlags(Qt::TextSelectableByMouse);
        navigation->body()->addWidget(where);
    }
    connect(routeMode,&QComboBox::currentIndexChanged,this,[this](int index){
        if(workflow_) workflow_->setRouteMode(index==1?RouteMode::Driving:RouteMode::General);
        userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kRouteMode,index==1?QStringLiteral("driving"):QStringLiteral("general"));
    });
    connect(userData_,&UserDataService::preferenceChanged,routeMode,[routeMode](const QString& scope,const QString& key,const QString& value){
        if(scope!=QLatin1String(UserDataService::kScopeNavigation)||key!=QLatin1String(UserDataService::kRouteMode)) return;
        const QSignalBlocker block(routeMode);routeMode->setCurrentIndex(value==QLatin1String("driving")?1:0);
    });
    connect(guidance,&QCheckBox::toggled,this,[this](bool on){
        // 与地图页“播报”按钮同步（按钮的 toggled 会更新语音桥接并保存偏好）。
        if(auto* navVoice=map_?map_->findChild<QPushButton*>("navigationVoice"):nullptr) navVoice->setChecked(on);
        else userData_->setBoolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,on);
    });
    connect(userData_,&UserDataService::preferenceChanged,guidance,[guidance](const QString& scope,const QString& key,const QString& value){
        if(scope!=QLatin1String(UserDataService::kScopeNavigation)||key!=QLatin1String(UserDataService::kVoiceGuidance)) return;
        const QSignalBlocker block(guidance);guidance->setChecked(value==QLatin1String("1"));
    });
    connect(keep,&QComboBox::currentIndexChanged,this,[this,keep](int){userData_->setHistoryLimit(keep->currentData().toInt());});
    layout->addWidget(navigation);

    auto* help = new Card(theme_);
    help->body()->addWidget(label("从这里开始", "sectionTitle"));
    help->body()->addWidget(label("Ctrl+1  返回数据导入\nCtrl+M  地图仅显示/恢复工作台\nCtrl+,  打开设置\nTab / Shift+Tab  移动焦点\nF1  查看帮助\nEsc  关闭对话框", "secondary"));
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
    layout->addWidget(label(QStringLiteral("P1 导航 · %1").arg(QCoreApplication::applicationVersion()), "sectionTitle"));
    layout->addWidget(label("1. 数据导入：导入 OSMX、PBF、OSM XML 或 gzip/bzip2 压缩的 OSM 数据；下次启动自动恢复上次地图。\n"
        "2. 地图导航：右键设置起点/终点或“收藏此地点”，点“导航”规划 A* 路线并开始导航；底部选择模拟定位或真实 GeoClue2 定位，可暂停/倍速/拖离路线测试偏航重算。\n"
        "3. 语音助手：本地中文播报与识别。可说“开始导航”“暂停”“继续”“还有多远”“重新规划”“导航到 + 收藏名称”“放大/缩小”“关闭语音播报”。\n"
        "4. 收藏历史：收藏地点与最近路线保存在本机，可一键再次导航。\n"
        "5. 离线数据：查看随应用分发的离线包，从本地仓库增量下载更新，并校验完整性。\n\n"
        "完整说明见安装目录 share/doc/p1-navigation/user-manual.md。", "secondary"));
    auto* close = button("知道了",true);
    connect(close,&QPushButton::clicked,dialog,&QDialog::accept);
    layout->addWidget(close); dialog->open(); close->setFocus();
}
}
