// G6 导航引擎 HTTP 客户端适配层 联调演示（4 号 · 第 4 次作业）。
// 用途：启动 G6NavigationClient → 建会话 → 轮询快照 → 打印状态/位置/引导/偏航，
//       演示 P1 契约如何消费 G6 服务。退出码 0 即成功。
//       支持 --diverge 用偏航终点触发 confirmed 偏航，--confirm 在偏航后自动确认重算，
//       用于端到端验证 OffRoute 状态映射、confirm_reroute 与 RouteUpdated 链路。
//
// 前置：G6 服务已在 http://127.0.0.1:8060 运行（G6Service.exe）。
// 用法：p1-g6-client-demo [--url http://127.0.0.1:8060] [--strategy delayed]
//       [--trajectory route_0_5m] [--token XXX] [--diverge] [--confirm]
#include "pal/g6/G6NavigationClient.h"

#include <QCoreApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QTextStream>
#include <QDateTime>
#include <QTimer>

using p1::contracts::NavigationStatus;
using p1::pal::g6::G6NavigationClient;
using p1::pal::g6::SessionOptions;

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("p1-g6-client-demo");

    QCommandLineParser parser;
    parser.setApplicationDescription("G6 HTTP client adapter demo (member 4, assignment 4)");
    parser.addHelpOption();
    QCommandLineOption urlOpt("url", "G6 service base URL", "url", "http://127.0.0.1:8060");
    QCommandLineOption strategyOpt("strategy", "reroute strategy", "s", "immediate");
    QCommandLineOption trajOpt("trajectory", "replay trajectory id", "t", "route_0_5m");
    QCommandLineOption tokenOpt("token", "Bearer token for Authorization header", "token", "");
    QCommandLineOption divergeOpt("diverge", "Use G6 bundled detour destination (edge 29424) to trigger off-route");
    QCommandLineOption confirmOpt("confirm", "Auto confirm_reroute once off-route is detected");
    parser.addOption(urlOpt);
    parser.addOption(strategyOpt);
    parser.addOption(trajOpt);
    parser.addOption(tokenOpt);
    parser.addOption(divergeOpt);
    parser.addOption(confirmOpt);
    parser.process(app);

    QTextStream out(stdout);

    G6NavigationClient client;
    client.setBaseUrl(QUrl(parser.value(urlOpt)));
    if (!parser.value(tokenOpt).isEmpty()) {
        client.setToken(parser.value(tokenOpt));
    }

    // 消费契约信号（与 5 号渲染 / 1 号语音同款）
    QObject::connect(&client, &G6NavigationClient::statusChanged,
                     [&](NavigationStatus s, bool p) {
                         out << "[status] " << p1::contracts::toString(s)
                             << (p ? " (paused)" : "") << "\n";
                     });
    QObject::connect(&client, &G6NavigationClient::guidanceUpdated,
                     [&](const p1::contracts::GuidanceInstruction& gi) {
                         out << "[guidance] " << qPrintable(gi.text)
                             << " @ " << gi.distanceToManeuverM << "m ("
                             << p1::contracts::toString(gi.kind) << ") index=" << gi.index << "\n";
                     });
    QObject::connect(&client, &G6NavigationClient::navigationEventOccurred,
                     [&](const p1::contracts::NavigationEvent& ev) {
                         out << "[event] " << p1::contracts::toString(ev.kind)
                             << " :: " << qPrintable(ev.reason) << "\n";
                     });
    QObject::connect(&client, &G6NavigationClient::snapshotUpdated,
                     [&](const p1::contracts::NavigationSnapshot& s) {
                         out << "[snapshot] 剩余 "
                             << (s.remainingDistanceM ? *s.remainingDistanceM : -1.0)
                             << "m route=" << (s.route ? qPrintable(s.route->routeId) : "-")
                             << "\n";
                     });

    SessionOptions opts;
    opts.mode = "replay";
    opts.trajectoryId = parser.value(trajOpt);
    opts.playbackSpeed = 20.0;
    opts.rerouteStrategy = parser.value(strategyOpt);
    if (parser.isSet(divergeOpt)) {
        // G6 随包偏航样例终点（route_0_5m 会因轨迹偏离而触发 confirmed 偏航）
        opts.hasDestination = true;
        opts.destLon = 113.87934695794839;
        opts.destLat = 22.55514558407136;
        opts.destEdgeId = 29424;
        opts.destOffsetM = 150.0;
    }

    p1::contracts::RoutePlanRequest req;
    req.requestId = 1;
    req.issuedAtMs = QDateTime::currentMSecsSinceEpoch();

    out << "start G6 session: trajectory=" << opts.trajectoryId
        << " strategy=" << opts.rerouteStrategy
        << (parser.isSet(divergeOpt) ? " diverge" : "") << "\n";
    client.start(opts, req);

    // 偏航后自动确认重算（验证 confirm_reroute → RouteUpdated 链路）
    if (parser.isSet(confirmOpt)) {
        QObject::connect(&client, &G6NavigationClient::navigationEventOccurred,
                         [&](const p1::contracts::NavigationEvent& ev) {
                             if (ev.kind == p1::contracts::NavigationEventKind::OffRouteDetected) {
                                 out << "[demo] 检测到偏航，自动确认重算...\n";
                                 p1::contracts::RerouteRequest rr;
                                 rr.requestId = client.currentRequestId() + 1;
                                 rr.issuedAtMs = QDateTime::currentMSecsSinceEpoch();
                                 client.requestReroute(rr);
                             }
                         });
    }

    // 运行 40 秒观察，然后停止
    QTimer::singleShot(40000, [&]() {
        out << "demo timeout, stopping...\n";
        client.stop();
        app.quit();
    });

    // 到达/停止自动退出
    QObject::connect(&client, &G6NavigationClient::statusChanged,
                     [&](NavigationStatus s, bool) {
                         if (s == NavigationStatus::Arrived) {
                             out << "arrived, stop.\n";
                             QTimer::singleShot(500, [&]() { client.stop(); app.quit(); });
                         }
                     });

    return app.exec();
}
