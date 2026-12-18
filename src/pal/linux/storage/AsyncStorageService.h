#pragma once
// 异步存储任务：把安装、下载更新、校验、删除等耗时文件操作放到工作线程执行，
// 通过 Qt 排队信号回到创建 AsyncStorageService 的线程（通常是 GUI 线程），
// 保证 Qt UI 不被大包 IO 阻塞。契约见 include/contracts/StorageAdapter.h 第 ② 节。
//
// 线程与所有权：
//   - AsyncStorageService 在创建它的线程使用（GUI 线程），不要求自身线程安全；
//   - 不拥有 StorageAdapter，调用方必须保证 adapter 的存活期长于 service；
//   - updateFromSource() 传入的 PackageSourceReader 指针也必须在该任务结束前保持存活；
//   - 任务在内部单线程队列中串行执行（安装/更新本身已由适配器串行化，无需并发）；
//   - 析构会丢弃尚未开始的任务并等待正在执行的任务结束，之后不再发出信号。

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

namespace p1::storage {

// 单后台线程的 FIFO 任务队列。任务内部不得访问 GUI 对象。
class StorageTaskQueue final : public QThread {
public:
    explicit StorageTaskQueue(QObject* parent = nullptr);
    ~StorageTaskQueue() override;

    void enqueue(std::function<void()> task);
    // 丢弃尚未开始的任务并等待当前任务结束；之后不再接受新任务（可重复调用）。
    void stop();
    int pendingTasks() const;

protected:
    void run() override;

private:
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<std::function<void()>> tasks_;
    std::atomic<bool> stopping_{false};
};

class AsyncStorageService final : public QObject {
    Q_OBJECT

public:
    explicit AsyncStorageService(p1::contracts::StorageAdapter* adapter, QObject* parent = nullptr);
    ~AsyncStorageService() override;

    // 提交任务并立刻返回任务 ID（>0，服务内单调递增）；服务正在销毁时返回 0。
    // 结果与错误通过 taskFinished 报告，不在调用线程抛出。
    qint64 installPackage(const QString& sourceDirectory,
                          const p1::contracts::PackageInstallOptions& options =
                              p1::contracts::PackageInstallOptions());
    qint64 updateFromSource(const p1::contracts::PackageSourceReader* source,
                            const QString& packageId,
                            const p1::contracts::PackageUpdateOptions& options =
                                p1::contracts::PackageUpdateOptions());
    qint64 verifyPackage(const QString& packageId);
    qint64 removePackage(const QString& packageId);

    // 取消排队中或正在执行的任务；任务已结束或 ID 未知时返回 false。
    // 取消是协作式的：正在执行的 IO 在下一次取消检查点（每个数据块）停止。
    bool cancel(qint64 taskId);
    bool isRunning(qint64 taskId) const;
    int pendingTasks() const;

signals:
    void taskStarted(qint64 taskId, const QString& kind);
    // percent 为 0–100 单调粗粒度进度，stage 可直接展示（中文短语）。
    void taskProgress(qint64 taskId, int percent, const QString& stage);
    void taskFinished(qint64 taskId, bool ok, const p1::contracts::StorageError& error);
    // 下载/更新任务在开始传输前回报一次增量计划，便于界面显示“将下载 X MiB”。
    void taskPlanned(qint64 taskId, const p1::contracts::PackageUpdatePlan& plan);

private:
    struct TaskState {
        qint64 id = 0;
        std::atomic<bool> cancelled{false};
        std::atomic<bool> finished{false};
    };

    qint64 enqueue(const QString& kind, std::function<void(const std::shared_ptr<TaskState>&)> work);
    void notifyStarted(qint64 taskId, const QString& kind);
    void notifyProgress(qint64 taskId, int percent, const QString& stage);
    void notifyFinished(qint64 taskId, bool ok, const p1::contracts::StorageError& error);

    p1::contracts::StorageAdapter* adapter_ = nullptr;
    StorageTaskQueue queue_;
    mutable std::mutex tasksMutex_;
    std::map<qint64, std::shared_ptr<TaskState>> tasks_;
    std::atomic<qint64> nextTaskId_{1};
    std::atomic<bool> destroying_{false};
};

} // namespace p1::storage
