#include "AsyncStorageService.h"

#include <QMetaType>
#include <QThread>

#include <algorithm>
#include <utility>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

contracts::StorageError cancelledError() {
    return contracts::makeStorageError(contracts::StorageErrorCode::Cancelled,
                                       QStringLiteral("任务已取消"));
}

contracts::StorageError noAdapterError() {
    return contracts::makeStorageError(contracts::StorageErrorCode::NotOpen,
                                       QStringLiteral("存储适配器为空或尚未就绪"));
}

} // namespace

// --- StorageTaskQueue -------------------------------------------------------

StorageTaskQueue::StorageTaskQueue(QObject* parent) : QThread(parent) {
    // 任务队列线程只做阻塞 IO，给一个可读的名字便于诊断。
    setObjectName(QStringLiteral("p1-storage-tasks"));
    start();
}

StorageTaskQueue::~StorageTaskQueue() {
    stop();
}

void StorageTaskQueue::enqueue(std::function<void()> task) {
    if (!task) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_.load()) return;
        tasks_.push_back(std::move(task));
    }
    condition_.notify_one();
}

void StorageTaskQueue::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_.store(true);
        tasks_.clear();
    }
    condition_.notify_all();
    // 等待当前任务自然结束；任务内部每个数据块都会检查取消标志。
    wait();
}

int StorageTaskQueue::pendingTasks() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(tasks_.size());
}

void StorageTaskQueue::run() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this] { return stopping_.load() || !tasks_.empty(); });
            if (tasks_.empty()) {
                if (stopping_.load()) break;
                continue;
            }
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        task();
    }
}

// --- AsyncStorageService ----------------------------------------------------

AsyncStorageService::AsyncStorageService(contracts::StorageAdapter* adapter, QObject* parent)
    : QObject(parent), adapter_(adapter) {
    // 跨线程排队信号的自定义参数类型必须注册。
    qRegisterMetaType<contracts::StorageError>("p1::contracts::StorageError");
    qRegisterMetaType<contracts::StorageErrorCode>("p1::contracts::StorageErrorCode");
    qRegisterMetaType<contracts::PackageUpdatePlan>("p1::contracts::PackageUpdatePlan");
}

AsyncStorageService::~AsyncStorageService() {
    destroying_.store(true);
    queue_.stop();
    std::lock_guard<std::mutex> lock(tasksMutex_);
    tasks_.clear();
}

qint64 AsyncStorageService::enqueue(const QString& kind,
                                    std::function<void(const std::shared_ptr<TaskState>&)> work) {
    if (!work || destroying_.load()) return 0;
    auto state = std::make_shared<TaskState>();
    const qint64 id = nextTaskId_.fetch_add(1);
    state->id = id;
    {
        std::lock_guard<std::mutex> lock(tasksMutex_);
        if (destroying_.load()) return 0;
        tasks_.emplace(id, state);
    }
    queue_.enqueue([this, kind, state, work = std::move(work)]() mutable {
        if (state->cancelled.load()) {
            notifyFinished(state->id, false, cancelledError());
            return;
        }
        notifyStarted(state->id, kind);
        work(state);
    });
    return id;
}

void AsyncStorageService::notifyStarted(qint64 taskId, const QString& kind) {
    if (destroying_.load()) return;
    emit taskStarted(taskId, kind);
}

void AsyncStorageService::notifyProgress(qint64 taskId, int percent, const QString& stage) {
    if (destroying_.load()) return;
    emit taskProgress(taskId, std::clamp(percent, 0, 100), stage);
}

void AsyncStorageService::notifyFinished(qint64 taskId, bool ok,
                                         const contracts::StorageError& error) {
    {
        std::lock_guard<std::mutex> lock(tasksMutex_);
        const auto it = tasks_.find(taskId);
        if (it != tasks_.end()) {
            if (it->second) it->second->finished.store(true);
            tasks_.erase(it);
        }
    }
    if (destroying_.load()) return;
    emit taskFinished(taskId, ok, error);
}

qint64 AsyncStorageService::installPackage(const QString& sourceDirectory,
                                           const contracts::PackageInstallOptions& options) {
    return enqueue(QStringLiteral("install"),
                   [this, sourceDirectory, options](const std::shared_ptr<TaskState>& state) {
                       if (!adapter_) {
                           notifyFinished(state->id, false, noAdapterError());
                           return;
                       }
                       contracts::StorageCallbacks callbacks;
                       callbacks.progress = [this, state](int percent, const QString& stage) {
                           notifyProgress(state->id, percent, stage);
                       };
                       callbacks.cancelled = [state]() { return state->cancelled.load(); };
                       contracts::StorageError error;
                       const bool ok = adapter_->offline().installPackage(sourceDirectory, options,
                                                                          callbacks, &error);
                       notifyFinished(state->id, ok, error);
                   });
}

qint64 AsyncStorageService::updateFromSource(const contracts::PackageSourceReader* source,
                                             const QString& packageId,
                                             const contracts::PackageUpdateOptions& options) {
    return enqueue(QStringLiteral("update"),
                   [this, source, packageId, options](const std::shared_ptr<TaskState>& state) {
                       if (!adapter_) {
                           notifyFinished(state->id, false, noAdapterError());
                           return;
                       }
                       if (!source) {
                           notifyFinished(state->id, false,
                                          contracts::makeStorageError(
                                              contracts::StorageErrorCode::InvalidArgument,
                                              QStringLiteral("离线包来源为空")));
                           return;
                       }
                       contracts::StorageCallbacks callbacks;
                       callbacks.progress = [this, state](int percent, const QString& stage) {
                           notifyProgress(state->id, percent, stage);
                       };
                       callbacks.cancelled = [state]() { return state->cancelled.load(); };
                       contracts::PackageUpdatePlan plan;
                       contracts::StorageError error;
                       const bool ok = adapter_->offline().updateFromSource(
                           *source, packageId, options, callbacks, &plan, &error);
                       if (!destroying_.load()) emit taskPlanned(state->id, plan);
                       notifyFinished(state->id, ok, error);
                   });
}

qint64 AsyncStorageService::verifyPackage(const QString& packageId) {
    return enqueue(QStringLiteral("verify"),
                   [this, packageId](const std::shared_ptr<TaskState>& state) {
                       if (!adapter_) {
                           notifyFinished(state->id, false, noAdapterError());
                           return;
                       }
                       contracts::StorageCallbacks callbacks;
                       callbacks.progress = [this, state](int percent, const QString& stage) {
                           notifyProgress(state->id, percent, stage);
                       };
                       callbacks.cancelled = [state]() { return state->cancelled.load(); };
                       QStringList problems;
                       contracts::StorageError error;
                       const bool ok = adapter_->offline().verifyPackage(packageId, &problems,
                                                                         callbacks, &error);
                       notifyFinished(state->id, ok, error);
                   });
}

qint64 AsyncStorageService::removePackage(const QString& packageId) {
    return enqueue(QStringLiteral("remove"),
                   [this, packageId](const std::shared_ptr<TaskState>& state) {
                       if (!adapter_) {
                           notifyFinished(state->id, false, noAdapterError());
                           return;
                       }
                       contracts::StorageError error;
                       const bool ok = adapter_->offline().removePackage(packageId, &error);
                       notifyFinished(state->id, ok, error);
                   });
}

bool AsyncStorageService::cancel(qint64 taskId) {
    std::lock_guard<std::mutex> lock(tasksMutex_);
    const auto it = tasks_.find(taskId);
    if (it == tasks_.end() || !it->second) return false;
    it->second->cancelled.store(true);
    return true;
}

bool AsyncStorageService::isRunning(qint64 taskId) const {
    std::lock_guard<std::mutex> lock(tasksMutex_);
    const auto it = tasks_.find(taskId);
    if (it == tasks_.end() || !it->second) return false;
    return !it->second->finished.load();
}

int AsyncStorageService::pendingTasks() const {
    return queue_.pendingTasks();
}

} // namespace p1::storage
