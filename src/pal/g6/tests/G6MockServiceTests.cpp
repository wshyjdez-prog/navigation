// G6 导航客户端模拟服务测试（4 号 · 第 4 次作业）。
// 用本地 QTcpServer 模拟 G6 HTTP 服务，喂入 G6 官方 examples/*.json 的快照，
// 验证 G6NavigationClient 的建会话、状态映射、偏航判定、确认重算、RouteUpdated、
// 到达、暂停/恢复、错误信息，以及多候选路线（alternative_routes + switch_route）解析。
// 无需真实 G6 服务即可回归。
//
// 数据来源：G6 交付包 G6Service/examples/*.json（由 G6 官方 verify 脚本生成并校验），
// 外加自建 ready_with_alternatives.json（在 ready.json 上叠加 3 条候选路线，用于测多候选）。
#include "pal/g6/G6NavigationClient.h"

#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QSignalSpy>
#include <QTest>

using p1::contracts::NavigationStatus;
using p1::contracts::NavigationEventKind;
using p1::contracts::NavigationErrorCode;
using p1::contracts::RoutePlanRef;
using p1::pal::g6::G6NavigationClient;
using p1::pal::g6::SessionOptions;

namespace {

// 记录 mock 收到的 action（用于断言客户端是否正确下发 pause/resume/stop/confirm/switch）。
struct RecordedAction {
    QString action;
    QString routeId;
    QString confirmationId;
};

// 可编程 HTTP 模拟：支持设定快照序列，并记录收到的 action。
//  POST /api/v1/navigation/sessions          → 201 + {"session_id":"mock-sid"}
//  GET  /api/v1/navigation/sessions/{id}/snapshot → 按 setSnapshotSequence 返回，到末尾则停在最后一张
//  POST /api/v1/navigation/sessions/{id}/actions  → 200，解析并记录 action
class MockServer : public QObject {
    Q_OBJECT
public:
    explicit MockServer(const QString& examplesDir, QObject* parent = nullptr)
        : QObject(parent), examplesDir_(examplesDir) {}

    bool listen() {
        server_ = new QTcpServer(this);
        if (!server_->listen(QHostAddress::LocalHost, 0)) return false;
        connect(server_, &QTcpServer::newConnection, this, &MockServer::onConnection);
        return true;
    }
    quint16 port() const { return server_ ? server_->serverPort() : 0; }

    // 加载同名 JSON 到快照序列（按名字数组，顺序就是每次 snapshot 请求的返回顺序；
    // 到末尾后反复返回最后一张）。
    void setSnapshotSequence(const QStringList& names) {
        snapshots_.clear();
        for (const QString& n : names) {
            snapshots_.append(load(examplesDir_ + "/" + n));
        }
        snapshotCursor_ = 0;
        actions_.clear();
    }

    // 直接用已构造的 JSON 对象填充快照序列（供测试构造 failed 等特殊快照）。
    void setSnapshotObjects(const QList<QJsonObject>& snaps) {
        snapshots_ = snaps;
        snapshotCursor_ = 0;
        actions_.clear();
    }

    // 让后续 /snapshot 请求返回指定状态码（用于测 404/401 会话失效、500 网络错误等）。
    // 置 0 恢复默认（200 + 正常快照）。
    void setSnapshotStatusCode(int code, const QString& bodyJson = QString()) {
        snapshotStatusCode_ = code;
        snapshotStatusBody_ = bodyJson;
    }

    const QList<RecordedAction>& actions() const { return actions_; }

private slots:
    void onConnection() {
        while (server_->hasPendingConnections()) {
            QTcpSocket* sock = server_->nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
                const QByteArray req = sock->readAll();
                const QString reqStr = QString::fromUtf8(req);
                const QString firstLine = reqStr.split("\r\n").value(0);
                const bool isSessionCreate =
                    firstLine.contains("/navigation/sessions") && !firstLine.contains("/snapshot") &&
                    !firstLine.contains("/actions");
                const bool isSnapshot = firstLine.contains("/snapshot");
                const bool isAction = firstLine.contains("/actions");

                QByteArray body;
                int code = 200;
                if (isSessionCreate) {
                    code = 201;
                    body = "{\"session_id\":\"mock-sid\",\"state\":\"calculating\",\"lifecycle\":\"active\"}";
                } else if (isSnapshot) {
                    if (snapshotStatusCode_ != 0) {
                        // 注入状态码：模拟会话失效(404/401)或网络错误(500)等待测场景
                        code = snapshotStatusCode_;
                        body = snapshotStatusBody_.toUtf8();
                        if (body.isEmpty()) {
                            body = "{\"error\":{\"code\":\"SESSION_NOT_FOUND\",\"message\":\"mock injected status\"}}";
                        }
                    } else if (snapshots_.isEmpty()) {
                        body = "{}";
                    } else {
                        const int idx = qMin(snapshotCursor_, snapshots_.size() - 1);
                        ++snapshotCursor_;
                        body = QJsonDocument(snapshots_[idx]).toJson(QJsonDocument::Compact);
                    }
                } else if (isAction) {
                    // 解析请求体里的 JSON action 并记录
                    const int bodyStart = reqStr.indexOf("\r\n\r\n");
                    if (bodyStart >= 0) {
                        const QByteArray rawBody = req.mid(bodyStart + 4);
                        const QJsonObject a = QJsonDocument::fromJson(rawBody).object();
                        RecordedAction ra;
                        ra.action = a.value("action").toString();
                        ra.routeId = a.value("route_id").toString();
                        ra.confirmationId = a.value("confirmation_id").toString();
                        actions_.append(ra);
                    }
                    body = "{\"ok\":true}";
                } else {
                    code = 404;
                    body = "{}";
                }

                QByteArray resp;
                resp += "HTTP/1.1 " + QByteArray::number(code) + " OK\r\n";
                resp += "Content-Type: application/json\r\n";
                resp += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
                resp += "Connection: close\r\n";
                resp += "\r\n";
                resp += body;
                sock->write(resp);
                sock->disconnectFromHost();
            });
        }
    }

private:
    QJsonObject load(const QString& path) const {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return QJsonObject{};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    QString examplesDir_;
    QTcpServer* server_ = nullptr;
    QList<QJsonObject> snapshots_;
    int snapshotCursor_ = 0;
    QList<RecordedAction> actions_;
    int snapshotStatusCode_ = 0;      // 0=不注入，正常返回快照
    QString snapshotStatusBody_;      // 注入状态码时返回的 body
};

// 从导航事件 spy 里收集某类事件是否出现过。
bool sawEvent(const QSignalSpy& spy, NavigationEventKind kind) {
    for (int i = 0; i < spy.count(); ++i) {
        const auto ev = qvariant_cast<p1::contracts::NavigationEvent>(spy.at(i).at(0));
        if (ev.kind == kind) return true;
    }
    return false;
}

} // namespace

class G6MockServiceTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        m_server = new MockServer(QStringLiteral(P1_G6_EXAMPLES_DIR), this);
        QVERIFY(m_server->listen());
    }

    void init() {
        m_client = new G6NavigationClient(this);
        m_client->setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(m_server->port())));
        // 每个用例重置注入状态码（上一个用例可能注入过 404/401/500）
        m_server->setSnapshotStatusCode(0);
    }

    void cleanup() {
        delete m_client;
        m_client = nullptr;
    }

    // ── 完整链路：planning → navigating → offroute(偏航) → 确认重算 → navigating(RouteUpdated) ──
    void fullSessionFlowWithReroute() {
        // 快照序列：ready(calculating→navigating) → awaiting_confirmation(confirmed 偏航) → replanned(重算后)
        m_server->setSnapshotSequence(
            {"ready.json", "awaiting_confirmation.json", "replanned.json"});

        QSignalSpy statusSpy(m_client, &G6NavigationClient::statusChanged);
        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);

        SessionOptions opts;
        opts.mode = "replay";
        opts.trajectoryId = "route_0_5m";
        opts.rerouteStrategy = "delayed";

        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        const std::uint64_t rid = m_client->start(opts, req);
        QVERIFY(rid > 0);

        // 1) 规划 → 导航：ready.json 是 navigating，应切到 Navigating 并发 RoutePlanApplied
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(sawEvent(eventSpy, NavigationEventKind::RoutePlanApplied), 5000);

        // 2) 偏航：awaiting_confirmation.json 是 deviation=confirmed → 应切到 OffRoute
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::OffRoute, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(sawEvent(eventSpy, NavigationEventKind::OffRouteDetected), 5000);

        // 3) 确认重算：客户端应已缓存 confirmation_id，requestReroute 触发 confirm_reroute，
        //    且下发的 confirmation_id 必须等于 G6 快照给出的编号（awaiting_confirmation.json 里的值）。
        m_client->requestReroute(p1::contracts::RerouteRequest{});
        const QString expectedConfirmId =
            QStringLiteral("4e6382cfc37e48ada9be480db9c07ea1:355");
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                for (const RecordedAction& a : m_server->actions()) {
                    if (a.action == "confirm_reroute" && a.confirmationId == expectedConfirmId) {
                        return true;
                    }
                }
                return false;
            }(),
            5000);

        // 4) 重算后：replanned.json 是新的 route_id → RouteUpdated + 回到 Navigating
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                // 已经历过 OffRoute，且最终 route_id 已变化（replanned 的 route_id）
                return sawEvent(eventSpy, NavigationEventKind::RouteUpdated);
            }(),
            5000);

        m_client->stop();
        QVERIFY(m_client->status() == NavigationStatus::Idle);
    }

    // ── 暂停 / 恢复下发动作 ──
    void pauseResumeActions() {
        m_server->setSnapshotSequence({"ready.json"});

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        // 1) 未暂停时 resume 应被拒绝（paused_ 为 false）
        QVERIFY(!m_client->resume());

        // 2) pause 下发 + 客户端进入暂停态：切换 mock 到 state=paused 的快照，
        //    使客户端轮询到 paused 后 paused_ 置 true
        QVERIFY(m_client->pause());
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                for (const RecordedAction& a : m_server->actions())
                    if (a.action == "pause") return true;
                return false;
            }(),
            5000);

        // 换成 paused 快照，让轮询回填 paused_=true
        QJsonObject pausedSnap = loadJson("ready.json");
        pausedSnap["state"] = "paused";
        m_server->setSnapshotObjects({pausedSnap});
        QTRY_VERIFY_WITH_TIMEOUT(m_client->paused() == true, 5000);

        // 3) 暂停后 resume 应成功，并下发 resume 动作
        QVERIFY(m_client->resume());
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                for (const RecordedAction& a : m_server->actions())
                    if (a.action == "resume") return true;
                return false;
            }(),
            5000);

        m_client->stop();
    }

    // ── 停止下发 stop 动作，且随后静默 ──
    void stopSendsActionAndSilences() {
        m_server->setSnapshotSequence({"ready.json"});

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);
        QSignalSpy snapSpy(m_client, &G6NavigationClient::snapshotUpdated);
        QSignalSpy statusSpy(m_client, &G6NavigationClient::statusChanged);

        m_client->stop();
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                for (const RecordedAction& a : m_server->actions())
                    if (a.action == "stop") return true;
                return false;
            }(),
            5000);

        // stop 后应有 NavigationStopped 事件、状态回到 Idle
        QVERIFY(m_client->status() == NavigationStatus::Idle);
        QVERIFY(sawEvent(eventSpy, NavigationEventKind::NavigationStopped));

        // 静默性：stop 时恰好发一次 statusChanged(→Idle) + 一次 NavigationStopped；
        // 之后轮询已停，即使 mock 还有候补快照，也不再收到 snapshotUpdated / statusChanged。
        const int snapCountAfterStop = snapSpy.count();
        const int statusCountAfterStop = statusSpy.count();
        // 等待一段超过轮询周期（500ms×3）的时间，确认没有新增回流
        QTest::qWait(1500);
        QCOMPARE(snapSpy.count(), snapCountAfterStop);
        QCOMPARE(statusSpy.count(), statusCountAfterStop);
        // 事件也仅多出 NavigationStopped 这一次停止相关事件，无后续偏航/引导等
        QCOMPARE(eventSpy.count(), 1);
    }

    // ── 多候选路线解析 + switch_route 下发 ──
    void alternativeRoutesParsedAndSwitch() {
        m_server->setSnapshotSequence({"ready_with_alternatives.json"});

        QSignalSpy altSpy(m_client, &G6NavigationClient::alternativeRoutesChanged);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        // 候选路线应被解析（3 条）
        QTRY_VERIFY_WITH_TIMEOUT(m_client->alternativeRoutes().size() == 3, 5000);
        QVERIFY(altSpy.count() >= 1);

        const QVector<RoutePlanRef> alts = m_client->alternativeRoutes();
        QCOMPARE(alts.size(), 3);
        QCOMPARE(alts[0].routeId, QStringLiteral("g4-http-alt-1"));

        // switchRoute 到第一条候选，应下发 switch_route action
        QVERIFY(m_client->switchRoute(alts[0].routeId));
        QTRY_VERIFY_WITH_TIMEOUT(
            [&]() {
                for (const RecordedAction& a : m_server->actions())
                    if (a.action == "switch_route" && a.routeId == "g4-http-alt-1") return true;
                return false;
            }(),
            5000);

        // switchRoute 到不在候选集的 route_id → 返回 false，不下发
        const int before = m_server->actions().size();
        QVERIFY(!m_client->switchRoute("not-a-route"));
        QCOMPARE(m_server->actions().size(), before);

        m_client->stop();
    }

    // ── 失败的 lifecycle=failed 应发 NavigationAborted + 错误信号 ──
    void failedLifecycleAborts() {
        // 构造 failed 快照（直接用 replanned.json 改写 lifecycle/state 不可行，加载后改字段）
        QJsonObject failedSnap = loadJson("ready.json");
        failedSnap["state"] = "navigating";
        failedSnap["lifecycle"] = "failed";
        failedSnap["message"] = "G6 内部错误：规划器崩溃";
        m_server->setSnapshotObjects({failedSnap});

        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);
        QSignalSpy errSpy(m_client, &G6NavigationClient::navigationErrorOccurred);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);

        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Idle, 5000);
        QVERIFY(sawEvent(eventSpy, NavigationEventKind::NavigationAborted));
        QVERIFY(errSpy.count() >= 1);
    }

    // ── 默认 baseUrl 必须带尾斜杠（防"8060api/..."非法路径回归）──
    void baseUrlDefaultHasTrailingSlash() {
        G6NavigationClient c;
        QVERIFY(c.baseUrl().toString().endsWith('/'));
    }

    // ── 快照 404：会话失效应报错并中止，而非静默卡死 ──
    void snapshot404Aborts() {
        m_server->setSnapshotSequence({"ready.json"});
        QSignalSpy errSpy(m_client, &G6NavigationClient::navigationErrorOccurred);
        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        // 注入 404（会话被服务端回收/重启）
        m_server->setSnapshotStatusCode(404);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Idle, 5000);
        QVERIFY(errSpy.count() >= 1);
        QVERIFY(sawEvent(eventSpy, NavigationEventKind::NavigationAborted));
    }

    // ── 快照 401：令牌失效应报错并中止 ──
    void snapshot401Aborts() {
        m_server->setSnapshotSequence({"ready.json"});
        QSignalSpy errSpy(m_client, &G6NavigationClient::navigationErrorOccurred);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        m_server->setSnapshotStatusCode(401, "{\"error\":{\"code\":\"UNAUTHORIZED\",\"message\":\"bad token\"}}");
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Idle, 5000);
        QVERIFY(errSpy.count() >= 1);
    }

    // ── 连续网络错误(500) 达阈值后按连接丢失中止 ──
    void repeatedNetworkErrorAborts() {
        m_server->setSnapshotSequence({"ready.json"});
        QSignalSpy errSpy(m_client, &G6NavigationClient::navigationErrorOccurred);
        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Navigating, 5000);

        // 注入 500（网络/服务错误）。轮询每 500ms 一次，10 次 ≈ 5s 内应中止。
        m_server->setSnapshotStatusCode(500);
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::Idle, 15000);
        QVERIFY(errSpy.count() >= 1);
        QVERIFY(sawEvent(eventSpy, NavigationEventKind::NavigationAborted));
    }

    // ── 暂停时处于 confirmed 偏航，应保留 OffRoute 而非被 paused 覆盖 ──
    void pausedKeepsOffRoute() {
        // 快照序列：navigating → confirmed 偏航（awaiting_confirmation）→ paused 且仍 confirmed
        QJsonObject pausedConfirmed = loadJson("awaiting_confirmation.json");
        pausedConfirmed["state"] = "paused";  // 暂停，但 deviation 仍 confirmed
        m_server->setSnapshotObjects({loadJson("ready.json"), loadJson("awaiting_confirmation.json"),
                                      pausedConfirmed, pausedConfirmed});

        QSignalSpy statusSpy(m_client, &G6NavigationClient::statusChanged);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        opts.rerouteStrategy = "delayed";
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        m_client->start(opts, req);

        // 先进入 OffRoute（confirmed 偏航）
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() == NavigationStatus::OffRoute, 5000);
        // 暂停态下的 confirmed 偏航仍应保持 OffRoute（不被 paused 覆盖成 Navigating）
        QTRY_VERIFY_WITH_TIMEOUT(m_client->paused() == true, 5000);
        QVERIFY(m_client->status() == NavigationStatus::OffRoute);
    }

    // ── routeCount 越界拒绝：报错但不发 NavigationAborted，且不建会话 ──
    void routeCountOutOfRangeRejected() {
        m_server->setSnapshotSequence({"ready.json"});
        QSignalSpy errSpy(m_client, &G6NavigationClient::navigationErrorOccurred);
        QSignalSpy eventSpy(m_client, &G6NavigationClient::navigationEventOccurred);

        SessionOptions opts;
        opts.trajectoryId = "route_0_5m";
        opts.routeCount = 9;  // 越界
        p1::contracts::RoutePlanRequest req;
        req.requestId = 1;
        const std::uint64_t rid = m_client->start(opts, req);
        QCOMPARE(rid, 0ull);
        QVERIFY(errSpy.count() >= 1);
        // 不应发 NavigationAborted（导航未开始）
        QVERIFY(!sawEvent(eventSpy, NavigationEventKind::NavigationAborted));
        // 状态仍 Idle（没进入 Planning）
        QVERIFY(m_client->status() == NavigationStatus::Idle);
    }

private:
    QJsonObject loadJson(const QString& name) {
        QFile f(QStringLiteral(P1_G6_EXAMPLES_DIR) + "/" + name);
        if (!f.open(QIODevice::ReadOnly)) return QJsonObject{};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    MockServer* m_server = nullptr;
    G6NavigationClient* m_client = nullptr;
};

QTEST_MAIN(G6MockServiceTests)
#include "G6MockServiceTests.moc"
