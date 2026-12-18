#include "WorkerHandoff.h"
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QtEndian>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
namespace {
using namespace p1::algorithms::resident;
bool awaitPermit(int channel) {
    char permit = 0;
    ssize_t count;
    do { count = ::read(channel,&permit,1); } while (count < 0 && errno == EINTR);
    return count == 1 && permit == workerStartPermit;
}

int number(const char* value) {
    bool ok = false;
    const int x = QByteArray(value).toInt(&ok);
    return ok ? x : -1;
}

bool isDead(int pidfd) {
    pollfd event{pidfd,POLLIN,0};
    return ::poll(&event,1,0) == 1 && (event.revents & POLLIN);
}

bool closed(int app, int life, int delay) {
    pollfd events[]{{app,POLLIN,0},{life,POLLIN|POLLRDHUP,0}};
    const int n = ::poll(events,2,delay);
    return n > 0 && (events[0].revents || events[1].revents);
}

bool sameDirectory(const char* path,const struct stat& before) {
    struct stat now{};
    return before.st_ino != 0 && ::lstat(path,&now) == 0 && S_ISDIR(now.st_mode) &&
        before.st_dev == now.st_dev && before.st_ino == now.st_ino;
}

int supervise(char** argv) {
    const auto application = number(argv[6]);
    const auto channel = number(argv[7]);
    const auto life = number(argv[8]);
    if (application <= 0 || channel < 3 || life < 3 || ::getppid() != application) return 2;
    const int app = static_cast<int>(::syscall(SYS_pidfd_open,application,0));
    if (app < 0 || ::getppid() != application) return 2;
    if (::fcntl(life,F_SETFD,FD_CLOEXEC) != 0) return 2;

    const int lease = number(argv[10]);
    struct stat pinned{}, assets{};
    const auto networkDirectory = QFile::encodeName(QFileInfo(QFile::decodeName(argv[2])).absolutePath());
    if (lease < 3 || ::fstat(lease,&pinned) != 0 || !sameDirectory(networkDirectory.constData(),pinned) ||
        !QFileInfo(QFile::decodeName(argv[9])).fileName().startsWith("p1-fmm-window-") ||
        ::lstat(argv[9],&assets) != 0 || !S_ISDIR(assets.st_mode) ||
        assets.st_uid != ::getuid() || (assets.st_mode & 077) != 0 ||
        (assets.st_dev == pinned.st_dev && assets.st_ino == pinned.st_ino)) return 2;

    const auto key = QByteArray("/run/user/") + QByteArray::number(::getuid()) + "/p1-navigation-fmm-worker.lock";
    const auto global = ::open(key.constData(),O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC,0600);
    struct stat identity{}, current{};
    if (global < 0 || ::fstat(global,&identity) != 0 || ::lstat(key.constData(),&current) != 0 ||
        !S_ISREG(identity.st_mode) || identity.st_uid != ::getuid() ||
        identity.st_dev != current.st_dev || identity.st_ino != current.st_ino) return 2;

    auto cleanupAfterApplicationDeath = [&]{
        if (isDead(app) && sameDirectory(argv[9],assets)) {
            const bool removed = QDir(QFile::decodeName(argv[9])).removeRecursively();
            if (!removed) std::fprintf(stderr,"Could not remove resident FMM workspace\n");
        }
    };
    while (::flock(global,LOCK_EX|LOCK_NB) != 0) {
        if (errno != EWOULDBLOCK && errno != EINTR) return 2;
        if (closed(app,life,20)) { cleanupAfterApplicationDeath(); return 0; }
    }
    if (closed(app,life,0)) { cleanupAfterApplicationDeath(); return 0; }

    const auto guard = ::getpid();
    auto guardText = QByteArray::number(guard);
    char* args[] = {argv[1],argv[2],argv[3],argv[4],guardText.data(),argv[5],nullptr};
    const auto worker = ::fork();
    if (worker == 0) {
        if (::prctl(PR_SET_PDEATHSIG,SIGKILL) != 0 || ::getppid() != guard ||
            !awaitPermit(channel) ||
            ::fcntl(global,F_SETFD,0) != 0 ||
            ::dup2(channel,STDIN_FILENO) < 0 || ::dup2(channel,STDOUT_FILENO) < 0) ::_exit(126);
        ::close(channel);
        ::execve(argv[1],args,environ);
        ::_exit(127);
    }
    ::close(channel);
    if (worker < 0) return 2;
    // The child cannot exec or load assets until the app owns this pidfd.
    const int handle = static_cast<int>(::syscall(SYS_pidfd_open,worker,0));
    // The app closes the same socket to request asynchronous physical retirement.
    bool stopping = handle < 0 || !sendIdentity(life,{worker,handle});
    if (handle >= 0) ::close(handle);
    int status = 0;
    while (true) {
        const auto result = ::waitpid(worker,&status,WNOHANG);
        if (result == worker) break;
        if (result < 0 && errno != EINTR) return 2;
        if (!stopping) stopping = closed(app,life,10);
        if (stopping) {
            ::kill(worker,SIGKILL);
            ::poll(nullptr,0,10);
        }
    }
    cleanupAfterApplicationDeath();
    // The global flock is held through confirmed worker waitpid and any orphan cleanup.
    return 0;
}
}

int main(int argc,char** argv) {
    return argc == 11 ? supervise(argv) : 2;
}
