#pragma once

#include "fmm/FmmClient.h"
#include <QDeadlineTimer>
#include <QStringList>
#include <sys/types.h>

namespace p1::algorithms::managed {

// Owns the original open file description, including its native flock.
struct Lease {
    int fd = -1;
    std::shared_ptr<const void> owner;
};
struct SealOwner {
    Lease lease;
    void operator()(const algorithms::FmmResourceSeal*) noexcept { lease.owner.reset(); }
};

enum class Outcome { Finished, Cancelled, TimedOut, StartFailed, Capacity, WaitFailed };
struct Result {
    Outcome outcome = Outcome::StartFailed;
    pid_t pid = -1;
    bool exitedNormally = false;
    int exitCode = -1;
    QByteArray log;
    QString message;
};

Result run(const QString& executable, const QStringList& arguments, const QString& cwd,
           const QDeadlineTimer& deadline, const algorithms::FmmCancellation& cancel,
           Lease lease, qint64 byteLimit = 0, std::shared_ptr<const void> window = {});
}
