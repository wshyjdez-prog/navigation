// G6 导航引擎 HTTP 客户端适配层实现（4 号 · 第 4 次作业）。
#include "G6NavigationClient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QDateTime>

namespace p1::pal::g6 {

namespace {

constexpr std::uint64_t kPollIntervalMs = 500;   // 快照轮询间隔（联调期，可调）
constexpr int kHttpTimeoutMs = 5000;              // 网络超时（毫秒）
constexpr int kNetworkErrorThreshold = 10;        // 连续网络错误达此数判定连接丢失并中止
// 注：判定耗时不固定——连接立刻失败（拒绝/重置）时约 10*0.5s≈5s；若服务卡住不响应，
// 每次请求须等满 kHttpTimeoutMs(5s) 超时且期间不并发新请求，实际约 10*5s≈50s 才判定。

// G6 返回的错误 message 提取（用于 reason 字段）。
QString errorMessage(const QJsonObject& obj) {
    const QJsonObject err = obj.value("error").toObject();
    return err.value("message").toString(err.value("code").toString());
}

// 解析 G6 snapshot 的 timestamp（ISO8601）为 Unix 毫秒；失败返回当前墙钟。
std::int64_t parseG6Timestamp(const QJsonValue& v) {
    if (!v.isString()) return QDateTime::currentMSecsSinceEpoch();
    const QDateTime dt = QDateTime::fromString(v.toString(), Qt::ISODate);
    return dt.isValid() ? dt.toMSecsSinceEpoch() : QDateTime::currentMSecsSinceEpoch();
}

// 从建会话/动作失败的回复提取可读错误：优先 JSON 里的 error.message/code，
// 连接被拒等网络层错误没有 JSON 体，用 QNetworkReply::errorString() 兜底。
QString replyErrorMessage(const QNetworkReply* reply, const QJsonObject& obj) {
    const QString jsonMsg = errorMessage(obj);
    if (!jsonMsg.isEmpty()) {
        return jsonMsg;
    }
    if (reply && !reply->errorString().isEmpty()) {
        return reply->errorString();
    }
    return QStringLiteral("未知网络错误");
}

} // namespace

G6NavigationClient::G6NavigationClient(QObject* parent)
    : contracts::NavigationController(parent)
    , nam_(new QNetworkAccessManager(this))
    , pollTimer_(new QTimer(this)) {
    pollTimer_->setInterval(kPollIntervalMs);
    connect(pollTimer_, &QTimer::timeout, this, &G6NavigationClient::pollSnapshot);
}

G6NavigationClient::~G6NavigationClient() = default;

void G6NavigationClient::setBaseUrl(const QUrl& url) {
    baseUrl_ = url;
    if (!baseUrl_.path().endsWith('/')) {
        baseUrl_.setPath(baseUrl_.path() + '/');
    }
}

void G6NavigationClient::setToken(const QString& bearer) {
    token_ = bearer;
}

// ─────────────────────────────────────────────────────────────────────────────
// contracts::NavigationController 只读视图
// ─────────────────────────────────────────────────────────────────────────────
contracts::NavigationSnapshot G6NavigationClient::snapshot() const { return snap_; }
contracts::NavigationStatus G6NavigationClient::status() const { return status_; }
bool G6NavigationClient::paused() const { return paused_; }
std::uint64_t G6NavigationClient::navigationId() const { return navigationId_; }
std::uint64_t G6NavigationClient::currentRequestId() const { return currentRequestId_; }

// ─────────────────────────────────────────────────────────────────────────────
// 命令入口
// ─────────────────────────────────────────────────────────────────────────────
std::uint64_t G6NavigationClient::start(const contracts::RoutePlanRequest& request) {
    SessionOptions opts;
    opts.mode = "replay";
    opts.trajectoryId = QStringLiteral("route_0_5m");
    opts.playbackSpeed = 1.0;
    opts.rerouteStrategy = "immediate";
    return start(opts, request);
}

std::uint64_t G6NavigationClient::start(const SessionOptions& options,
                                        const contracts::RoutePlanRequest& request) {
    // 契约：非 Idle 时丢弃（须先 stop()）。
    if (status_ != contracts::NavigationStatus::Idle) {
        return 0;
    }
    // routeCount 越界（1~4 之外，含负数）静默忽略会导致调用方误以为多候选已生效；
    // 这里明确拒绝非法值（不含 0，0 表示用 G6 默认）。
    if (options.routeCount < 0 || options.routeCount > 4) {
        contracts::NavigationError error;
        error.code = contracts::NavigationErrorCode::PlanningFailed;
        error.message = QStringLiteral("routeCount 非法值 %1（须 0~4）").arg(options.routeCount);
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
        // 仅报错，不发 NavigationAborted：此时导航尚未开始（Idle），不存在"被中断的导航"，
        // 多发表面上似有一次导航中止，会让 UI 误判。
        return 0;
    }
    ++navigationId_;
    currentRequestId_ = 1;  // G6 无 requestId，本地自维护
    sessionId_.clear();
    confirmationId_.clear();
    currentManeuverId_.clear();
    nextGuidanceIndex_ = 0;
    currentRouteId_.clear();
    alternativeRoutes_.clear();
    g6EngineSession_ = 0;
    pendingRequests_ = 0;
    consecutiveNetworkErrors_ = 0;
    stopped_ = false;
    sessionStartWallMs_ = QDateTime::currentMSecsSinceEpoch();

    // 进入 Planning，发 NavigationStarted + RoutePlanningStarted
    status_ = contracts::NavigationStatus::Planning;
    paused_ = false;
    snap_ = contracts::NavigationSnapshot{};
    snap_.status = status_;
    snap_.navigationId = navigationId_;
    snap_.currentRequestId = currentRequestId_;
    snap_.dataVersion = options.networkVersion;
    snap_.updatedAtMs = sessionStartWallMs_;

    emit statusChanged(status_, paused_);
    emitEvent(contracts::NavigationEventKind::NavigationStarted, QStringLiteral("G6 会话创建"));
    emitEvent(contracts::NavigationEventKind::RoutePlanningStarted, QStringLiteral("向 G6 发起规划"));

    createSession(options, request);
    return currentRequestId_;
}

bool G6NavigationClient::pause() {
    if (status_ != contracts::NavigationStatus::Navigating &&
        status_ != contracts::NavigationStatus::OffRoute) {
        return false;
    }
    postAction(QJsonObject{{"action", "pause"}});
    return true;
}

bool G6NavigationClient::resume() {
    if (!paused_) {
        return false;
    }
    postAction(QJsonObject{{"action", "resume"}});
    return true;
}

void G6NavigationClient::stop() {
    if (status_ == contracts::NavigationStatus::Idle && stopped_) {
        return;  // 重复 stop / 从未 start：空操作
    }

    // 若已有会话号，向 G6 下发 stop（让服务端会话真正停止）
    if (!sessionId_.isEmpty()) {
        postAction(QJsonObject{{"action", "stop"}});
    }
    // 无论是否有会话号，本地立即进入终止静默态，停止轮询
    pollTimer_->stop();
    stopped_ = true;

    // 契约 ③：stop() 后只发一次 NavigationStopped，不再回调。
    status_ = contracts::NavigationStatus::Idle;
    paused_ = false;
    currentRequestId_ = 0;
    snap_.status = status_;
    snap_.route = std::nullopt;
    snap_.currentPosition = std::nullopt;
    snap_.remainingDistanceM = std::nullopt;
    snap_.remainingDurationSec = std::nullopt;
    snap_.guidance = std::nullopt;
    snap_.guidanceIndex = std::nullopt;
    snap_.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

    emit statusChanged(status_, paused_);
    emitEvent(contracts::NavigationEventKind::NavigationStopped, QStringLiteral("手动停止"));
    sessionId_.clear();
    confirmationId_.clear();
    currentManeuverId_.clear();
    currentRouteId_.clear();
    alternativeRoutes_.clear();
}

void G6NavigationClient::locationUpdated(const contracts::PositionSample& sample) {
    // G6 链路下定位由服务端提供，这里仅记录最新样本到快照（若当前无路线不做推进）。
    if (status_ == contracts::NavigationStatus::Idle ||
        status_ == contracts::NavigationStatus::Planning) {
        // 规划前只缓存，不改变状态
        snap_.currentPosition = sample;
    }
}

std::uint64_t G6NavigationClient::requestReroute(const contracts::RerouteRequest& request) {
    Q_UNUSED(request);
    if (status_ == contracts::NavigationStatus::Idle ||
        status_ == contracts::NavigationStatus::Arrived) {
        return 0;
    }
    if (confirmationId_.isEmpty()) {
        // 无待确认重算，没有可下发的动作，序号不应推进
        return currentRequestId_;
    }
    ++currentRequestId_;
    confirmReroute(confirmationId_);
    return currentRequestId_;
}

void G6NavigationClient::routeResultReady(const contracts::RoutePlanResult&) {}
void G6NavigationClient::routeFailed(std::uint64_t, contracts::NavigationErrorCode,
                                     const QString&) {}
void G6NavigationClient::arrived(std::uint64_t) {}
void G6NavigationClient::offRoute(std::uint64_t) {}

void G6NavigationClient::confirmReroute(const QString& confirmationId) {
    if (confirmationId.isEmpty()) return;
    postAction(QJsonObject{{"action", "confirm_reroute"},
                           {"confirmation_id", confirmationId}});
    // 确认已下发，清空待确认编号，避免重复确认导致 409
    confirmationId_.clear();
}

void G6NavigationClient::cancelReroute(const QString& confirmationId) {
    if (confirmationId.isEmpty()) return;
    postAction(QJsonObject{{"action", "cancel_reroute"},
                           {"confirmation_id", confirmationId}});
}

bool G6NavigationClient::switchRoute(const QString& routeId) {
    if (routeId.isEmpty() || sessionId_.isEmpty()) {
        return false;
    }
    // 仅当 routeId 在当前候选集中才允许切换（避免下发无效 route_id）。
    bool found = false;
    for (const contracts::RoutePlanRef& r : alternativeRoutes_) {
        if (r.routeId == routeId) {
            found = true;
            break;
        }
    }
    if (!found) {
        return false;
    }
    // G6 切换路线要求处于导航进行中（避免在规划/到达态误发）。
    if (status_ != contracts::NavigationStatus::Navigating &&
        status_ != contracts::NavigationStatus::OffRoute) {
        return false;
    }
    postAction(QJsonObject{{"action", "switch_route"}, {"route_id", routeId}});
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// HTTP 会话管理
// ─────────────────────────────────────────────────────────────────────────────
void G6NavigationClient::createSession(const SessionOptions& opts,
                                       const contracts::RoutePlanRequest& req) {
    const QUrl url(baseUrl_.toString() + QStringLiteral("api/v1/navigation/sessions"));
    sendJson(url, buildSessionBody(opts, req), "POST");
}

QJsonObject G6NavigationClient::buildSessionBody(
    const SessionOptions& opts,
    const contracts::RoutePlanRequest& req) const {
    // G6 的终点需要 edge_id + offset_m（有向边定位），而 req.destination 只有经纬度，
    // 因此 replay 模式终点由 SessionOptions.hasDestination/destLon/destLat 提供，
    // req 的经纬度在 G6 端点模型下暂不参与（联调报告说明）。
    Q_UNUSED(req);
    QJsonObject body;
    body["mode"] = opts.mode;
    body["reroute_strategy"] = opts.rerouteStrategy;
    if (!opts.trajectoryId.isEmpty()) {
        body["trajectory_id"] = opts.trajectoryId;
    }
    if (opts.playbackSpeed > 0) {
        body["playback_speed"] = opts.playbackSpeed;
    }
    if (!opts.algorithm.isEmpty()) {
        body["algorithm"] = opts.algorithm;
    }
    if (opts.routeCount >= 1 && opts.routeCount <= 4) {
        body["route_count"] = opts.routeCount;
    }
    if (!opts.networkVersion.isEmpty()) {
        body["network_version"] = opts.networkVersion;
    }
    if (opts.hasDestination) {
        QJsonObject dest;
        dest["coordinate"] = QJsonArray{opts.destLon, opts.destLat};
        dest["edge_id"] = static_cast<double>(opts.destEdgeId);
        dest["offset_m"] = opts.destOffsetM;
        body["destination"] = dest;
    }
    return body;
}

void G6NavigationClient::fetchSnapshot() {
    if (sessionId_.isEmpty() || stopped_) return;
    // 防堆积：上一个快照请求未返回前不重复发起
    if (pendingRequests_ > 0) return;

    const QUrl url(baseUrl_.toString() +
                   QStringLiteral("api/v1/navigation/sessions/") + sessionId_ +
                   QStringLiteral("/snapshot"));
    QNetworkRequest rq(url);
    rq.setTransferTimeout(kHttpTimeoutMs);
    if (!token_.isEmpty()) {
        rq.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    }
    const std::uint64_t gen = navigationId_;
    QNetworkReply* reply = nam_->get(rq);
    ++pendingRequests_;
    connect(reply, &QNetworkReply::finished, this, [this, gen]() {
        // 仅当仍是发起时的会话代际才减计数：stop 后立即 start 时，旧会话的迟到
        // 回调若继续 --pendingRequests_，会把新会话清零后的计数减成 -1，使防堆积失效一次。
        if (gen == navigationId_) {
            --pendingRequests_;
        }
        onSnapshotFetched(gen);
    });
}

void G6NavigationClient::postAction(const QJsonObject& action) {
    if (sessionId_.isEmpty()) return;
    const QUrl url(baseUrl_.toString() +
                   QStringLiteral("api/v1/navigation/sessions/") + sessionId_ +
                   QStringLiteral("/actions"));
    sendJson(url, action, "POST");
}

void G6NavigationClient::sendJson(const QUrl& url, const QJsonObject& body,
                                  const char* method) {
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    rq.setTransferTimeout(kHttpTimeoutMs);
    if (!token_.isEmpty()) {
        rq.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    }
    const bool isCreate = url.path().endsWith(QStringLiteral("/sessions"));
    const std::uint64_t gen = navigationId_;
    QNetworkReply* reply = nam_->sendCustomRequest(
        rq, QByteArray(method), QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (isCreate) {
        connect(reply, &QNetworkReply::finished, this, [this, gen]() {
            onSessionCreated(gen);
        });
    } else {
        connect(reply, &QNetworkReply::finished, this, [this, gen]() {
            onActionFinished(gen);
        });
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// 网络回调
// ─────────────────────────────────────────────────────────────────────────────
void G6NavigationClient::onSessionCreated(std::uint64_t navGen) {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    // 会话代际核对：stop 后立即 start 时，旧会话的建会话回复不得写入新会话
    if (navGen != navigationId_ || stopped_) {
        return;
    }

    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();

    if (code != 201) {
        // 建会话失败 → 中止（网络错误时用 errorString 兜底）
        const QString reason = replyErrorMessage(reply, obj);
        status_ = contracts::NavigationStatus::Idle;
        currentRequestId_ = 0;
        stopped_ = true;
        contracts::NavigationError error;
        error.code = contracts::NavigationErrorCode::PlanningFailed;
        error.message = reason;
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
        emit statusChanged(status_, paused_);
        emitEvent(contracts::NavigationEventKind::NavigationAborted,
                  QStringLiteral("G6 建会话失败: ") + reason);
        return;
    }

    sessionId_ = obj.value("session_id").toString();
    fetchSnapshot();
    pollTimer_->start();
}

void G6NavigationClient::onSnapshotFetched(std::uint64_t navGen) {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    // 会话代际核对 + 停止后静默：stop 后不再回流任何快照
    if (navGen != navigationId_ || stopped_) {
        return;
    }

    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
    if (code != 200) {
        // 会话失效类状态码（G6 会话仅存内存、服务重启即失效，最多 16 会话自动回收）：
        // 404 / 401 表示会话已不存在或令牌失效，继续轮询只会永远卡在最后状态，
        // 必须报错并中止。
        if (code == 404 || code == 401) {
            pollTimer_->stop();
            stopped_ = true;
            status_ = contracts::NavigationStatus::Idle;
            paused_ = false;
            currentRequestId_ = 0;
            snap_.status = status_;
            snap_.route = std::nullopt;
            snap_.guidance = std::nullopt;
            snap_.guidanceIndex = std::nullopt;
            snap_.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

            const QString reason = replyErrorMessage(reply, obj);
            contracts::NavigationError error;
            error.code = contracts::NavigationErrorCode::PlanningFailed;
            error.message = QStringLiteral("G6 会话失效(%1): %2").arg(code).arg(reason);
            error.timestampMs = QDateTime::currentMSecsSinceEpoch();
            error.navigationId = navigationId_;
            error.source = contracts::SourceKind::Real;
            emit navigationErrorOccurred(error);
            emit statusChanged(status_, paused_);
            emitEvent(contracts::NavigationEventKind::NavigationAborted,
                      QStringLiteral("G6 会话失效(%1): %2").arg(code).arg(reason));
            emit snapshotUpdated(snap_);
            return;
        }
        // 其余网络/服务错误：连续 N 次（=约 N*500ms）后按"连接丢失"报一次错并中止，
        // 避免断网每 0.5s 刷屏，也避免静默卡死。
        ++consecutiveNetworkErrors_;
        if (consecutiveNetworkErrors_ >= kNetworkErrorThreshold) {
            pollTimer_->stop();
            stopped_ = true;
            status_ = contracts::NavigationStatus::Idle;
            paused_ = false;
            currentRequestId_ = 0;
            snap_.status = status_;
            snap_.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

            contracts::NavigationError error;
            error.code = contracts::NavigationErrorCode::AbortedByLocationLost;
            error.message = QStringLiteral("G6 连接丢失（连续 %1 次网络错误）")
                                .arg(consecutiveNetworkErrors_);
            error.timestampMs = QDateTime::currentMSecsSinceEpoch();
            error.navigationId = navigationId_;
            error.source = contracts::SourceKind::Real;
            emit navigationErrorOccurred(error);
            emit statusChanged(status_, paused_);
            emitEvent(contracts::NavigationEventKind::NavigationAborted,
                      error.message);
            emit snapshotUpdated(snap_);
            return;
        }
        return;  // 未达阈值前静默，等下一轮轮询重试
    }
    // 快照恢复正常，清零连续错误计数
    consecutiveNetworkErrors_ = 0;
    applySnapshot(obj);
}

void G6NavigationClient::onActionFinished(std::uint64_t navGen) {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    if (navGen != navigationId_) {
        return;  // 旧会话动作回调丢弃
    }
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code >= 400) {
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        contracts::NavigationError error;
        error.code = mapErrorCode(obj.value("error").toObject().value("code").toString());
        error.message = replyErrorMessage(reply, obj);
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
    }
}

void G6NavigationClient::pollSnapshot() {
    fetchSnapshot();
}

// ─────────────────────────────────────────────────────────────────────────────
// 快照映射（详见 docs/G6-field-mapping.md）
// ─────────────────────────────────────────────────────────────────────────────
void G6NavigationClient::applySnapshot(const QJsonObject& snap) {
    const QString state = snap.value("state").toString();
    const QString lifecycle = snap.value("lifecycle").toString();
    const QJsonObject dev = snap.value("deviation").toObject();
    const QString deviation = dev.value("status").toString();
    const QJsonObject rr = snap.value("reroute").toObject();

    // ── 失败处理：lifecycle=failed 必须显式中止，不得静默改 Idle ──
    if (lifecycle == "failed") {
        pollTimer_->stop();
        stopped_ = true;
        status_ = contracts::NavigationStatus::Idle;
        paused_ = false;
        currentRequestId_ = 0;
        snap_.status = status_;
        snap_.route = std::nullopt;
        snap_.guidance = std::nullopt;
        snap_.guidanceIndex = std::nullopt;
        snap_.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

        contracts::NavigationError error;
        error.code = contracts::NavigationErrorCode::PlanningFailed;
        error.message = snap.value("message").toString(QStringLiteral("G6 导航失败"));
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
        emit statusChanged(status_, paused_);
        emitEvent(contracts::NavigationEventKind::NavigationAborted,
                  snap.value("message").toString(QStringLiteral("G6 导航失败")));
        emit snapshotUpdated(snap_);
        return;
    }

    // 缓存待确认重算 id（仅当非重复、且上次确认后清空才重新缓存）
    if (rr.value("waiting_confirmation").toBool()) {
        const QString cid = rr.value("confirmation_id").toString();
        if (!cid.isEmpty() && cid != confirmationId_) {
            confirmationId_ = cid;
        }
    } else if (rr.value("status").toString() == "idle") {
        confirmationId_.clear();
    }

    bool newPaused = false;
    const contracts::NavigationStatus newStatus =
        mapState(state, lifecycle, deviation, newPaused);

    // navigationId：优先取 G6 的 engine_session（映射文档第 2 节），否则保留本地累加值
    if (snap.value("engine_session").isDouble()) {
        g6EngineSession_ = static_cast<std::uint64_t>(snap.value("engine_session").toDouble());
        snap_.navigationId = g6EngineSession_;
    } else {
        snap_.navigationId = navigationId_;
    }

    snap_.status = newStatus;
    snap_.paused = newPaused;

    // 位置（含精度修正：用 confidence 近似，非 match_distance_m）
    if (!snap.value("position").isNull() && snap.value("position").isObject()) {
        snap_.currentPosition = mapPosition(snap.value("position").toObject());
    } else {
        snap_.currentPosition = std::nullopt;
    }

    // 路线（记录 route_id 用于 immediate 重算检测）
    if (!snap.value("active_route").isNull()) {
        snap_.route = mapRoute(snap.value("active_route").toObject());
    } else {
        snap_.route = std::nullopt;
    }

    // 多候选路线（12-17 新版：G4 DLL 多候选；alternative_routes 为候选数组，可能为空）。
    // 候选集变化（route_id 集合不一致）时发 alternativeRoutesChanged。
    const QJsonArray altArray = snap.value("alternative_routes").toArray();
    QVector<contracts::RoutePlanRef> newAlts = mapAlternativeRoutes(altArray);
    bool altsChanged = (newAlts.size() != alternativeRoutes_.size());
    if (!altsChanged) {
        for (int i = 0; i < newAlts.size(); ++i) {
            if (newAlts[i].routeId != alternativeRoutes_[i].routeId) {
                altsChanged = true;
                break;
            }
        }
    }
    alternativeRoutes_ = newAlts;

    // 剩余距离/时长
    snap_.remainingDistanceM =
        snap.value("remaining_distance_m").isDouble()
            ? std::optional<double>(snap.value("remaining_distance_m").toDouble())
            : std::nullopt;
    snap_.remainingDurationSec = std::nullopt;  // G6 不提供

    // 引导（去重：只有 maneuver.id 变化才更新 index 并发 guidanceUpdated）
    const QJsonObject guidance = snap.value("guidance").toObject();
    const QJsonObject nm = guidance.value("next_maneuver").toObject();
    bool guidanceChanged = false;
    if (!nm.isEmpty()) {
        const QString maneuverId = nm.value("id").toString();
        contracts::GuidanceInstruction gi = mapGuidance(guidance);
        if (gi.kind != contracts::GuidanceKind::Unknown || !gi.text.isEmpty()) {
            if (maneuverId != currentManeuverId_) {
                // 新的转向动作 → 分配新的单调 index
                currentManeuverId_ = maneuverId;
                gi.index = nextGuidanceIndex_++;
                guidanceChanged = true;
            } else {
                // 同一动作点：保持原 index（距离/文本可能变化，但 index 不变）
                gi.index = (nextGuidanceIndex_ > 0) ? nextGuidanceIndex_ - 1 : 0;
            }
            snap_.guidance = gi;
            snap_.guidanceIndex = gi.index;
        } else {
            snap_.guidance = std::nullopt;
            snap_.guidanceIndex = std::nullopt;
        }
    } else {
        snap_.guidance = std::nullopt;
        snap_.guidanceIndex = std::nullopt;
    }

    snap_.source = contracts::SourceKind::Real;
    // updatedAtMs：优先取 G6 的 timestamp（ISO8601 → ms），否则本机墙钟
    snap_.updatedAtMs = parseG6Timestamp(snap.value("timestamp"));

    // ── 路线更新检测：immediate 重算可能在两次轮询间完成，靠 route_id 变化补发 RouteUpdated ──
    const QString newRouteId = snap_.route ? snap_.route->routeId : QString();
    const bool routeChanged = (!newRouteId.isEmpty() && !currentRouteId_.isEmpty() &&
                               newRouteId != currentRouteId_ &&
                               newStatus == contracts::NavigationStatus::Navigating);
    const bool firstRoute = (currentRouteId_.isEmpty() && !newRouteId.isEmpty());
    if (firstRoute) {
        currentRouteId_ = newRouteId;
    } else if (routeChanged) {
        currentRouteId_ = newRouteId;
    }

    // 状态/暂停变化才发 statusChanged
    if (newStatus != status_ || newPaused != paused_) {
        const contracts::NavigationStatus prevStatus = status_;
        status_ = newStatus;
        paused_ = newPaused;
        emit statusChanged(status_, paused_);

        if (status_ == contracts::NavigationStatus::Arrived) {
            emitEvent(contracts::NavigationEventKind::Arrived,
                      snap.value("message").toString());
        } else if (status_ == contracts::NavigationStatus::OffRoute) {
            emitEvent(contracts::NavigationEventKind::OffRouteDetected,
                      dev.value("reason").toString());
        } else if (status_ == contracts::NavigationStatus::Navigating &&
                   prevStatus == contracts::NavigationStatus::OffRoute) {
            emitEvent(contracts::NavigationEventKind::RouteUpdated,
                      snap.value("message").toString());
        } else if (status_ == contracts::NavigationStatus::Navigating &&
                   prevStatus == contracts::NavigationStatus::Planning) {
            emitEvent(contracts::NavigationEventKind::RoutePlanApplied,
                      snap.value("message").toString());
        }
    } else if (routeChanged) {
        // 状态未变（一直 Navigating）但 route_id 变了 → immediate 重算漏采 OffRoute，
        // 补发 RouteUpdated
        emitEvent(contracts::NavigationEventKind::RouteUpdated,
                  snap.value("message").toString());
    }

    // 引导变化才发 guidanceUpdated（与注释一致）
    if (guidanceChanged && snap_.guidance) {
        emit guidanceUpdated(*snap_.guidance);
    }

    // 候选路线集变化通知（UI 据此刷新备选路线展示）
    if (altsChanged) {
        emit alternativeRoutesChanged(alternativeRoutes_);
    }

    emit snapshotUpdated(snap_);

    // 到达后停止轮询
    if (status_ == contracts::NavigationStatus::Arrived ||
        lifecycle == "stopped") {
        pollTimer_->stop();
    }
}

contracts::NavigationStatus G6NavigationClient::mapState(
    const QString& state, const QString& lifecycle, const QString& deviation,
    bool& outPaused) const {
    outPaused = false;

    if (lifecycle == "arrived" || state == "arrived") {
        return contracts::NavigationStatus::Arrived;
    }
    if (state == "stopped" || lifecycle == "stopped" || lifecycle == "failed") {
        return contracts::NavigationStatus::Idle;
    }
    if (state == "paused") {
        outPaused = true;
        // 暂停时若正处于"确认偏航"阶段（deviation=confirmed），应保留 OffRoute，
        // 而不是被 paused 覆盖成 Navigating——否则界面看不到偏航提示，恢复后才重现。
        if (deviation == "confirmed") {
            return contracts::NavigationStatus::OffRoute;
        }
        return contracts::NavigationStatus::Navigating;
    }
    if (state == "calculating" || state == "waiting_for_position") {
        return contracts::NavigationStatus::Planning;
    }
    if (state == "rerouting") {
        return contracts::NavigationStatus::OffRoute;
    }
    if (state == "navigating") {
        if (deviation == "confirmed") {
            return contracts::NavigationStatus::OffRoute;
        }
        // suspected / on_route / unknown 都仍是导航中
        return contracts::NavigationStatus::Navigating;
    }
    return contracts::NavigationStatus::Idle;
}

contracts::GuidanceInstruction G6NavigationClient::mapGuidance(
    const QJsonObject& guidance) const {
    const QJsonObject nm = guidance.value("next_maneuver").toObject();
    if (nm.isEmpty()) {
        return {};  // 到达/等待时 next_maneuver 为空
    }
    contracts::GuidanceInstruction gi;
    const QString kind = nm.value("kind").toString();
    // kind → GuidanceKind 分档（docs/G6-field-mapping.md 第 6 节）
    if (kind == "left") gi.kind = contracts::GuidanceKind::TurnLeft;
    else if (kind == "right") gi.kind = contracts::GuidanceKind::TurnRight;
    else if (kind == "uturn") gi.kind = contracts::GuidanceKind::UTurn;
    else if (kind == "straight" || kind == "continue") gi.kind = contracts::GuidanceKind::ContinueStraight;
    else if (kind == "arrive" || kind == "destination") gi.kind = contracts::GuidanceKind::ArriveDestination;
    else if (kind == "slight_left") gi.kind = contracts::GuidanceKind::SlightLeft;
    else if (kind == "slight_right") gi.kind = contracts::GuidanceKind::SlightRight;
    else if (kind == "sharp_left") gi.kind = contracts::GuidanceKind::SharpLeft;
    else if (kind == "sharp_right") gi.kind = contracts::GuidanceKind::SharpRight;
    else if (kind == "roundabout" || kind == "enter_roundabout") gi.kind = contracts::GuidanceKind::RoundaboutEnter;
    else if (kind == "exit_roundabout") gi.kind = contracts::GuidanceKind::RoundaboutExit;
    else if (kind == "merge") gi.kind = contracts::GuidanceKind::Merge;
    else gi.kind = contracts::GuidanceKind::Unknown;

    gi.text = nm.value("text").toString(nm.value("description").toString());
    gi.distanceToManeuverM = nm.value("distance_m").toDouble();
    // index 由 applySnapshot 根据 maneuver.id（turn:N）是否变化统一分配单调序号，
    // 这里不再固定写 0（否则语音桥接按 index 判"已播"会导致只播第一条）。
    gi.index = 0;
    return gi;
}

contracts::RoutePlanRef G6NavigationClient::mapRoute(const QJsonObject& route) const {
    contracts::RoutePlanRef ref;
    ref.routeId = route.value("route_id").toString();
    ref.dataVersion = route.value("network_version").toString();
    const QJsonObject meta = route.value("metadata").toObject();
    ref.totalDistanceM = meta.value("declared_distance_m").toDouble();
    const QJsonValue est = meta.value("estimated_time_s");
    ref.totalDurationSec = est.isDouble() ? est.toDouble() : 0.0;
    ref.source = contracts::SourceKind::Real;
    ref.requestId = currentRequestId_;

    // geometryRef：G6 折线坐标序列化为 [lon,lat,...] 紧凑字符串（不透明，格式待 3 号确认）
    const QJsonArray coords = route.value("coordinates").toArray();
    QString geom;
    for (const QJsonValue& v : coords) {
        const QJsonArray p = v.toArray();
        if (p.size() >= 2) {
            if (!geom.isEmpty()) geom += ';';
            geom += QString::number(p[0].toDouble(), 'f', 7) + ',' +
                    QString::number(p[1].toDouble(), 'f', 7);
        }
    }
    ref.geometryRef = geom;
    return ref;
}

QVector<contracts::RoutePlanRef> G6NavigationClient::mapAlternativeRoutes(
    const QJsonArray& alternatives) const {
    QVector<contracts::RoutePlanRef> result;
    result.reserve(alternatives.size());
    for (const QJsonValue& v : alternatives) {
        if (v.isObject()) {
            result.append(mapRoute(v.toObject()));
        }
    }
    return result;
}

contracts::PositionSample G6NavigationClient::mapPosition(const QJsonObject& pos) const {
    contracts::PositionSample sample;
    const QJsonArray coord = pos.value("coordinates").toArray();
    if (coord.size() >= 2) {
        sample.coordinate.crs = contracts::CoordinateSystem::WGS84;
        sample.coordinate.latitudeDeg = coord[1].toDouble();
        sample.coordinate.longitudeDeg = coord[0].toDouble();
    }
    if (pos.value("speed_mps").isDouble()) {
        sample.speedMps = pos.value("speed_mps").toDouble();
    }
    // heading 仅当 heading_valid 为真才可信（G6 语义：匹配道路方向非车头朝向）
    if (pos.value("heading_valid").toBool() && pos.value("heading_deg").isDouble()) {
        sample.bearingDeg = pos.value("heading_deg").toDouble();
    }
    // 精度：G6 无独立水平精度字段；match_distance_m 是 GPS 到匹配道路的残差、confidence 是匹配
    // 置信度（0~1），两者都不是定位精度，故 horizontalAccuracyM 保持空（不伪造）。
    sample.horizontalAccuracyM = std::nullopt;
    // 时间戳：G5 相对秒 + 会话起始墙钟；回放倍速会拉伸时间轴，直接把相对秒当真实秒换算
    // 会在 20× 回放时冲到未来，因此这里保留 G6 报告的 sample_timestamp_s 原值语义，
    // 转换为"会话起始 + floor(相对秒*1000)"仅作排序用（真实墙钟语义由 G6 侧维护，说明见报告）。
    const double relSec = pos.value("sample_timestamp_s").toDouble();
    sample.timestampMs = sessionStartWallMs_ + static_cast<std::int64_t>(relSec * 1000.0);
    sample.seq = static_cast<std::uint64_t>(pos.value("sequence").toDouble());
    sample.sessionId = navigationId_;
    sample.dataVersion = pos.value("network_version").toString();
    sample.source = contracts::SourceKind::Real;
    return sample;
}

contracts::NavigationErrorCode G6NavigationClient::mapErrorCode(
    const QString& g6Code) const {
    if (g6Code == "ROADNET_MISMATCH" || g6Code == "EVENT_CURSOR_INVALID") {
        return contracts::NavigationErrorCode::NoRouteAvailable;
    }
    // CONFIRMATION_EXPIRED 是"确认编号过期"——应提示刷新状态后重新确认，属一次失败，
    // 不是"无可用路线"，归 PlanningFailed（且不中止导航）。
    if (g6Code == "LIVE_SOURCE_NOT_CONFIGURED" || g6Code == "SERVICE_ERROR" ||
        g6Code == "CONFIRMATION_EXPIRED") {
        return contracts::NavigationErrorCode::PlanningFailed;
    }
    return contracts::NavigationErrorCode::PlanningFailed;
}

void G6NavigationClient::emitEvent(contracts::NavigationEventKind kind,
                                   const QString& reason) {
    contracts::NavigationEvent ev;
    ev.kind = kind;
    ev.status = status_;
    ev.paused = paused_;
    ev.timestampMs = QDateTime::currentMSecsSinceEpoch();
    ev.requestId = currentRequestId_;
    ev.navigationId = navigationId_;
    ev.reason = reason;
    ev.source = contracts::SourceKind::Real;
    emit navigationEventOccurred(ev);
}

} // namespace p1::pal::g6
