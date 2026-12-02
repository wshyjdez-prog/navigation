#include "AsyncPlannerBridge.h"

#include <QtGlobal>
#include <QThread>

namespace p1::navigation {

AsyncPlannerBridge::AsyncPlannerBridge(p1::contracts::NavigationController* controller, QObject* parent)
    : QObject(parent), controller_(controller) {
    Q_ASSERT(controller_ != nullptr);
    // 跨线程队列连接需要自定义类型注册；重复调用无害（NavigationTypes.h 既定入口）。
    p1::contracts::registerNavigationMetaTypes();

    // 控制器接线只做一次（构造时）：替换规划器（attachPlanner）不重复接线，
    // 避免二次 attach 造成计数翻倍与双投递（2026-12-02 修复）。
    connect(controller_, &p1::contracts::NavigationController::routePlanRequested, this,
            [this](const p1::contracts::RoutePlanRequest& request) {
                if (planner_ == nullptr) return; // 未接入规划器：如实丢弃（会话构造即接入，常态不发生）
                ++inFlight_;
                emit planRequested(request);
            });

    // 控制器取消（stop()/重规划）→ 工作线程；在途计数同步回收（取消的请求不会再回流结果）。
    connect(controller_, &p1::contracts::NavigationController::routePlanCancelled, this,
            [this](std::uint64_t requestId) {
                if (inFlight_.load() > 0) {
                    --inFlight_;
                }
                if (planner_ != nullptr) emit planCancelled(requestId);
            },
            Qt::QueuedConnection);
}

AsyncPlannerBridge::~AsyncPlannerBridge() {
    // 先退出工作线程事件循环并等待，保证删除 planner 时无并发访问；
    // 工作线程中尚未执行的排队任务随退出被丢弃，符合契约"析构后不再回调"。
    worker_.quit();
    worker_.wait();
    // 当前规划器与被替换退役的旧规划器一并回收（连接已全部断开、线程已停止，
    // 确定性删除，不依赖工作线程处理 DeferredDelete 事件）。
    delete planner_;
    planner_ = nullptr;
    for (p1::contracts::RoutePlanner* retired : retired_) delete retired;
    retired_.clear();
}

void AsyncPlannerBridge::attachPlanner(p1::contracts::RoutePlanner* planner) {
    Q_ASSERT(planner != nullptr);
    Q_ASSERT(QThread::currentThread() == thread()); // 在桥所属（控制器）线程调用
    if (planner == planner_) return;

    // 替换语义（2026-12-02 修复：原"只允许接入一次"的断言使会话构造接入默认
    // 规划器后 usePlanner() 必崩；Release 下则泄漏旧规划器且新旧同时收请求）。
    // 调用方须保证无在途请求（会话 usePlanner 已守卫），此处不再重复校验。
    if (planner_ != nullptr) {
        disconnect(planner_, nullptr, this, nullptr);
        disconnect(this, nullptr, planner_, nullptr);
        retired_.push_back(planner_); // 连接已断；析构时统一回收（线程停止后确定性删除）
    }
    planner_ = planner;
    planner_->moveToThread(&worker_);
    if (!worker_.isRunning()) worker_.start();

    // 投递工作线程执行：functor 以 planner 为 context（其线程 = 工作线程），
    // Qt::QueuedConnection 保证 lambda 在工作线程事件循环中运行，不占控制器线程。
    connect(this, &AsyncPlannerBridge::planRequested, planner_,
            [planner](const p1::contracts::RoutePlanRequest& request) { planner->requestRoute(request); },
            Qt::QueuedConnection);
    connect(this, &AsyncPlannerBridge::planCancelled, planner_,
            [planner](std::uint64_t requestId) { planner->cancel(requestId); },
            Qt::QueuedConnection);

    // 结果回流：planner 在工作线程发出 → 经队列连接回到本桥（控制器线程）→ 同步转调控制器。
    // 契约：信号参数按值复制；转发为透明透传，采纳/丢弃（silent、陈旧 requestId）由控制器实现。
    connect(planner_, &p1::contracts::RoutePlanner::routeReady, this,
            [this](const p1::contracts::RoutePlanResult& result) {
                if (inFlight_.load() > 0) {
                    --inFlight_;
                }
                controller_->routeResultReady(result);
            },
            Qt::QueuedConnection);
    connect(planner_, &p1::contracts::RoutePlanner::routeFailed, this,
            [this](std::uint64_t requestId, p1::contracts::NavigationErrorCode code, const QString& message) {
                if (inFlight_.load() > 0) {
                    --inFlight_;
                }
                controller_->routeFailed(requestId, code, message);
            },
            Qt::QueuedConnection);
}

} // namespace p1::navigation
