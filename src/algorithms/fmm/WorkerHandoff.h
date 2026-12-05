#pragma once

#include <QtEndian>
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace p1::algorithms::resident {

// The command socket carries exactly one byte before the existing framed protocol.
// The supervisor transfers the kernel process handle on its private seqpacket socket.
constexpr char workerStartPermit = '\x51';
struct WorkerIdentity {
    pid_t pid = -1;
    int pidfd = -1;
};

inline bool sendIdentity(int socket, WorkerIdentity worker) {
    unsigned char pidBytes[4];
    qToBigEndian<quint32>(worker.pid,pidBytes);
    iovec payload{pidBytes,sizeof(pidBytes)};
    alignas(cmsghdr) unsigned char control[CMSG_SPACE(sizeof(int))]{};
    msghdr message{};
    message.msg_iov = &payload;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    auto* header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(header),&worker.pidfd,sizeof(int));
    return ::sendmsg(socket,&message,MSG_NOSIGNAL|MSG_DONTWAIT) == sizeof(pidBytes);
}

enum class IdentityRead { Ready, Retry, Failed };

// MSG_CMSG_CLOEXEC keeps an accepted handle out of future application children.
inline IdentityRead receiveIdentity(int socket, WorkerIdentity& worker) {
    unsigned char pidBytes[4];
    iovec payload{pidBytes,sizeof(pidBytes)};
    alignas(cmsghdr) unsigned char control[CMSG_SPACE(sizeof(int))]{};
    msghdr message{};
    message.msg_iov = &payload;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    const auto size = ::recvmsg(socket,&message,MSG_DONTWAIT|MSG_CMSG_CLOEXEC);
    if (size < 0 && (errno == EINTR || errno == EAGAIN)) return IdentityRead::Retry;
    if (size <= 0) return IdentityRead::Failed;

    int descriptor = -1;
    unsigned count = 0;
    for (auto* header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message,header)) {
        if (header->cmsg_level != SOL_SOCKET || header->cmsg_type != SCM_RIGHTS) continue;
        const auto bytes = header->cmsg_len - CMSG_LEN(0);
        for (std::size_t offset = 0; offset + sizeof(int) <= bytes; offset += sizeof(int)) {
            int fd = -1;
            std::memcpy(&fd,CMSG_DATA(header)+offset,sizeof(int));
            if (++count == 1) descriptor = fd;
            else ::close(fd);
        }
    }
    if (size == sizeof(pidBytes) && count == 1 && descriptor >= 0 &&
        !(message.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) {
        const auto pid = static_cast<pid_t>(qFromBigEndian<quint32>(pidBytes));
        if (pid > 0) {
            worker = {pid,descriptor};
            return IdentityRead::Ready;
        }
    }
    if (descriptor >= 0) ::close(descriptor);
    return IdentityRead::Failed;
}
}
