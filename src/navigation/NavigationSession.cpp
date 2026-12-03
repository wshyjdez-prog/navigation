// 4 号第 3 次作业：导航会话封装实现（见头文件设计说明）。
#include "navigation/NavigationSession.h"

#include "navigation/RouteTrackBuilder.h"

namespace p1::navigation {

using p1::contracts::LocationSource;
using p1::contracts::LocationStatus;
using p1::contracts::NavigationStatus;
using p1::contracts::RoutePlanRequest;

namespace {
// 与 MockLocationSource::isRunning（私有）等价：运行中 = Starting/Active/NoFix。
bool mockRunning(const MockLocationSource& mock) {
    switch (mock.status()) {
    case LocationStatus::Starting:
    case LocationStatus::Active:
    case LocationStatus::NoFix:
        return true;
    default:
        return false;
    }
}
} // namespace

NavigationSession::NavigationSession(QObject* parent)
    : QObject(parent),
      controller_(this),
      bridge_(&controller_, this),
      mock_(this) {
    // 默认规划器：StubRoutePlanner（确定性桩）包在引导注入装饰器里——折线重载
    // 经装饰器把 GuidanceGenerator 的真实引导写进规划结果；3 号真实规划器经
    // usePlanner() 替换（如需引导注入，调用方包同一装饰器，装饰器属公共件）。
    defaultPlanner_ = new GuidanceRoutePlanner(new StubRoutePlanner());
    bridge_.attachPlanner(defaultPlanner_);

    // 默认定位来源：内部 Mock 源。
    controller_.attachLocationSource(&mock_);

    // ── 信号原样转发（装配层零加工） ─────────────────────────────────────────
    connect(&controller_, &p1::contracts::NavigationController::statusChanged,
            this, &NavigationSession::statusChanged);
    connect(&controller_, &p1::contracts::NavigationController::navigationEventOccurred,
            this, &NavigationSession::navigationEventOccurred);
    connect(&controller_, &p1::contracts::NavigationController::guidanceUpdated,
            this, &NavigationSession::guidanceUpdated);
    connect(&controller_, &p1::contracts::NavigationController::snapshotUpdated,
            this, &NavigationSession::snapshotUpdated);
    connect(&controller_, &p1::contracts::NavigationController::navigationErrorOccurred,
            this, &NavigationSession::navigationErrorOccurred);
    connect(&controller_, &p1::contracts::NavigationController::mapMatchRequested,
            this, &NavigationSession::mapMatchRequested);
    connect(&mock_, &MockLocationSource::replayFinished,
            this, &NavigationSession::replayFinished);

    // ── 内置偏离量/沿程源（方案 B 过渡，见头文件说明） ───────────────────────
    // ① 自动应答：状态机发出 mapMatchRequested 时，若开启且已知当前路线折线，
    //    用 RouteDeviationCalculator 算点到折线投影并回填 mapMatchReady——
    //    distanceToRouteM（偏航/回归判定）与 alongRouteDistanceM（引导推进/
    //    剩余距离/到达判定，2026-12-03 二次修复：此前只填横向偏离，真实流程
    //    无沿程证据，到不了"到达"、剩余距离与转向提示不更新）。无已知路线时
    //    不应答——状态机按"无证据"处理。
    connect(&controller_, &p1::contracts::NavigationController::mapMatchRequested,
            this, [this](const p1::contracts::MapMatchRequest& request) {
        if (!builtinDeviation_ || !deviation_.hasRoute()) return;
        const auto projection = deviation_.projectOntoRoute(request.position);
        if (!projection.has_value()) return;
        p1::contracts::MapMatchResult result;
        result.requestId = request.requestId;
        result.locationSeq = request.locationSeq;
        result.distanceToRouteM = projection->deviationM;
        result.alongRouteDistanceM = projection->alongRouteDistanceM;
        controller_.mapMatchReady(result);
    });
    // ② 偏航重算的几何连续性（2026-12-03 二次修复，再修 ③）：偏航触发重算时，
    //    默认桩/演示路径下的规划器本身返回的路线无几何（stub 只有起终点直线）。
    //    会话在 **RerouteRequested 时**（规划结果回来之前）就按"偏航点 → 回连垂足
    //    → 原路线剩余部分"合成回连折线（rerouteConnectBackPolyline）并 setPolyline
    //    交给装饰器——这样重算结果回来时装饰器经折线注入生成**中文引导**，且
    //    totalDistanceM 按回连折线累计弧长算（与沿程推进同一基准）。此前在
    //    RouteUpdated 时才合成，状态机 route_ 仍是 stub 直线距离，剩余距离偏小、
    //    拐弯路线会提前判到达（再修 ③，2026-12-03）。
    //    合成折线同时接入内置偏离量/沿程源（同一条折线，偏航可再次触发）。
    connect(&controller_, &p1::contracts::NavigationController::navigationEventOccurred,
            this, [this](const p1::contracts::NavigationEvent& event) {
        if (event.kind != p1::contracts::NavigationEventKind::RerouteRequested) return;
        if (!builtinDeviation_ || routeBasis_.size() < 2) return;
        const auto pos = controller_.snapshot().currentPosition;
        if (!pos.has_value()) return;
        const auto polyline = rerouteConnectBackPolyline(routeBasis_, pos->coordinate);
        if (polyline.size() < 2) return;
        // 交给装饰器：重算结果回来时经折线注入生成中文引导 + 弧长口径 totalDistanceM。
        if (defaultPlanner_ != nullptr) defaultPlanner_->setPolyline(polyline);
        // 内置偏离量/沿程源同步同一折线（偏航可再次触发）。
        if (deviation_.setRoute(polyline)) routeBasis_ = polyline;
    });
}

NavigationSession::~NavigationSession() = default;

bool NavigationSession::usePlanner(p1::contracts::RoutePlanner* planner) {
    if (planner == nullptr) return false;
    if (bridge_.inFlightCount() != 0 || controller_.currentRequestId() != 0) return false;
    bridge_.attachPlanner(planner); // 桥取得所有权；替换语义（旧默认规划器被回收）
    // 默认规划器（引导注入装饰器）已随替换退役：折线重载此后不可用（返回 0），
    // 引导注入由调用方把新规划器包进 GuidanceRoutePlanner（装饰器为公共件）。
    defaultPlanner_ = nullptr;
    return true;
}

bool NavigationSession::loadTrack(FixedTrack track) {
    if (mode_ != LocationMode::Mock) return false;
    return mock_.setTrack(std::move(track));
}

std::uint64_t NavigationSession::startSimulated(const RoutePlanRequest& request,
                                                FixedTrack track) {
    if (mode_ != LocationMode::Mock) return 0;
    if (!track.frames.empty()) { // 空轨迹 = 沿用已加载轨迹
        if (mockRunning(mock_)) return 0;
        if (!mock_.setTrack(std::move(track))) return 0;
    }
    // 新开程即新路线：清除可能残留的旧折线（一次性注入的兜底——未消费的折线
    // 不得注入到新路线，2026-12-02 修复）。折线重载路径不经此处清折线。
    if (defaultPlanner_ != nullptr) defaultPlanner_->clearPolyline();
    deviation_.clearRoute(); // 同口径：旧路线折线不再作为偏离量证据
    routeBasis_.clear();     // 本趟路线基准失效（重算不再按旧折线合成）
    const std::uint64_t requestId = controller_.start(request);
    if (requestId == 0) return 0;
    mock_.start();
    return requestId;
}

std::uint64_t NavigationSession::startSimulated(
    const RoutePlanRequest& request,
    const std::vector<p1::contracts::GeoCoordinate>& routePolyline) {
    // 无自备轨迹：折线等距采样自建回放轨迹（见下一重载注释）。
    return startSimulated(request, routePolyline, FixedTrack{});
}

std::uint64_t NavigationSession::startSimulated(
    const RoutePlanRequest& request,
    const std::vector<p1::contracts::GeoCoordinate>& routePolyline, FixedTrack track) {
    if (mode_ != LocationMode::Mock) return 0;
    // ① 折线 → 回放轨迹（自备轨迹为空时；非法折线直接拒绝，不静默——
    //    自备轨迹路径同样要求折线合法，因为折线是引导与偏离量/沿程的基准）。
    if (track.frames.empty()) {
        const auto built = RouteTrackBuilder::buildFromPolyline(
            routePolyline, RouteTrackOptions{}, QStringLiteral("route-sim"));
        if (!built.has_value()) return 0;
        track = *built;
    }
    // ② 折线 → 引导注入（默认规划器路径；无在途请求时才可设置，与 start 顺序
    //    天然满足：此时回放未启动、规划未发起）。折线为一次性注入（首次规划
    //    回流消费后失效，偏航重算由装饰器合成回连折线，见 GuidanceRoutePlanner）。
    if (defaultPlanner_ == nullptr) return 0; // 已 usePlanner 换真实规划器
    if (bridge_.inFlightCount() != 0 || controller_.currentRequestId() != 0) return 0;
    defaultPlanner_->setPolyline(routePolyline);
    // 方案 B：同一折线也是内置偏离量/沿程计算的"当前路线"与本趟路线基准
    // （一折线多用途：引导注入 + 偏离量/沿程证据 + 重算回连合成依据——换路线
    // 后经 RouteUpdated 由会话合成回连折线，见构造函数 ②）。
    deviation_.setRoute(routePolyline);
    routeBasis_ = routePolyline;
    // ③ 内联开程（不走会清折线的 FixedTrack 重载）：装载轨迹 → start → 回放。
    if (!track.frames.empty()) {
        if (mockRunning(mock_)) return 0;
        if (!mock_.setTrack(track)) return 0;
    }
    const std::uint64_t requestId = controller_.start(request);
    if (requestId == 0) {
        defaultPlanner_->clearPolyline(); // start 被拒：撤回折线，不留给下一次
        return 0;
    }
    mock_.start();
    return requestId;
}

std::uint64_t NavigationSession::start(const RoutePlanRequest& request) {
    // 与 startSimulated(FixedTrack) 同口径：新开程 = 新路线，旧折线不得注入。
    if (defaultPlanner_ != nullptr) defaultPlanner_->clearPolyline();
    deviation_.clearRoute();
    routeBasis_.clear();
    return controller_.start(request);
}

bool NavigationSession::pause() {
    // 先停发帧（偏航/推进的输入源），再暂停引导推进（仅导航相关状态有效）。
    const bool replay = mock_.pause();
    bool nav = false;
    const NavigationStatus s = controller_.status();
    if ((s == NavigationStatus::Navigating || s == NavigationStatus::OffRoute) &&
        !controller_.paused()) {
        nav = controller_.pause();
    }
    return replay || nav;
}

bool NavigationSession::resume() {
    // 反序：先恢复引导推进，再恢复发帧（保证恢复后首帧立即参与推进）。
    bool nav = false;
    if (controller_.paused()) nav = controller_.resume();
    const bool replay = mock_.resume();
    return nav || replay;
}

void NavigationSession::stop() {
    mock_.stop();
    controller_.stop();
    deviation_.clearRoute(); // 导航结束：路线不再有效，偏离量证据随路线失效
}

bool NavigationSession::setSpeed(double factor) {
    if (mode_ != LocationMode::Mock) return false;
    return mock_.setSpeed(factor);
}

double NavigationSession::speed() const { return mock_.speed(); }

bool NavigationSession::seekTo(std::uint64_t trackFrame) {
    if (mode_ != LocationMode::Mock) return false;
    return mock_.seekTo(trackFrame);
}

bool NavigationSession::stepOnce() {
    if (mode_ != LocationMode::Mock) return false;
    return mock_.stepOnce();
}

bool NavigationSession::setSource(LocationMode mode, LocationSource* external) {
    if (mode == mode_ && mode == LocationMode::Mock) return false; // 无改动
    if (mode == LocationMode::External && external == nullptr) return false;
    if (mode == mode_ && mode == LocationMode::External && external == externalSource_)
        return false; // 同源重复接线

    if (mode == LocationMode::External) {
        mock_.stop(); // 防双源并发发帧（sessionId 语义按源独立，混流会互相污染）
        externalSource_ = external;
    } else {
        externalSource_ = nullptr; // 仅解除接线；外部源由调用方处置（契约 ② 解耦常开）
    }
    mode_ = mode;
    controller_.attachLocationSource(mode == LocationMode::Mock ? &mock_ : external);
    return true;
}

void NavigationSession::mapMatchReady(const p1::contracts::MapMatchResult& result) {
    controller_.mapMatchReady(result);
}

NavigationStatus NavigationSession::status() const { return controller_.status(); }
bool NavigationSession::paused() const { return controller_.paused(); }
std::uint64_t NavigationSession::navigationId() const { return controller_.navigationId(); }
p1::contracts::NavigationSnapshot NavigationSession::snapshot() const {
    return controller_.snapshot();
}

} // namespace p1::navigation
