#pragma once
// 4 号第 3 次作业：导航会话封装（任务书"模拟导航演示"的应用侧落点）。
//
// 职责：把既有交付件装配成一条可驱动的数据流——
//   路线请求 → RoutePlanner（AsyncPlannerBridge 后台线程）→ 状态机采纳
//   → 定位源（Mock 回放 / 外部源如 GeoClue2）→ locationUpdated
//   → 匹配结果回流（3 号 MapMatcher，经 mapMatchRequested/mapMatchReady）
//   → 状态机推进 → snapshotUpdated/guidanceUpdated 供 UI（5 号）消费。
//
// 设计约束：
//   - 本类只做装配与转发，不新增任何导航行为：五态转换、偏航判定、重算去重
//     全部在 NavigationStateMachine（契约第 ⑤⑥ 节）；回放语义在 MockLocationSource；
//     线程模型在 AsyncPlannerBridge。
//   - 偏离量/沿程来源（方案 B 过渡，2026-12-03）：既定分工归 3 号（MapMatcher 的
//     distanceToRouteM / alongRouteDistanceM），但其 FMM 实现不填这两个值且单次
//     约 47 s 不适合逐帧调用。会话内置 RouteDeviationCalculator（Boost.Geometry
//     点到折线投影）自动应答 mapMatchRequested，同时填横向偏离（偏航/回归判定）
//     与沿程距离（引导推进/剩余距离/到达判定，2026-12-03 二次修复补齐）；
//     外接真实匹配器（3 号方案 A 或脚本化测试匹配器）时应经
//     setBuiltinDeviationEnabled(false) 关闭，避免同一匹配请求被双重应答。
//     3 号接口到位后整体替换（入口 mapMatchReady 不变）。
//     偏航重算后的新路线：默认桩/演示路径下新路线无几何，会话按"偏航点 → 回连
//     垂足 → 原路线剩余"合成回连折线（RouteUpdated 时接入，偏航可再次触发）；
//     真实规划器无几何路径仍如实清空，3 号提供几何后经 deviationSource() 注入。
//     详见 docs/navigation-session-integration.md 第 4 节。
//   - 所有权：状态机、桥、Mock 源由会话拥有；外部定位源不取得所有权（契约 ②）；
//     经 usePlanner() 注入的规划器所有权随桥回收。
//   - 线程：与契约一致，只能在所属（GUI）线程调用。
//
// 暂停语义（两层同时生效，演示口径"暂停/加速/回放"）：
//   pause() = 暂停回放发帧（MockLocationSource::pause）+ 暂停导航引导推进
//             （NavigationController::pause，仅 Navigating/OffRoute 可暂停）；
//             两层均不可暂停时返回 false。resume() 反向，先恢复引导再恢复回放。
//   单步 stepOnce() 暂停期间仍可发帧（回放层语义），导航层按样本照常推进。
//
// 来源切换 setSource()：切换到 External 时不取得所有权、不停止外部源（契约 ②：
// 定位源可与导航解耦常开）；切换回 Mock 时先停回放再接回。切换不产生导航事件，
// 状态机的接线经 attachLocationSource() 幂等替换。
#include "contracts/LocationSource.h"
#include "contracts/NavigationController.h"
#include "navigation/AsyncPlannerBridge.h"
#include "navigation/FixedTrackLoader.h"
#include "navigation/GuidanceRoutePlanner.h"
#include "navigation/MockLocationSource.h"
#include "navigation/NavigationStateMachine.h"
#include "navigation/RouteDeviationCalculator.h"
#include "navigation/StubRoutePlanner.h"

#include <QPointer>

#include <vector>

namespace p1::navigation {

class NavigationSession final : public QObject {
    Q_OBJECT
public:
    // 定位来源：Mock（默认，轨迹回放）或 External（外部注入的 LocationSource，
    // 如 src/pal/linux/location/ 的 GeoClue2LocationSource，由调用方持有）。
    enum class LocationMode { Mock, External };

    explicit NavigationSession(QObject* parent = nullptr);
    ~NavigationSession() override;

    // ── 装配 ────────────────────────────────────────────────────────────────
    // 替换默认规划器（如 3 号 BoostRoutePlanner）。取得所有权并移入桥的后台线程；
    // **替换语义**（2026-12-02 修复：原实现与桥的"只接一次"断言冲突，Debug 必崩）：
    // 旧的默认规划器（引导注入装饰器）被桥断开并回收，折线重载此后返回 0；
    // 规划进行中/已发起规划后调用返回 false。如需引导注入，调用方把新规划器
    // 包进 GuidanceRoutePlanner 后传入（装饰器为公共件）。
    bool usePlanner(p1::contracts::RoutePlanner* planner);

    // ── 模拟导航 ────────────────────────────────────────────────────────────
    // 加载回放轨迹：仅 Mock 模式且回放未运行时有效（运行中拒绝，Mock 同规则）。
    bool loadTrack(FixedTrack track);
    // 一键开程：加载轨迹（可选）→ 状态机 start（发规划请求）→ 回放 start。
    // 规划回流前的帧按转换表【Planning】行采纳为最新位置，不丢导航上下文。
    // 返回状态机分配的 requestId（0 = start 被拒或轨迹未就绪）。
    std::uint64_t startSimulated(const p1::contracts::RoutePlanRequest& request,
                                 FixedTrack track = {});
    // 折线重载：路线 WGS84 顶点同时驱动两条链路——
    //   ① RouteTrackBuilder 等距采样 → 回放轨迹（模拟定位）；
    //   ② GuidanceRoutePlanner 折线注入 → 规划结果回流时由 GuidanceGenerator
    //      生成真实转向引导（替换 stub 的出发/到达两条占位指令）。
    // 默认规划器路径下即得"路线 → 模拟定位 → 状态机 → 真实引导 → 到达"全链路
    // （沿程/偏离证据由内置投影源自动应答，2026-12-03 二次修复）。
    // 折线为一次性注入（首次规划回流消费后失效；偏航重算由会话合成回连折线
    // ——偏航可多次触发；新开程不再用旧折线注入，每条新路线须重新走本重载，
    // 2026-12-02 修复）。
    // 折线非法（<2 点/非 WGS84/越界）返回 0。
    std::uint64_t startSimulated(const p1::contracts::RoutePlanRequest& request,
                                 const std::vector<p1::contracts::GeoCoordinate>& routePolyline);
    // 自备轨迹 + 折线注入：折线仍为引导注入与偏离量/沿程基准，轨迹由调用方
    // 提供（含偏离段，用于偏航→重算→回归/再次偏航场景的演示与测试）。
    // 轨迹空时退化为上一重载（折线采样自建轨迹）。折线/轨迹非法返回 0。
    std::uint64_t startSimulated(const p1::contracts::RoutePlanRequest& request,
                                 const std::vector<p1::contracts::GeoCoordinate>& routePolyline,
                                 FixedTrack track);

    // ── 导航控制（转发状态机契约方法） ──────────────────────────────────────
    std::uint64_t start(const p1::contracts::RoutePlanRequest& request);
    bool pause();  // 回放暂停 + 引导暂停（两层均不可暂停时返回 false）
    bool resume();
    void stop();   // 回放停止 + 导航中止回 Idle

    // ── 回放控制（仅 Mock 模式有效；External 模式返回 false） ───────────────
    bool setSpeed(double factor); // 倍速 [0.1, 32]
    double speed() const;
    bool seekTo(std::uint64_t trackFrame);
    bool stepOnce();

    // ── 定位来源切换 ────────────────────────────────────────────────────────
    // Mock：先停回放再接回内部 Mock 源；External：external 须非空（不取得所有权，
    // 调用方负责其生命周期至少覆盖会话使用期）。重复/非法调用返回 false 不改动。
    bool setSource(LocationMode mode, p1::contracts::LocationSource* external = nullptr);
    LocationMode locationMode() const { return mode_; }

    // ── 匹配结果回流（3 号 MapMatcher 接线点；原样转发状态机） ─────────────
    void mapMatchReady(const p1::contracts::MapMatchResult& result);

    // ── 内置偏离量/沿程源（方案 B 过渡，默认开启） ────────────────────────
    // 开启时：会话以 RouteDeviationCalculator（Boost.Geometry 点到折线投影）
    // 自动应答状态机的 mapMatchRequested，填 distanceToRouteM（偏航/回归判定
    // 证据）与 alongRouteDistanceM（引导推进/剩余距离/到达判定证据）；折线重载
    // startSimulated 的折线即当前路线，偏航重算后自动换装饰器合成的回连折线。
    // 关闭时：不自动应答，完全依赖外部匹配器（3 号真实 MapMatcher / 脚本化
    // 测试匹配器）。无已知路线时不应答（无证据）。
    void setBuiltinDeviationEnabled(bool enabled) { builtinDeviation_ = enabled; }
    bool builtinDeviationEnabled() const { return builtinDeviation_; }

    // ── 观测（转发状态机） ──────────────────────────────────────────────────
    p1::contracts::NavigationStatus status() const;
    bool paused() const;
    std::uint64_t navigationId() const;
    p1::contracts::NavigationSnapshot snapshot() const;

    // Mock 源高级配置入口（精度阈值、步长等）；External 模式下仍可预配置。
    MockLocationSource* mockSource() { return &mock_; }
    // 内置偏离量/沿程源的路线折线配置入口：自备轨迹/外接定位源偏离路线的场景
    // （含测试）用它指定"当前路线"；折线重载 startSimulated 已自动配置同一折线
    // 及重算回连折线，无需调用。3 号真实规划器提供新路线几何后（第 4 次/方案 A
    // 收敛），经同一入口换新折线。
    RouteDeviationCalculator* deviationSource() { return &deviation_; }

signals:
    // 全部为状态机/回放信号的原样转发（装配层零加工）。
    void statusChanged(p1::contracts::NavigationStatus status, bool paused);
    void navigationEventOccurred(const p1::contracts::NavigationEvent& event);
    void guidanceUpdated(const p1::contracts::GuidanceInstruction& instruction);
    void snapshotUpdated(const p1::contracts::NavigationSnapshot& snapshot);
    void navigationErrorOccurred(const p1::contracts::NavigationError& error);
    void mapMatchRequested(const p1::contracts::MapMatchRequest& request);
    void replayFinished(std::uint64_t sessionId); // Mock 源：轨迹播完（≠导航到达）

private:
    // 声明顺序即析构依赖：先 mock（停回放）→ 桥（退出工作线程、回收规划器）→ 状态机。
    NavigationStateMachine controller_;
    AsyncPlannerBridge bridge_;
    MockLocationSource mock_;
    // 默认规划器为引导注入装饰器（所有权随桥）；折线重载经它注入 GuidanceGenerator。
    GuidanceRoutePlanner* defaultPlanner_ = nullptr;
    QPointer<p1::contracts::LocationSource> externalSource_;
    LocationMode mode_ = LocationMode::Mock;
    // 方案 B 过渡：内置偏离量/沿程计算（点到当前路线折线投影，见类头注释）。
    RouteDeviationCalculator deviation_;
    // 本趟路线折线基准（GUI 线程私有）：重算 RouteUpdated 后，若规划器未提供
    // 新几何，按"偏航点 → 回连垂足 → 原路线剩余"合成回连折线续接证据
    // （偏航可再次触发，2026-12-03 二次修复）。
    std::vector<p1::contracts::GeoCoordinate> routeBasis_;
    bool builtinDeviation_ = true;
};

} // namespace p1::navigation
