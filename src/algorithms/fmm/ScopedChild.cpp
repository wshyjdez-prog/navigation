#include "ScopedChild.h"
#include <QFile>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;

namespace p1::algorithms::managed {
namespace {
using namespace std::chrono_literals;
constexpr unsigned maximumSlots = 4;
constexpr int sliceMs = 10;
enum class State { Free, Request, Pending };

struct Slot {
    std::atomic<State> state{State::Free};
    pid_t pid = -1;
    int pidfd = -1;
    Lease lease;
    std::shared_ptr<const void> window;
};

void terminate(const Slot& slot) {
    if (slot.pidfd >= 0) ::syscall(SYS_pidfd_send_signal,slot.pidfd,SIGKILL,nullptr,0);
    else if (slot.pid > 0) ::kill(slot.pid,SIGKILL);
}

// Only the slot's request owner or the janitor can wait for this child.
bool reap(Slot& slot,int& status) {
    const auto result=::waitpid(slot.pid,&status,WNOHANG);
    if (result == slot.pid) return true;
    if (result < 0 && errno == ECHILD && slot.pidfd >= 0) {
        pollfd exited{slot.pidfd,POLLIN,0};
        return ::poll(&exited,1,0)==1 && (exited.revents & POLLIN);
    }
    return false;
}

void release(Slot& slot) {
    if (slot.pidfd >= 0) ::close(slot.pidfd);
    slot.pidfd = -1;
    slot.window.reset();
    slot.lease.owner.reset();
    slot.lease.fd=-1;
    slot.pid=-1;
    slot.state.store(State::Free,std::memory_order_release);
}

class Reaper {
public:
    Reaper() {
        std::thread([this] {
            while (true) {
                for (auto& slot : slots_) {
                    if (slot.state.load(std::memory_order_acquire) != State::Pending) continue;
                    terminate(slot);
                    int status=-1;
                    if (!reap(slot,status)) continue;
                    release(slot);
                }
                std::this_thread::sleep_for(10ms);
            }
        }).detach();
    }
    Slot* reserve() {
        for (unsigned i=0;i<maximumSlots;++i) {
            auto expected=State::Free;
            if (slots_[i].state.compare_exchange_strong(expected,State::Request,std::memory_order_acq_rel))
                return &slots_[i];
        }
        return nullptr;
    }
private:
    std::array<Slot,maximumSlots> slots_;
};

Reaper& reaper() {
    // No process wait or janitor join at application shutdown. The kernel's
    // parent-death signal and inherited lease cover that lifetime boundary.
    static auto* service=new Reaper;
    return *service;
}

struct Job {
    Slot* slot;
    ~Job() {
        if (!slot) return;
        if (slot->pid <= 0) {release(*slot); return;}
        terminate(*slot);
        slot->state.store(State::Pending,std::memory_order_release);
    }
    void finished() {
        release(*slot);
        slot=nullptr;
    }
};

struct Pipe {
    int read=-1,write=-1;
    ~Pipe() {closeRead();closeWrite();}
    void closeRead() {if (read>=0) ::close(read);read=-1;}
    void closeWrite() {if (write>=0) ::close(write);write=-1;}
    bool create() {
        int fd[2];
        if (::pipe2(fd,O_CLOEXEC)!=0) return false;
        read=fd[0]; write=fd[1];
        return ::fcntl(read,F_SETFL,O_NONBLOCK)==0;
    }
};

void drain(int fd,QByteArray& log) {
    char buffer[4096];
    for (int i=0;i<4;++i) {
        const auto n=::read(fd,buffer,sizeof buffer);
        if (n<=0) break;
        log.append(buffer,qsizetype(n));
        if (log.size()>16384) log=log.right(16384);
    }
}
bool cancelled(const algorithms::FmmCancellation& cancel) { return cancel && cancel->load(); }
}

Result run(const QString& executable,const QStringList& arguments,const QString& cwd,
           const QDeadlineTimer& deadline,const algorithms::FmmCancellation& cancel,
           Lease lease,qint64 byteLimit,std::shared_ptr<const void> window) {
    Result result;
    auto finish=[&](Outcome outcome,const QString& message) {
        result.outcome=outcome;
        result.message=message;
        return result;
    };
    if (cancelled(cancel)) return finish(Outcome::Cancelled,"已取消");
    if (deadline.hasExpired()) return finish(Outcome::TimedOut,"子进程请求超时");
    if (lease.fd<3 || !lease.owner) return finish(Outcome::StartFailed,"缺少子进程资产租约");

    Job job{reaper().reserve()};
    if (!job.slot) {
        return finish(Outcome::Capacity,"子进程回收槽位已满");
    }
    auto& slot=*job.slot;
    slot.lease=std::move(lease);
    slot.window=std::move(window);
    Pipe output, execStatus;
    if (!output.create() || !execStatus.create()) return finish(Outcome::StartFailed,"无法初始化子进程管道");

    std::vector<QByteArray> encoded{QFile::encodeName(executable)};
    for (const auto& arg:arguments) encoded.push_back(QFile::encodeName(arg));
    std::vector<char*> argv;
    for (auto& arg:encoded) argv.push_back(arg.data());
    argv.push_back(nullptr);
    auto** argumentData=argv.data();
    const auto workingDir=QFile::encodeName(cwd);
    const char* directory=workingDir.constData();
    const auto owner=::getpid();
    const int heldFd=slot.lease.fd;
    if (cancelled(cancel)) return finish(Outcome::Cancelled,"已取消");
    if (deadline.hasExpired()) return finish(Outcome::TimedOut,"子进程请求超时");

    const auto pid=::fork();
    if (pid==0) {
        if (::prctl(PR_SET_PDEATHSIG,SIGKILL)==0 && ::getppid()==owner &&
            ::fcntl(heldFd,F_SETFD,0)==0 &&
            ::dup2(output.write,STDOUT_FILENO)>=0 && ::dup2(output.write,STDERR_FILENO)>=0 &&
            (!directory[0] || ::chdir(directory)==0)) {
            const rlimit limit{static_cast<rlim_t>(byteLimit),static_cast<rlim_t>(byteLimit)};
            if (byteLimit==0 || ::setrlimit(RLIMIT_FSIZE,&limit)==0)
                ::execve(argumentData[0],argumentData,environ);
        }
        const auto error=errno;
        ::write(execStatus.write,&error,sizeof error);
        ::_exit(126);
    }
    output.closeWrite();
    execStatus.closeWrite();
    if (pid<0) return finish(Outcome::StartFailed,"无法启动受管子进程");
    slot.pid=result.pid=pid;
    slot.pidfd=static_cast<int>(::syscall(SYS_pidfd_open,pid,0));

    const QDeadlineTimer startDeadline(std::min<qint64>(5000,deadline.remainingTime()),Qt::PreciseTimer);
    bool running = false;
    while (true) {
        if (cancelled(cancel)) return finish(Outcome::Cancelled,"已取消");
        if (deadline.hasExpired()) return finish(Outcome::TimedOut,"子进程请求超时");
        if (!running) {
            int err=0;
            const auto bytes=::read(execStatus.read,&err,sizeof err);
            if (bytes>0) return finish(Outcome::StartFailed,QString("子进程启动失败 (%1)").arg(err));
            if (bytes==0) {
                running = true;
                execStatus.closeRead();
            } else if (errno!=EAGAIN && errno!=EINTR)
                return finish(Outcome::StartFailed,"无法检查子进程启动状态");
            else if (startDeadline.hasExpired())
                return finish(Outcome::StartFailed,"子进程启动未在限时内完成");
        }

        drain(output.read,result.log);
        int status=-1;
        if (reap(slot,status)) {
            drain(output.read,result.log);
            job.finished();
            if (status<0) return finish(Outcome::WaitFailed,"无法读取子进程退出状态");
            result.exitedNormally=WIFEXITED(status);
            result.exitCode=result.exitedNormally ? WEXITSTATUS(status) : -1;
            return finish(Outcome::Finished,{});
        }

        pollfd descriptors[]{{output.read,POLLIN,0},{execStatus.read,POLLIN,0},{slot.pidfd,POLLIN,0}};
        const int remaining=static_cast<int>(std::clamp(deadline.remainingTime(),qint64(0),qint64(sliceMs)));
        if (::poll(descriptors,3,remaining)<0 && errno!=EINTR)
            return finish(Outcome::WaitFailed,"无法等待子进程事件");
    }
}
}
