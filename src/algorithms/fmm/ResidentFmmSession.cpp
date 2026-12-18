#include "ResidentFmmSession.h"
#include "Wire.h"
#include "WorkerHandoff.h"
#include "ScopedChild.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUuid>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>

extern char** environ;

namespace p1::algorithms {
using namespace p1::algorithms::resident;
using namespace std::chrono_literals;
namespace {
constexpr int failureLimit = 3;
constexpr int pollMs = 10;
constexpr auto applicationExitBudget = 2s;
constexpr auto exhausted = "连续匹配后端连续失败三次，请停止并重新开始导航";

bool isCancelled(const FmmCancellation& cancel) { return cancel && cancel->load(); }
void closeFd(int& fd) { if (fd >= 0) ::close(fd); fd = -1; }
}

struct ResidentFmmSession::State {
    QString executable, network, ubodt, version;
    std::shared_ptr<const FmmResourceSeal> resourceLease;
    std::shared_ptr<QTemporaryDir> crashAssets;
    std::atomic_bool retired{false}, invalidated{false};
    int failures = 0; // under the broker lock
    QByteArray verifiedEpoch;
    bool unexpectedExit = false;

    State(QString exe, const FmmConfig& config)
        : executable(std::move(exe)), network(config.networkFile), ubodt(config.ubodtFile),
          version(config.networkVersion), resourceLease(config.resources) {}
};

namespace {
struct Slot {
    std::shared_ptr<ResidentFmmSession::State> owner;
    std::shared_ptr<QTemporaryDir> window;
    int channel = -1, lifeline = -1, workerFd = -1;
    pid_t guard = -1;
    QString generation;
    QString lastRetiredAssets;
    std::uint64_t sequence = 0;
    bool pending = false, guardReaped = false, permitIssued = false;

    void stop() {
        if (!owner || pending) return;
        pending = true;
        // The supervisor reacts independently to closure. Also signal by pidfd
        // when known, so a suspended supervisor cannot defer worker termination.
        if (workerFd >= 0) ::syscall(SYS_pidfd_send_signal,workerFd,SIGKILL,nullptr,0);
        // Disarm the bootstrap, but retain the read side as its close witness
        // when the Guard died before delivering a kernel process handle.
        if (channel >= 0) ::shutdown(channel,SHUT_WR);
        closeFd(lifeline);
    }

    void pollReap() {
        if (!owner) return;
        if (owner->retired.load() || owner->invalidated.exchange(false)) stop();
        if (!guardReaped) {
            int status = 0;
            const auto exited = ::waitpid(guard,&status,WNOHANG);
            if (exited != guard) return;
            guardReaped = true;
            if (!pending) {
                owner->unexpectedExit = true;
                stop();
            }
        }
        if (workerFd >= 0) {
            pollfd exited{workerFd,POLLIN,0};
            if (::poll(&exited,1,0) != 1 || !(exited.revents & POLLIN)) return;
        } else {
            // Lack of a pidfd proves nothing about process exit. Without a
            // permit the only possible child is the bootstrap, which holds
            // this endpoint until it exits and cannot open matching assets.
            if (permitIssued || channel < 0) return;
            pollfd bootstrap{channel,POLLRDHUP,0};
            if (::poll(&bootstrap,1,0) != 1 || !(bootstrap.revents & (POLLRDHUP|POLLHUP))) return;
        }
        lastRetiredAssets = owner->crashAssets ? owner->crashAssets->path() : QString();
        closeFd(channel);
        closeFd(workerFd);
        window.reset();
        owner.reset();
        guard = -1;
        generation.clear();
        pending = guardReaped = permitIssued = false;
    }
};

struct Broker {
    std::mutex mutex;
    Slot slot;
    Broker() {
        std::thread([this] {
            while (true) {
                {
                    std::unique_lock lock(mutex,std::try_to_lock);
                    if (lock) slot.pollReap();
                }
                std::this_thread::sleep_for(10ms);
            }
        }).detach();
    }
};
std::atomic<Broker*> activeBroker{nullptr};
Broker& broker() {
    // The janitor has application lifetime. The external guard handles process exit.
    static auto* instance = [] {
        auto* result = new Broker;
        activeBroker.store(result);
        return result;
    }();
    return *instance;
}

bool start(Slot& slot, const std::shared_ptr<ResidentFmmSession::State>& state) {
    const auto* managed = std::get_deleter<p1::algorithms::managed::SealOwner>(state->resourceLease);
    if (!managed || !state->crashAssets) return false;
    const int leaseFd = managed->lease.fd;
    int link[2], life[2];
    if (::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,link) != 0) return false;
    if (::socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,life) != 0) {
        ::close(link[0]); ::close(link[1]); return false;
    }
    const auto generation = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QByteArray guard = QFile::encodeName(QFileInfo(state->executable).dir().filePath("p1-fmm-guard"));
    QByteArray worker = QFile::encodeName(state->executable);
    QByteArray network = QFile::encodeName(state->network);
    QByteArray ubodt = QFile::encodeName(state->ubodt);
    QByteArray owner = QByteArray::number(::getpid());
    QByteArray socket = QByteArray::number(link[1]), control = QByteArray::number(life[1]);
    QByteArray marker = generation.toLatin1();
    QByteArray limit = QByteArray::number(maxWorkerAddressSpace);
    QByteArray assets = QFile::encodeName(state->crashAssets->path());
    QByteArray lease = QByteArray::number(leaseFd);
    char* argv[] = {guard.data(),worker.data(),network.data(),ubodt.data(),marker.data(),limit.data(),
                    owner.data(),socket.data(),control.data(),assets.data(),lease.data(),nullptr};
    const auto pid = ::fork();
    if (pid == 0) {
        if (::fcntl(link[1],F_SETFD,0) == 0 && ::fcntl(life[1],F_SETFD,0) == 0 &&
            ::fcntl(leaseFd,F_SETFD,0) == 0)
            ::execve(guard.constData(),argv,environ);
        ::_exit(126);
    }
    ::close(link[1]); ::close(life[1]);
    if (pid < 0) { ::close(link[0]); ::close(life[0]); return false; }
    slot.owner = state;
    slot.guard = pid;
    slot.channel = link[0];
    slot.lifeline = life[0];
    slot.generation = generation;
    slot.sequence = 0;
    return true;
}

enum class Io { Ok, Cancelled, TimedOut, Failed };
Io check(const ResidentFmmSession::State& owner, const QDeadlineTimer& deadline, const FmmCancellation& cancel) {
    if (owner.retired.load() || owner.invalidated.load() || isCancelled(cancel)) return Io::Cancelled;
    return deadline.hasExpired() ? Io::TimedOut : Io::Ok;
}
Io receiveHandoff(Slot& slot, WorkerIdentity& worker, const QDeadlineTimer& deadline,
                  const FmmCancellation& cancel) {
    while (true) {
        if (const auto outcome=check(*slot.owner,deadline,cancel); outcome!=Io::Ok) return outcome;
        switch (receiveIdentity(slot.lifeline,worker)) {
        case IdentityRead::Ready: return Io::Ok;
        case IdentityRead::Failed: return Io::Failed;
        case IdentityRead::Retry: break;
        }
        pollfd ready{slot.lifeline,POLLIN,0};
        const auto milliseconds=static_cast<int>(qMin<qint64>(deadline.remainingTime(),qint64(pollMs)));
        if (::poll(&ready,1,qMax(0,milliseconds)) < 0 && errno != EINTR) return Io::Failed;
    }
}

Io transfer(Slot& slot, int fd, QByteArray& bytes, bool sending,
            const QDeadlineTimer& deadline, const FmmCancellation& cancel) {
    qsizetype done = 0;
    while (done < bytes.size()) {
        if (const auto outcome = check(*slot.owner,deadline,cancel); outcome != Io::Ok) return outcome;
        pollfd descriptor{fd,static_cast<short>(sending ? POLLOUT : POLLIN),0};
        const int remaining = static_cast<int>(qMin<qint64>(deadline.remainingTime(),qint64(pollMs)));
        const int ready = ::poll(&descriptor,1,qMax(0,remaining));
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0) return Io::Failed;
        const auto size = static_cast<size_t>(bytes.size() - done);
        const auto count = sending ? ::send(fd,bytes.constData()+done,size,MSG_NOSIGNAL|MSG_DONTWAIT)
                                   : ::recv(fd,bytes.data()+done,size,MSG_DONTWAIT);
        if (count < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (count <= 0) return Io::Failed;
        done += count;
    }
    return Io::Ok;
}

Io receive(Slot& slot, QJsonObject& message, const QDeadlineTimer& deadline,
           const FmmCancellation& cancel) {
    QByteArray header(4,'\0');
    const auto head = transfer(slot,slot.channel,header,false,deadline,cancel);
    if (head != Io::Ok) return head;
    const auto size = payloadSize(header);
    if (size == 0 || size > maxPayload) return Io::Failed;
    QByteArray payload(size,'\0');
    const auto body = transfer(slot,slot.channel,payload,false,deadline,cancel);
    if (body != Io::Ok) return body;
    message = decode(payload);
    return message.isEmpty() ? Io::Failed : Io::Ok;
}

ResidentReply error(Io outcome,const QString& message) {
    if (outcome == Io::Cancelled) return {FmmStatus::Cancelled,"Cancelled"};
    return {outcome == Io::TimedOut ? FmmStatus::TimedOut : FmmStatus::ExecutionFailed,message};
}
}

ResidentFmmSession::ResidentFmmSession(QString executable, const FmmConfig& config)
    : state_(std::make_shared<State>(std::move(executable),config)) {}
ResidentFmmSession::~ResidentFmmSession() { retire(); }

ResidentFmmExitDrain::~ResidentFmmExitDrain() {
    // The workflow is already destroyed. Deliver its matcher deletions while Qt
    // is still alive so their configs can release resident session ownership.
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    auto* broker = activeBroker.load();
    if (!broker) return;
    const auto deadline = std::chrono::steady_clock::now() + applicationExitBudget;
    auto& global = *broker;
    QString currentAssets;
    QString previousAssets;
    while (std::chrono::steady_clock::now() < deadline) {
        bool brokerEmpty = false;
        {
            std::unique_lock lock(global.mutex,std::try_to_lock);
            if (lock) {
                const auto& slot = global.slot;
                brokerEmpty = !slot.owner;
                if (previousAssets.isEmpty()) previousAssets = slot.lastRetiredAssets;
                if (slot.owner) {
                    slot.owner->retired.store(true);
                    if (slot.owner->crashAssets) currentAssets = slot.owner->crashAssets->path();
                }
            }
        }
        if (brokerEmpty && (currentAssets.isEmpty() || !QFileInfo::exists(currentAssets)) &&
            (previousAssets.isEmpty() || !QFileInfo::exists(previousAssets))) {
            return;
        }
        std::this_thread::sleep_for(2ms);
    }
    // The application may quit if the bounded wait expires. The existing local
    // slot and external Guard keep their ownership and exit checks.
    qWarning("Resident FMM retirement did not settle before application shutdown");
}
void ResidentFmmSession::invalidate() noexcept { state_->invalidated.store(true); }
void ResidentFmmSession::retire() noexcept { state_->retired.store(true); }

ResidentFmmSession::Transaction::Transaction(std::shared_ptr<State> owner, QDeadlineTimer deadline,
    FmmCancellation cancel) : owner_(std::move(owner)), deadline_(deadline), cancel_(std::move(cancel)) {}

void ResidentFmmSession::Transaction::invalidate() {
    invalidate_ = true;
    auto& slot = broker().slot;
    if (slot.owner == owner_) slot.stop();
}

QString ResidentFmmSession::Transaction::windowTemplate() const {
    if (!owner_->crashAssets) {
        auto workspace = std::make_shared<QTemporaryDir>(QDir::temp().filePath("p1-fmm-window-XXXXXX"));
        if (!workspace->isValid()) return {};
        owner_->crashAssets = std::move(workspace);
    }
    return owner_->crashAssets->filePath("bf-window-XXXXXX");
}

static QByteArray assetEpoch(const FmmConfig& config) {
    QByteArray epoch;
    for (const auto& item : *config.resources) {
        struct stat metadata{};
        if (::lstat(QFile::encodeName(item.path).constData(),&metadata) != 0 ||
            !S_ISREG(metadata.st_mode)) return {};
        for (const auto value : {qulonglong(metadata.st_dev),qulonglong(metadata.st_ino),
                qulonglong(metadata.st_size),qulonglong(metadata.st_mtim.tv_sec),
                qulonglong(metadata.st_mtim.tv_nsec),qulonglong(metadata.st_ctim.tv_sec),
                qulonglong(metadata.st_ctim.tv_nsec)})
            epoch += QByteArray::number(value) + ':';
    }
    return epoch;
}

bool ResidentFmmSession::Transaction::needsResourceAudit(const FmmConfig& config) {
    resourceEpoch_ = assetEpoch(config);
    const bool changed = resourceEpoch_.isEmpty() || resourceEpoch_ != owner_->verifiedEpoch;
    if (changed) invalidate();
    return changed;
}

bool ResidentFmmSession::Transaction::resourcesUnchanged(const FmmConfig& config) const {
    return !resourceEpoch_.isEmpty() && resourceEpoch_ == assetEpoch(config);
}

ResidentReply ResidentFmmSession::Transaction::exchange(const FmmConfig& config,
        const QString& input, const QString& output, double radius, double sigma,
        std::shared_ptr<QTemporaryDir> window) {
    auto& slot = broker().slot;
    while (slot.pending) {
        if (const auto why = check(*owner_,deadline_,cancel_); why != Io::Ok)
            return error(why,"Previous resident FMM process is still retiring");
        slot.pollReap();
        if (slot.pending) std::this_thread::sleep_for(5ms);
    }
    if (const auto why = check(*owner_,deadline_,cancel_); why != Io::Ok)
        return error(why,"Resident FMM request deadline");
    invalidate_ = false;
    attempted_ = true;
    if (!slot.owner) {
        if (!start(slot,owner_)) return {FmmStatus::ExecutionFailed,"Cannot launch resident FMM supervisor"};
        slot.window = window;
        WorkerIdentity identity;
        auto outcome = receiveHandoff(slot,identity,deadline_,cancel_);
        if (outcome != Io::Ok) return error(outcome,"Resident FMM worker identity was not delivered");
        slot.workerFd = identity.pidfd;
        QByteArray permit(1,workerStartPermit);
        outcome = transfer(slot,slot.channel,permit,true,deadline_,cancel_);
        if (outcome != Io::Ok) return error(outcome,"Resident FMM could not receive its startup permit");
        slot.permitIssued = true;
        QJsonObject ready;
        outcome = receive(slot,ready,deadline_,cancel_);
        if (outcome != Io::Ok || !envelopeMatches(ready,slot.generation,"0","ready") ||
            ready.value("fmm").toString() != QLatin1String(revision))
            return error(outcome,"Resident FMM did not become ready");
    }
    slot.window = std::move(window);
    const auto id = QString::number(++slot.sequence);
    auto request = frame({{"v",protocolVersion},{"kind","match"},{"generation",slot.generation},
                          {"id",id},{"input",input},{"output",output},{"k",config.candidates},
                          {"radius",radius},{"sigma",sigma},{"reverse",config.reverseTolerance}});
    if (request.isEmpty()) return {FmmStatus::ExecutionFailed,"Invalid resident FMM request frame"};
    auto outcome = transfer(slot,slot.channel,request,true,deadline_,cancel_);
    if (outcome != Io::Ok) return error(outcome,"Resident FMM write failed");
    QJsonObject reply;
    outcome = receive(slot,reply,deadline_,cancel_);
    if (outcome != Io::Ok || !envelopeMatches(reply,slot.generation,id,"result") ||
        !reply.value("ok").isBool() || !reply.value("ok").toBool()) {
        return error(outcome,"Resident FMM returned no valid result");
    }
    return {FmmStatus::Matched,{}};
}

FmmResult ResidentFmmSession::transact(const FmmConfig& config, const FmmCancellation& cancel,
               const std::function<FmmResult(Transaction&)>& run) {
    const QDeadlineTimer deadline(config.timeoutMs,Qt::PreciseTimer);
    auto failure = [&config](FmmStatus status,const QString& detail) {
        FmmResult result;
        result.status = status;
        result.message = detail;
        result.datasetId = config.datasetId;
        result.dataVersion = config.networkVersion;
        result.synthetic = config.units == FmmUnits::SyntheticSampleUnits;
        result.resource.backendTimeout = status == FmmStatus::TimedOut;
        return result;
    };
    if (config.networkFile != state_->network || config.ubodtFile != state_->ubodt ||
        config.networkVersion != state_->version || config.resources != state_->resourceLease ||
        !std::get_deleter<p1::algorithms::managed::SealOwner>(config.resources) || config.timeoutMs <= 0)
        return failure(FmmStatus::InvalidConfiguration,"Resident FMM resource generation or deadline mismatch");

    auto& global = broker();
    std::unique_lock lock(global.mutex,std::defer_lock);
    while (true) {
        if (state_->retired.load() || isCancelled(cancel))
            return failure(FmmStatus::Cancelled,"Cancelled");
        if (deadline.hasExpired())
            return failure(FmmStatus::TimedOut,"Resident FMM single worker slot unavailable");
        if (lock.try_lock()) {
            global.slot.pollReap();
            if (!global.slot.owner || (global.slot.owner == state_ && !global.slot.pending)) break;
            lock.unlock();
        }
        std::this_thread::sleep_for(5ms);
    }
    if (state_->failures >= failureLimit) {
        return failure(FmmStatus::ExecutionFailed,QString::fromUtf8(exhausted));
    }
    if (std::exchange(state_->unexpectedExit,false)) {
        ++state_->failures;
        return failure(FmmStatus::ExecutionFailed,"Resident FMM exited before the next request");
    }
    if (!global.slot.owner) state_->invalidated.exchange(false);
    Transaction txn(state_,deadline,cancel);
    FmmResult result;
    try {
        result = run(txn);
    } catch (...) {
        if (txn.attempted_ && global.slot.owner == state_) global.slot.stop();
        if (txn.attempted_) ++state_->failures;
        throw;
    }
    if (const auto why = check(*state_,deadline,cancel); why != Io::Ok) {
        const auto reason = error(why,"Resident FMM deadline during output or resource validation");
        result.status = reason.status;
        result.message = reason.message;
        result.resource.backendTimeout = why == Io::TimedOut;
    }
    const bool valid = result.status == FmmStatus::Matched || result.status == FmmStatus::NoMatch;
    if (txn.attempted_) {
        if (valid && !txn.invalidate_) {
            state_->failures = 0;
            state_->verifiedEpoch = txn.resourceEpoch_;
            global.slot.window.reset();
        } else {
            if (result.status != FmmStatus::Cancelled) ++state_->failures;
            if (global.slot.owner == state_) global.slot.stop();
        }
    }
    return result;
}
}
