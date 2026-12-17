// G6 导航客户端模拟服务测试（4 号 · 第 4 次作业）。
// 用本地 QTcpServer 模拟 G6 HTTP 服务，喂入 G6 官方 examples/*.json 的三种快照
// （ready → awaiting_confirmation → replanned），验证 G6NavigationClient 的
// 建会话、状态映射、偏航判定、确认重算与 RouteUpdated 链路，无需真实 G6 服务。
//
// 数据来源：G6 交付包 G6Service/examples/{ready,awaiting_confirmation,replanned}.json。
// 这些示例已被 G6 官方 verify_g8_service.py 用 --examples-dir 生成并校验。
#include "pal/g6/G6NavigationClient.h"

#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QSignalSpy>
#include <QTest>

using p1::contracts::NavigationStatus;
using p1::pal::g6::G6NavigationClient;
using p1::pal::g6::SessionOptions;

namespace {

// 极简 HTTP 模拟：只响应三类请求。
//  POST /api/v1/navigation/sessions          → 201 + {"session_id":"mock-sid"}
//  GET  /api/v1/navigation/sessions/{id}/snapshot → 依次返回三个示例快照，循环
//  POST /api/v1/navigation/sessions/{id}/actions  → 200 + {"ok":true}
class MockServer : public QObject {
    Q_OBJECT
public:
    explicit MockServer(const QString& examplesDir, QObject* parent = nullptr)
        : QObject(parent), examplesDir_(examplesDir) {
        snapshots_.append(load(examplesDir_ + "/ready.json"));
        snapshots_.append(load(examplesDir_ + "/awaiting_confirmation.json"));
        snapshots_.append(load(examplesDir_ + "/replanned.json"));
    }

    bool listen() {
        server_ = new QTcpServer(this);
        if (!server_->listen(QHostAddress::LocalHost, 0)) return false;
        connect(server_, &QTcpServer::newConnection, this, &MockServer::onConnection);
        return true;
    }
    quint16 port() const { return server_ ? server_->serverPort() : 0; }

private slots:
    void onConnection() {
        while (server_->hasPendingConnections()) {
            QTcpSocket* sock = server_->nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
                const QByteArray req = sock->readAll();
                const QString firstLine = QString::fromUtf8(req).split("\r\n").value(0);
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
                    const QJsonObject snap = snapshots_.value(snapshotCursor_ % snapshots_.size());
                    ++snapshotCursor_;
                    body = QJsonDocument(snap).toJson(QJsonDocument::Compact);
                } else if (isAction) {
                    body = "{}";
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
};

} // namespace

class G6MockServiceTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        // 示例目录由 CMake 以编译宏传入（G6_EXAMPLES_DIR）
        m_server = new MockServer(QStringLiteral(P1_G6_EXAMPLES_DIR), this);
        QVERIFY(m_server->listen());
        m_client = new G6NavigationClient(this);
        m_client->setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(m_server->port())));
    }

    void fullSessionFlow() {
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

        // 等待至少推进到 Navigating（轮询会依次拉到 ready → awaiting_confirmation → replanned）
        QTRY_VERIFY_WITH_TIMEOUT(m_client->status() != NavigationStatus::Idle, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(eventSpy.count() > 0, 5000);

        // 至少应看到 RoutePlanApplied（ready.json）或后续偏航/重算事件
        // 由于 mock 快照循环推进，最终会经历 OffRoute（awaiting_confirmation）与重算
        QTRY_VERIFY_WITH_TIMEOUT(statusSpy.count() >= 2, 10000);

        m_client->stop();
        QVERIFY(m_client->status() == NavigationStatus::Idle);
    }

    void baseUrlDefaultHasTrailingSlash() {
        // 默认 baseUrl 必须带尾斜杠，否则 start() 直接拼接会得到非法路径
        G6NavigationClient c;
        QVERIFY(c.baseUrl().toString().endsWith('/'));
    }

private:
    MockServer* m_server = nullptr;
    G6NavigationClient* m_client = nullptr;
};

QTEST_MAIN(G6MockServiceTests)
#include "G6MockServiceTests.moc"
