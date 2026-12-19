#include <climits>
#include <cstring>
#include <memory>
#include <vector>
#include <sys/socket.h>
#include <sys/syscall.h>
#include "felix86/common/log.hpp"
#include "felix86/hle/socket32.hpp"
#include "felix86/hle/syscall.hpp"

#ifndef SO_RCVTIMEO_OLD
#define SO_RCVTIMEO_OLD 20
#endif
#ifndef SO_SNDTIMEO_OLD
#define SO_SNDTIMEO_OLD 21
#endif
#ifndef SO_TIMESTAMP_OLD
#define SO_TIMESTAMP_OLD 29
#endif
#ifndef SO_TIMESTAMPNS_OLD
#define SO_TIMESTAMPNS_OLD 35
#endif
#ifndef SO_TIMESTAMPING_OLD
#define SO_TIMESTAMPING_OLD 37
#endif
#ifndef SO_MEMINFO
#define SO_MEMINFO 55
#endif
#ifndef SO_INCOMING_NAPI_ID
#define SO_INCOMING_NAPI_ID 56
#endif
#ifndef SO_PEERGROUPS
#define SO_PEERGROUPS 59
#endif
#ifndef SO_ZEROCOPY
#define SO_ZEROCOPY 60
#endif
#ifndef SO_TXTIME
#define SO_TXTIME 61
#endif
#ifndef SO_BINDTOIFINDEX
#define SO_BINDTOIFINDEX 62
#endif
#ifndef SO_TIMESTAMP_NEW
#define SO_TIMESTAMP_NEW 63
#endif
#ifndef SO_TIMESTAMPNS_NEW
#define SO_TIMESTAMPNS_NEW 64
#endif
#ifndef SO_TIMESTAMPING_NEW
#define SO_TIMESTAMPING_NEW 65
#endif
#ifndef SO_RCVTIMEO_NEW
#define SO_RCVTIMEO_NEW 66
#endif
#ifndef SO_SNDTIMEO_NEW
#define SO_SNDTIMEO_NEW 67
#endif
#ifndef SO_DETACH_REUSEPORT_BPF
#define SO_DETACH_REUSEPORT_BPF 68
#endif
#ifndef SO_PREFER_BUSY_POLL
#define SO_PREFER_BUSY_POLL 69
#endif
#ifndef SO_BUSY_POLL_BUDGET
#define SO_BUSY_POLL_BUDGET 70
#endif
#ifndef SO_NETNS_COOKIE
#define SO_NETNS_COOKIE 71
#endif
#ifndef SO_BUF_LOCK
#define SO_BUF_LOCK 72
#endif
#ifndef SO_RESERVE_MEM
#define SO_RESERVE_MEM 73
#endif
#ifndef SO_TXREHASH
#define SO_TXREHASH 74
#endif
#ifndef SO_RCVMARK
#define SO_RCVMARK 75
#endif
#ifndef SO_PASSPIDFD
#define SO_PASSPIDFD 76
#endif
#ifndef SO_PEERPIDFD
#define SO_PEERPIDFD 77
#endif

#ifndef SCM_PIDFD
#define SCM_PIDFD 4
#endif

static void copyReceivedMessage(x86_msghdr& guest, msghdr& host) {
    guest.msg_namelen = host.msg_namelen;
    guest.msg_flags = host.msg_flags;
    size_t remaining = guest.msg_controllen;
    guest.msg_controllen = 0;

    for (cmsghdr* cmsg = CMSG_FIRSTHDR(&host); cmsg; cmsg = CMSG_NXTHDR(&host, cmsg)) {
        const u8* data = CMSG_DATA(cmsg);
        size_t size = cmsg->cmsg_len - CMSG_LEN(0);
        u32 timestamp[6];
        if (cmsg->cmsg_level == SOL_SOCKET) {
            switch (cmsg->cmsg_type) {
            case SO_TIMESTAMP_OLD:
            case SO_TIMESTAMPNS_OLD:
            case SO_TIMESTAMPING_OLD: {
                size_t count = cmsg->cmsg_type == SO_TIMESTAMPING_OLD ? 6 : 2;
                if (size == count * sizeof(long)) {
                    for (size_t i = 0; i < count; ++i) {
                        timestamp[i] = ((const long*)data)[i];
                    }
                    data = (const u8*)timestamp;
                    size = count * sizeof(u32);
                }
                break;
            }
            case SCM_RIGHTS:
            case SCM_PIDFD: {
                size_t available = remaining > sizeof(x86_cmsghdr) ? remaining - sizeof(x86_cmsghdr) : 0;
                size_t count = std::min(size, available) / sizeof(int);
                for (size_t i = count; i < size / sizeof(int); ++i) {
                    close(((const int*)data)[i]);
                    guest.msg_flags |= MSG_CTRUNC;
                }
                if (!count) {
                    continue;
                }
                size = count * sizeof(int);
                break;
            }
            }
        }

        size_t len = sizeof(x86_cmsghdr) + size;
        if (remaining < len) {
            guest.msg_flags |= MSG_CTRUNC;
            if (remaining < sizeof(x86_cmsghdr)) {
                continue;
            }
            len = remaining;
        }
        x86_cmsghdr header{(u32)len, (u32)cmsg->cmsg_level, (u32)cmsg->cmsg_type};
        u8* dest = (u8*)(u64)guest.msg_control + guest.msg_controllen;
        memcpy(dest, &header, sizeof(header));
        memcpy(dest + sizeof(header), data, len - sizeof(header));
        size_t used = std::min(remaining, (len + 3) & ~size_t(3));
        guest.msg_controllen += used;
        remaining -= used;
    }
}

struct MessageBuffers {
    std::vector<iovec> iovecs;
    std::unique_ptr<u8[]> control;

    void prepare(msghdr& host, const x86_msghdr& guest) {
        host.msg_name = (void*)(u64)guest.msg_name;
        host.msg_namelen = guest.msg_namelen;
        host.msg_iovlen = guest.msg_iovlen;
        if (guest.msg_iov && guest.msg_iovlen <= IOV_MAX) {
            auto* start = (const x86_iovec*)(u64)guest.msg_iov;
            iovecs.assign(start, start + guest.msg_iovlen);
            host.msg_iov = iovecs.data();
        }
        if (guest.msg_control && guest.msg_controllen) {
            host.msg_controllen = size_t(guest.msg_controllen) * 2;
            control.reset(new u8[host.msg_controllen]);
            host.msg_control = control.get();
        }
    }
};

int recvmsg32(int fd, x86_msghdr* guest_msghdr, int flags) {
    msghdr host_msghdr{};
    MessageBuffers buffers;
    buffers.prepare(host_msghdr, *guest_msghdr);

    int result = interruptible_syscall(SYS_recvmsg, fd, (u64)&host_msghdr, flags);
    if (result != -1) {
        copyReceivedMessage(*guest_msghdr, host_msghdr);
    }
    return result;
}

static int prepareSendMessage(msghdr& host, const x86_msghdr& guest, MessageBuffers& buffers) {
    if (guest.msg_iovlen > IOV_MAX) {
        return -EMSGSIZE;
    }
    buffers.prepare(host, guest);
    if (!guest.msg_controllen) {
        return 0;
    }
    if (!guest.msg_control) {
        return -EFAULT;
    }
    if (guest.msg_controllen < sizeof(x86_cmsghdr)) {
        return -EINVAL;
    }

    host.msg_controllen = 0;
    const u8* control = (const u8*)(u64)guest.msg_control;
    for (size_t offset = 0; offset + sizeof(x86_cmsghdr) <= guest.msg_controllen;) {
        x86_cmsghdr header;
        memcpy(&header, control + offset, sizeof(header));
        if (header.cmsg_len < sizeof(header) || header.cmsg_len > guest.msg_controllen - offset) {
            return -EINVAL;
        }
        size_t size = header.cmsg_len - sizeof(header);
        auto* cmsg = (cmsghdr*)(buffers.control.get() + host.msg_controllen);
        cmsg->cmsg_level = header.cmsg_level;
        cmsg->cmsg_type = header.cmsg_type;
        cmsg->cmsg_len = CMSG_LEN(size);
        memcpy(CMSG_DATA(cmsg), control + offset + sizeof(header), size);
        host.msg_controllen += CMSG_SPACE(size);
        offset += (size_t(header.cmsg_len) + 3) & ~size_t(3);
    }
    return 0;
}

int sendmsg32(int fd, const x86_msghdr* guest_msghdr, int flags) {
    msghdr host_msghdr{};
    MessageBuffers buffers;
    int error = prepareSendMessage(host_msghdr, *guest_msghdr, buffers);
    if (error) {
        return error;
    }
    return interruptible_syscall(SYS_sendmsg, fd, (u64)&host_msghdr, flags);
}

int recvmmsg32(int fd, x86_mmsghdr* messages, u32 n, int flags, timespec* timeout) {
    std::vector<mmsghdr> host_mmsgs(n);
    std::vector<MessageBuffers> buffers(n);
    for (u32 i = 0; i < n; i++) {
        buffers[i].prepare(host_mmsgs[i].msg_hdr, messages[i].header);
    }

    int result = interruptible_syscall(SYS_recvmmsg, fd, (u64)host_mmsgs.data(), n, flags, (u64)timeout);

    if (result != -1) {
        for (int i = 0; i < result; i++) {
            copyReceivedMessage(messages[i].header, host_mmsgs[i].msg_hdr);
            messages[i].msg_len = host_mmsgs[i].msg_len;
        }
    }

    return result;
}

int sendmmsg32(int fd, x86_mmsghdr* messages, u32 n, int flags) {
    n = std::min<u32>(n, IOV_MAX);
    std::vector<mmsghdr> host_mmsgs(n);
    std::vector<MessageBuffers> buffers(n);
    for (u32 i = 0; i < n; i++) {
        int error = prepareSendMessage(host_mmsgs[i].msg_hdr, messages[i].header, buffers[i]);
        if (error) {
            if (!i) {
                return error;
            }
            n = i;
            break;
        }
    }

    int result = interruptible_syscall(SYS_sendmmsg, fd, (u64)host_mmsgs.data(), n, flags);

    if (result != -1) {
        for (int i = 0; i < result; i++) {
            messages[i].msg_len = host_mmsgs[i].msg_len;
        }
    }

    return result;
}

int getsockopt32(int fd, int level, int optname, char* optval, u32* optlen) {
    if (level != SOL_SOCKET) {
        return ::getsockopt(fd, level, optname, optval, optlen);
    } else {
        switch (optname) {
        case SO_RCVTIMEO_OLD:
        case SO_SNDTIMEO_OLD: {
            struct timeval host_timeval;
            socklen_t host_optlen = sizeof(host_timeval);
            int result = ::getsockopt(fd, level, optname, &host_timeval, &host_optlen);
            if (result == 0) {
                x86_timeval guest_timeval = host_timeval;
                *optlen = std::min<u32>(*optlen, sizeof(x86_timeval));
                memcpy(optval, &guest_timeval, *optlen);
            }
            return result;
        }
        case SO_DEBUG:
        case SO_REUSEADDR:
        case SO_TYPE:
        case SO_ERROR:
        case SO_DONTROUTE:
        case SO_BROADCAST:
        case SO_SNDBUF:
        case SO_RCVBUF:
        case SO_SNDBUFFORCE:
        case SO_RCVBUFFORCE:
        case SO_KEEPALIVE:
        case SO_OOBINLINE:
        case SO_NO_CHECK:
        case SO_PRIORITY:
        case SO_LINGER:
        case SO_BSDCOMPAT:
        case SO_REUSEPORT:
        case SO_PASSCRED:
        case SO_PEERCRED:
        case SO_RCVLOWAT:
        case SO_SNDLOWAT:
        case SO_SECURITY_AUTHENTICATION:
        case SO_SECURITY_ENCRYPTION_TRANSPORT:
        case SO_SECURITY_ENCRYPTION_NETWORK:
        case SO_ATTACH_FILTER:
        case SO_DETACH_FILTER:
        case SO_PEERNAME:
        case SO_TIMESTAMP_OLD:
        case SO_ACCEPTCONN:
        case SO_PEERSEC:
        case SO_PASSSEC:
        case SO_TIMESTAMPNS_OLD:
        case SO_MARK:
        case SO_TIMESTAMPING_OLD:
        case SO_PROTOCOL:
        case SO_DOMAIN:
        case SO_RXQ_OVFL:
        case SO_WIFI_STATUS:
        case SO_PEEK_OFF:
        case SO_NOFCS:
        case SO_LOCK_FILTER:
        case SO_SELECT_ERR_QUEUE:
        case SO_BUSY_POLL:
        case SO_MAX_PACING_RATE:
        case SO_BPF_EXTENSIONS:
        case SO_INCOMING_CPU:
        case SO_ATTACH_BPF:
        case SO_ATTACH_REUSEPORT_CBPF:
        case SO_ATTACH_REUSEPORT_EBPF:
        case SO_CNX_ADVICE:
        case SO_MEMINFO:
        case SO_INCOMING_NAPI_ID:
        case SO_COOKIE:
        case SO_PEERGROUPS:
        case SO_ZEROCOPY:
        case SO_TXTIME:
        case SO_BINDTOIFINDEX:
        case SO_TIMESTAMP_NEW:
        case SO_TIMESTAMPNS_NEW:
        case SO_TIMESTAMPING_NEW:
        case SO_RCVTIMEO_NEW:
        case SO_SNDTIMEO_NEW:
        case SO_DETACH_REUSEPORT_BPF:
        case SO_PREFER_BUSY_POLL:
        case SO_BUSY_POLL_BUDGET:
        case SO_NETNS_COOKIE:
        case SO_BUF_LOCK:
        case SO_RESERVE_MEM:
        case SO_TXREHASH:
        case SO_RCVMARK:
        case SO_PASSPIDFD:
        case SO_PEERPIDFD: {
            return ::getsockopt(fd, level, optname, optval, optlen);
        }
        default: {
            ERROR("Unhandled getsockopt optname: %d", optname);
            return -ENOSYS;
        }
        }
    }
}

int setsockopt32(int fd, int level, int optname, char* optval, int optlen) {
    if (level != SOL_SOCKET) {
        return ::setsockopt(fd, level, optname, optval, optlen);
    } else {
        switch (optname) {
        case SO_ATTACH_FILTER:
        case SO_ATTACH_REUSEPORT_CBPF: {
            struct sock_fprog32 {
                uint16_t len;
                uint32_t filter;
            };
            struct sock_fprog64 {
                uint16_t len;
                uint64_t filter;
            };

            if (optlen != sizeof(sock_fprog32)) {
                return -EINVAL;
            }

            sock_fprog32* prog = (sock_fprog32*)optval;
            sock_fprog64 prog64{};
            prog64.len = prog->len;
            prog64.filter = prog->filter;

            return ::setsockopt(fd, level, optname, &prog64, sizeof(sock_fprog64));
        }
        case SO_RCVTIMEO_OLD: {
            struct timeval timeval = *(x86_timeval*)optval;
            return ::setsockopt(fd, level, SO_RCVTIMEO_NEW, &timeval, sizeof(timeval));
        }
        case SO_SNDTIMEO_OLD: {
            struct timeval timeval = *(x86_timeval*)optval;
            return ::setsockopt(fd, level, SO_SNDTIMEO_NEW, &timeval, sizeof(timeval));
        }
        case SO_DEBUG:
        case SO_REUSEADDR:
        case SO_TYPE:
        case SO_ERROR:
        case SO_DONTROUTE:
        case SO_BROADCAST:
        case SO_SNDBUF:
        case SO_RCVBUF:
        case SO_SNDBUFFORCE:
        case SO_RCVBUFFORCE:
        case SO_KEEPALIVE:
        case SO_OOBINLINE:
        case SO_NO_CHECK:
        case SO_PRIORITY:
        case SO_LINGER:
        case SO_BSDCOMPAT:
        case SO_REUSEPORT:
        case SO_PASSCRED:
        case SO_PEERCRED:
        case SO_RCVLOWAT:
        case SO_SNDLOWAT:
        case SO_SECURITY_AUTHENTICATION:
        case SO_SECURITY_ENCRYPTION_TRANSPORT:
        case SO_SECURITY_ENCRYPTION_NETWORK:
        case SO_DETACH_FILTER:
        case SO_PEERNAME:
        case SO_TIMESTAMP_OLD:
        case SO_ACCEPTCONN:
        case SO_PEERSEC:
        case SO_PASSSEC:
        case SO_TIMESTAMPNS_OLD:
        case SO_MARK:
        case SO_TIMESTAMPING_OLD:
        case SO_PROTOCOL:
        case SO_DOMAIN:
        case SO_RXQ_OVFL:
        case SO_WIFI_STATUS:
        case SO_PEEK_OFF:
        case SO_NOFCS:
        case SO_LOCK_FILTER:
        case SO_SELECT_ERR_QUEUE:
        case SO_BUSY_POLL:
        case SO_MAX_PACING_RATE:
        case SO_BPF_EXTENSIONS:
        case SO_INCOMING_CPU:
        case SO_ATTACH_BPF:
        case SO_ATTACH_REUSEPORT_EBPF:
        case SO_CNX_ADVICE:
        case SO_MEMINFO:
        case SO_INCOMING_NAPI_ID:
        case SO_COOKIE:
        case SO_PEERGROUPS:
        case SO_ZEROCOPY:
        case SO_TXTIME:
        case SO_BINDTOIFINDEX:
        case SO_TIMESTAMP_NEW:
        case SO_TIMESTAMPNS_NEW:
        case SO_TIMESTAMPING_NEW:
        case SO_RCVTIMEO_NEW:
        case SO_SNDTIMEO_NEW:
        case SO_DETACH_REUSEPORT_BPF:
        case SO_PREFER_BUSY_POLL:
        case SO_BUSY_POLL_BUDGET:
        case SO_NETNS_COOKIE:
        case SO_BUF_LOCK:
        case SO_RESERVE_MEM:
        case SO_TXREHASH:
        case SO_RCVMARK:
        case SO_PASSPIDFD:
        case SO_PEERPIDFD: {
            return ::setsockopt(fd, level, optname, optval, optlen);
        }
        default: {
            ERROR("Unhandled setsockopt optname: %d", optname);
            return -ENOSYS;
        }
        }
    }
}
