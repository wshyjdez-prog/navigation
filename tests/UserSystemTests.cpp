// 1 号第 4 次作业：用户系统（收藏/历史/偏好）、离线数据页、语音控制接入地图导航的回归测试。
// 全部使用临时 P1_STORAGE_DATA_DIR（真实 2 号 SQLite StorageAdapter），不访问真实用户数据；
// 路网为与 BusinessTests 相同的合成 OSM（真实导入 → 真实 A*）。
#include "app/MainWindow.h"
#include "app/NavigationWorkflow.h"
#include "app/user/OfflinePage.h"
#include "app/user/UserDataService.h"
#include "app/user/UserPage.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "ui/common/Theme.h"
#include "ui/map/SimulatedDrive.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/DriveNavigationController.h"
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoicePlaces.h"
#include "app/voice/VoiceService.h"
#endif

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace p1;

namespace {
QByteArray roads() {
    return R"(<osm version="0.6">
<node id="1" lat="30.593" lon="114.305"/><node id="2" lat="30.593" lon="114.306"/>
<node id="3" lat="30.593" lon="114.307"/><node id="4" lat="30.594" lon="114.305"/><node id="5" lat="30.594" lon="114.306"/>
<way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="highway" v="residential"/><tag k="oneway" v="yes"/><tag k="name:zh" v="真实数据测试路"/></way>
<way id="11"><nd ref="4"/><nd ref="5"/><tag k="highway" v="residential"/></way></osm>)";
}
// 同一路网 + 兴趣点：两个无名停车场（近/远）、一个有名加油站、一个有名餐厅。
QByteArray roadsWithPois() {
    return R"(<osm version="0.6">
<node id="1" lat="30.593" lon="114.305"/><node id="2" lat="30.593" lon="114.306"/>
<node id="3" lat="30.593" lon="114.307"/><node id="4" lat="30.594" lon="114.305"/><node id="5" lat="30.594" lon="114.306"/>
<node id="20" lat="30.5931" lon="114.3068"><tag k="amenity" v="parking"/></node>
<node id="21" lat="30.6100" lon="114.3300"><tag k="amenity" v="parking"/></node>
<node id="22" lat="30.5938" lon="114.3052"><tag k="amenity" v="fuel"/><tag k="name" v="测试石化加油站"/></node>
<node id="23" lat="30.5940" lon="114.3061"><tag k="amenity" v="restaurant"/><tag k="name" v="江边测试餐厅"/></node>
<way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="highway" v="residential"/><tag k="name:zh" v="真实数据测试路"/></way>
<way id="11"><nd ref="4"/><nd ref="5"/><tag k="highway" v="residential"/></way>
<way id="12"><nd ref="1"/><nd ref="4"/><tag k="highway" v="residential"/></way>
<way id="13"><nd ref="2"/><nd ref="5"/><tag k="highway" v="residential"/></way></osm>)";
}
bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}
}  // namespace

class UserSystemTests : public QObject {
    Q_OBJECT
private slots:
    void init() {
        dir_ = std::make_unique<QTemporaryDir>();
        qputenv("P1_STORAGE_DATA_DIR", dir_->filePath("storage").toUtf8());
    }
    void cleanup() { dir_.reset(); }

    // 偏好经 SQLite 持久化：主题、路线模式、语音引导、历史保留条数、启动恢复，重建窗口后仍在。
    void preferencesPersistAcrossRestart() {
        {
            ui::Theme theme;
            app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
            QVERIFY(window.userData()->available());
            window.setCurrentPage("settings");
            window.findChild<QComboBox*>("themeCombo")->setCurrentIndex(1);
            window.findChild<QComboBox*>("routeModeCombo")->setCurrentIndex(1);
            window.findChild<QCheckBox*>("voiceGuidanceCheck")->setChecked(false);
            auto* keep = window.findChild<QComboBox*>("historyLimitCombo");
            keep->setCurrentIndex(keep->findData(50));
            window.findChild<QCheckBox*>("restoreMapCheck")->setChecked(false);
            QVERIFY(theme.isDark());
            QCOMPARE(window.workflow()->routeMode(), app::RouteMode::Driving);
        }
        ui::Theme theme;  // 新进程等价：新主题对象默认浅色
        QVERIFY(!theme.isDark());
        app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
        QVERIFY(theme.isDark());
        QCOMPARE(window.workflow()->routeMode(), app::RouteMode::Driving);
        QCOMPARE(window.findChild<QComboBox*>("routeModeCombo")->currentIndex(), 1);
        QVERIFY(!window.findChild<QCheckBox*>("voiceGuidanceCheck")->isChecked());
        QVERIFY(!window.findChild<QPushButton*>("navigationVoice")->isChecked());
        QCOMPARE(window.findChild<QComboBox*>("historyLimitCombo")->currentData().toInt(), 50);
        QVERIFY(!window.findChild<QCheckBox*>("restoreMapCheck")->isChecked());
        QVERIFY(!window.restoreLastMap());  // 已关闭启动恢复
        QVERIFY(window.findChild<QLabel*>("userDatabasePath")->text().contains(dir_->filePath("storage")));
    }

    // 收藏 CRUD、名称模糊匹配、就近匹配；历史 JSON 往返与按保留条数裁剪；页面列表、筛选与信号。
    void favoritesAndHistoryService() {
        app::UserDataService data;
        QVERIFY2(data.available(), qPrintable(data.lastError()));
        QSignalSpy favChanged(&data, &app::UserDataService::favoritesChanged);
        const qint64 home = data.addFavorite(QStringLiteral("家"), QPointF(114.305, 30.593));
        const qint64 office = data.addFavorite(QStringLiteral("公司"), QPointF(114.307, 30.593), QStringLiteral("真实数据测试路"));
        const qint64 cafe = data.addFavorite(QStringLiteral("公司楼下咖啡店"), QPointF(114.3071, 30.5931));
        QVERIFY(home > 0 && office > 0 && cafe > 0);
        QCOMPARE(favChanged.count(), 3);
        QCOMPARE(data.addFavorite(QStringLiteral("  "), QPointF(114.3, 30.5)), qint64(-1));  // 空名称由存储层拒绝
        QVERIFY(!data.lastError().isEmpty());
        QCOMPARE(data.findFavorite(QStringLiteral("公司"))->id, office);          // 完全相同优先
        QCOMPARE(data.findFavorite(QStringLiteral("咖啡店"))->id, cafe);          // 包含匹配
        QCOMPARE(data.findFavorite(QStringLiteral("公 司。"))->id, office);       // 忽略 ASR 空格与标点
        QVERIFY(!data.findFavorite(QStringLiteral("学校")));
        QCOMPARE(data.favoriteNear(QPointF(114.30501, 30.59301))->id, home);     // ~1.4 m
        QVERIFY(!data.favoriteNear(QPointF(114.31, 30.60)));
        QVERIFY(data.renameFavorite(home, QStringLiteral("我的家")));
        QCOMPARE(data.findFavorite(QStringLiteral("我的家"))->id, home);
        QVERIFY(data.removeFavorite(cafe));
        QCOMPARE(data.favorites().size(), 2);

        QVERIFY(data.setHistoryLimit(3));
        for (int i = 0; i < 5; ++i) {
            app::RouteHistoryRecord r;
            r.start = QPointF(114.305, 30.593);
            r.end = QPointF(114.307 + i * 1e-4, 30.593);
            r.endName = QStringLiteral("终点%1").arg(i);
            r.distanceM = 190 + i;
            r.mode = QStringLiteral("driving");
            r.occurredAtMs = 1'700'000'000'000 + i * 1000;
            QVERIFY(data.addRouteHistory(r) > 0);
        }
        const auto history = data.routeHistory();
        QCOMPARE(history.size(), 3);  // 裁剪到最近 3 条
        QCOMPARE(history.first().endName, QStringLiteral("终点4"));  // 时间倒序
        QCOMPARE(history.first().mode, QStringLiteral("driving"));
        QVERIFY(std::abs(history.first().end.x() - 114.3074) < 1e-9);
        QVERIFY(std::abs(history.first().start.y() - 30.593) < 1e-9);
        QCOMPARE(history.first().distanceM, 194.0);
        QVERIFY(history.first().label.endsWith(QStringLiteral("→ 终点4")));

        ui::Theme theme;
        app::UserPage page(theme, &data);
        auto* favorites = page.findChild<QListWidget*>("favoriteList");
        auto* list = page.findChild<QListWidget*>("historyList");
        QCOMPARE(favorites->count(), 2);
        QCOMPARE(list->count(), 3);
        QVERIFY(!page.findChild<QPushButton*>("favoriteNavigate")->isEnabled());
        page.findChild<QLineEdit*>("userFilter")->setText(QStringLiteral("公司"));
        QCOMPARE(favorites->count(), 1);
        QCOMPARE(list->count(), 0);
        QVERIFY(page.findChild<QLabel*>("historyEmpty")->text().contains(QStringLiteral("公司")));
        page.findChild<QLineEdit*>("userFilter")->clear();
        QSignalSpy go(&page, &app::UserPage::navigateToRequested);
        favorites->setCurrentRow(0);
        QVERIFY(page.findChild<QPushButton*>("favoriteNavigate")->isEnabled());
        QTest::mouseClick(page.findChild<QPushButton*>("favoriteNavigate"), Qt::LeftButton);
        QCOMPARE(go.count(), 1);
        QSignalSpy again(&page, &app::UserPage::routeAgainRequested);
        list->setCurrentRow(0);
        QTest::mouseClick(page.findChild<QPushButton*>("historyRouteAgain"), Qt::LeftButton);
        QCOMPARE(again.count(), 1);
        QCOMPARE(again[0][3].toString(), QStringLiteral("终点4"));
        QTest::mouseClick(page.findChild<QPushButton*>("historyRemove"), Qt::LeftButton);
        QCOMPARE(list->count(), 2);
        QVERIFY(data.clearHistory());
        QCOMPARE(list->count(), 0);
        QVERIFY(!page.findChild<QPushButton*>("historyClear")->isEnabled());

        // 收藏增删：单条 SQLite 事务在 GUI 线程执行，记录耗时供文档引用（非性能门槛）。
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 200; ++i) data.addFavorite(QStringLiteral("批量%1").arg(i), QPointF(114.3 + i * 1e-5, 30.59));
        const double addMs = t.nsecsElapsed() / 1e6 / 200;
        t.restart();
        QCOMPARE(data.favorites().size(), 202);
        const double listMs = t.nsecsElapsed() / 1e6;
        qInfo("favorite add %.3f ms/item, list 202 items %.3f ms", addMs, listMs);
    }

    // 真实导入 → 地图右键“收藏此地点” → 收藏页“导航到这里” → 真实 A* → 历史带收藏名；
    // 重启后启动恢复上次地图。
    void favoriteNavigationRecordsHistoryAndRestores() {
        const QString source = dir_->filePath("roads.osm");
        QVERIFY(writeFile(source, roads()));
        const auto imported = data::OsmImportParser(dir_->filePath("cache")).parse(source, {}, {}, {});
        QVERIFY2(imported.ok, qPrintable(imported.error));
        {
            ui::Theme theme;
            app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
            window.show();
            auto* flow = window.workflow();
            QSignalSpy done(flow, &app::NavigationWorkflow::completed);
            flow->load(imported, 30.593, 114.305, 1);
            QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
            QVERIFY(flow->state().network);
            QVERIFY(window.setCurrentPage("map"));
            auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
            QTRY_VERIFY_WITH_TIMEOUT(canvas->property("hasFrame").toBool(), 10000);

            // 右键菜单 → 收藏此地点 → 命名对话框（canvas 中心附近即可，坐标由地图换算）。
            const QPoint centre = canvas->rect().center();
            QContextMenuEvent event(QContextMenuEvent::Mouse, centre, canvas->mapToGlobal(centre));
            QApplication::sendEvent(canvas, &event);
            auto* menu = canvas->findChild<QMenu*>("mapPointMenu");
            QVERIFY(menu);
            auto* favorite = menu->findChild<QAction*>("favoriteMapPoint");
            QVERIFY(favorite);
            favorite->trigger();
            menu->close();
            auto* dialog = window.findChild<QInputDialog*>("favoriteAddDialog");
            QVERIFY(dialog);
            dialog->setTextValue(QStringLiteral("地图中心"));
            dialog->accept();
            QTRY_COMPARE(window.userData()->favorites().size(), 1);

            // 收藏页：终点为“公司”，起点已设置时直接规划并导航。
            const qint64 office = window.userData()->addFavorite(QStringLiteral("公司"), QPointF(114.307, 30.593));
            QVERIFY(office > 0);
            flow->setEndpoint(true, QPointF(114.305, 30.593));
            auto* page = window.findChild<app::UserPage*>("userPage");
            QVERIFY(page);
            auto* favorites = page->findChild<QListWidget*>("favoriteList");
            QTRY_COMPARE(favorites->count(), 2);
            for (int i = 0; i < favorites->count(); ++i)
                if (favorites->item(i)->text().startsWith(QStringLiteral("公司"))) favorites->setCurrentRow(i);
            QTest::mouseClick(page->findChild<QPushButton*>("favoriteNavigate"), Qt::LeftButton);
            QCOMPARE(window.currentPageId(), QString("map"));
            QTRY_VERIFY_WITH_TIMEOUT(done.count() >= 2 && !flow->busy(), 10000);
            QVERIFY2(flow->lastResult().ok, qPrintable(flow->status()));
            QCOMPARE(flow->state().route.size(), 3);
            const auto history = window.userData()->routeHistory();
            QCOMPARE(history.size(), 1);
            QCOMPARE(history.first().endName, QStringLiteral("公司"));
            QVERIFY(history.first().distanceM > 180 && history.first().distanceM < 200);
            QVERIFY(history.first().label.endsWith(QStringLiteral("→ 公司")));
            // 同一对起终点再规划不重复记录。
            flow->plan(*flow->startPoint(), *flow->endPoint());
            QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 10000);
            QCOMPARE(window.userData()->routeHistory().size(), 1);
            auto* drive = window.findChild<ui::SimulatedDrive*>("simulatedDrive");
            if (drive) drive->stop();
            QCOMPARE(window.userData()->preference(app::UserDataService::kScopeApp, app::UserDataService::kLastDataset),
                     imported.cachePath);
        }
        // 重启：启动恢复上次地图并打开地图页。
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
        QSignalSpy restored(&window, &app::MainWindow::restoreFinished);
        auto* flow = window.workflow();
        QSignalSpy done(flow, &app::NavigationWorkflow::completed);
        QVERIFY(window.restoreLastMap());
        QTRY_COMPARE_WITH_TIMEOUT(restored.count(), 1, 10000);
        QVERIFY(restored[0][0].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(flow->state().network != nullptr, 10000);
        QCOMPARE(flow->activeDataset()->cachePath, imported.cachePath);
        QCOMPARE(window.currentPageId(), QString("map"));
        // 收藏页“再次导航”：历史起终点与名称还原。
        auto* list = window.findChild<QListWidget*>("historyList");
        QCOMPARE(list->count(), 1);
    }

    // 离线数据页：随应用分发的示例包可见；从本地仓库安装 → 增量更新 → 校验 → 删除，均在后台任务中完成。
    void offlinePageInstallUpdateVerifyRemove() {
        app::UserDataService data;
        QVERIFY(data.available());
        auto* storage = data.adapter();
        auto makePackage = [&](const QString& version, int code, const QByteArray& roadsJson) {
            const QString src = dir_->filePath("src-" + version);
            if (!writeFile(src + "/data/roads.json", roadsJson) || !writeFile(src + "/data/pois.json", "[]")) return false;
            contracts::PackageBuildSpec spec;
            spec.id = QStringLiteral("test-city");
            spec.name = QStringLiteral("测试城市");
            spec.version = version;
            spec.versionCode = code;
            spec.format = QStringLiteral("p1-json");
            contracts::StorageError error;
            const bool ok = storage->offline().createPackage(src, dir_->filePath("mirror/test-city"), spec, {}, true, &error);
            if (!ok) qWarning() << error.toString();
            return ok;
        };
        QVERIFY(makePackage(QStringLiteral("1.0.0"), 1, "[1]"));

        ui::Theme theme;
        app::OfflinePage page(theme, storage);
        QTRY_VERIFY(!page.busy());
        const int bundled = page.packageCount();
        QVERIFY2(bundled >= 1, "随应用分发的 demo-basemap 应可见");
        QSignalSpy finished(&page, &app::OfflinePage::taskCompleted);
        auto* candidates = page.findChild<QListWidget*>("offlineCandidateList");

        page.openSource(QStringLiteral("file://") + dir_->filePath("mirror"));
        QTRY_VERIFY(!page.busy());
        QCOMPARE(page.candidateCount(), 1);
        QVERIFY(candidates->item(0)->text().contains(QStringLiteral("安装")));
        candidates->setCurrentRow(0);
        QVERIFY(page.findChild<QPushButton*>("offlineUpdate")->isEnabled());
        page.updateSelectedCandidate();
        QVERIFY(page.busy());
        QVERIFY(!page.findChild<QPushButton*>("offlineRefresh")->isEnabled());  // 任务中不并发读取
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY2(finished[0][1].toBool(), qPrintable(finished[0][2].toString()));
        QTRY_VERIFY(!page.busy());
        QCOMPARE(page.packageCount(), bundled + 1);
        QVERIFY(candidates->item(0)->text().contains(QStringLiteral("已是最新")));

        // 新版本只改 roads.json：增量计划只传输变化文件。
        QVERIFY(makePackage(QStringLiteral("1.1.0"), 2, "[1,2,3]"));
        page.openSource(dir_->filePath("mirror"));
        QTRY_VERIFY(!page.busy());
        QVERIFY2(candidates->item(0)->text().contains(QStringLiteral("更新")), qPrintable(candidates->item(0)->text()));
        QVERIFY(candidates->item(0)->text().contains(QStringLiteral("修改 1")));
        candidates->setCurrentRow(0);
        page.updateSelectedCandidate();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY2(finished[1][1].toBool(), qPrintable(finished[1][2].toString()));
        QTRY_VERIFY(!page.busy());
        contracts::OfflinePackageInfo info;
        QVERIFY(storage->offline().packageInfo(QStringLiteral("test-city"), &info));
        QCOMPARE(info.version, QStringLiteral("1.1.0"));

        auto* packages = page.findChild<QListWidget*>("offlinePackageList");
        for (int i = 0; i < packages->count(); ++i)
            if (packages->item(i)->data(Qt::UserRole).toString() == QLatin1String("test-city")) packages->setCurrentRow(i);
        QVERIFY(page.findChild<QPushButton*>("offlineRemove")->isEnabled());
        page.verifySelected();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 3, 10000);
        QVERIFY(finished[2][1].toBool());
        QTRY_VERIFY(!page.busy());
        for (int i = 0; i < packages->count(); ++i)
            if (packages->item(i)->data(Qt::UserRole).toString() == QLatin1String("test-city")) packages->setCurrentRow(i);
        page.removeSelected();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 4, 10000);
        QVERIFY(finished[3][1].toBool());
        QTRY_VERIFY(!page.busy());
        QCOMPARE(page.packageCount(), bundled);

        // 随应用分发的包只读：删除按钮不可用；网络来源被 2 号 X07 方案 A 明确拒绝。
        packages->setCurrentRow(0);
        QVERIFY(!page.findChild<QPushButton*>("offlineRemove")->isEnabled());
        page.openSource(QStringLiteral("https://example.invalid/packages"));
        QVERIFY(page.findChild<QLabel*>("offlineSourceLabel")->text().contains(QStringLiteral("无法打开仓库")));
    }

#ifdef P1_VOICE_AVAILABLE
    // 语音指令作用于地图导航：无导航时暂停/继续/停止被拒并有确认语；“导航到 + 收藏名”走收藏页同一入口。
    void voiceCommandsReachMapNavigation() {
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
        auto* bridge = window.findChild<app::VoiceNavigationBridge*>("voiceNavigationBridge");
        auto* controller = window.findChild<app::DriveNavigationController*>("driveNavigationController");
        QVERIFY(bridge && controller);
        QCOMPARE(controller->status(), contracts::NavigationStatus::Idle);
        QVERIFY(!controller->pause());
        QVERIFY(!controller->resume());
        QCOMPARE(bridge->handleRecognized(QStringLiteral("暂停导航")).kind, app::VoiceCommandKind::PauseNavigation);
        QCOMPARE(bridge->handleRecognized(QStringLiteral("还有多远")).kind, app::VoiceCommandKind::AskRemaining);

        // 未加载地图：导航到收藏 → 终点已设置并提示先加载地图。
        window.userData()->addFavorite(QStringLiteral("公司"), QPointF(114.307, 30.593));
        QCOMPARE(bridge->handleRecognized(QStringLiteral("导航到公司")).argument, QStringLiteral("公司"));
        QCOMPARE(window.currentPageId(), QString("map"));
        QVERIFY(window.workflow()->endPoint());
        QVERIFY(std::abs(window.workflow()->endPoint()->x() - 114.307) < 1e-9);
        QVERIFY(window.findChild<QLabel*>("workspaceNotice")->text().contains(QStringLiteral("加载地图")));

        // 关闭/打开语音播报：同步地图页“播报”按钮与偏好。
        bridge->handleRecognized(QStringLiteral("关闭语音播报"));
        QVERIFY(!window.findChild<QPushButton*>("navigationVoice")->isChecked());
        QVERIFY(!window.userData()->boolPreference(app::UserDataService::kScopeNavigation, app::UserDataService::kVoiceGuidance, true));
        bridge->handleRecognized(QStringLiteral("打开语音播报"));
        QVERIFY(window.findChild<QPushButton*>("navigationVoice")->isChecked());
        QVERIFY(bridge->guidanceEnabled());
    }

    // 地点类语音指令：最近的停车场（无名、按类别）、按名称设终点、附近有没有、我在哪、收藏这里、
    // 收藏名设起点、路线模式、总览、清除、主题。识别文本直接注入桥接（ASR 链路由上一用例覆盖）。
    void voicePlaceCommandsOnMap() {
        const QString source = dir_->filePath("pois.osm");
        QVERIFY(writeFile(source, roadsWithPois()));
        const auto imported = data::OsmImportParser(dir_->filePath("cache")).parse(source, {}, {}, {});
        QVERIFY2(imported.ok, qPrintable(imported.error));
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
        window.show();
        auto* voice = window.findChild<app::VoiceService*>("voiceService");
        auto* bridge = window.findChild<app::VoiceNavigationBridge*>("voiceNavigationBridge");
        QVERIFY(voice && bridge);
        app::VoiceOptions o;
        o.ttsBackend = "none";  // 只检查文字回复，不加载 TTS
        o.asrBackend = "none";
        voice->setOptions(o);
        auto* flow = window.workflow();
        QSignalSpy done(flow, &app::NavigationWorkflow::completed);
        flow->load(imported, 30.593, 114.305, 1);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QVERIFY(window.setCurrentPage("map"));
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("hasFrame").toBool(), 10000);
        auto* notice = window.findChild<QLabel*>("workspaceNotice");
        const auto near = [](std::optional<QPointF> p, double lon, double lat) {
            return p && std::abs(p->x() - lon) < 1e-6 && std::abs(p->y() - lat) < 1e-6;
        };

        // 没有起点也没有定位：拒绝并提示。
        QCOMPARE(bridge->handleRecognized(QStringLiteral("定位最近的停车场")).kind, app::VoiceCommandKind::FindNearby);
        QVERIFY2(notice->text().contains(QStringLiteral("请先设置起点")), qPrintable(notice->text()));
        QVERIFY(!flow->endPoint());

        // 有起点：最近的（无名）停车场设为终点并规划路线，不开始导航。
        flow->setEndpoint(true, QPointF(114.305, 30.593));
        QElapsedTimer timer;
        timer.start();
        const int before = done.count();
        bridge->handleRecognized(QStringLiteral("定位最近的停车场"));
        QTRY_VERIFY_WITH_TIMEOUT(near(flow->endPoint(), 114.3068, 30.5931), 10000);
        qInfo() << "nearest parking resolved in" << timer.elapsed() << "ms";
        QVERIFY2(notice->text().contains(QStringLiteral("最近的停车场")), qPrintable(notice->text()));
        QTRY_VERIFY_WITH_TIMEOUT(done.count() > before && !flow->busy(), 10000);
        QVERIFY2(flow->lastResult().ok, qPrintable(flow->status()));
        bool navigating = true;
        QVERIFY(QMetaObject::invokeMethod(window.findChild<QWidget*>("mapPage"), "navigationActive", Q_RETURN_ARG(bool, navigating)));
        QVERIFY(!navigating);

        // 按名称设终点（兴趣点，非收藏）；“附近有没有加油站”取最近的加油站。
        bridge->handleRecognized(QStringLiteral("终点设为江边测试餐厅"));
        QTRY_VERIFY_WITH_TIMEOUT(near(flow->endPoint(), 114.3061, 30.5940), 10000);
        bridge->handleRecognized(QStringLiteral("附近有没有加油站"));
        QTRY_VERIFY_WITH_TIMEOUT(near(flow->endPoint(), 114.3052, 30.5938), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(notice->text().contains(QStringLiteral("测试石化加油站")), 10000);

        // 我在哪：无定位时以起点为参照，报最近的有名称地点。
        bridge->handleRecognized(QStringLiteral("我在哪"));
        QTRY_VERIFY_WITH_TIMEOUT(notice->text().contains(QStringLiteral("起点在测试石化加油站附近")), 10000);

        // 收藏这里（无定位时为起点），再用收藏名设起点。
        bridge->handleRecognized(QStringLiteral("把这里收藏为测试点"));
        const auto saved = window.userData()->findFavorite(QStringLiteral("测试点"));
        QVERIFY(saved && std::abs(saved->lon - 114.305) < 1e-6 && std::abs(saved->lat - 30.593) < 1e-6);
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 10000);
        bridge->handleRecognized(QStringLiteral("清除路线"));
        QVERIFY(!flow->startPoint() && !flow->endPoint());
        bridge->handleRecognized(QStringLiteral("起点设为测试点"));
        QVERIFY(near(flow->startPoint(), 114.305, 30.593));
        QVERIFY(notice->text().contains(QStringLiteral("测试点")));

        // 路线模式、主题。
        bridge->handleRecognized(QStringLiteral("切换到行车模式"));
        QCOMPARE(flow->routeMode(), app::RouteMode::Driving);
        QVERIFY(window.findChild<QAction*>("routeModeDriving")->isChecked());
        bridge->handleRecognized(QStringLiteral("一般模式"));
        QCOMPARE(flow->routeMode(), app::RouteMode::General);
        bridge->handleRecognized(QStringLiteral("夜间模式"));
        QVERIFY(theme.isDark());
        bridge->handleRecognized(QStringLiteral("白天模式"));
        QVERIFY(!theme.isDark());
        bridge->handleRecognized(QStringLiteral("路线总览"));
        QVERIFY(notice->text().contains(QStringLiteral("没有路线")));

        // 远处无该类地点：100 km 内没有“动物园”。
        bridge->handleRecognized(QStringLiteral("最近的动物园"));
        QTRY_VERIFY_WITH_TIMEOUT(notice->text().contains(QStringLiteral("没有找到动物园")), 10000);
    }

    // 类别词表：完全相同 vs 只包含类别词（先按名称找）。
    void placeCategories() {
        bool exact = false;
        auto c = app::placeCategoryFor(QStringLiteral("停车场"), &exact);
        QVERIFY(c && exact && c->label == QStringLiteral("停车场"));
        c = app::placeCategoryFor(QStringLiteral("一个停车场吧"), &exact);
        QVERIFY(c && exact);
        c = app::placeCategoryFor(QStringLiteral("中石化加油站"), &exact);
        QVERIFY(c && !exact && c->label == QStringLiteral("加油站"));
        QVERIFY(!app::placeCategoryFor(QStringLiteral("黄鹤楼")));
        QCOMPARE(app::spokenDistance(347), QStringLiteral("约350米"));
        QCOMPARE(app::spokenDistance(2440), QStringLiteral("约2.4公里"));
    }

    // 地图页语音按钮：Piper 合成“开始导航”作为麦克风输入（Vosk 识别），点击按钮 → 聆听 → 指令 → 地图提示。
    void mapVoiceButtonRecognizesCommand() {
        const QString wav = dir_->filePath("start.wav");
        {
            app::VoiceService synth;
            app::VoiceOptions o;
            o.ttsBackend = "piper";
            o.asrBackend = "none";
            o.outputWavPath = wav;
            synth.setOptions(o);
            QSignalSpy done(&synth, &app::VoiceService::speakFinished);
            QVERIFY(synth.speak(QStringLiteral("开始导航")) != 0);
            QVERIFY(done.wait(60000));
        }
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("cache"));
        auto* button = window.findChild<QPushButton*>("voiceControlButton");
        auto* voice = window.findChild<app::VoiceService*>("voiceService");
        auto* bridge = window.findChild<app::VoiceNavigationBridge*>("voiceNavigationBridge");
        auto* map = window.findChild<QWidget*>("mapPage");
        QVERIFY(button && voice && bridge && map);
        QVERIFY(!button->isHidden());
        QVERIFY(button->isEnabled());
        QCOMPARE(button->accessibleName(), QStringLiteral("语音控制"));

        app::VoiceOptions o;
        o.ttsBackend = "piper";
        o.asrBackend = "vosk";
        o.inputWavPath = wav;
        o.outputWavPath = dir_->filePath("reply.wav");
        voice->setOptions(o);
        voice->setMicrophoneConsent(true);  // 测试不弹授权对话框
        QSignalSpy commands(bridge, &app::VoiceNavigationBridge::commandRecognized);
        QSignalSpy listening(voice, &app::VoiceService::listeningChanged);
        button->click();
        QVERIFY(voice->listening());
        QCOMPARE(button->accessibleName(), QStringLiteral("结束语音输入"));  // 聆听中
        QVERIFY(commands.wait(60000));
        const auto command = qvariant_cast<app::VoiceCommand>(commands.at(0).at(0));
        qInfo() << "heard:" << command.heard;
        QCOMPARE(int(command.kind), int(app::VoiceCommandKind::StartNavigation));
        QTRY_VERIFY_WITH_TIMEOUT(!voice->listening(), 10000);
        bool mapListening = true;
        QVERIFY(QMetaObject::invokeMethod(map, "voiceListening", Q_RETURN_ARG(bool, mapListening)));
        QVERIFY(!mapListening);
        QCOMPARE(button->accessibleName(), QStringLiteral("语音控制"));
        // 没有起终点：开始导航被拒绝，地图提示显示识别到的指令。
        QCOMPARE(window.currentPageId(), QString("map"));
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        QVERIFY(canvas);
        QVERIFY2(canvas->property("mapNotice").toString().contains(QStringLiteral("开始导航")),
                 qPrintable(canvas->property("mapNotice").toString()));
        QVERIFY(!listening.isEmpty());
    }
#endif

private:
    std::unique_ptr<QTemporaryDir> dir_;
};

QTEST_MAIN(UserSystemTests)
#include "UserSystemTests.moc"
