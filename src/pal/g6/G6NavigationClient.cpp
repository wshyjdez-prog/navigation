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

// G6 返回的错误 message 提取（用于 reason 字段）。
QString errorMessage(const QJsonObject& obj) {
    const QJsonObject err = obj.value("error").toObject();
    return err.value("message").toString(err.value("code").toString());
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
    ++navigationId_;
    currentRequestId_ = 1;  // G6 无 requestId，本地自维护
    sessionId_.clear();
    confirmationId_.clear();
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
    if (status_ == contracts::NavigationStatus::Idle) {
        return;  // 重复 stop 空操作
    }
    postAction(QJsonObject{{"action", "stop"}});
    pollTimer_->stop();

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
    // G6 的重算由服务端偏航判定驱动；delayed 策略下这里映射为"确认重算"。
    // request 的经纬度/终点在 G6 端点模型下由服务端维护，本适配层不自算（联调报告说明）。
    Q_UNUSED(request);
    if (status_ == contracts::NavigationStatus::Idle ||
        status_ == contracts::NavigationStatus::Arrived) {
        return 0;
    }
    ++currentRequestId_;
    if (!confirmationId_.isEmpty()) {
        confirmReroute(confirmationId_);
    }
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
}

void G6NavigationClient::cancelReroute(const QString& confirmationId) {
    if (confirmationId.isEmpty()) return;
    postAction(QJsonObject{{"action", "cancel_reroute"},
                           {"confirmation_id", confirmationId}});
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
    if (sessionId_.isEmpty()) return;
    const QUrl url(baseUrl_.toString() +
                   QStringLiteral("api/v1/navigation/sessions/") + sessionId_ +
                   QStringLiteral("/snapshot"));
    QNetworkRequest rq(url);
    if (!token_.isEmpty()) {
        rq.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    }
    QNetworkReply* reply = nam_->get(rq);
    connect(reply, &QNetworkReply::finished, this, &G6NavigationClient::onSnapshotFetched);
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
    if (!token_.isEmpty()) {
        rq.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    }
    QNetworkReply* reply = nam_->sendCustomRequest(
        rq, QByteArray(method), QJsonDocument(body).toJson(QJsonDocument::Compact));
    // 建会话/动作的完成在各自槽处理；这里用 onActionFinished 统一，建会话用 onSessionCreated。
    if (url.path().endsWith(QStringLiteral("/sessions"))) {
        connect(reply, &QNetworkReply::finished, this, &G6NavigationClient::onSessionCreated);
    } else {
        connect(reply, &QNetworkReply::finished, this, &G6NavigationClient::onActionFinished);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// 网络回调
// ─────────────────────────────────────────────────────────────────────────────
void G6NavigationClient::onSessionCreated() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();

    if (code != 201) {
        // 建会话失败 → 中止
        status_ = contracts::NavigationStatus::Idle;
        currentRequestId_ = 0;
        contracts::NavigationError error;
        error.code = contracts::NavigationErrorCode::PlanningFailed;
        error.message = errorMessage(obj);
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
        emit statusChanged(status_, paused_);
        emitEvent(contracts::NavigationEventKind::NavigationAborted,
                  QStringLiteral("G6 建会话失败: ") + errorMessage(obj));
        return;
    }

    sessionId_ = obj.value("session_id").toString();
    fetchSnapshot();
    pollTimer_->start();
}

void G6NavigationClient::onSnapshotFetched() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
    if (code != 200) {
        contracts::NavigationError error;
        error.code = contracts::NavigationErrorCode::PlanningFailed;
        error.message = errorMessage(obj);
        error.timestampMs = QDateTime::currentMSecsSinceEpoch();
        error.navigationId = navigationId_;
        error.source = contracts::SourceKind::Real;
        emit navigationErrorOccurred(error);
        return;
    }
    applySnapshot(obj);
}

void G6NavigationClient::onActionFinished() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    reply->deleteLater();
    // actions 结果通过下一次快照轮询统一反映；这里仅处理错误码。
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code >= 400) {
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        contracts::NavigationError error;
        error.code = mapErrorCode(obj.value("error").toObject().value("code").toString());
        error.message = errorMessage(obj);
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

    // 缓存待确认重算 id
    if (rr.value("waiting_confirmation").toBool()) {
        confirmationId_ = rr.value("confirmation_id").toString();
    } else if (rr.value("status").toString() == "idle") {
        confirmationId_.clear();
    }

    bool newPaused = false;
    const contracts::NavigationStatus newStatus =
        mapState(state, lifecycle, deviation, newPaused);

    snap_.status = newStatus;
    snap_.paused = newPaused;
    snap_.navigationId = navigationId_;

    // 位置
    if (!snap.value("position").isNull() && snap.value("position").isObject()) {
        snap_.currentPosition = mapPosition(snap.value("position").toObject());
    } else {
        snap_.currentPosition = std::nullopt;
    }

    // 路线
    if (!snap.value("active_route").isNull()) {
        snap_.route = mapRoute(snap.value("active_route").toObject());
    } else {
        snap_.route = std::nullopt;
    }

    // 剩余距离/时长
    snap_.remainingDistanceM =
        snap.value("remaining_distance_m").isDouble()
            ? std::optional<double>(snap.value("remaining_distance_m").toDouble())
            : std::nullopt;
    snap_.remainingDurationSec = std::nullopt;  // G6 不提供

    // 引导
    const QJsonObject guidance = snap.value("guidance").toObject();
    const QJsonObject nm = guidance.value("next_maneuver").toObject();
    if (!nm.isEmpty()) {
        contracts::GuidanceInstruction gi = mapGuidance(guidance);
        if (gi.kind != contracts::GuidanceKind::Unknown || !gi.text.isEmpty()) {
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
    snap_.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

    // 状态/暂停变化才发 statusChanged
    if (newStatus != status_ || newPaused != paused_) {
        const contracts::NavigationStatus prevStatus = status_;
        status_ = newStatus;
        paused_ = newPaused;
        emit statusChanged(status_, paused_);

        // 边沿事件：到达/偏航/路线更新
        if (status_ == contracts::NavigationStatus::Arrived) {
            emitEvent(contracts::NavigationEventKind::Arrived,
                      snap.value("message").toString());
        } else if (status_ == contracts::NavigationStatus::OffRoute) {
            emitEvent(contracts::NavigationEventKind::OffRouteDetected,
                      dev.value("reason").toString());
        } else if (status_ == contracts::NavigationStatus::Navigating &&
                   prevStatus == contracts::NavigationStatus::OffRoute) {
            // OffRoute → Navigating：重算后路线更新（G6 ROUTE_OK from=rerouting）
            emitEvent(contracts::NavigationEventKind::RouteUpdated,
                      snap.value("message").toString());
        } else if (status_ == contracts::NavigationStatus::Navigating &&
                   prevStatus == contracts::NavigationStatus::Planning) {
            // Planning → Navigating：首次规划采纳
            emitEvent(contracts::NavigationEventKind::RoutePlanApplied,
                      snap.value("message").toString());
        }
    }

    // 引导变化
    if (snap_.guidance) {
        emit guidanceUpdated(*snap_.guidance);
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
    gi.index = 0;  // G6 用字符串 id，P1 索引由快照层维护单调（简化：本轮置 0）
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
    // 水平精度：G6 无直接字段，用 match_distance_m（GPS 到匹配点残差）近似，非真正精度，
    // 语义差异在联调报告说明。
    if (pos.value("match_distance_m").isDouble()) {
        sample.horizontalAccuracyM = pos.value("match_distance_m").toDouble();
    }
    // 相对时间戳 → Unix ms（sessionStartWallMs_ + 相对秒*1000，映射表待确认项 3）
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
    if (g6Code == "ROADNET_MISMATCH" || g6Code == "CONFIRMATION_EXPIRED" ||
        g6Code == "EVENT_CURSOR_INVALID") {
        return contracts::NavigationErrorCode::NoRouteAvailable;
    }
    if (g6Code == "LIVE_SOURCE_NOT_CONFIGURED" || g6Code == "SERVICE_ERROR") {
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
