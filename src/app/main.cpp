#include "app/MainWindow.h"
#include "app/user/UserDataService.h"
#include "ui/common/Theme.h"
#include <QApplication>
#ifdef Q_OS_LINUX
#include "algorithms/fmm/ResidentFmmSession.h"
#endif
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QWindow>
#include <QScreen>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>
#include <ctime>
#include <unistd.h>

namespace {
// 启动计时（--startup-report）：进程创建到 main() 的时间取自 /proc/self/stat 第 22 列 starttime
// （开机以来的时钟滴答）与 CLOCK_BOOTTIME 之差；其后用单调时钟。仅 Linux 有 /proc，其余平台记为 -1。
double processAgeMs() {
#ifdef Q_OS_LINUX
    QFile stat(QStringLiteral("/proc/self/stat"));
    if (!stat.open(QIODevice::ReadOnly)) return -1;
    const QByteArray line = stat.readAll();
    const int close = line.lastIndexOf(')');
    const auto fields = line.mid(close + 2).split(' ');  // fields[0] 是第 3 列 state
    if (fields.size() < 20) return -1;
    const double startTicks = fields[19].toDouble();     // 第 22 列
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);
    const double hz = double(sysconf(_SC_CLK_TCK));
    return (now.tv_sec + now.tv_nsec / 1e9 - startTicks / hz) * 1000.0;
#else
    return -1;
#endif
}
// 当前与峰值常驻内存（KiB），来自 /proc/self/status 的 VmRSS / VmHWM。
std::pair<qint64, qint64> rssKiB() {
    QFile f(QStringLiteral("/proc/self/status"));
    qint64 rss = -1, hwm = -1;
    if (f.open(QIODevice::ReadOnly))
        for (const auto& l : f.readAll().split('\n')) {
            if (l.startsWith("VmRSS:")) rss = l.mid(6).trimmed().split(' ').value(0).toLongLong();
            if (l.startsWith("VmHWM:")) hwm = l.mid(6).trimmed().split(' ').value(0).toLongLong();
        }
    return {rss, hwm};
}
}  // namespace

int main(int argc, char* argv[]) {
    const double preMainMs = processAgeMs();
    QElapsedTimer startup; startup.start();
    QApplication app(argc,argv);
    const double qtReadyMs = startup.nsecsElapsed() / 1e6;
#ifdef Q_OS_LINUX
    p1::algorithms::ResidentFmmExitDrain residentExitDrain;
#endif
    QApplication::setStyle("Fusion");
    QCoreApplication::setApplicationName("p1-navigation");
    QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));
    QCoreApplication::setOrganizationName("P1Linux");
    QCommandLineParser args;
    args.setApplicationDescription("P1 Linux navigation · offline road map, A* and FMM workflow");
    args.addHelpOption(); args.addVersionOption();
    args.addOption({"smoke","Show the window and exit after processing initial events."});
    args.addOption({"capture-dir","Capture application views for UI review, then exit.","directory"});
    args.addOption({"startup-report","Print startup timings (JSON) and exit after the first frame, or after the restored map's first frame."});
    args.addOption({"no-restore","Do not restore the last map at startup (this run only)."});
    args.process(app);
    // 1 号（第 4 次作业）：用户偏好（经 2 号 StorageAdapter）在建窗前读取，主题不闪烁。
    auto* userData = new p1::app::UserDataService({}, &app);
    const double storageMs = startup.nsecsElapsed() / 1e6;
    p1::ui::Theme theme;
    theme.setDark(userData->boolPreference(p1::app::UserDataService::kScopeApp, p1::app::UserDataService::kThemeDark, false));
    theme.apply(app);
    p1::app::MainWindow window(theme, nullptr, {}, userData);
    const double windowMs = startup.nsecsElapsed() / 1e6;
    const auto available = window.screen()->availableGeometry().size();
    if (args.isSet("capture-dir")) {
        // Review captures intentionally exercise the documented reference sizes.
        window.resize(1440,900);
        window.show();
    } else if (available.width() < 1440 || available.height() < 900) {
        // Let the Wayland compositor account for panels and native decorations.
        window.showMaximized();
    } else {
        window.show();
    }
    if (args.isSet("capture-dir")) {
        const auto directory = args.value("capture-dir");
        if (!QDir().mkpath(directory)) return 2;
        // Separate event-loop turns let layouts and style changes settle before capture.
        auto capture = [&window,directory](const QString& name) {
            return window.grab().save(QDir(directory).filePath(name+".png"));
        };
        // 每步：切换页面/主题 → 等布局与样式稳定 → 截图；语音页按需启动服务，留出加载识别模型的时间。
        struct Shot { int delayMs; std::function<void()> prepare; QString name; };
        auto shots = std::make_shared<std::vector<Shot>>(std::vector<Shot>{
            {400, [] {}, "import-light"},
            {250, [&window] { window.setCurrentPage("components"); }, "components-light"},
            {400, [&window] { window.setCurrentPage("map"); }, "map-light"},
            {250, [&window] { window.setCurrentPage("history"); }, "history-light"},
            {250, [&window] { window.setCurrentPage("offline"); }, "offline-light"},
            {250, [&window] { window.setCurrentPage("settings"); }, "settings-light"},
#ifdef P1_VOICE_AVAILABLE
            {3000, [&window] { window.setCurrentPage("voice"); }, "voice-light"},
            {250, [&theme] { theme.setDark(true); }, "voice-dark"},
            {250, [&window] { window.setCurrentPage("history"); }, "history-dark"},
#else
            {250, [&window, &theme] { theme.setDark(true); window.setCurrentPage("history"); }, "history-dark"},
#endif
            {250, [&window] { window.setCurrentPage("import"); }, "import-dark"},
            {250, [&window, &theme] { theme.setDark(false); window.resize(1024, 720); }, "import-compact"},
        });
        auto next = std::make_shared<std::function<void(std::size_t, bool)>>();
        *next = [&window, &app, capture, shots, next](std::size_t i, bool ok) {
            if (i == shots->size()) { app.exit(ok ? 0 : 3); return; }
            (*shots)[i].prepare();
            QTimer::singleShot((*shots)[i].delayMs, &window, [capture, shots, next, i, ok] {
                const bool saved = capture((*shots)[i].name);
                (*next)(i + 1, saved && ok);
            });
        };
        (*next)(0, true);
    } else if (args.isSet("startup-report")) {
        // 计时终点：主窗口首次曝光后的下一轮事件循环（首帧已提交）；恢复上次地图时再记到地图首帧。
        struct Marks { double exposed = -1, firstFrame = -1, mapFrame = -1, mapComplete = -1; bool restoring = false; bool done = false; };
        auto marks = std::make_shared<Marks>();
        auto finish = [&app, &window, marks, preMainMs, qtReadyMs, storageMs, windowMs, &startup](const QString& end) {
            if (marks->done) return;
            marks->done = true;
            const auto [rss, hwm] = rssKiB();
            QJsonObject trace;
            for (const auto& [phase, ms] : window.constructionTrace()) trace.insert(phase, ms);
            QJsonObject o{{"preMainMs", preMainMs}, {"qtReadyMs", qtReadyMs}, {"storageReadyMs", storageMs},
                          {"windowConstructedMs", windowMs}, {"firstExposeMs", marks->exposed},
                          {"firstFrameMs", marks->firstFrame}, {"restoredMapFrameMs", marks->mapFrame},
                          {"restoredMapCompleteMs", marks->mapComplete},
                          {"restoring", marks->restoring}, {"endedBy", end},
                          {"totalSinceProcessStartMs", (preMainMs >= 0 ? preMainMs : 0) + startup.nsecsElapsed() / 1e6},
                          {"rssKiB", rss}, {"peakRssKiB", hwm}, {"platform", QGuiApplication::platformName()}, {"windowTrace", trace}};
            std::puts(QJsonDocument(o).toJson(QJsonDocument::Compact).constData());
            std::fflush(stdout);
            app.exit(end == QLatin1String("timeout") ? 4 : 0);
        };
        class ExposeFilter final : public QObject {
        public:
            std::function<void()> onExpose;
            bool eventFilter(QObject* o, QEvent* e) override {
                if (e->type() == QEvent::Expose && onExpose) { auto f = std::move(onExpose); onExpose = nullptr; f(); }
                return QObject::eventFilter(o, e);
            }
        };
        auto* filter = new ExposeFilter;
        filter->setParent(&app);
        filter->onExpose = [marks, &startup, finish] {
            marks->exposed = startup.nsecsElapsed() / 1e6;
            QTimer::singleShot(0, [marks, &startup, finish] {
                marks->firstFrame = startup.nsecsElapsed() / 1e6;
                if (!marks->restoring) finish(QStringLiteral("firstFrame"));
            });
        };
        if (window.windowHandle()) window.windowHandle()->installEventFilter(filter);
        if (!args.isSet("no-restore")) {
            QObject::connect(&window, &p1::app::MainWindow::restoreFinished, &app, [finish](bool ok, const QString&) {
                if (!ok) finish(QStringLiteral("restoreFailed"));
            });
            // 地图首帧 = 第一帧含恢复后真实路网（画布 realDataset）；地图完整 = 可见瓦片全部就绪（tilesComplete）。
            QObject::connect(&window, &p1::app::MainWindow::mapFramePublished, &app, [&window, marks, &startup, finish] {
                auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
                if (!canvas || !canvas->property("realDataset").toBool()) return;
                const double now = startup.nsecsElapsed() / 1e6;
                if (marks->mapFrame < 0) marks->mapFrame = now;
                if (canvas->property("tilesComplete").toBool()) {
                    marks->mapComplete = now;
                    finish(QStringLiteral("restoredMapComplete"));
                }
            });
            marks->restoring = window.restoreLastMap();
        }
        QTimer::singleShot(60000, &app, [finish] { finish(QStringLiteral("timeout")); });
    } else if (args.isSet("smoke")) {
        QTimer::singleShot(300,&app,[&app]{std::puts("P1 shell startup: PASS"); app.quit();});
    } else if (!args.isSet("no-restore")) {
        // 首帧之后再恢复上次地图（摘要读取与路网加载都在工作线程），不拖慢窗口出现。
        QTimer::singleShot(0, &window, [&window] { window.restoreLastMap(); });
    }
    return app.exec();
}
