#pragma once
// G6 导航引擎 HTTP 客户端适配层（4 号 · 第 4 次作业）。
//
// 目标：把 G6 组交付的 HTTP 导航服务（协议 v1）接入 P1 工程，实现
// contracts::NavigationController 契约，从而替换掉第 3 次作业自研的
// NavigationStateMachine / OffRouteDetector / GuidanceGenerator 这套本地实现。
//
// 这样 5 号渲染、1 号语音、UI 均可零改动地消费同一契约（契约"替换点即插即换"的初衷）。
// 字段映射依据见 docs/G6-field-mapping.md。
//
// ════════════════════════════════════════════════════════════════════════════
// 与契约的语义差异（必须理解，联调报告同述）：
//   1. 状态模型：G6 用 state + lifecycle 双维度 + deviation.status 三段式偏航；
//      本适配层把它们规约到契约五态 + paused 子标志（见 mapState()）。
//   2. 偏航判定：G6 是服务端判定，P1 的 OffRouteDetector 不再被调用；
//      offRoute(locationSeq) 在本实现中不主动发起重算，只记录（G6 已内部处理）。
//   3. 线程模型：G6 是异步 HTTP，本适配层的 start/pause/resume/stop 都是**异步**的，
//      状态经 snapshot 轮询/事件流回流后再发 statusChanged（区别于本地状态机同步转换）。
//   4. 位置来源：由 G6 服务端（内置 G4 深圳路网 + G5 回放/live）提供，
//      P1 的 LocationAdapter/GeoClue2 不参与 G6 这条链路。
// ════════════════════════════════════════════════════════════════════════════
//
// 线程归属（对齐 NavigationController.h 文件头）：
//   - 本对象在 GUI 主线程创建；所有公共方法必须在同一线程调用。
//   - QNetworkAccessManager 的回调经 Qt 事件循环回投到本对象线程。
//   - 信号在本对象线程发出。
//
// 配置：通过 setBaseUrl()/setToken() 设置 G6 服务地址与可选 Bearer 令牌；
// 默认 http://127.0.0.1:8060/（尾斜杠必须保留，否则拼接出的路径缺分隔符），无令牌（本机受控联调）。
#include "contracts/NavigationController.h"
#include "contracts/NavigationTypes.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>

QT_BEGIN_NAMESPACE
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
QT_END_NAMESPACE

namespace p1::pal::g6 {

// 会话启动参数（对应 G6 POST /navigation/sessions 的请求体）。
struct SessionOptions {
    QString mode = "replay";            // replay | live
    QString trajectoryId;               // 回放轨迹 ID（replay 必填）
    double playbackSpeed = 1.0;         // 回放倍率 0.25~20；live 忽略
    QString rerouteStrategy = "immediate"; // immediate | delayed | smart
    QString algorithm;                  // 规划算法，空则用 G6 默认双向 A*
    int routeCount = 0;                 // 期望路线数 0~4；0=用 G6 默认（新版默认 2）；越界在 start() 拒绝
    QString networkVersion;             // 可选，校验客户端路网版本
    // 自定义终点（有向边 + offset；缺省时回放用轨迹末点、实时必填）。
    bool hasDestination = false;
    double destLon = 0.0;
    double destLat = 0.0;
    std::int64_t destEdgeId = 0;
    double destOffsetM = 0.0;
};

// G6 导航引擎 HTTP 客户端：实现 contracts::NavigationController。
class G6NavigationClient : public contracts::NavigationController {
    Q_OBJECT
public:
    explicit G6NavigationClient(QObject* parent = nullptr);
    ~G6NavigationClient() override;

    // ── 配置 ──────────────────────────────────────────────────────────
    void setBaseUrl(const QUrl& url);        // 默认 http://127.0.0.1:8060/（无尾斜杠时自动补齐）
    void setToken(const QString& bearer);    // 可选 Bearer 令牌；空则不发送 Authorization
    QUrl baseUrl() const { return baseUrl_; }

    // ── contracts::NavigationController 实现 ─────────────────────────
    contracts::NavigationSnapshot snapshot() const override;
    contracts::NavigationStatus status() const override;
    bool paused() const override;
    std::uint64_t navigationId() const override;
    std::uint64_t currentRequestId() const override;

    // 开始一次导航（异步）：Idle → Planning，随后轮询 G6 会话状态。
    // options 描述 G6 会话参数；RoutePlanRequest 里的经纬度在此仅作记录（可选）。
    std::uint64_t start(const contracts::RoutePlanRequest& request) override;
    std::uint64_t start(const SessionOptions& options,
                        const contracts::RoutePlanRequest& request);

    bool pause() override;
    bool resume() override;
    void stop() override;

    // 定位样本入口：G6 链路下由服务端提供定位，本方法仅记录最新样本供诊断，
    // 不驱动状态（G6 内部已通过 G4/G5 闭环）。保留以对齐契约。
    void locationUpdated(const contracts::PositionSample& sample) override;

    // 主动重算：映射到 G6 的 confirm_reroute / switch_route 语义受限，
    // 这里仅发起一次快照刷新并回填 requestId；G6 重算由服务端偏航判定驱动。
    std::uint64_t requestReroute(const contracts::RerouteRequest& request) override;

    // 以下回流入口在 G6 链路中不使用（结果由 snapshot 轮询统一回流），
    // 保留为空实现以对齐抽象契约。
    void routeResultReady(const contracts::RoutePlanResult& result) override;
    void routeFailed(std::uint64_t requestId,
                     contracts::NavigationErrorCode code,
                     const QString& message) override;
    void arrived(std::uint64_t locationSeq) override;
    void offRoute(std::uint64_t locationSeq) override;

    // ── G6 专属：动作下发（供 UI/测试显式触发，可选）────────────────
    void confirmReroute(const QString& confirmationId);
    void cancelReroute(const QString& confirmationId);

    // ── G6 多候选路线（12-17 新版，G4 DLL）─────────────────────────
    // 候选路线来自 G6 snapshot 的 alternative_routes（切到主路线可用的替代路线）。
    // alternativeRoutesChanged 在候选集变化时发出；替代路线为 G6 服务端给出的
    // RoutePlanRef 快照，UI 据此渲染备选并调用 switchRoute() 切换。
    QVector<contracts::RoutePlanRef> alternativeRoutes() const { return alternativeRoutes_; }
    // 切换 active_route 到指定候选路线（对应 G6 {action:"switch_route", route_id}）。
    // 仅当 routeId 在当前候选集中且处于导航中时下发；否则静默忽略并返回 false。
    bool switchRoute(const QString& routeId);

signals:
    // 候选路线集发生变化（规则：route_id 集合与上一快照不一致时发出）。
    void alternativeRoutesChanged(const QVector<contracts::RoutePlanRef>& routes);

private slots:
    void onSessionCreated(std::uint64_t navGen);       // 201 建会话成功（navGen 为发起时会话代际）
    void onSnapshotFetched(std::uint64_t navGen);      // 快照回调（核对会话代际 + 停止静默）
    void onActionFinished(std::uint64_t navGen);       // actions 回调（核对会话代际）
    void pollSnapshot();           // 定时轮询快照

private:
    void createSession(const SessionOptions& opts, const contracts::RoutePlanRequest& req);
    QJsonObject buildSessionBody(const SessionOptions& opts,
                                 const contracts::RoutePlanRequest& req) const;
    void fetchSnapshot();
    void postAction(const QJsonObject& action);

    // 映射（详见 docs/G6-field-mapping.md）
    void applySnapshot(const QJsonObject& snap);
    contracts::NavigationStatus mapState(const QString& state,
                                         const QString& lifecycle,
                                         const QString& deviationStatus,
                                         bool& outPaused) const;
    contracts::GuidanceInstruction mapGuidance(const QJsonObject& guidance) const;
    contracts::RoutePlanRef mapRoute(const QJsonObject& activeRoute) const;
    QVector<contracts::RoutePlanRef> mapAlternativeRoutes(const QJsonArray& alternatives) const;
    contracts::PositionSample mapPosition(const QJsonObject& position) const;
    contracts::NavigationErrorCode mapErrorCode(const QString& g6Code) const;

    void emitEvent(contracts::NavigationEventKind kind,
                   const QString& reason = QStringLiteral("G6"));

    // 网络辅助
    void sendJson(const QUrl& url, const QJsonObject& body, const char* method);

private:
    QNetworkAccessManager* nam_;
    QTimer* pollTimer_;

    QUrl baseUrl_{QStringLiteral("http://127.0.0.1:8060/")};
    QString token_;

    // 会话状态
    QString sessionId_;                // G6 会话 ID
    std::uint64_t navigationId_ = 0;   // P1 侧会话标识（每次 start 递增）
    std::uint64_t currentRequestId_ = 0;
    std::uint64_t g6EngineSession_ = 0; // G6 快照 engine_session（映射 navigationId，见字段映射）

    // 最新映射后的本地视图
    contracts::NavigationSnapshot snap_;
    contracts::NavigationStatus status_ = contracts::NavigationStatus::Idle;
    bool paused_ = false;

    // 待确认重算的 confirmation_id（delayed 策略）
    QString confirmationId_;

    // 起始墙钟（相对时间戳 → Unix ms 换算基准，映射表待确认项 3）
    std::int64_t sessionStartWallMs_ = 0;

    // 引导去重：G6 maneuver.id（turn:N）→ 本地单调 index 的映射，及当前已播 index
    QString currentManeuverId_;
    std::uint32_t nextGuidanceIndex_ = 0;

    // 当前路线 id（用于检测 immediate 重算漏采 OffRoute 时仍发 RouteUpdated）
    QString currentRouteId_;

    // 多候选路线（映射自 G6 snapshot 的 alternative_routes，含 route_id/+algorithm_used 等）
    QVector<contracts::RoutePlanRef> alternativeRoutes_;

    // 在途请求计数（防堆积）
    int pendingRequests_ = 0;

    // 连续网络错误计数（达阈值判定连接丢失并中止，见 kNetworkErrorThreshold）
    int consecutiveNetworkErrors_ = 0;

    // 停止后静默标志：stop() 后到下一次 start() 前，所有在途回调一律丢弃
    bool stopped_ = true;
};

} // namespace p1::pal::g6
