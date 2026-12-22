#include <cassert>
#include <csignal>
#include <memory>
#include <new>
#include <unordered_set>
#include <errno.h>
#include <fcntl.h>
#include <fmt/format.h>
#include <linux/futex.h>
#include <linux/openat2.h>
#include <linux/seccomp.h>
#include <linux/sem.h>
#include <poll.h>
#include <sched.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include "felix86/common/global.hpp"
#undef VMIN
#include "felix86/common/log.hpp"
#include "felix86/common/qsbr.hpp"
#include "felix86/common/script.hpp"
#include "felix86/common/state.hpp"
#include "felix86/common/strace.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/hle/brk.hpp"
#include "felix86/hle/fd.hpp"
#include "felix86/hle/filesystem.hpp"
#include "felix86/hle/guest_types.hpp"
#include "felix86/hle/ioctl32.hpp"
#include "felix86/hle/ipc32.hpp"
#include "felix86/hle/mmap.hpp"
#include "felix86/hle/ptrace.hpp"
#include "felix86/hle/seccomp.hpp"
#include "felix86/hle/signals.hpp"
#include "felix86/hle/socket32.hpp"
#include "felix86/hle/syscall.hpp"
#include "felix86/hle/thread.hpp"
#include "felix86/v2/recompiler.hpp"

// Annoyingly, the ::syscall function returns -1 instead of the actual error number.
struct Result {
    Result& operator=(ssize_t inner) {
        if (inner == -1) {
            this->inner = -errno;
        } else {
            this->inner = inner;
        }
        return *this;
    }

    operator ssize_t() const {
        return inner;
    }

    operator void*() const {
        return (void*)inner;
    }

private:
    ssize_t inner = -1;
};

// We add felix86_${ARCH}_ in front of the linux related identifiers to avoid
// naming conflicts

#define felix86_x86_64_ARCH_SET_GS 0x1001
#define felix86_x86_64_ARCH_SET_FS 0x1002
#define felix86_x86_64_ARCH_GET_FS 0x1003
#define felix86_x86_64_ARCH_GET_GS 0x1004

#ifndef SS_AUTODISARM
#define SS_AUTODISARM (1U << 31)
#endif

#define SYSCALL(name, ...) (syscall(x64_to_riscv(felix86_x86_64_##name), ##__VA_ARGS__))

long interruptible_syscall(long nr, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5, u64 arg6) {
    ThreadState* state = ThreadState::Get();
    i64 result = state->recompiler->interruptibleSyscall(&state->effective_deferred_signals, nr, arg1, arg2, arg3, arg4, arg5, arg6);
    if (result < 0 && result >= -4095) {
        errno = -result;
        return -1;
    }
    return result;
}

#define INTERRUPTIBLE_SYSCALL(name, ...) (interruptible_syscall(x64_to_riscv(felix86_x86_64_##name), ##__VA_ARGS__))

static ssize_t host_result(long result) {
    return result == -1 ? -errno : result;
}

static ssize_t read_guest_wait_mask(u64 mask, u64 size, const u64** out) {
    *out = nullptr;
    if (!mask) {
        return 0;
    }

    if (size != sizeof(u64)) {
        return -EINVAL;
    }

    if (!felix86_address_check((void*)mask)) {
        return -EFAULT;
    }

    *out = (const u64*)mask;
    return 0;
}

template <typename F>
static ssize_t wait_with_guest_mask(ThreadState* state, const u64* guest_mask, F&& host_wait) {
    // If a signal happens during sigsuspend we need to defer it and activate the fault page
    // The signal needs to be set in effective_deferred_signals accordingly, so we need to temporarily change the mask
    sigset_t old_mask = state->signal_mask;
    sigset_t wait_mask = old_mask;
    if (guest_mask) {
        wait_mask.__val[0] = *guest_mask;
        sigdelset(&wait_mask, SIGKILL);
        sigdelset(&wait_mask, SIGSTOP);
    }
    u64 host_wait_mask = wait_mask.__val[0] & Signals::hostSignalMask()->__val[0];

    u64 full = -1ull;
    u64 old_host_mask = 0;
    ASSERT(syscall(SYS_rt_sigprocmask, SIG_BLOCK, &full, &old_host_mask, sizeof(u64)) == 0);

    state->signal_mask.__val[0] = wait_mask.__val[0];
    state->effective_deferred_signals |= state->deferred_signals & ~wait_mask.__val[0];

    ssize_t result = -EINTR;
    while (!state->effective_deferred_signals) {
        result = host_wait(&host_wait_mask);
        if (result != -EINTR) {
            break;
        }
    }

    if (result == -EINTR) {
        state->ArmSafepoint();
        if (guest_mask) {
            state->saved_signal_mask = old_mask;
            state->restore_saved_signal_mask = true;
            ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &host_wait_mask, nullptr, sizeof(u64)) == 0);
        } else {
            ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &old_host_mask, nullptr, sizeof(u64)) == 0);
        }
        // Will set RAX to EINTR and the actual signal will be handled in the safepoint after the syscall
        return result;
    } else {
        if (guest_mask) {
            state->signal_mask = old_mask;
            state->effective_deferred_signals = state->deferred_signals & ~old_mask.__val[0];
            if (state->effective_deferred_signals) {
                state->ArmSafepoint();
            } else {
                state->DisarmSafepoint();
            }
        }
        ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &old_host_mask, nullptr, sizeof(u64)) == 0);
        return result;
    }
}

static ssize_t guest_poll(ThreadState* state, u64 fds, u64 nfds, int timeout_ms) {
    timespec timeout;
    timespec* timeout_ptr = nullptr;
    if (timeout_ms >= 0) {
        timeout.tv_sec = timeout_ms / 1000;
        timeout.tv_nsec = (timeout_ms % 1000) * 1000000l;
        timeout_ptr = &timeout;
    }

    return wait_with_guest_mask(state, nullptr,
                                [&](const u64* host_mask) { return host_result(SYSCALL(ppoll, fds, nfds, timeout_ptr, host_mask, sizeof(u64))); });
}

static ssize_t guest_epoll_wait(ThreadState* state, bool pwait2, u64 epfd, u64 events, u64 maxevents, u64 timeout, const u64* guest_mask) {
    int max_events = INT_MAX / sizeof(x86_epoll_event);
    if ((int)maxevents <= 0 || (int)maxevents > max_events) {
        return -EINVAL;
    }

    std::unique_ptr<epoll_event[]> host_events(new (std::nothrow) epoll_event[(int)maxevents]);
    if (!host_events) {
        return -ENOMEM;
    }

    bool infinite = false;
    timespec relative = {};
    if (pwait2) {
        if (!timeout) {
            infinite = true;
        } else {
            if (!felix86_address_check((void*)timeout)) {
                return -EFAULT;
            }
            relative = *(const timespec*)timeout;
            if (relative.tv_sec < 0 || relative.tv_nsec < 0 || relative.tv_nsec >= 1000000000) {
                return -EINVAL;
            }
        }
    } else if ((int)timeout < 0) {
        infinite = true;
    } else {
        relative.tv_sec = (int)timeout / 1000;
        relative.tv_nsec = ((int)timeout % 1000) * 1000000l;
    }

    timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    if (!infinite) {
        if (relative.tv_sec > INT64_MAX - deadline.tv_sec - 1) {
            infinite = true;
        } else {
            deadline.tv_sec += relative.tv_sec;
            deadline.tv_nsec += relative.tv_nsec;
            if (deadline.tv_nsec >= 1000000000) {
                deadline.tv_sec++;
                deadline.tv_nsec -= 1000000000;
            }
        }
    }

    ssize_t result = wait_with_guest_mask(state, guest_mask, [&](const u64* host_mask) {
        timespec remaining = {};
        if (!infinite) {
            timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            remaining.tv_sec = deadline.tv_sec - now.tv_sec;
            remaining.tv_nsec = deadline.tv_nsec - now.tv_nsec;
            if (remaining.tv_nsec < 0) {
                remaining.tv_sec--;
                remaining.tv_nsec += 1000000000;
            }
            if (remaining.tv_sec < 0) {
                remaining = {};
            }
        }

        if (pwait2) {
            return host_result(SYSCALL(epoll_pwait2, epfd, host_events.get(), maxevents, infinite ? nullptr : &remaining, host_mask, sizeof(u64)));
        } else {
            long timeout_ms = infinite ? -1 : remaining.tv_sec * 1000 + (remaining.tv_nsec + 999999) / 1000000;
            return host_result(SYSCALL(epoll_pwait, epfd, host_events.get(), maxevents, timeout_ms, host_mask, sizeof(u64)));
        }
    });

    if (result > 0) {
        x86_epoll_event* guest_events = (x86_epoll_event*)events;
        for (int i = 0; i < result; i++) {
            guest_events[i] = host_events[i];
        }
    }
    return result;
}

// TODO: move me elsewhere
static bool try_strace_ioctl(int rdi, u64 rsi, u64 rdx, u64 result) {
    if (!g_config.strace) {
        return false;
    }

    switch (rsi) {
    case TCGETS:
    case TCSETS:
    case TCSETSW: {
        termios term = *(termios*)rdx;
        std::string name;
        std::string c_iflag, c_oflag, c_cflag, c_lflag;
#define ADD(name, flag)                                                                                                                              \
    if (term.c_##name & flag) {                                                                                                                      \
        c_##name += #flag "|";                                                                                                                       \
        term.c_##name &= ~flag;                                                                                                                      \
    }
        ADD(iflag, IGNBRK);
        ADD(iflag, BRKINT);
        ADD(iflag, IGNPAR);
        ADD(iflag, PARMRK);
        ADD(iflag, INPCK);
        ADD(iflag, ISTRIP);
        ADD(iflag, INLCR);
        ADD(iflag, IGNCR);
        ADD(iflag, ICRNL);
        ADD(iflag, IUCLC);
        ADD(iflag, IXON);
        ADD(iflag, IXANY);
        ADD(iflag, IXOFF);
        ADD(iflag, IMAXBEL);
        ADD(iflag, IUTF8);

        if (!c_iflag.empty()) {
            c_iflag.pop_back();
        }

        if (term.c_iflag != 0) {
            c_iflag += fmt::format("0x{:x}", term.c_iflag);
        }

        ADD(oflag, OPOST);
        ADD(oflag, OLCUC);
        ADD(oflag, ONLCR);
        ADD(oflag, OCRNL);
        ADD(oflag, ONOCR);
        ADD(oflag, ONLRET);
        ADD(oflag, OFILL);
        ADD(oflag, OFDEL);

        if (!c_oflag.empty()) {
            c_oflag.pop_back();
        }

        if (term.c_oflag != 0) {
            c_oflag += fmt::format("0x{:x}|", term.c_oflag);
        }

        ADD(cflag, CSIZE);
        ADD(cflag, CSTOPB);
        ADD(cflag, CREAD);
        ADD(cflag, PARENB);
        ADD(cflag, PARODD);
        ADD(cflag, HUPCL);
        ADD(cflag, CLOCAL);

        if (!c_cflag.empty()) {
            c_cflag.pop_back();
        }

        if (term.c_cflag != 0) {
            c_cflag += fmt::format("0x{:x}|", term.c_cflag);
        }

        ADD(lflag, ISIG);
        ADD(lflag, ICANON);
        ADD(lflag, ECHO);
        ADD(lflag, ECHOE);
        ADD(lflag, ECHOK);
        ADD(lflag, ECHONL);
        ADD(lflag, NOFLSH);
        ADD(lflag, TOSTOP);

        if (!c_lflag.empty()) {
            c_lflag.pop_back();
        }

        if (term.c_lflag != 0) {
            c_lflag += fmt::format("0x{:x}", term.c_lflag);
        }
#undef ADD

#define CHECK_NAME(id)                                                                                                                               \
    if (rsi == id)                                                                                                                                   \
        name = #id;
        CHECK_NAME(TCGETS);
        CHECK_NAME(TCSETS);
        CHECK_NAME(TCSETSW);
#undef CHECK_NAME
        STRACE("ioctl(%d, %s, {c_iflag=%s, c_oflag=%s, c_cflag=%s, c_lflag=%s}) = %d", rdi, name.c_str(), c_iflag.c_str(), c_oflag.c_str(),
               c_cflag.c_str(), c_lflag.c_str(), (int)result);
        return true;
    }
    }

    return false;
}

static bool is_xdg_open_url(const char* arg) {
    std::string_view url = arg;
    return url.starts_with("https://") || url.starts_with("http://");
}

static Result felix86_syscall_common(felix86_frame* frame, int rv_syscall, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5, u64 arg6) {
    ThreadState* state = frame->state;
    bool mode32 = state->ctx.Mode32();
    Result result;
    switch (rv_syscall) {
    case felix86_riscv64_brk: {
        result = BRK::set(mode32, arg1);
        break;
    }
    case felix86_riscv64_kcmp: {
        result = SYSCALL(kcmp, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_readv: {
        result = INTERRUPTIBLE_SYSCALL(readv, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_getrlimit: {
        result = SYSCALL(getrlimit, arg1, arg2);
        break;
    }
    case felix86_riscv64_pidfd_open: {
        result = SYSCALL(pidfd_open, arg1, arg2);
        break;
    }
    case felix86_riscv64_pidfd_getfd: {
        result = SYSCALL(pidfd_getfd, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_pidfd_send_signal: {
        result = SYSCALL(pidfd_send_signal, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_setrlimit: {
        result = SYSCALL(setrlimit, arg1, arg2);
        break;
    }
    case felix86_riscv64_set_tid_address: {
        state->clear_tid_address = (pid_t*)arg1;
        result = gettid();
        break;
    }
    case felix86_riscv64_set_robust_list: {
        result = SYSCALL(set_robust_list, arg1, arg2);
        break;
    }
    case felix86_riscv64_get_robust_list: {
        result = SYSCALL(get_robust_list, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_landlock_create_ruleset: {
        result = SYSCALL(landlock_create_ruleset, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_landlock_add_rule: {
        result = SYSCALL(landlock_add_rule, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_landlock_restrict_self: {
        result = SYSCALL(landlock_restrict_self, arg1, arg2);
        break;
    }
    case felix86_riscv64_rseq: {
        // Couldn't find any solid documentation and FEX doesn't support it either
        result = -ENOSYS;
        break;
    }
    case felix86_riscv64_userfaultfd: {
        result = -ENOSYS;
        break;
    }
    case felix86_riscv64_futex_waitv: {
        result = INTERRUPTIBLE_SYSCALL(futex_waitv, arg1, arg2, arg3, arg4, arg5, 0);
        break;
    }
    case felix86_riscv64_personality: {
        u32 persona = arg1;
        u64 old_persona = state->persona;
        if (persona == 0xffffffff) {
            result = old_persona;
        } else {
            result = SYSCALL(personality, persona & ~PER_LINUX32);
            if (result >= 0) {
                state->persona = persona;
                if (g_config.guest_memory_tracking_enabled && ((old_persona ^ persona) & READ_IMPLIES_EXEC)) {
                    state->recompiler->setPendingCacheClear(state);
                }
                result = old_persona;
            }
        }
        break;
    }
    case felix86_riscv64_process_vm_readv: {
        result = SYSCALL(process_vm_readv, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_process_vm_writev: {
        result = SYSCALL(process_vm_writev, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_prlimit64: {
        result = SYSCALL(prlimit64, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getrandom: {
        result = SYSCALL(getrandom, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_mprotect: {
        result = g_mapper->protect((void*)arg1, arg2, arg3);
        u64 start = arg1;
        u64 size = arg2;
        int prot = arg3;
        // If a page becomes non-executable we invalidate the blocks as they must now fault
        // It's faster to just invalidate them than to check what protections the pages used to have
        const bool no_exec = g_config.guest_memory_tracking_enabled && !(prot & PROT_EXEC);
        const bool writable = prot & PROT_WRITE;
        if ((writable || no_exec) && result == 0) {
            // We mark pages as read-only when we recompile their code. But if the guest program
            // decides to override that by marking them as PROT_WRITE then we can no longer keep track
            // of them. So in that case, we will invalidate everything in that region that's not a self-validating block
            InvalidationKind kind = InvalidationKind::Reset;
            if (writable) {
                kind = no_exec ? InvalidationKind::NoExec : InvalidationKind::Modify;
            }
            Recompiler::invalidateRangeGlobal(start, start + size, "mprotect", kind);
        }
        break;
    }
    case felix86_riscv64_close: {
        result = FD::close(arg1);
        break;
    }
    case felix86_riscv64_close_range: {
        result = FD::close_range(arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_copy_file_range: {
        result = SYSCALL(copy_file_range, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_shutdown: {
        result = SYSCALL(shutdown, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_shmget: {
        result = SYSCALL(shmget, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_shmat: {
        if (g_is_single_thread) {
            // Similar to mmap with MAP_SHARED
            g_is_single_thread = false;
            Recompiler::invalidateRangeGlobal(0, UINT64_MAX & ~0xFFFull, "shmat happened");
        }
        u64 result_address = 0;
        result = g_mapper->shmat(false, (int)arg1, (void*)arg2, (int)arg3, &result_address);
        if (result == 0) {
            ASSERT(result_address != 0);
            result = result_address;
        }
        if (result >= 0 && ((u64)result) > mmap_min_addr() && result <= UINT32_MAX) {
            WARN("shmat in 32-bit address space, this could cause problems with MAP_32BIT");
        }
        break;
    }
    case felix86_riscv64_shmctl: {
        result = SYSCALL(shmctl, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_shmdt: {
        if (arg1 > mmap_min_addr() && arg1 <= UINT32_MAX) {
            WARN("shmdt in 32-bit address space, this could cause problems with MAP_32BIT");
        }
        result = g_mapper->shmdt(false, (void*)arg1);
        break;
    }
    case felix86_riscv64_getsid: {
        result = SYSCALL(getsid, arg1);
        break;
    }
    case felix86_riscv64_keyctl: {
        result = SYSCALL(keyctl, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_add_key: {
        result = SYSCALL(add_key, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_request_key: {
        result = SYSCALL(request_key, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_bind: {
        // TODO: HACK: does this need porting to other socket related syscalls?
        auto sock = (sockaddr*)arg2;
        if (g_config.no_rootfs) {
            result = SYSCALL(bind, arg1, arg2, arg3);
        } else {
            if (arg3 <= 2 || sock->sa_family != AF_UNIX || (sock->sa_family == AF_UNIX && sock->sa_data[0] == 0)) {
                result = SYSCALL(bind, arg1, arg2, arg3);
            } else {
                FdPath socket_path = Filesystem::resolve((char*)sock->sa_data, true);
                int len = strlen(socket_path.full_path());
                if (len >= 108) {
                    WARN("AF_UNIX path overflowed: %s %d", socket_path.full_path(), len);
                }
                sockaddr_un addr = {0};
                addr.sun_family = AF_UNIX;
                strncpy(addr.sun_path, socket_path.full_path(), sizeof(addr.sun_path) - 1);
                size_t addrlen = offsetof(sockaddr_un, sun_path) + strlen(addr.sun_path) + 1;

                result = SYSCALL(bind, arg1, &addr, addrlen);
            }
        }
        break;
    }
    case felix86_riscv64_setpgid: {
        result = SYSCALL(setpgid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setpriority: {
        result = SYSCALL(setpriority, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getpriority: {
        result = SYSCALL(getpriority, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getrusage: {
        result = SYSCALL(getrusage, arg1, arg2);
        break;
    }
    case felix86_riscv64_getcwd: {
        result = Filesystem::Getcwd((char*)arg1, arg2);
        break;
    }
    case felix86_riscv64_symlinkat: {
        result = Filesystem::SymlinkAt((char*)arg1, arg2, (char*)arg3);
        break;
    }
    case felix86_riscv64_renameat2: {
        result = Filesystem::RenameAt2(arg1, (char*)arg2, arg3, (char*)arg4, arg5);
        break;
    }
    case felix86_riscv64_io_uring_enter: {
        if (g_config.enable_io_uring) {
            result = SYSCALL(io_uring_enter, arg1, arg2, arg3, arg4, arg5, arg6);
        } else {
            result = -ENOSYS;
        }
        break;
    }
    case felix86_riscv64_io_uring_register: {
        if (g_config.enable_io_uring) {
            result = SYSCALL(io_uring_register, arg1, arg2, arg3, arg4);
        } else {
            result = -ENOSYS;
        }
        break;
    }
    case felix86_riscv64_io_uring_setup: {
        if (g_config.enable_io_uring) {
            result = SYSCALL(io_uring_setup, arg1, arg2);
        } else {
            result = -ENOSYS;
        }
        break;
    }
    case felix86_riscv64_epoll_ctl: {
        if (arg4) {
            epoll_event host_event = *(x86_epoll_event*)arg4;
            result = SYSCALL(epoll_ctl, arg1, arg2, arg3, &host_event);
            if (result == 0) {
                *(x86_epoll_event*)arg4 = host_event;
            }
        } else {
            result = SYSCALL(epoll_ctl, arg1, arg2, arg3, nullptr);
        }
        break;
    }
    case felix86_riscv64_epoll_pwait: {
        const u64* guest_mask;
        result = read_guest_wait_mask(arg5, arg6, &guest_mask);
        if (result != 0) {
            break;
        }
        result = guest_epoll_wait(state, false, arg1, arg2, arg3, arg4, guest_mask);
        break;
    }
    case felix86_riscv64_epoll_pwait2: {
        const u64* guest_mask;
        result = read_guest_wait_mask(arg5, arg6, &guest_mask);
        if (result != 0) {
            break;
        }
        result = guest_epoll_wait(state, true, arg1, arg2, arg3, arg4, guest_mask);
        break;
    }
    case felix86_riscv64_mount: {
        result = Filesystem::Mount((char*)arg1, (char*)arg2, (char*)arg3, arg4, (void*)arg5);
        break;
    }
    case felix86_riscv64_chroot: {
        result = Filesystem::Chroot((char*)arg1);
        break;
    }
    case felix86_riscv64_pivot_root: {
        result = Filesystem::PivotRoot((char*)arg1, (char*)arg2);
        break;
    }
    case felix86_riscv64_unshare: {
        result = Threads::Unshare(arg1);
        break;
    }
    case felix86_riscv64_accept: {
        result = INTERRUPTIBLE_SYSCALL(accept, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_accept4: {
        result = INTERRUPTIBLE_SYSCALL(accept4, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_socketpair: {
        result = SYSCALL(socketpair, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setgid: {
        result = SYSCALL(setgid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setsid: {
        result = SYSCALL(setsid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setreuid: {
        result = SYSCALL(setreuid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_capset: {
        result = SYSCALL(capset, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_capget: {
        result = SYSCALL(capget, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setresuid: {
        result = SYSCALL(setresuid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setregid: {
        result = SYSCALL(setregid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setresgid: {
        result = SYSCALL(setresgid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setgroups: {
        result = SYSCALL(setgroups, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getgroups: {
        result = SYSCALL(getgroups, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setuid: {
        result = SYSCALL(setuid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_umount2: {
        result = Filesystem::Umount((char*)arg1, arg2);
        break;
    }
    case felix86_riscv64_sched_getscheduler: {
        result = SYSCALL(sched_getscheduler, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_getparam: {
        result = SYSCALL(sched_getparam, arg1, arg2);
        break;
    }
    case felix86_riscv64_sched_setparam: {
        result = SYSCALL(sched_setparam, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_clock_gettime: {
        result = SYSCALL(clock_gettime, arg1, arg2);
        break;
    }
    case felix86_riscv64_clock_getres: {
        result = SYSCALL(clock_getres, arg1, arg2);
        break;
    }
    case felix86_riscv64_getresuid: {
        result = SYSCALL(getresuid, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_getresgid: {
        result = SYSCALL(getresgid, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_gettimeofday: {
        result = SYSCALL(gettimeofday, arg1, arg2);
        break;
    }
    case felix86_riscv64_dup: {
        result = SYSCALL(dup, arg1);
        if (result > 0) {
            Ioctl32::duplicateFd(arg1, result);
        }
        break;
    }
    case felix86_riscv64_dup3: {
        result = FD::dup3(arg1, arg2, arg3);
        if (result > 0) {
            Ioctl32::duplicateFd(arg1, result);
        }
        break;
    }
    case felix86_riscv64_fstat: {
        x86_stat* guest_stat = (x86_stat*)arg2;
        struct stat host_stat;
        result = SYSCALL(fstat, arg1, &host_stat);
        if (result >= 0) {
            *guest_stat = host_stat;
        }
        break;
    }
    case felix86_riscv64_fsync: {
        result = SYSCALL(fsync, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sync: {
        result = SYSCALL(sync);
        break;
    }
    case felix86_riscv64_syncfs: {
        result = SYSCALL(syncfs, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sendfile: {
        result = INTERRUPTIBLE_SYSCALL(sendfile, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_sendmmsg: {
        result = INTERRUPTIBLE_SYSCALL(sendmmsg, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_recvmmsg: {
        result = INTERRUPTIBLE_SYSCALL(recvmmsg, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_setsockopt: {
        result = SYSCALL(setsockopt, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getsockopt: {
        result = SYSCALL(getsockopt, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_statx: {
        result = Filesystem::Statx((int)arg1, (char*)arg2, (int)arg3, (u32)arg4, (struct statx*)arg5);
        break;
    }
    case felix86_riscv64_fadvise64: {
        result = SYSCALL(fadvise64, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_fcntl: {
        result = INTERRUPTIBLE_SYSCALL(fcntl, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_pselect6: {
        const u64* guest_mask = nullptr;
        if (arg6) {
            if (!felix86_address_check((void*)arg6)) {
                result = -EFAULT;
                break;
            }
            const u64* guest_pack = (const u64*)arg6;
            result = read_guest_wait_mask(guest_pack[0], guest_pack[1], &guest_mask);
            if (result != 0) {
                break;
            }
        }
        result = wait_with_guest_mask(state, guest_mask, [&](const u64* host_mask) {
            u64 host_pack[2] = {(u64)host_mask, sizeof(u64)};
            return host_result(SYSCALL(pselect6, arg1, arg2, arg3, arg4, arg5, host_pack));
        });
        break;
    }
    case felix86_riscv64_chdir: {
        result = Filesystem::Chdir((char*)arg1);
        break;
    }
    case felix86_riscv64_fchown: {
        result = SYSCALL(fchown, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_unlinkat: {
        result = Filesystem::UnlinkAt((int)arg1, (char*)arg2, (int)arg3);
        break;
    }
    case felix86_riscv64_fchdir: {
        result = SYSCALL(fchdir, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_newfstatat: {
        struct stat stat;
        result = Filesystem::FStatAt((int)arg1, (char*)arg2, &stat, (int)arg4);
        if (result >= 0) {
            *(x86_stat*)arg3 = stat;
        }
        break;
    }
    case felix86_riscv64_sysinfo: {
        result = SYSCALL(sysinfo, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_ioctl: {
        result = INTERRUPTIBLE_SYSCALL(ioctl, arg1, arg2, arg3, arg4, arg5, arg6);

        if (!try_strace_ioctl(arg1, arg2, arg3, result)) {
        }
        break;
    }
    case felix86_riscv64_write: {
        result = INTERRUPTIBLE_SYSCALL(write, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_writev: {
        result = INTERRUPTIBLE_SYSCALL(writev, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_preadv: {
        result = INTERRUPTIBLE_SYSCALL(preadv, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_preadv2: {
        result = INTERRUPTIBLE_SYSCALL(preadv2, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_pwritev: {
        result = INTERRUPTIBLE_SYSCALL(pwritev, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_pwritev2: {
        result = INTERRUPTIBLE_SYSCALL(pwritev2, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_exit_group: {
        if (g_config.calltrace_on_exit) {
            dump_states();
        }
        g_process_globals.shm_manager.unlink();
        LOG("Process %d called exit_group(%d)", gettid(), (int)arg1);
        SYSCALL(exit_group, arg1);
        UNREACHABLE();
        break;
    }
    case felix86_riscv64_faccessat:
        arg4 = 0; // faccessat doesn't take flags while faccessat2 does
        [[fallthrough]];
    case felix86_riscv64_faccessat2: {
        result = Filesystem::FAccessAt((int)arg1, (char*)arg2, (int)arg3, (int)arg4);
        break;
    }
    case felix86_riscv64_pipe2: {
        result = SYSCALL(pipe2, arg1, arg2);
        break;
    }
    case felix86_riscv64_memfd_create: {
        result = SYSCALL(memfd_create, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_ftruncate: {
        result = SYSCALL(ftruncate, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_truncate: {
        result = Filesystem::Truncate((char*)arg1, arg2);
        break;
    }
    case felix86_riscv64_read: {
        result = INTERRUPTIBLE_SYSCALL(read, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getdents64: {
        result = FD::getdents64(arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_lgetxattr: {
        result = Filesystem::LGetXAttr((char*)arg1, (char*)arg2, (void*)arg3, arg4);
        break;
    }
    case felix86_riscv64_getxattr: {
        result = Filesystem::GetXAttr((char*)arg1, (char*)arg2, (void*)arg3, arg4);
        break;
    }
    case felix86_riscv64_fgetxattr: {
        result = SYSCALL(fgetxattr, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_setxattr: {
        result = Filesystem::SetXAttr((char*)arg1, (char*)arg2, (void*)arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_lsetxattr: {
        result = Filesystem::LSetXAttr((char*)arg1, (char*)arg2, (void*)arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_fsetxattr: {
        result = SYSCALL(fsetxattr, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_removexattr: {
        result = Filesystem::RemoveXAttr((char*)arg1, (char*)arg2);
        break;
    }
    case felix86_riscv64_lremovexattr: {
        result = Filesystem::LRemoveXAttr((char*)arg1, (char*)arg2);
        break;
    }
    case felix86_riscv64_fremovexattr: {
        result = SYSCALL(fremovexattr, arg1, arg2);
        break;
    }
    case felix86_riscv64_pwrite64: {
        result = INTERRUPTIBLE_SYSCALL(pwrite64, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_pread64: {
        result = INTERRUPTIBLE_SYSCALL(pread64, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_signalfd4: {
        WARN("Calling signalfd...");
        result = SYSCALL(signalfd4, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_openat: {
        result = g_fs->OpenAt(mode32, (int)arg1, (char*)arg2, (int)arg3, arg4);
        break;
    }
    case felix86_riscv64_openat2: {
        open_how* how = (open_how*)arg3;
        if (how->resolve) {
            IMPORTANT("Ignored how->resolve flags: %llx", how->resolve);
        }
        result = g_fs->OpenAt(mode32, (int)arg1, (char*)arg2, how->flags, how->mode);
        break;
    }
    case felix86_riscv64_tgkill: {
        if (arg3 != 0) { // sig==0 is used to check if process exists
            SIGLOG("%d is calling tgkill with sig: %d for TGID: %d and TID: %d", gettid(), (int)arg3, (int)arg1, (int)arg2);
        }
        result = SYSCALL(tgkill, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_tkill: {
        if (arg2 != 0) {
            SIGLOG("%d is calling tkill with sig: %d for TID: %d", gettid(), (int)arg2, (int)arg1);
        }
        result = SYSCALL(tkill, arg1, arg2);
        break;
    }
    case felix86_riscv64_kill: {
        if (arg2 != 0) {
            SIGLOG("%d is calling kill with sig: %d and PID: %d", gettid(), (int)arg2, (int)arg1);
        }
        result = SYSCALL(kill, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_mmap: {
#ifndef MAP_32BIT
#define MAP_32BIT 0x40
#endif
        u64 flags = arg4;
        if (g_is_single_thread && (flags & MAP_TYPE) != MAP_PRIVATE) {
            // If a MAP_SHARED happens we can no longer do single threaded optimizations like not emitting TSO fences
            g_is_single_thread = false;
            Recompiler::invalidateRangeGlobal(0, UINT64_MAX & ~0xFFFull, "MAP_SHARED happened");
        }
        // The MAP_32BIT flag is x86 only so we need to emulate it
        // For example, Mono tries to use it to allocate code cache pages near the executable so that it can use
        // +-2GiB jumps. If it doesn't get them near enough it will eventually crash and die.
        // We need to also track fixed mappings in the 32-bit address space
        bool is_fixed = ((flags & MAP_FIXED) || (flags & MAP_FIXED_NOREPLACE)) && arg1 <= UINT32_MAX;
        bool is_mmap32 = is_fixed || (flags & MAP_32BIT) || mode32;
        result = (ssize_t)g_mapper->map(is_mmap32, (void*)arg1, arg2, arg3, (int)arg4, (int)arg5, arg6);

        // If there's any blocks in any threads that match this mmapped range they need to be invalidated
        if (result > 0) {
            Recompiler::invalidateRangeGlobal(result, result + arg2, "mmap");

            if ((int)arg5 != -1) {
                // uses file descriptor, mmaps file to memory, may need to update mappings
                // this can occur when using something like dlopen or when the interpreter initially loads the symbols
                g_symbols_cached = false;
            }
        }
        break;
    }
    case felix86_riscv64_munmap: {
        // Track unmaps in the 32-bit address space for MAP_32BIT in 64-bit mode
        bool is_munmap32 = arg1 <= UINT32_MAX || mode32;
        result = g_mapper->unmap(is_munmap32, (void*)arg1, arg2);

        if (result == 0) {
            Recompiler::invalidateRangeGlobal(arg1, arg1 + arg2, "munmap");
            g_symbols_cached = false;
        }
        break;
    }
    case felix86_riscv64_setitimer: {
        result = SYSCALL(setitimer, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timer_create: {
        result = SYSCALL(timer_create, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timer_gettime: {
        result = SYSCALL(timer_gettime, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timer_settime: {
        result = SYSCALL(timer_settime, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timer_getoverrun: {
        result = SYSCALL(timer_getoverrun, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timer_delete: {
        result = SYSCALL(timer_delete, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getuid: {
        result = SYSCALL(getuid);
        break;
    }
    case felix86_riscv64_fdatasync: {
        result = SYSCALL(fdatasync, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_geteuid: {
        result = SYSCALL(geteuid);
        break;
    }
    case felix86_riscv64_getegid: {
        result = SYSCALL(getegid);
        break;
    }
    case felix86_riscv64_utimensat: {
        result = Filesystem::UtimensAt(arg1, (const char*)arg2, (struct timespec*)arg3, arg4);
        break;
    }
    case felix86_riscv64_getgid: {
        result = SYSCALL(getgid);
        break;
    }
    case felix86_riscv64_setfsgid: {
        result = SYSCALL(setfsgid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_setfsuid: {
        result = SYSCALL(setfsuid, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getppid: {
        result = SYSCALL(getppid);
        break;
    }
    case felix86_riscv64_getpid: {
        result = SYSCALL(getpid);
        break;
    }
    case felix86_riscv64_getpgid: {
        result = SYSCALL(getpgid, arg1);
        break;
    }
    case felix86_riscv64_gettid: {
        result = SYSCALL(gettid);
        break;
    }
    case felix86_riscv64_seccomp: {
        switch (arg1) {
        case SECCOMP_SET_MODE_STRICT: {
            WARN("seccomp(SECCOMP_SET_MODE_STRICT)");
            result = -EINVAL;
            break;
        }
        case SECCOMP_SET_MODE_FILTER: {
            if (!Seccomp::setFilter(arg2, (void*)arg3, 0)) {
                WARN("Seccomp::setFilter failed");
                result = -EINVAL;
            } else {
                result = 0;
            }
            break;
        }
        default: {
            WARN("seccomp(%lx)", arg1);
            result = -EINVAL;
            break;
        }
        }
        break;
    }
    case felix86_riscv64_socket: {
        result = SYSCALL(socket, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_connect: {
        // TODO: HACK: port this to 32-bit socket syscalls too
        if (g_config.no_rootfs) {
            result = INTERRUPTIBLE_SYSCALL(connect, arg1, arg2, arg3, arg4, arg5, arg6);
        } else {
            auto sock = (sockaddr*)arg2;
            if (arg3 <= 2 || sock->sa_family != AF_UNIX || (sock->sa_family == AF_UNIX && sock->sa_data[0] == 0)) {
                result = INTERRUPTIBLE_SYSCALL(connect, arg1, arg2, arg3, arg4, arg5, arg6);
            } else {
                FdPath socket_path = Filesystem::resolve((char*)sock->sa_data, true);
                int len = strlen(socket_path.full_path());
                if (len >= 108) {
                    WARN("AF_UNIX path overflowed: %s %d", socket_path.full_path(), len);
                }
                sockaddr_un addr = {0};
                addr.sun_family = AF_UNIX;
                strncpy(addr.sun_path, socket_path.full_path(), sizeof(addr.sun_path) - 1);
                size_t addrlen = offsetof(sockaddr_un, sun_path) + strlen(addr.sun_path) + 1;

                result = INTERRUPTIBLE_SYSCALL(connect, arg1, (u64)&addr, addrlen);
            }
        }
        break;
    }
    case felix86_riscv64_mremap: {
        result = (u64)g_mapper->remap(mode32, (void*)arg1, arg2, arg3, arg4, (void*)arg5);
        if (result > 0) {
            Recompiler::invalidateRangeGlobal(arg1, arg1 + arg2, "mremap");
            Recompiler::invalidateRangeGlobal(result, result + arg3, "mremap");
        }
        break;
    }
    case felix86_riscv64_msync: {
        result = SYSCALL(msync, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sendto: {
        result = INTERRUPTIBLE_SYSCALL(sendto, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_times: {
        result = SYSCALL(times, arg1);
        break;
    }
    case felix86_riscv64_recvfrom: {
        result = INTERRUPTIBLE_SYSCALL(recvfrom, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_lseek: {
        result = SYSCALL(lseek, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_getcpu: {
        result = SYSCALL(getcpu, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_nanosleep: {
        result = INTERRUPTIBLE_SYSCALL(nanosleep, arg1, arg2);
        break;
    }
    case felix86_riscv64_uname: {
        struct utsname host_uname;
        struct utsname* guest_uname = (struct utsname*)arg1;
        if (uname(&host_uname) == 0) {
            memcpy(guest_uname->nodename, host_uname.nodename, sizeof(host_uname.nodename));
            memcpy(guest_uname->domainname, host_uname.domainname, sizeof(host_uname.domainname));
        } else {
            strcpy(guest_uname->nodename, "felix86");
            WARN("Failed to determine host node name");
        }
        strcpy(guest_uname->sysname, "Linux");
        strcpy(guest_uname->release, (state->persona & UNAME26) ? "2.6.60" : "5.0.0");
        std::string version = "#1 SMP " __DATE__ " " __TIME__;
        strcpy(guest_uname->version, version.c_str());
        strcpy(guest_uname->machine, ((state->persona & PER_MASK) == PER_LINUX32) ? "i686" : "x86_64");
        result = 0;
        break;
    }
    case felix86_riscv64_listxattr: {
        result = Filesystem::Listxattr((char*)arg1, (char*)arg2, arg3, false);
        break;
    }
    case felix86_riscv64_llistxattr: {
        result = Filesystem::Listxattr((char*)arg1, (char*)arg2, arg3, true);
        break;
    }
    case felix86_riscv64_flistxattr: {
        result = SYSCALL(flistxattr, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_timerfd_create: {
        result = SYSCALL(timerfd_create, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timerfd_settime: {
        result = SYSCALL(timerfd_settime, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_timerfd_gettime: {
        result = SYSCALL(timerfd_gettime, arg1, arg2);
        break;
    }
    case felix86_riscv64_statfs: {
        result = Filesystem::StatFs((char*)arg1, (struct statfs*)arg2);
        break;
    }
    case felix86_riscv64_fstatfs: {
        result = SYSCALL(fstatfs, arg1, arg2);
        break;
    }
    case felix86_riscv64_getsockname: {
        result = SYSCALL(getsockname, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_madvise: {
        result = SYSCALL(madvise, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_exit: {
        if (g_config.calltrace_on_exit) {
            dump_states();
        }
        g_process_globals.shm_manager.removeThread(state->thread_stats);
        LOG("Thread %d exited with SYS_exit(%d)", gettid(), (int)arg1);
        if (state->clear_tid_address) {
            __atomic_store_n(state->clear_tid_address, 0, __ATOMIC_SEQ_CST);
            syscall(SYS_futex, state->clear_tid_address, FUTEX_WAKE, ~0ULL, 0, 0, 0);
        }
        sigset_t all;
        sigfillset(&all);
        syscall(SYS_rt_sigprocmask, SIG_SETMASK, &all, nullptr, 8);
        void* host_stack = state->host_stack;
        ThreadState::Destroy(state);
        Threads::ExitThread(host_stack, arg1);
        UNREACHABLE();
        break;
    }
    case felix86_riscv64_eventfd2: {
        result = SYSCALL(eventfd2, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_fchmod: {
        result = SYSCALL(fchmod, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_fchmodat: {
        result = Filesystem::FChmodAt((int)arg1, (char*)arg2, arg3);
        break;
    }
    case felix86_riscv64_fchmodat2: {
        result = -ENOSYS; // TODO: support me in newer kernel versions (>= 6.6)
        break;
    }
    case felix86_riscv64_recvmsg: {
        result = INTERRUPTIBLE_SYSCALL(recvmsg, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_sendmsg: {
        result = INTERRUPTIBLE_SYSCALL(sendmsg, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_semget: {
        result = SYSCALL(semget, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_semop: {
        result = INTERRUPTIBLE_SYSCALL(semop, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_semtimedop: {
        result = INTERRUPTIBLE_SYSCALL(semtimedop, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_semctl: {
        x64_semid64_ds* guest_semi = (x64_semid64_ds*)arg4;
        switch (arg3) {
        case IPC_SET: {
            ASSERT(guest_semi);
            struct semid64_ds host_semi{};
            host_semi = *guest_semi;
            result = SYSCALL(semctl, arg1, arg2, arg3, &host_semi);
            if (result == 0) {
                *guest_semi = host_semi;
            }
            break;
        }
        case SEM_STAT:
        case SEM_STAT_ANY:
        case IPC_STAT: {
            struct semid64_ds host_semi{};
            result = SYSCALL(semctl, arg1, arg2, arg3, &host_semi);
            if (result == 0) {
                ASSERT(guest_semi);
                *guest_semi = host_semi;
            }
            break;
        }
        case SEM_INFO:
        case IPC_INFO:
        case IPC_RMID:
        case GETPID:
        case GETNCNT:
        case GETZCNT:
        case GETVAL:
        case GETALL:
        case SETALL:
        case SETVAL: {
            result = SYSCALL(semctl, arg1, arg2, arg3, arg4, arg5, arg6);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
        break;
    }
    case felix86_riscv64_flock: {
        result = INTERRUPTIBLE_SYSCALL(flock, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_clock_nanosleep: {
        result = INTERRUPTIBLE_SYSCALL(clock_nanosleep, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_rt_sigqueueinfo: {
        result = SYSCALL(rt_sigqueueinfo, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_rt_tgsigqueueinfo: {
        result = SYSCALL(rt_tgsigqueueinfo, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_rt_sigaction: {
        if (arg4 != sizeof(u64)) {
            result = -EINVAL;
            break;
        }

        if (arg1 > 64 || arg1 == 0) {
            result = -EINVAL;
            break;
        }

        x64_sigaction* act = (x64_sigaction*)arg2;
        if (act && (arg1 == SIGKILL || arg1 == SIGSTOP)) {
            result = -EINVAL;
            break;
        }

        RegisteredSignal old = *SignalHandlerTable::getRegisteredSignal(state->signal_table, arg1);
        if (act) {
            auto handler = act->handler;
            Signals::registerSignalHandler(state, arg1, (u64)handler, act->sa_mask, act->sa_flags, act->restorer);
#if 0
            PLAIN("Installed signal handler %s at:", strsignal(arg1));
            print_address((u64)handler);
            PLAIN("Flags: %lx\n", act->sa_flags);
#endif
        }

        x64_sigaction* old_act = (x64_sigaction*)arg3;
        if (old_act) {
            old_act->handler = old.func;
            old_act->sa_flags = old.flags;
            old_act->sa_mask = old.mask;
            old_act->restorer = old.restorer;
        }

        result = 0;
        break;
    }
    case felix86_riscv64_rt_sigtimedwait: {
        result = INTERRUPTIBLE_SYSCALL(rt_sigtimedwait, arg1, arg2, arg3, arg4, arg5, arg6);
        WARN_ONCE("This program uses rt_sigtimedwait");
        break;
    }
    case felix86_riscv64_sched_yield: {
        result = SYSCALL(sched_yield);
        break;
    }
    case felix86_riscv64_get_mempolicy: {
        result = SYSCALL(get_mempolicy, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_set_mempolicy: {
        result = SYSCALL(set_mempolicy, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_membarrier: {
        result = SYSCALL(membarrier, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_mknodat: {
        result = Filesystem::MknodAt(arg1, (const char*)arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_sigaltstack: {
        result = Signals::sigaltstack(state, (stack_t*)arg1, (stack_t*)arg2, arg3);
        break;
    }
    case felix86_riscv64_prctl: {
#ifndef PR_GET_AUXV
#define PR_GET_AUXV 0x41555856
#endif
        int option = arg1;
        switch (option) {
        case PR_GET_AUXV: {
            if (arg4 || arg5) {
                WARN("PR_GET_AUXV with arg4 or arg5");
                result = -EINVAL;
            } else {
                void* addr = (void*)arg2;
                size_t size = arg3;
                size_t actual_size = std::min(size, g_guest_auxv_size);
                memcpy(addr, (void*)g_guest_auxv, actual_size);
                result = actual_size;
            }
            break;
        }
        case PR_SET_SECCOMP:
        case PR_GET_SECCOMP: {
            if (option == PR_SET_SECCOMP && arg2 == SECCOMP_MODE_FILTER) {
                if (!Seccomp::setFilter(0, (void*)arg3, 0)) {
                    WARN("Seccomp::setFilter failed");
                    result = -EINVAL;
                } else {
                    result = 0;
                }
            } else {
                WARN("prctl(SECCOMP, %lu) not implemented", arg2);
                result = -EINVAL;
            }
            break;
        }
        case PR_SET_SYSCALL_USER_DISPATCH: {
            // Not supported
            WARN("prctl(PR_SET_SYSCALL_USER_DISPATCH) not supported");
            result = -EINVAL;
            break;
        }
        default: {
            result = SYSCALL(prctl, arg1, arg2, arg3, arg4, arg5, arg6);
            break;
        }
        }
        break;
    }
    case felix86_riscv64_futex: {
        result = INTERRUPTIBLE_SYSCALL(futex, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_inotify_init1: {
        result = SYSCALL(inotify_init1, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_inotify_add_watch: {
        result = Filesystem::INotifyAddWatch(arg1, (char*)arg2, arg3);
        break;
    }
    case felix86_riscv64_inotify_rm_watch: {
        result = SYSCALL(inotify_rm_watch, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_fallocate: {
        result = SYSCALL(fallocate, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_getaffinity: {
        result = SYSCALL(sched_getaffinity, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_getattr: {
        result = SYSCALL(sched_getattr, arg1, arg2, arg3, arg4);
        break;
    }
    case felix86_riscv64_sched_setattr: {
        result = SYSCALL(sched_setattr, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_sched_setaffinity: {
        result = SYSCALL(sched_setaffinity, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_get_priority_min: {
        result = SYSCALL(sched_get_priority_min, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_get_priority_max: {
        result = SYSCALL(sched_get_priority_max, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sched_setscheduler: {
        result = SYSCALL(sched_setscheduler, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_mincore: {
        result = SYSCALL(mincore, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_listen: {
        result = SYSCALL(listen, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_clone3: {
        result = -ENOSYS; // don't support these for now
        break;
    }
    case felix86_riscv64_clone: {
        u64 child_tid = arg4;
        u64 parent_tid = arg3;
        u64 guest_flags = arg1;
        CloneArgs args{
            .parent_state = state,
            .guest_flags = guest_flags,
            .parent_tid = (pid_t*)parent_tid,
            .child_tid = (pid_t*)child_tid,
            .new_tls = arg5,
            .new_rsp = arg2,
            .new_rip = state->ctx.gprs[X86_REF_RCX],
            .new_thread = 0,
            .new_tid = 0,
        };
        result = Threads::Clone(state, &args);
        break;
    }
    case felix86_riscv64_wait4: {
        if (g_config.ptrace_enabled) {
            result = Ptrace::wait4(arg1, (int*)arg2, arg3, (struct rusage*)arg4);
        } else {
            result = INTERRUPTIBLE_SYSCALL(wait4, arg1, arg2, arg3, arg4);
        }
        break;
    }
    case felix86_riscv64_splice: {
        result = INTERRUPTIBLE_SYSCALL(splice, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_waitid: {
        GUESTPTRACELOG("waitid is not implemented for ptrace");
        result = INTERRUPTIBLE_SYSCALL(waitid, arg1, arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_fchownat: {
        result = Filesystem::FChownAt(arg1, (const char*)arg2, arg3, arg4, arg5);
        break;
    }
    case felix86_riscv64_ioprio_get: {
        result = SYSCALL(ioprio_get, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_ioprio_set: {
        result = SYSCALL(ioprio_set, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_sync_file_range: {
        result = SYSCALL(sync_file_range, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_mlock: {
        result = SYSCALL(mlock, arg1, arg2);
        break;
    }
    case felix86_riscv64_munlock: {
        result = SYSCALL(munlock, arg1, arg2);
        break;
    }
    case felix86_riscv64_mlock2: {
        result = SYSCALL(mlock2, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_mlockall: {
        result = SYSCALL(mlockall, arg1);
        break;
    }
    case felix86_riscv64_munlockall: {
        result = SYSCALL(munlockall);
        break;
    }
    case felix86_riscv64_mkdirat: {
        result = Filesystem::MkdirAt(arg1, (char*)arg2, arg3);
        break;
    }
    case felix86_riscv64_execve: {
        if (!arg1) {
            WARN("execve with nullptr as executable path?");
            result = -EINVAL;
            break;
        }

        if (g_config.xdg_open_passthrough && std::filesystem::path((char*)arg1).filename() == "xdg-open") {
            const char* url = nullptr;
            if (arg2) {
                size_t ptr_size = mode32 ? 4 : 8;
                u64 argv0_ptr = 0, url_ptr = 0, next_ptr = 0;
                memcpy(&argv0_ptr, (u8*)arg2, ptr_size);
                if (argv0_ptr) {
                    memcpy(&url_ptr, (u8*)arg2 + ptr_size, ptr_size);
                }
                if (url_ptr) {
                    memcpy(&next_ptr, (u8*)arg2 + ptr_size * 2, ptr_size);
                }
                if (url_ptr && !next_ptr && is_xdg_open_url((const char*)url_ptr)) {
                    url = (const char*)url_ptr;
                }
            }

            if (!url) {
                VERBOSE("xdg-open wasn't called with a URL, using the guest xdg-open instead");
            } else {
                const char* xdg_argv[] = {"xdg-open", url, nullptr};

                LOG("Calling host xdg-open: %s", url);

                g_process_globals.shm_manager.unlink();

                ThreadState::Set(nullptr);
                execvpe("xdg-open", (char* const*)xdg_argv, environ);
                ThreadState::Set(state);

                WARN("Couldn't run the host xdg-open with error %s, running the guest xdg-open instead", strerror(errno));
            }
        }

        FdPath fd_path = Filesystem::resolve((char*)arg1, true);

        if (!fd_path.path() || !std::filesystem::exists(fd_path.full_path())) {
            WARN("Execve couldn't find path: %s", (char*)arg1);
            result = -ENOENT;
            break;
        }

        std::filesystem::path path = fd_path.full_path();
        if (!std::filesystem::is_regular_file(path)) {
            WARN("Not regular file during execve: %s", path.c_str());
            result = -ENOENT;
            break;
        }

        std::vector<const char*> argv;
        std::vector<const char*> envp;
        std::string script_interpreter;
        std::string argv0_original;
        std::vector<std::string> script_args;

        // This is going to be the first argument in execve
        // Depending on if binfmt_misc is installed or not, it will be either the guest
        // executable or the emulator
        std::filesystem::path executable;

        bool is_script = Script::Peek(path) == Script::PeekResult::Script;
        if (!g_config.binfmt_misc_installed) {
            // If binfmt_misc is not installed, push the emulator at the start of the arguments
            executable = g_emulator_path;
            argv.push_back(executable.c_str());

            if (!is_script && check_if_privileged_executable(path)) {
                // If this is a privileged executable, it won't work out if we don't have binfmt_misc support
                // Because binfmt_misc would see that the binary has extra permissions and give the emulator
                // those permissions as well. When we run it through the emulator manually however, we can't
                // do the same. So warn that this might end badly.
                WARN("About to run privileged executable %s, but there's no binfmt_misc support, so things may go wrong. Please enable "
                     "binfmt_misc support by running `felix86 -b` and disabling it for any other x86/x86-64 emulators",
                     path.c_str());
            }
        } else {
            executable = path;
        }

        // Don't push the emulator, push just the executable and binfmt_misc will figure it out
        // If it's a script we need to push the interpreter too
        if (is_script) {
            Script script(path);
            const std::string& args = script.GetArgs();
            script_interpreter = script.GetInterpreter();
            argv0_original = std::string("__FELIX86_ARGV0=") + script_interpreter;
            FdPath interpreter_fd_path = Filesystem::resolve(script_interpreter.c_str(), true);
            if (interpreter_fd_path.is_error() || !interpreter_fd_path.full_path()) {
                WARN("Interpreter not found during execve: %s", script_interpreter.c_str());
                result = -ENOENT;
                break;
            }
            ASSERT(interpreter_fd_path.full_path()[0] == '/');
            script_interpreter = interpreter_fd_path.full_path();
            script_args = split_string(args, ' ');
            argv.push_back(script_interpreter.c_str());
            for (auto it = script_args.begin(); it < script_args.end(); it++) {
                if (it->empty())
                    continue;

                argv.push_back(it->c_str());
            }

            if (g_config.binfmt_misc_installed) {
                executable = script_interpreter;
            } else {
                // Retain emulator path
            }

            path = std::filesystem::absolute(path);
            if (path.string().find(g_config.rootfs_path.string()) != 0) {
                WARN("Script path is not inside rootfs? %s", path.c_str()); // TODO: might be inside a fakemounted folder, check and don't warn
            } else {
                // We are running it through emulated bash, so the script itself needs to be a regular path
                path = path.string().substr(g_config.rootfs_path.string().size());
            }

            envp.push_back(argv0_original.c_str());

            // Pass the unresolved path to the interpreter. The interpreter will do path resolving by itself,
            // and it's important to maintain the correct argv0.
            // It's important that argv0 is correctly passed, for example winecfg which is a symlink into wineapploader
            // which behaves differently based on the argv0.
            argv.push_back((char*)arg1);
        } else {
            // Change the emulated argv0 to be what we got in the execve, but pass the resolved path to the emulator
            u64 guest_argv0 = 0;
            if (arg2) {
                memcpy(&guest_argv0, (u8*)arg2, mode32 ? 4 : 8);
            }
            argv0_original = std::string("__FELIX86_ARGV0=") + (guest_argv0 ? (const char*)guest_argv0 : "");
            envp.push_back(argv0_original.c_str());
            argv.push_back(path.c_str());
        }

        std::string execfn_original = std::string("__FELIX86_EXECFN=") + (char*)arg1;
        envp.push_back(execfn_original.c_str());

        if (arg2) {
            u8* guest_argv = (u8*)arg2;
            u64 argv0 = 0;
            memcpy(&argv0, guest_argv, mode32 ? 4 : 8);
            if (argv0 != 0) {
                guest_argv += mode32 ? 4 : 8;
                while (true) {
                    u64 ptr = 0;
                    memcpy(&ptr, guest_argv, mode32 ? 4 : 8);
                    if (ptr == 0) {
                        break;
                    }

                    argv.push_back((const char*)ptr);
                    guest_argv += mode32 ? 4 : 8;
                }
            }
        } else {
            WARN("argv null during execve...?");
        }
        argv.push_back(nullptr);

        std::unordered_set<std::string_view> guest_overrides;
        std::string guest_envs = "__FELIX86_GUEST_ENVS=";
        if (arg3) {
            u8* guest_envp = (u8*)arg3;
            while (true) {
                u64 ptr = 0;
                memcpy(&ptr, guest_envp, mode32 ? 4 : 8);
                if (ptr == 0) {
                    break;
                }

                guest_envp += mode32 ? 4 : 8;

                constexpr const char* felix86_start = "FELIX86_";
                if (strncmp((const char*)ptr, felix86_start, strlen(felix86_start)) == 0) {
                    // If it starts with FELIX86_, a guest program is trying to pass us config options
                    // This isn't any less secure than a host program passing them to a guest setuid program
                    // which can reject them from secure_getenv.
                    // So pass them along to the host for convenience (such as being able to set FELIX86 env vars
                    // in the Steam environment from the GUI)
                    std::string_view env = (const char*)ptr;
                    guest_overrides.insert(env.substr(0, env.find('=')));
                    envp.push_back((const char*)ptr);
                } else {
                    // Transform to hex because environment variables may have commas
                    guest_envs += string_to_hex((const char*)ptr);
                    guest_envs += ",";
                }
            }

            if (!guest_envs.empty()) {
                guest_envs.pop_back();
            }

            envp.push_back(guest_envs.c_str());
        } else {
            WARN("envp null during execve...?");
        }

        char** host_environ = environ;
        while (*host_environ) {
            std::string_view env = *host_environ;
            if (env.find("__FELIX86") == std::string_view::npos && !guest_overrides.contains(env.substr(0, env.find('=')))) {
                envp.push_back(*host_environ);
            }
            host_environ++;
        }

        std::string flags;
        std::string former_tracee;
        std::string parent_tid_env = std::string("__FELIX86_PARENT_TID=") + std::to_string(state->ptrace_data.constants.parent_tid);
        envp.push_back(parent_tid_env.c_str());
        if (Ptrace::is_traced(state)) {
            flags = std::string("__FELIX86_PTRACE_FLAGS=") + std::to_string(state->ptrace_data.constants.flags);
            former_tracee = std::string("__FELIX86_PTRACE_FORMER_TRACEE=") + std::to_string(gettid());
            envp.push_back(flags.c_str());
            envp.push_back(former_tracee.c_str());
        }

        envp.push_back("__FELIX86_EXECVE=1");
        std::string online_env = std::string("__FELIX86_ONLINE_CPUS=");
        if (!g_online_cpu_string.empty()) {
            online_env += g_online_cpu_string;
            envp.push_back(online_env.c_str());
        }
        std::string rootfs_env = std::string("__FELIX86_ROOTFS=") + g_config.rootfs_path.string();
        envp.push_back(rootfs_env.c_str());
        std::string extensions_env = "__FELIX86_EXTENSIONS=" + get_extensions();
        envp.push_back(extensions_env.c_str());
        std::string mounts_env = std::string("__FELIX86_MOUNTS=") + g_mounts_path.string();
        envp.push_back(mounts_env.c_str());
        size_t current_mount = 0;
        std::vector<std::string> mount_envs;
        for (auto& mount_path : g_process_globals.mount_paths) {
            mount_envs.push_back(std::string("__FELIX86_MOUNT_") + std::to_string(current_mount++) + "=" + mount_path.string());
        }
        for (auto& mount_env : mount_envs) {
            envp.push_back(mount_env.c_str());
        }
        // We only care about the first u64 and this is unlikely to ever change
        std::string mask_env = std::string("__FELIX86_SIGNAL_MASK=") + std::to_string(state->signal_mask.__val[0]);
        envp.push_back(mask_env.c_str());
        envp.push_back(nullptr);

        std::string args = "";
        for (auto arg : argv) {
            args += " ";
            args += arg ? arg : "";
        }

        if (g_config.verbose) {
            std::string full;
            for (auto env : envp) {
                if (env) {
                    full += env;
                    full += " ";
                }
            }
            VERBOSE("Child environment: %s", full.c_str());
        }

        g_process_globals.shm_manager.unlink();

        LOG("Running execve on %s, wish me luck. Args:%s", executable.c_str(), args.c_str());

        // Despite our wishes, execve will raise a SIGTRAP if traced
        // We want to raise our own guest SIGTRAP after felix86 initialization happens instead
        // So we detect this SIGTRAP on the tracer side and skip it
        // Since we can't use PTRACE_O_TRACEEXEC because an execve trap can be the first stop a tracee gets
        // we set ThreadState (gp register) to null, and on the tracer side we can detect that the
        // remote gp is null and that this is a SIGTRAP, which means it's the execve SIGTRAP
        // Note that we can't use in_clone here because the $gp register will point to uninitialized memory
        // as the execve has loaded the new process
        ThreadState::Set(nullptr);
        result = syscall(SYS_execve, executable.c_str(), &argv[0], envp.data());
        // If execve fails, set it back
        ThreadState::Set(state);

        ssize_t error = result;
        WARN("Error during execve: %d %s (executable: %s)", (int)error, strerror(-error), executable.c_str());
        break;
    }
    case felix86_riscv64_umask: {
        result = SYSCALL(umask, arg1, arg2, arg3, arg4, arg5, arg6);
        break;
    }
    case felix86_riscv64_ptrace: {
        if (!g_config.ptrace_enabled) {
            // TODO: remove me when we rewrite result/SYSCALL macro to not use errno
            errno = EPERM; // since -EPERM == -1 the result operator= will use errno...
            result = -EPERM;
            break;
        }

        result = Ptrace::sys_ptrace((felix86_ptrace_request)arg1, arg2, (void*)arg3, (void*)arg4);
        break;
    }
    case felix86_riscv64_ppoll: {
        const u64* guest_mask;
        result = read_guest_wait_mask(arg4, arg5, &guest_mask);
        if (result != 0) {
            break;
        }
        result = wait_with_guest_mask(state, guest_mask,
                                      [&](const u64* host_mask) { return host_result(SYSCALL(ppoll, arg1, arg2, arg3, host_mask, sizeof(u64))); });
        break;
    }
    case felix86_riscv64_linkat: {
        result = Filesystem::LinkAt((int)arg1, (char*)arg2, (int)arg3, (char*)arg4, (int)arg5);
        break;
    }
    case felix86_riscv64_readlinkat: {
        if (arg2 == arg3) {
            WARN("arg2 == arg3 during readlinkat");
        }
        result = Filesystem::ReadlinkAt((int)arg1, (char*)arg2, (char*)arg3, (int)arg4);
        break;
    }
    case felix86_riscv64_getpeername: {
        result = SYSCALL(getpeername, arg1, arg2, arg3);
        break;
    }
    case felix86_riscv64_rt_sigsuspend: {
        SIGLOG("Entering rt_sigsuspend");
        if (arg2 != sizeof(u64)) {
            result = -EINVAL;
            break;
        }

        const u64* guest_mask = (const u64*)arg1;
        if (!guest_mask || !felix86_address_check((void*)guest_mask)) {
            result = -EFAULT;
            break;
        }

        result =
            wait_with_guest_mask(state, guest_mask, [](const u64* host_mask) { return host_result(SYSCALL(rt_sigsuspend, host_mask, sizeof(u64))); });
        SIGLOG("rt_sigsuspend returned with %d", (int)result);
        break;
    }
    case felix86_riscv64_rt_sigpending: {
        SIGLOG("Entering rt_sigpending");
        result = SYSCALL(rt_sigpending, arg1, arg2);
        if (result == 0) {
            sigset_t* set = (sigset_t*)arg1;
            set->__val[0] |= state->deferred_signals;
        }
        SIGLOG("rt_sigpending returned with %d", (int)result);
        break;
    }
    case felix86_riscv64_epoll_create1: {
        result = SYSCALL(epoll_create1, arg1);
        break;
    }
    case felix86_riscv64_rt_sigprocmask: {
        result = Signals::sigprocmask(state, arg1, (sigset_t*)arg2, (sigset_t*)arg3);
        break;
    }
    default: {
        result = -ENOSYS;
        IMPORTANT("Unimplemented syscall %s (%d)", riscv_get_name(rv_syscall), rv_syscall);
        break;
    }
    }
    return result;
}

static constexpr x86_ref_e syscall64_arg_regs[6] = {X86_REF_RDI, X86_REF_RSI, X86_REF_RDX, X86_REF_R10, X86_REF_R8, X86_REF_R9};
static constexpr x86_ref_e syscall32_arg_regs[6] = {X86_REF_RBX, X86_REF_RCX, X86_REF_RDX, X86_REF_RSI, X86_REF_RDI, X86_REF_RBP};

static void read_syscall_args(ThreadState* state, const x86_ref_e (&regs)[6], u64 (&args)[6]) {
    for (int i = 0; i < 6; i++) {
        args[i] = state->GetGpr(regs[i]);
    }
}

static void syscall_enter_stop(ThreadState* state, const x86_ref_e (&regs)[6], u64& syscall_number, u64 (&args)[6]) {
    if (!Ptrace::stops_on_syscall(state)) {
        return;
    }

    Ptrace::raise_syscall_enter_stop(state, syscall_number, args);

    syscall_number = state->GetGpr(X86_REF_RAX);
    // TODO: test this? syscall enter -> interruptible syscall -> send signal -> check orig_rax
    state->ctx.orig_rax = syscall_number;
    read_syscall_args(state, regs, args);
}

static void syscall_exit_stop(ThreadState* state, ssize_t result) {
    if (Ptrace::stops_on_syscall(state)) {
        Ptrace::raise_syscall_exit_stop(state, result);
    }
}

static void strace_syscall(std::string trace, ssize_t result) {
    trace += " = ";
    if (result < 0) {
        trace += std::to_string(result);
    } else {
        trace += fmt::format("0x{:x}", (u64)result);
    }
    STRACE("%s", trace.c_str());
}

void felix86_syscall(felix86_frame* frame) {
    ASSERT(frame->magic == felix86_frame::expected_magic);
    ThreadState* state = frame->state;
    bool mode32 = state->ctx.Mode32();
    state->syscall_restart = SyscallRestart::None;
    state->sigreturned = false;
    u64 syscall_number = state->GetGpr(X86_REF_RAX);
    state->ctx.orig_rax = syscall_number;
    u64 args[6];
    read_syscall_args(state, syscall64_arg_regs, args);
    syscall_enter_stop(state, syscall64_arg_regs, syscall_number, args);
    u64 arg1 = args[0];
    u64 arg2 = args[1];
    u64 arg3 = args[2];
    u64 arg4 = args[3];
    u64 arg5 = args[4];
    u64 arg6 = args[5];

    bool is_common = is_x64_common(syscall_number);
    Result result;

    switch (syscall_number) {
    case felix86_x86_64_futex:
    case felix86_x86_64_waitid:
    case felix86_x86_64_wait4:
    case felix86_x86_64_open:
    case felix86_x86_64_openat:
    case felix86_x86_64_openat2:
    case felix86_x86_64_creat:
    case felix86_x86_64_read:
    case felix86_x86_64_readv:
    case felix86_x86_64_pread64:
    case felix86_x86_64_preadv:
    case felix86_x86_64_preadv2:
    case felix86_x86_64_write:
    case felix86_x86_64_writev:
    case felix86_x86_64_pwrite64:
    case felix86_x86_64_pwritev:
    case felix86_x86_64_pwritev2:
    case felix86_x86_64_ioctl:
    case felix86_x86_64_accept:
    case felix86_x86_64_accept4:
    case felix86_x86_64_connect:
    case felix86_x86_64_recvfrom:
    case felix86_x86_64_recvmsg:
    case felix86_x86_64_recvmmsg:
    case felix86_x86_64_sendto:
    case felix86_x86_64_sendmsg:
    case felix86_x86_64_sendmmsg:
    case felix86_x86_64_flock:
    case felix86_x86_64_fcntl:
    case felix86_x86_64_splice:
    case felix86_x86_64_sendfile: {
        state->syscall_restart = SyscallRestart::Restartable;
        break;
    }
    default: {
        break;
    }
    }

    if (syscall_number == felix86_x86_64_rt_sigreturn) {
        STRACE("rt_sigreturn: {}");
        Signals::sigreturn(frame->state, true);
        return;
    }

    if (is_common) {
        int rv_syscall = x64_to_riscv(syscall_number);
        result = felix86_syscall_common(frame, rv_syscall, arg1, arg2, arg3, arg4, arg5, arg6);
    } else {
        switch (syscall_number) {
        case felix86_x86_64_time: {
            result = ::time((time_t*)arg1);
            break;
        }
        case felix86_x86_64_get_kernel_syms: {
            // Deprecated syscall
            result = -ENOSYS;
            break;
        }
        case felix86_x86_64_pause: {
            SIGLOG("Entering pause");
            result = wait_with_guest_mask(state, nullptr,
                                          [](const u64* host_mask) { return host_result(SYSCALL(rt_sigsuspend, host_mask, sizeof(u64))); });
            SIGLOG("pause returned with %d", (int)result);
            break;
        }
        case felix86_x86_64_inotify_init: {
            result = SYSCALL(inotify_init1, 0);
            break;
        }
        case felix86_x86_64_link: {
            result = Filesystem::LinkAt(AT_FDCWD, (char*)arg1, AT_FDCWD, (char*)arg2, 0);
            break;
        }
        case felix86_x86_64_readlink: {
            if (arg1 == arg2) {
                WARN("arg1 == arg2 during readlink");
            }
            result = Filesystem::ReadlinkAt(AT_FDCWD, (char*)arg1, (char*)arg2, (int)arg3);
            break;
        }
        case felix86_x86_64_getpgrp: {
            result = getpgrp();
            break;
        }
        case felix86_x86_64_rename: {
            result = Filesystem::RenameAt2(AT_FDCWD, (char*)arg1, AT_FDCWD, (char*)arg2, 0);
            break;
        }
        case felix86_x86_64_epoll_create: {
            // epoll_create has obsolete and ignored argument size, acts the same as epoll_create1 with flags=0
            result = SYSCALL(epoll_create1, 0);
            break;
        }
        case felix86_x86_64_epoll_wait: {
            result = guest_epoll_wait(state, false, arg1, arg2, arg3, arg4, nullptr);
            break;
        }
        case felix86_x86_64_chmod: {
            result = Filesystem::Chmod((char*)arg1, arg2);
            break;
        }
        case felix86_x86_64_creat: {
            result = Filesystem::Creat((char*)arg1, arg2);
            break;
        }
        case felix86_x86_64_symlink: {
            result = Filesystem::SymlinkAt((char*)arg1, AT_FDCWD, (char*)arg2);
            break;
        }
        case felix86_x86_64_renameat: {
            result = Filesystem::RenameAt2(arg1, (char*)arg2, arg3, (char*)arg4, 0);
            break;
        }
        case felix86_x86_64_poll: {
            result = guest_poll(state, arg1, arg2, (int)arg3);
            break;
        }
        case felix86_x86_64_select: {
            timeval* guest_timeout = (timeval*)arg5;
            timespec host_timeout;
            timespec* host_timeout_ptr = nullptr;
            if (guest_timeout) {
                if (!felix86_address_check(guest_timeout)) {
                    result = -EFAULT;
                    break;
                }
                timeval tv = *guest_timeout;
                if (tv.tv_sec < 0 || tv.tv_usec < 0) {
                    result = -EINVAL;
                    break;
                }
                time_t extra_sec = tv.tv_usec / 1000000;
                host_timeout.tv_sec = tv.tv_sec > INT64_MAX - extra_sec ? INT64_MAX : tv.tv_sec + extra_sec;
                host_timeout.tv_nsec = (tv.tv_usec % 1000000) * 1000;
                host_timeout_ptr = &host_timeout;
            }
            result = wait_with_guest_mask(state, nullptr, [&](const u64* host_mask) {
                u64 host_pack[2] = {(u64)host_mask, sizeof(u64)};
                return host_result(SYSCALL(pselect6, arg1, arg2, arg3, arg4, host_timeout_ptr, host_pack));
            });
            if (guest_timeout) {
                guest_timeout->tv_sec = host_timeout.tv_sec;
                guest_timeout->tv_usec = host_timeout.tv_nsec / 1000;
            }
            break;
        }
        case felix86_x86_64_dup2: {
            result = FD::dup2(arg1, arg2);
            break;
        }
        case felix86_x86_64_lstat: {
            struct stat stat;
            result = Filesystem::FStatAt(AT_FDCWD, (char*)arg1, &stat, AT_SYMLINK_NOFOLLOW);
            if (result >= 0) {
                *(x86_stat*)arg2 = stat;
            }
            break;
        }
        case felix86_x86_64_chown: {
            result = Filesystem::FChownAt(AT_FDCWD, (const char*)arg1, arg2, arg3, 0);
            break;
        }
        case felix86_x86_64_lchown: {
            result = Filesystem::FChownAt(AT_FDCWD, (const char*)arg1, arg2, arg3, AT_SYMLINK_NOFOLLOW);
            break;
        }
        case felix86_x86_64_access: {
            result = Filesystem::FAccessAt(AT_FDCWD, (char*)arg1, (int)arg2, 0);
            break;
        }
        case felix86_x86_64_pipe: {
            result = ::pipe((int*)arg1);
            break;
        }
        case felix86_x86_64_mknod: {
            result = Filesystem::MknodAt(AT_FDCWD, (char*)arg1, arg2, arg3);
            break;
        }
        case felix86_x86_64_mkdir: {
            result = Filesystem::MkdirAt(AT_FDCWD, (char*)arg1, arg2);
            break;
        }
        case felix86_x86_64_open: {
            result = g_fs->OpenAt(mode32, AT_FDCWD, (char*)arg1, (int)arg2, arg3);
            break;
        }
        case felix86_x86_64_alarm: {
            result = ::alarm(arg1);
            break;
        }
        case felix86_x86_64_unlink: {
            result = Filesystem::UnlinkAt(AT_FDCWD, (char*)arg1, 0);
            break;
        }
        case felix86_x86_64_stat: {
            struct stat stat;
            result = Filesystem::FStatAt(AT_FDCWD, (char*)arg1, &stat, 0);
            if (result >= 0) {
                *(x86_stat*)arg2 = stat;
            }
            break;
        }
        case felix86_x86_64_rmdir: {
            result = Filesystem::Rmdir((char*)arg1);
            break;
        }
        case felix86_x86_64_getdents: {
            u32 fd = arg1;
            u64 dirp = arg2;
            u32 count = arg3;

            result = FD::getdents64(fd, dirp, count);
            if (result > 0) {
                size_t bytes = result;
                for (size_t i = 0; i < bytes;) {
                    u8* record = (u8*)(dirp + i);
                    x86_linux_dirent64* src = (x86_linux_dirent64*)record;
                    x86_linux_dirent* dst = (x86_linux_dirent*)record;
                    u16 reclen = src->d_reclen;
                    u8 type = src->d_type;
                    memmove(dst->d_name, src->d_name, reclen - sizeof(x86_linux_dirent64));
                    record[reclen - 1] = type;
                    i += reclen;
                }
            }
            break;
        }
        case felix86_x86_64_fork: {
            CloneArgs args = {};
            u64 guest_flags = SIGCHLD;
            args.guest_flags = guest_flags;
            args.parent_state = state;
            result = Threads::Clone(state, &args);
            break;
        }
        case felix86_x86_64_vfork: {
            CloneArgs args = {};
            u64 guest_flags = CLONE_VM | CLONE_VFORK | SIGCLD;
            args.guest_flags = guest_flags;
            result = Threads::Clone(state, &args);
            break;
        }
        case felix86_x86_64_arch_prctl: {
            switch (arg1) {
            case felix86_x86_64_ARCH_SET_GS: {
                if (arg2 > mmap_max_addr()) {
                    WARN("Passing bad address to ARCH_SET_GS: %lx", arg2);
                    errno = EPERM; // TODO: when result is reworked, remove this
                    result = -EPERM;
                    break;
                }

                state->ctx.gs = 0;
                state->ctx.gsbase = arg2;
                result = 0;
                break;
            }
            case felix86_x86_64_ARCH_SET_FS: {
                if (arg2 > mmap_max_addr()) {
                    WARN("Passing bad address to ARCH_SET_FS: %lx", arg2);
                    errno = EPERM; // TODO: when result is reworked, remove this
                    result = -EPERM;
                    break;
                }

                state->ctx.fs = 0;
                state->ctx.fsbase = arg2;
                result = 0;
                break;
            }
            case felix86_x86_64_ARCH_GET_FS: {
                *(u64*)arg2 = state->ctx.fsbase;
                result = 0;
                break;
            }
            case felix86_x86_64_ARCH_GET_GS: {
                *(u64*)arg2 = state->ctx.gsbase;
                result = 0;
                break;
            }
            default: {
                IMPORTANT("Unimplemented arch_prctl: %d", (int)arg1);
                result = -EINVAL;
                break;
            }
            }
            break;
        }
        default: {
            result = -ENOSYS;
            const char* name = x64_get_name(syscall_number);
            if (name) {
                IMPORTANT("Unimplemented syscall %s (%d)", name, (int)syscall_number);
            }
            break;
        }
        }
    }

    if (result == -FELIX86_ERESTARTNOINTR) {
        state->syscall_restart = SyscallRestart::RestartAlways;
        result = -EINTR;
    } else if (state->syscall_restart == SyscallRestart::Restartable && result == -EINTR) {
        state->syscall_restart = SyscallRestart::RestartIfSaRestart;
    } else {
        state->syscall_restart = SyscallRestart::None;
    }
    if (state->syscall_restart != SyscallRestart::None) {
        state->ctx.orig_rax = syscall_number;
    }

    state->SetGpr(X86_REF_RAX, result);

    syscall_exit_stop(state, result);

    if (g_config.strace || (g_config.strace_errors && (i64)result < 0)) {
        strace_syscall(trace64(syscall_number, arg1, arg2, arg3, arg4, arg5, arg6), result);
    }
}

enum {
    SYS_SOCKET = 1,
    SYS_BIND = 2,
    SYS_CONNECT = 3,
    SYS_LISTEN = 4,
    SYS_ACCEPT = 5,
    SYS_GETSOCKNAME = 6,
    SYS_GETPEERNAME = 7,
    SYS_SOCKETPAIR = 8,
    SYS_SEND = 9,
    SYS_RECV = 10,
    SYS_SENDTO = 11,
    SYS_RECVFROM = 12,
    SYS_SHUTDOWN = 13,
    SYS_SETSOCKOPT = 14,
    SYS_GETSOCKOPT = 15,
    SYS_SENDMSG = 16,
    SYS_RECVMSG = 17,
    SYS_ACCEPT4 = 18,
    SYS_RECVMMSG = 19,
    SYS_SENDMMSG = 20,
};

// This wrapper guards against two things:
// - RIP changed during syscall (possible in sigreturn, or if guest is in syscall stop and tracer changes it)
// in which cases it needs to jump back to the dispatcher instead of back to the block, and syscall_thunk
// handles a return of 0 to do that
// OR
// - Cache invalidated during syscall. Syscalls mark the thread as offline, so a segment could be retired
// or reclaimed. In those cases we need to again return to the dispatcher as the return address is invalid
u64 felix86_syscall_wrapper(felix86_frame* frame, u64 rip_next, u64 return_address, u64 int80) {
    ThreadState* state = frame->state;
    CodeCache& code_cache = state->recompiler->getCodeCache();
    const u64 rip = state->ctx.rip;
    const u16 cs = state->ctx.cs;
    const u64 generation = code_cache.codeGeneration(return_address);

    const bool was_online = !state->IsOffline();
    if (was_online) {
        // Mark threads in syscalls offline. This way we can't have threads hold segments while they are sleeping
        QSBR::mark_offline();
    }
    if (int80) {
        felix86_syscall32(frame, rip_next);
    } else {
        felix86_syscall(frame);
    }
    if (was_online) {
        QSBR::mark_online();
    }

    if (state->sigreturned) {
        return 0;
    }

    const bool ruined = &state->recompiler->getCodeCache() != &code_cache || code_cache.isCodeRuined(return_address, generation);
    if (!ruined) {
        return return_address;
    }

    // Ptrace RIP/CS change check
    if (state->ctx.rip == rip && state->ctx.cs == cs) {
        state->ctx.rip = rip_next;
    }
    return 0;
}

void felix86_syscall32(felix86_frame* frame, u64 rip_next) {
    ASSERT(frame->magic == felix86_frame::expected_magic);
    ThreadState* state = frame->state;
    bool mode32 = state->ctx.Mode32();
    u64 syscall_number = (u32)state->GetGpr(X86_REF_RAX);
    if (!mode32) {
        WARN("Executing 32-bit syscall %lu on 64-bit process", syscall_number);
    }
    state->syscall_restart = SyscallRestart::None;
    state->sigreturned = false;
    state->ctx.orig_rax = syscall_number;
    u64 args[6];
    read_syscall_args(state, syscall32_arg_regs, args);
    for (u64& arg : args) {
        arg = (u32)arg;
    }

    syscall_enter_stop(state, syscall32_arg_regs, syscall_number, args);
    syscall_number = (u32)syscall_number;
    for (u64& arg : args) {
        arg = (u32)arg;
    }
    u64 arg1 = args[0];
    u64 arg2 = args[1];
    u64 arg3 = args[2];
    u64 arg4 = args[3];
    u64 arg5 = args[4];
    u64 arg6 = args[5];

    switch (syscall_number) {
    case felix86_x86_32_futex:
    case felix86_x86_32_futex_time32:
    case felix86_x86_32_waitid:
    case felix86_x86_32_waitpid:
    case felix86_x86_32_wait4:
    case felix86_x86_32_open:
    case felix86_x86_32_openat:
    case felix86_x86_32_openat2:
    case felix86_x86_32_creat:
    case felix86_x86_32_read:
    case felix86_x86_32_readv:
    case felix86_x86_32_ia32_pread64:
    case felix86_x86_32_preadv:
    case felix86_x86_32_preadv2:
    case felix86_x86_32_write:
    case felix86_x86_32_writev:
    case felix86_x86_32_ia32_pwrite64:
    case felix86_x86_32_pwritev:
    case felix86_x86_32_pwritev2:
    case felix86_x86_32_ioctl:
    case felix86_x86_32_accept4:
    case felix86_x86_32_connect:
    case felix86_x86_32_recvfrom:
    case felix86_x86_32_recvmsg:
    case felix86_x86_32_recvmmsg:
    case felix86_x86_32_recvmmsg_time32:
    case felix86_x86_32_sendto:
    case felix86_x86_32_sendmsg:
    case felix86_x86_32_sendmmsg:
    case felix86_x86_32_flock:
    case felix86_x86_32_fcntl:
    case felix86_x86_32_fcntl64:
    case felix86_x86_32_splice:
    case felix86_x86_32_sendfile:
    case felix86_x86_32_sendfile64: {
        state->syscall_restart = SyscallRestart::Restartable;
        break;
    }
    case felix86_x86_32_socketcall: {
        switch (arg1) {
        case SYS_CONNECT:
        case SYS_ACCEPT:
        case SYS_SEND:
        case SYS_RECV:
        case SYS_SENDTO:
        case SYS_RECVFROM:
        case SYS_SENDMSG:
        case SYS_RECVMSG:
        case SYS_ACCEPT4:
        case SYS_RECVMMSG:
        case SYS_SENDMMSG: {
            state->syscall_restart = SyscallRestart::Restartable;
            break;
        }
        default: {
            break;
        }
        }
        break;
    }
    default: {
        break;
    }
    }

    if (syscall_number == felix86_x86_32_rt_sigreturn) {
        STRACE("rt_sigreturn: {}");
        Signals::sigreturn(frame->state, true);
        return;
    } else if (syscall_number == felix86_x86_32_sigreturn) {
        STRACE("sigreturn: {}");
        Signals::sigreturn(frame->state, false);
        return;
    }

    Result result;

    bool is_common = is_x86_common(syscall_number);

    if (is_common) {
        int rv_syscall = x86_to_riscv(syscall_number);
        result = felix86_syscall_common(frame, rv_syscall, arg1, arg2, arg3, arg4, arg5, arg6);
    } else {
        switch (syscall_number) {
        case felix86_x86_32_alarm: {
            result = ::alarm(arg1);
            break;
        }
        case felix86_x86_32_pidfd_send_signal: {
            siginfo_t* host_siginfo_ptr = nullptr;
            siginfo_t host_siginfo;
            x86_siginfo_t* guest_siginfo_ptr = (x86_siginfo_t*)arg3;
            if (guest_siginfo_ptr) {
                host_siginfo = *guest_siginfo_ptr;
                host_siginfo_ptr = &host_siginfo;
            }

            result = SYSCALL(pidfd_send_signal, arg1, arg2, host_siginfo_ptr, arg4);
            break;
        }
        case felix86_x86_32_fork: {
            WARN("32-bit fork");
            CloneArgs args = {};
            u64 guest_flags = SIGCHLD;
            args.guest_flags = guest_flags;
            args.parent_state = state;
            result = Threads::Clone(state, &args);
            break;
        }
        case felix86_x86_32_vfork: {
            WARN("32-bit vfork");
            CloneArgs args = {};
            u64 guest_flags = CLONE_VM | CLONE_VFORK | SIGCLD;
            args.guest_flags = guest_flags;
            result = Threads::Clone(state, &args);
            break;
        }
        case felix86_x86_32_pause: {
            SIGLOG("Entering pause");
            result = wait_with_guest_mask(state, nullptr,
                                          [](const u64* host_mask) { return host_result(SYSCALL(rt_sigsuspend, host_mask, sizeof(u64))); });
            SIGLOG("pause returned with %d", (int)result);
            break;
        }
        case felix86_x86_32_symlink: {
            result = Filesystem::SymlinkAt((char*)arg1, AT_FDCWD, (char*)arg2);
            break;
        }
        case felix86_x86_32_getpgrp: {
            result = ::getpgrp();
            break;
        }
        case felix86_x86_32_clone: {
            u64 child_tid = arg5;
            u64 parent_tid = arg3;
            u64 guest_flags = arg1;
            CloneArgs args{
                .parent_state = state,
                .guest_flags = guest_flags,
                .parent_tid = (pid_t*)parent_tid,
                .child_tid = (pid_t*)child_tid,
                .new_tls = arg4, // in this case it's a x86_user_desc*
                .new_rsp = arg2,
                .new_rip = rip_next,
                .new_thread = 0,
                .new_tid = 0,
            };
            result = Threads::Clone(state, &args);
            break;
        }
        case felix86_x86_32_chmod: {
            result = Filesystem::Chmod((char*)arg1, arg2);
            break;
        }
        case felix86_x86_32_rename: {
            result = Filesystem::RenameAt2(AT_FDCWD, (char*)arg1, AT_FDCWD, (char*)arg2, 0);
            break;
        }
        case felix86_x86_32_rmdir: {
            result = Filesystem::Rmdir((char*)arg1);
            break;
        }
        case felix86_x86_32_mkdir: {
            result = Filesystem::MkdirAt(AT_FDCWD, (char*)arg1, arg2);
            break;
        }
        case felix86_x86_32_mknod: {
            result = Filesystem::MknodAt(AT_FDCWD, (char*)arg1, arg2, arg3);
            break;
        }
        case felix86_x86_32_pipe: {
            result = ::pipe((int*)arg1);
            break;
        }
        case felix86_x86_32_rt_sigqueueinfo: {
            siginfo_t* host_info = nullptr;
            siginfo_t host_info_storage;
            x86_siginfo_t* guest_info = (x86_siginfo_t*)arg3;
            if (guest_info) {
                host_info_storage = *guest_info;
                host_info = &host_info_storage;
            }
            result = SYSCALL(rt_sigqueueinfo, arg1, arg2, host_info);
            break;
        }
        case felix86_x86_32_rt_tgsigqueueinfo: {
            siginfo_t* host_info = nullptr;
            siginfo_t host_info_storage;
            x86_siginfo_t* guest_info = (x86_siginfo_t*)arg4;
            if (guest_info) {
                host_info_storage = *guest_info;
                host_info = &host_info_storage;
            }
            result = SYSCALL(rt_tgsigqueueinfo, arg1, arg2, arg3, host_info);
            break;
        }
        case felix86_x86_32_rt_sigtimedwait_time32: {
            siginfo_t host_info;
            timespec host_timeout;
            timespec* timeout = nullptr;
            if (arg3) {
                host_timeout = *(x86_timespec*)arg3;
                timeout = &host_timeout;
            }
            result = INTERRUPTIBLE_SYSCALL(rt_sigtimedwait, arg1, arg2 ? (u64)&host_info : 0, (u64)timeout, arg4);
            if (result >= 0 && arg2) {
                *(x86_siginfo_t*)arg2 = host_info;
            }
            break;
        }
        case felix86_x86_32_rt_sigtimedwait: {
            siginfo_t host_info;
            result = INTERRUPTIBLE_SYSCALL(rt_sigtimedwait, arg1, arg2 ? (u64)&host_info : 0, arg3, arg4);
            if (result >= 0 && arg2) {
                *(x86_siginfo_t*)arg2 = host_info;
            }
            break;
        }
        case felix86_x86_32_llseek: {
            int fd = arg1;
            u64 offset_high = arg2;
            u64 offset_low = arg3;
            loff_t* res = (loff_t*)arg4;
            u64 whence = arg5;
            u64 offset = (offset_high << 32) | offset_low;
            result = ::lseek(fd, offset, whence);
            if (result >= 0) {
                *res = result;
                result = 0;
            }
            break;
        }
        case felix86_x86_32_getuid16: {
            result = SYSCALL(getuid);
            break;
        }
        case felix86_x86_32_getgid16: {
            result = SYSCALL(getgid);
            break;
        }
        case felix86_x86_32_getegid16: {
            result = SYSCALL(getegid);
            break;
        }
        case felix86_x86_32_geteuid16: {
            result = SYSCALL(geteuid);
            break;
        }
        case felix86_x86_32_setuid16: {
            result = SYSCALL(setuid, arg1);
            break;
        }
        case felix86_x86_32_setgid16: {
            result = SYSCALL(setgid, arg1);
            break;
        }
        case felix86_x86_32_sendfile: {
            u32* offset = (u32*)arg3;
            off_t host_offset;
            off_t* host_offset_ptr = nullptr;
            if (offset) {
                host_offset = *offset;
                host_offset_ptr = &host_offset;
            }
            result = INTERRUPTIBLE_SYSCALL(sendfile, arg1, arg2, (u64)host_offset_ptr, arg4);
            if (result >= 0 && offset) {
                if (host_offset > UINT32_MAX) {
                    WARN("Host offset during sendfile exceeds UINT32_MAX: %lx", host_offset);
                }
                *offset = (u32)host_offset;
            }
            break;
        }
        case felix86_x86_32_sendfile64: {
            result = INTERRUPTIBLE_SYSCALL(sendfile, arg1, arg2, arg3, arg4);
            break;
        }
        case felix86_x86_32_ia32_fallocate: {
            int fd = arg1;
            int mode = arg2;
            u64 offset_low = arg3;
            u64 offset_high = arg4;
            u64 length_low = arg5;
            u64 length_high = arg6;
            u64 offset = (offset_high << 32) | offset_low;
            u64 length = (length_high << 32) | length_low;
            result = fallocate(fd, mode, offset, length);
            break;
        }
        case felix86_x86_32_readv: {
            x86_iovec* iovecs32 = (x86_iovec*)arg2;
            if (arg3 > UIO_MAXIOV) {
                result = -EINVAL;
                break;
            }
            std::vector<iovec> iovecs(iovecs32, iovecs32 + arg3);
            result = INTERRUPTIBLE_SYSCALL(readv, arg1, (u64)iovecs.data(), arg3);
            break;
        }
        case felix86_x86_32_writev: {
            x86_iovec* iovecs32 = (x86_iovec*)arg2;
            if (arg3 > UIO_MAXIOV) {
                result = -EINVAL;
                break;
            }
            std::vector<iovec> iovecs(iovecs32, iovecs32 + arg3);
            result = INTERRUPTIBLE_SYSCALL(writev, arg1, (u64)iovecs.data(), arg3);
            break;
        }
        case felix86_x86_32_epoll_create: {
            // epoll_create has obsolete and ignored argument size, acts the same as epoll_create1 with flags=0
            result = SYSCALL(epoll_create1, 0);
            break;
        }
        case felix86_x86_32_epoll_wait: {
            result = guest_epoll_wait(state, false, arg1, arg2, arg3, arg4, nullptr);
            break;
        }
        case felix86_x86_32_inotify_init: {
            result = SYSCALL(inotify_init1, 0);
            break;
        }
        case felix86_x86_32_set_robust_list: {
            state->robust_list = arg1;
            result = 0;
            break;
        }
        case felix86_x86_32_get_robust_list: {
            u32* head_ptr = (u32*)arg2;
            u32* size_ptr = (u32*)arg3;
            *head_ptr = state->robust_list;
            *size_ptr = 12;
            result = 0;
            break;
        }
        case felix86_x86_32_clock_gettime32: {
            if (arg2) {
                struct timespec time;
                result = clock_gettime(arg1, &time);
                *(x86_timespec*)arg2 = time;
            } else {
                result = -EFAULT;
            }
            break;
        }
        case felix86_x86_32_process_vm_readv: {
            x86_iovec* lvec = (x86_iovec*)arg2;
            size_t liovcnt = arg3;
            x86_iovec* rvec = (x86_iovec*)arg4;
            size_t riovcnt = arg5;

            if (liovcnt > UIO_MAXIOV || riovcnt > UIO_MAXIOV) {
                result = -EINVAL;
                break;
            }

            std::vector<iovec> lvec_host(lvec, lvec + liovcnt);
            std::vector<iovec> rvec_host(rvec, rvec + riovcnt);

            result = SYSCALL(process_vm_readv, arg1, lvec_host.data(), liovcnt, rvec_host.data(), riovcnt, arg6);
            break;
        }
        case felix86_x86_32_process_vm_writev: {
            x86_iovec* lvec = (x86_iovec*)arg2;
            size_t liovcnt = arg3;
            x86_iovec* rvec = (x86_iovec*)arg4;
            size_t riovcnt = arg5;

            if (liovcnt > UIO_MAXIOV || riovcnt > UIO_MAXIOV) {
                result = -EINVAL;
                break;
            }

            std::vector<iovec> lvec_host(lvec, lvec + liovcnt);
            std::vector<iovec> rvec_host(rvec, rvec + riovcnt);

            result = SYSCALL(process_vm_writev, arg1, lvec_host.data(), liovcnt, rvec_host.data(), riovcnt, arg6);
            break;
        }
        case felix86_x86_32_timer_create: {
            sigevent host_sigevent;
            sigevent* host_sigevent_ptr = nullptr;
            x86_sigevent* guest_sigevent = (x86_sigevent*)arg2;
            if (guest_sigevent) {
                host_sigevent = *guest_sigevent;
                host_sigevent_ptr = &host_sigevent;
            }
            result = SYSCALL(timer_create, arg1, host_sigevent_ptr, arg3);
            break;
        }
        case felix86_x86_32_clock_settime32: {
            if (arg2) {
                struct timespec time;
                time = *(x86_timespec*)arg2;
                result = clock_settime(arg1, &time);
            } else {
                result = -EFAULT;
            }
            break;
        }
        case felix86_x86_32_sigprocmask: {
            u32* guest_set = (u32*)arg2;
            u32* guest_old_set = (u32*)arg3;
            sigset_t host_set{};
            sigset_t host_old_set{};
            if (guest_set) {
                if ((int)arg1 == SIG_SETMASK) {
                    host_set = state->signal_mask;
                }
                host_set.__val[0] = (host_set.__val[0] & ~0xFFFF'FFFFull) | *guest_set;
            }
            result = Signals::sigprocmask(state, arg1, guest_set ? &host_set : nullptr, guest_old_set ? &host_old_set : nullptr);
            if (result == 0 && guest_old_set) {
                *guest_old_set = host_old_set.__val[0];
            }
            break;
        }
        case felix86_x86_32_mmap: {
            x86_mmap_arg_struct* mmap_args = (x86_mmap_arg_struct*)arg1;
            u64 offset = mmap_args->offset;
            if (offset & 0xFFF) {
                result = -EINVAL;
                break;
            }

            if (g_is_single_thread && (mmap_args->flags & MAP_TYPE) != MAP_PRIVATE) {
                // If a MAP_SHARED happens we can no longer do single threaded optimizations like not emitting TSO fences
                g_is_single_thread = false;
                Recompiler::invalidateRangeGlobal(0, UINT64_MAX & ~0xFFFull, "MAP_SHARED happened");
            }

            u64 size = mmap_args->len;
            int fd = mmap_args->fd;
            result = (ssize_t)g_mapper->map(mode32, (void*)(u64)mmap_args->addr, size, mmap_args->prot, mmap_args->flags, fd, offset);
            if (result > 0) {
                Recompiler::invalidateRangeGlobal(result, result + size, "mmap");

                if (fd != -1) {
                    g_symbols_cached = false;
                }
            }
            break;
        }
        case felix86_x86_32_mmap_pgoff: {
            // mmap2 is like mmap but file offset is in pages (4096 bytes) to help with the lack of big enough integers in x86-32
            u64 offset = arg6 * 4096;

            if (g_is_single_thread && (arg4 & MAP_TYPE) != MAP_PRIVATE) {
                // If a MAP_SHARED happens we can no longer do single threaded optimizations like not emitting TSO fences
                g_is_single_thread = false;
                Recompiler::invalidateRangeGlobal(0, UINT64_MAX & ~0xFFFull, "MAP_SHARED happened");
            }

            result = (ssize_t)g_mapper->map(mode32, (void*)arg1, arg2, arg3, arg4, arg5, offset);
            if (result > 0) {
                Recompiler::invalidateRangeGlobal(result, result + arg2, "mmap_pgoff");

                if ((int)arg5 != -1) {
                    g_symbols_cached = false;
                }
            }
            break;
        }
        case felix86_x86_32_mremap: {
            result = (ssize_t)g_mapper->remap32((void*)arg1, arg2, arg3, arg4, (void*)arg5);
            if (result > 0) {
                Recompiler::invalidateRangeGlobal(arg1, arg1 + arg2, "mremap");
                Recompiler::invalidateRangeGlobal(result, result + arg3, "mremap");
            }
            break;
        }
        case felix86_x86_32_rt_sigaction: {
            if (arg4 != sizeof(u64)) {
                result = -EINVAL;
                break;
            }

            if (arg1 > 64 || arg1 == 0) {
                result = -EINVAL;
                break;
            }

            x86_sigaction* act = (x86_sigaction*)arg2;
            if (act && (arg1 == SIGKILL || arg1 == SIGSTOP)) {
                result = -EINVAL;
                break;
            }

            RegisteredSignal old = *SignalHandlerTable::getRegisteredSignal(state->signal_table, arg1);
            if (act) {
                auto handler = act->handler;
                u64 mask = (u64)act->sa_mask[0] | (u64)act->sa_mask[1] << 32;
                Signals::registerSignalHandler(state, arg1, (u64)handler, mask, act->sa_flags, act->restorer);
#if 0
                PLAIN("Installed signal handler %s at:", strsignal(arg1));
                print_address((u64)handler);
                PLAIN("Flags: %lx\n", act->sa_flags);
#endif
            }

            x86_sigaction* old_act = (x86_sigaction*)arg3;
            if (old_act) {
                old_act->handler = (decltype(old_act->handler))old.func;
                old_act->sa_flags = old.flags;
                old_act->restorer = old.restorer;
                old_act->sa_mask[0] = old.mask;
                old_act->sa_mask[1] = old.mask >> 32;
            }

            result = 0;
            break;
        }
        case felix86_x86_32_open: {
            result = g_fs->OpenAt(mode32, AT_FDCWD, (char*)arg1, (int)arg2, arg3);
            break;
        }
        case felix86_x86_32_shmat: {
            if (g_is_single_thread) {
                // Similar to mmap with MAP_SHARED
                g_is_single_thread = false;
                Recompiler::invalidateRangeGlobal(0, UINT64_MAX & ~0xFFFull, "shmat happened");
            }
            u64 result_address = 0;
            result = g_mapper->shmat(true, (int)arg1, (void*)arg2, (int)arg3, &result_address);
            if (result == 0) {
                ASSERT(result_address != 0);
                ASSERT(result_address >> 32 == 0 || result_address >> 32 == 0xFFFF'FFFF);
                result = result_address;
            }
            break;
        }
        case felix86_x86_32_shmdt: {
            result = g_mapper->shmdt(true, (void*)arg1);
            break;
        }
        case felix86_x86_32_waitid: {
            siginfo_t host_siginfo = {};
            rusage host_rusage = {};

            GUESTPTRACELOG("waitid is not implemented for ptrace");
            result = INTERRUPTIBLE_SYSCALL(waitid, arg1, arg2, (u64)&host_siginfo, arg4, arg5 ? (u64)&host_rusage : 0);
            if (result == -FELIX86_ERESTARTNOINTR) {
                break;
            }

            if (result == 0 && host_siginfo.si_signo == SIGCHLD && arg5) {
                *(x86_rusage*)arg5 = host_rusage;
            }

            if (arg3) {
                x86_siginfo_t* guest_siginfo = (x86_siginfo_t*)arg3;
                guest_siginfo->si_signo = host_siginfo.si_signo;
                guest_siginfo->si_errno = host_siginfo.si_errno;
                guest_siginfo->si_code = host_siginfo.si_code;
                guest_siginfo->fields._sigchld._pid = host_siginfo.si_pid;
                guest_siginfo->fields._sigchld._uid = host_siginfo.si_uid;
                guest_siginfo->fields._sigchld._status = host_siginfo.si_status;
            }
            break;
        }
        case felix86_x86_32_set_thread_area: {
            x86_user_desc* udesc = (x86_user_desc*)arg1;
            result = state->SetUserDesc(udesc);
            break;
        }
        case felix86_x86_32_get_thread_area: {
            x86_user_desc* udesc = (x86_user_desc*)arg1;
            u32 index = udesc->entry_number;
            if (index < 12 || index > 14) {
                result = -EINVAL;
                break;
            }

            *udesc = {};
            udesc->entry_number = index;
            udesc->base_addr = state->gdt[index];

            if (udesc->base_addr != 0) {
                udesc->limit = 0xFFFFF;
                udesc->seg_32bit = 1;
                udesc->limit_in_pages = 1;
                udesc->usable = 1;
            } else {
                udesc->read_exec_only = 1;
                udesc->seg_not_present = 1;
            }

            LOG("Getting thread area %d which is %x", index, udesc->base_addr);

            result = 0;
            break;
        }
        case felix86_x86_32_setrlimit: {
            rlimit limit = *(x86_rlimit*)arg2;
            result = setrlimit((int)arg1, &limit);
            break;
        }
        case felix86_x86_32_getrlimit: {
            rlimit limit;
            result = getrlimit((int)arg1, &limit);
            if (result == 0) {
                x86_rlimit* guest_limit = (x86_rlimit*)arg2;
                *guest_limit = limit;
            }
            break;
        }
        case felix86_x86_32_sigaltstack: {
            x86_stack_t* new_ss = (x86_stack_t*)arg1;
            x86_stack_t* old_ss = (x86_stack_t*)arg2;
            stack_t host_new_ss = {};
            stack_t host_old_ss = {};
            stack_t* host_new_ss_ptr = nullptr;
            stack_t* host_old_ss_ptr = nullptr;
            if (new_ss) {
                host_new_ss = *new_ss;
                host_new_ss_ptr = &host_new_ss;
            }
            if (old_ss) {
                host_old_ss = *old_ss;
                host_old_ss_ptr = &host_old_ss;
            }
            result = Signals::sigaltstack(state, host_new_ss_ptr, host_old_ss_ptr, arg3);
            if (old_ss) {
                *old_ss = host_old_ss;
            }
            break;
        }
        case felix86_x86_32_access: {
            result = Filesystem::FAccessAt(AT_FDCWD, (char*)arg1, (int)arg2, 0);
            break;
        }
        case felix86_x86_32_unlink: {
            result = Filesystem::UnlinkAt(AT_FDCWD, (char*)arg1, 0);
            break;
        }
        case felix86_x86_32_fcntl:
        case felix86_x86_32_fcntl64: {
            constexpr int X86_GETLK64 = 12;
            constexpr int X86_SETLK64 = 13;
            constexpr int X86_SETLKW64 = 14;
            const int fd = arg1;
            struct flock host_flock;
            x86_flock64* guest_flock64 = (x86_flock64*)arg3;
            x86_flock* guest_flock32 = (x86_flock*)arg3;
            switch (arg2) {
            case X86_GETLK64: {
                host_flock = *guest_flock64;
                result = ::fcntl(fd, F_GETLK, &host_flock);
                if (result >= 0) {
                    *guest_flock64 = host_flock;
                }
                break;
            }
            case X86_SETLK64: {
                host_flock = *guest_flock64;
                result = ::fcntl(fd, F_SETLK, &host_flock);
                break;
            }
            case X86_SETLKW64: {
                host_flock = *guest_flock64;
                result = INTERRUPTIBLE_SYSCALL(fcntl, fd, F_SETLKW, (u64)&host_flock);
                break;
            }
            case F_OFD_GETLK: {
                host_flock = *guest_flock64;
                result = ::fcntl(fd, F_OFD_GETLK, &host_flock);
                if (result >= 0) {
                    *guest_flock64 = host_flock;
                }
                break;
            }
            case F_OFD_SETLK:
            case F_OFD_SETLKW: {
                host_flock = *guest_flock64;
                result = INTERRUPTIBLE_SYSCALL(fcntl, fd, arg2, (u64)&host_flock);
                break;
            }
            case F_GETLK: {
                host_flock = *guest_flock32;
                result = ::fcntl(fd, F_GETLK, &host_flock);
                if (result >= 0) {
                    *guest_flock32 = host_flock;
                }
                break;
            }
            case F_SETLK: {
                host_flock = *guest_flock32;
                result = ::fcntl(fd, F_SETLK, &host_flock);
                break;
            }
            case F_SETLKW: {
                host_flock = *guest_flock32;
                result = INTERRUPTIBLE_SYSCALL(fcntl, fd, F_SETLKW, (u64)&host_flock);
                break;
            }
            case F_DUPFD:
            case F_DUPFD_CLOEXEC: {
                result = ::fcntl(arg1, arg2, arg3);
                if (result > 0) {
                    Ioctl32::duplicateFd(fd, result);
                }
                break;
            }
            case F_SETFL:
            case F_GETFD:
            case F_SETFD:
            case F_GETFL:
            case F_ADD_SEALS:
            case F_GET_SEALS:
            case F_GETPIPE_SZ:
            case F_SETPIPE_SZ:
            case F_NOTIFY: {
                result = ::fcntl(arg1, arg2, arg3);
                break;
            }
            default: {
                WARN("Unknown fcntl: %lu", arg2);
                result = ::fcntl(arg1, arg2, arg3);
                break;
            }
            }
            break;
        }
        case felix86_x86_32_waitpid: {
            result = Ptrace::wait4((pid_t)arg1, (int*)arg2, (int)arg3, nullptr);
            break;
        }
        case felix86_x86_32_ioctl: {
            result = ::ioctl32(arg1, arg2, arg3);
            break;
        }
        case felix86_x86_32_statfs64: {
            if (arg2 != sizeof(x86_statfs64)) {
                result = -EINVAL;
                break;
            }
            struct statfs statfs;
            x86_statfs64* guest_statfs = (x86_statfs64*)arg3;
            result = Filesystem::StatFs((char*)arg1, &statfs);
            if (result >= 0) {
                *guest_statfs = statfs;
            }
            break;
        }
        case felix86_x86_32_fstatfs64: {
            if (arg2 != sizeof(x86_statfs64)) {
                result = -EINVAL;
                break;
            }
            struct statfs statfs;
            x86_statfs64* guest_statfs = (x86_statfs64*)arg3;
            result = ::fstatfs(arg1, &statfs);
            if (result >= 0) {
                *guest_statfs = statfs;
            }
            break;
        }
        case felix86_x86_32_sysinfo: {
            struct sysinfo host_sysinfo;
            result = ::sysinfo(&host_sysinfo);
            if (result == 0) {
                *(x86_sysinfo*)arg1 = host_sysinfo;
            }
            break;
        }
        case felix86_x86_32_link: {
            result = Filesystem::LinkAt(AT_FDCWD, (char*)arg1, AT_FDCWD, (char*)arg2, 0);
            break;
        }
        case felix86_x86_32_time32: {
            result = ::time(nullptr);
            if (result >= 0 && arg1) {
                if (result > UINT32_MAX) {
                    WARN("Host time during time32 exceeds UINT32_MAX: %lx", (u64)result);
                }
                *(u32*)arg1 = result;
            }
            break;
        }
        case felix86_x86_32_ia32_fadvise64: {
            int fd = arg1;
            u64 offset_low = arg2;
            u64 offset_high = arg3;
            u64 len = arg4;
            int advice = arg5;
            u64 offset = offset_low | (offset_high << 32);
            result = SYSCALL(fadvise64, fd, offset, len, advice);
            break;
        }
        case felix86_x86_32_ia32_fadvise64_64: {
            int fd = arg1;
            u64 offset_low = arg2;
            u64 offset_high = arg3;
            u64 len_low = arg4;
            u64 len_high = arg5;
            int advice = arg6;
            u64 offset = offset_low | (offset_high << 32);
            u64 len = len_low | (len_high << 32);
            result = SYSCALL(fadvise64, fd, offset, len, advice);
            break;
        }
        case felix86_x86_32_readlink: {
            if (arg1 == arg2) {
                WARN("arg1 == arg2 during readlink");
            }
            result = Filesystem::ReadlinkAt(AT_FDCWD, (char*)arg1, (char*)arg2, (int)arg3);
            break;
        }
        case felix86_x86_32_ipc: {
            result = ::ipc32(arg1, arg2, arg3, arg4, (void*)arg5, arg6);
            break;
        }
        case felix86_x86_32_stat64: {
            struct stat stat;
            result = Filesystem::FStatAt(AT_FDCWD, (char*)arg1, &stat, 0);
            if (result >= 0) {
                *(x86_stat64*)arg2 = stat;
            }
            break;
        }
        case felix86_x86_32_lstat64: {
            struct stat host_stat;
            result = Filesystem::FStatAt(AT_FDCWD, (char*)arg1, &host_stat, AT_SYMLINK_NOFOLLOW);
            if (result >= 0) {
                *(x86_stat64*)arg2 = host_stat;
            }
            break;
        }
        case felix86_x86_32_getdents: {
            WARN("This program uses getdents");
            result = -ENOSYS;
            break;
        }
        case felix86_x86_32_getdents64: {
            u32 fd = arg1;
            u64 dirp = arg2;
            u32 count = arg3;

            result = FD::getdents64(fd, dirp, count);
            if (result >= 0) {
                size_t bytes = result;
                size_t num = 0;
                for (size_t i = 0; i < bytes;) {
                    x86_linux_dirent64* current = (x86_linux_dirent64*)(dirp + i);
                    current->d_off = num++;
                    i += current->d_reclen;
                }
            }
            break;
        }
        case felix86_x86_32_ppoll_time32: {
            struct pollfd* ufds = (struct pollfd*)arg1;
            u64 nfds = arg2;
            struct x86_timespec* tsp = (struct x86_timespec*)arg3;
            const u64* guest_mask;
            result = read_guest_wait_mask(arg4, arg5, &guest_mask);
            if (result != 0) {
                break;
            }
            struct timespec host_timespec;
            if (tsp) {
                host_timespec = *tsp;
            }

            result = wait_with_guest_mask(state, guest_mask, [&](const u64* host_mask) {
                return host_result(SYSCALL(ppoll, ufds, nfds, tsp ? &host_timespec : nullptr, host_mask, sizeof(u64)));
            });

            if (tsp) {
                *tsp = host_timespec;
            }
            break;
        }
        case felix86_x86_32_fstat64: {
            struct stat host_stat;
            result = ::fstat(arg1, &host_stat);
            if (result >= 0) {
                *(x86_stat64*)arg2 = host_stat;
            }
            break;
        }
        case felix86_x86_32_clock_nanosleep_time32: {
            timespec rqtp, rmtp;
            const x86_timespec* guest_rqtp = (x86_timespec*)arg3;
            x86_timespec* guest_rmtp = (x86_timespec*)arg4;
            if (!guest_rqtp) {
                result = -EFAULT;
                break;
            }

            rqtp = *guest_rqtp;
            result = INTERRUPTIBLE_SYSCALL(clock_nanosleep, arg1, arg2, (u64)&rqtp, (u64)&rmtp);

            if (result == -EINTR && guest_rmtp && !(arg2 & TIMER_ABSTIME)) {
                *guest_rmtp = rmtp;
            }
            break;
        }
        case felix86_x86_32_clock_getres_time32: {
            timespec tp;
            x86_timespec* guest_tp = (x86_timespec*)arg2;

            result = SYSCALL(clock_getres, arg1, guest_tp ? &tp : nullptr);

            if (result == 0 && guest_tp) {
                *guest_tp = tp;
            }
            break;
        }
        case felix86_x86_32_ia32_pread64: {
            u64 pos_low = arg4;
            u64 pos_high = arg5;
            u64 pos = pos_low | (pos_high << 32);
            result = INTERRUPTIBLE_SYSCALL(pread64, arg1, arg2, arg3, pos);
            break;
        }
        case felix86_x86_32_ia32_pwrite64: {
            u64 pos_low = arg4;
            u64 pos_high = arg5;
            u64 pos = pos_low | (pos_high << 32);
            result = INTERRUPTIBLE_SYSCALL(pwrite64, arg1, arg2, arg3, pos);
            break;
        }
        case felix86_x86_32_futex_time32: {
            const x86_timespec* guest_spec = (x86_timespec*)arg4;
            int cmd = arg2 & FUTEX_CMD_MASK;
            bool is_timespec =
                cmd == FUTEX_WAIT || cmd == FUTEX_LOCK_PI || cmd == FUTEX_WAIT_BITSET || cmd == FUTEX_WAIT_REQUEUE_PI || cmd == FUTEX_LOCK_PI2;
            if (guest_spec && is_timespec) {
                const timespec host_spec = *guest_spec;
                result = INTERRUPTIBLE_SYSCALL(futex, arg1, arg2, arg3, (u64)&host_spec, arg5, arg6);
            } else {
                result = INTERRUPTIBLE_SYSCALL(futex, arg1, arg2, arg3, arg4, arg5, arg6);
            }
            break;
        }
        case felix86_x86_32_poll: {
            result = guest_poll(state, arg1, arg2, (int)arg3);
            break;
        }
        case felix86_x86_32_sendmsg: {
            result = ::sendmsg32(arg1, (x86_msghdr*)arg2, arg3);
            break;
        }
        case felix86_x86_32_recvmsg: {
            result = ::recvmsg32(arg1, (x86_msghdr*)arg2, arg3);
            break;
        }
        case felix86_x86_32_getsockopt: {
            result = ::getsockopt32(arg1, arg2, arg3, (char*)arg4, (u32*)arg5);
            break;
        }
        case felix86_x86_32_setsockopt: {
            result = ::setsockopt32(arg1, arg2, arg3, (char*)arg4, arg5);
            break;
        }
        case felix86_x86_32_wait4: {
            x86_rusage* guest_rusage = (x86_rusage*)arg4;
            rusage host_rusage;
            rusage* host_rusage_ptr = nullptr;
            if (guest_rusage) {
                host_rusage = *guest_rusage;
                host_rusage_ptr = &host_rusage;
            }

            if (g_config.ptrace_enabled) {
                result = Ptrace::wait4(arg1, (int*)arg2, arg3, host_rusage_ptr);
            } else {
                result = INTERRUPTIBLE_SYSCALL(wait4, arg1, arg2, arg3, (u64)host_rusage_ptr);
            }

            if (guest_rusage) {
                *guest_rusage = host_rusage;
            }
            break;
        }
        case felix86_x86_32_getrusage: {
            if (!arg2) {
                WARN("getrusage with nullptr argument?");
                result = -EINVAL;
            } else {
                x86_rusage* guest_rusage = (x86_rusage*)arg2;
                rusage host_rusage = *guest_rusage;
                result = getrusage(arg1, &host_rusage);
                *guest_rusage = host_rusage;
            }
            break;
        }
        case felix86_x86_32_pselect6_time32: {
            // fd_set in x86-32 is a bunch of 32-bit integers, while in 64-bit architectures it's
            // a bunch of 64-bit integers, so some marshalling is due
            int nfds = arg1;
            const int guest_nfds = nfds;
            x86_fdset* readfds = (x86_fdset*)arg2;
            x86_fdset* writefds = (x86_fdset*)arg3;
            x86_fdset* exceptfds = (x86_fdset*)arg4;
            x86_timespec* timeout = (x86_timespec*)arg5;
            x86_sigset_argpack* sigset = (x86_sigset_argpack*)arg6;
            const u64* guest_mask = nullptr;
            if (sigset) {
                if (!felix86_address_check(sigset)) {
                    result = -EFAULT;
                    break;
                }
                result = read_guest_wait_mask(sigset->data, sigset->size, &guest_mask);
                if (result != 0) {
                    break;
                }
            }
            struct timespec host_timespec;
            if (timeout) {
                host_timespec = *timeout;
            }

            fd_set host_readfds;
            fd_set host_writefds;
            fd_set host_exceptfds;
            FD_ZERO(&host_readfds);
            FD_ZERO(&host_writefds);
            FD_ZERO(&host_exceptfds);

            nfds += 31;
            nfds &= ~31;

            int word_count = nfds / sizeof(u32);

            if (readfds) {
                for (int word_index = 0; word_index < word_count; word_index++) {
                    int remaining = nfds - (word_index * 32);
                    for (int i = 0; i < 32 && i < remaining; i++) {
                        bool is_set = (readfds[word_index] >> i) & 1;
                        if (is_set) {
                            FD_SET(word_index * 32 + i, &host_readfds);
                        }
                    }
                }
            }

            if (writefds) {
                for (int word_index = 0; word_index < word_count; word_index++) {
                    int remaining = nfds - (word_index * 32);
                    for (int i = 0; i < 32 && i < remaining; i++) {
                        bool is_set = (writefds[word_index] >> i) & 1;
                        if (is_set) {
                            FD_SET(word_index * 32 + i, &host_writefds);
                        }
                    }
                }
            }

            if (exceptfds) {
                for (int word_index = 0; word_index < word_count; word_index++) {
                    int remaining = nfds - (word_index * 32);
                    for (int i = 0; i < 32 && i < remaining; i++) {
                        bool is_set = (exceptfds[word_index] >> i) & 1;
                        if (is_set) {
                            FD_SET(word_index * 32 + i, &host_exceptfds);
                        }
                    }
                }
            }

            result = wait_with_guest_mask(state, guest_mask, [&](const u64* host_mask) {
                u64 host_pack[2] = {(u64)host_mask, sizeof(u64)};
                return host_result(SYSCALL(pselect6, guest_nfds, readfds ? &host_readfds : nullptr, writefds ? &host_writefds : nullptr,
                                           exceptfds ? &host_exceptfds : nullptr, timeout ? &host_timespec : nullptr, host_pack));
            });

            if (readfds) {
                for (int i = 0; i < nfds; i++) {
                    if (FD_ISSET(i, &host_readfds)) {
                        readfds[i / 32] |= 1 << (i & 31);
                    } else {
                        readfds[i / 32] &= ~(1 << (i & 31));
                    }
                }
            }

            if (writefds) {
                for (int i = 0; i < nfds; i++) {
                    if (FD_ISSET(i, &host_writefds)) {
                        writefds[i / 32] |= 1 << (i & 31);
                    } else {
                        writefds[i / 32] &= ~(1 << (i & 31));
                    }
                }
            }

            if (exceptfds) {
                for (int i = 0; i < nfds; i++) {
                    if (FD_ISSET(i, &host_exceptfds)) {
                        exceptfds[i / 32] |= 1 << (i & 31);
                    } else {
                        exceptfds[i / 32] &= ~(1 << (i & 31));
                    }
                }
            }

            if (timeout) {
                *timeout = host_timespec;
            }
            break;
        }
        case felix86_x86_32_dup2: {
            result = FD::dup2(arg1, arg2);
            if (result > 0) {
                Ioctl32::duplicateFd(arg1, result);
            }
            break;
        }
        case felix86_x86_32_chown: {
            result = Filesystem::FChownAt(AT_FDCWD, (const char*)arg1, arg2, arg3, 0);
            break;
        }
        case felix86_x86_32_lchown: {
            result = Filesystem::FChownAt(AT_FDCWD, (const char*)arg1, arg2, arg3, AT_SYMLINK_NOFOLLOW);
            break;
        }
        case felix86_x86_32_recvmmsg: {
            result = ::recvmmsg32(arg1, (x86_mmsghdr*)arg2, arg3, arg4, (timespec*)arg5);
            break;
        }
        case felix86_x86_32_sendmmsg: {
            result = ::sendmmsg32(arg1, (x86_mmsghdr*)arg2, arg3, arg4);
            break;
        }
        case felix86_x86_32_fstatat64: {
            x86_stat64* stat = (x86_stat64*)arg3;
            struct stat64 host_stat;
            result = Filesystem::FStatAt64(arg1, (char*)arg2, &host_stat, arg4);
            if (result == 0) {
                *stat = host_stat;
            }
            break;
        }
        case felix86_x86_32_utimensat_time32: {
            struct timespec host_times[2];
            int dirfd = arg1;
            const char* pathname = (const char*)arg2;
            x86_timespec* guest_times = (x86_timespec*)arg3;
            int flags = arg4;

            if (guest_times) {
                host_times[0] = guest_times[0];
                host_times[1] = guest_times[1];
                result = Filesystem::UtimensAt(dirfd, pathname, host_times, flags);
            } else {
                result = Filesystem::UtimensAt(dirfd, pathname, nullptr, flags);
            }
            break;
        }
        case felix86_x86_32_times: {
            struct tms host_tms{};
            result = ::times(&host_tms);
            if (arg1) {
                *(x86_tms*)arg1 = host_tms;
            }
            break;
        }
        case felix86_x86_32_ia32_truncate64: {
            u64 offset_low = arg2;
            u64 offset_high = arg3;
            u64 offset = offset_low | offset_high << 32;
            result = Filesystem::Truncate((char*)arg1, offset);
            break;
        }
        case felix86_x86_32_ia32_ftruncate64: {
            int fd = arg1;
            u64 offset_low = arg2;
            u64 offset_high = arg3;
            u64 offset = (offset_high << 32) | offset_low;
            result = ftruncate(fd, offset);
            break;
        }
        case felix86_x86_32_socketcall: { // Funny syscall before the functions were separated
            u32* args = (u32*)arg2;
            switch (arg1) {
            case SYS_SOCKET: {
                result = ::socket(args[0], args[1], args[2]);
                break;
            }
            case SYS_BIND: {
                if (g_config.no_rootfs) {
                    result = ::bind(args[0], (sockaddr*)(u64)args[1], args[2]);
                } else {
                    auto sock = (sockaddr*)(u64)args[1];
                    if (args[2] <= 2 || sock->sa_family != AF_UNIX || (sock->sa_family == AF_UNIX && sock->sa_data[0] == 0)) {
                        result = ::bind(args[0], (sockaddr*)(u64)args[1], args[2]);
                    } else {
                        FdPath socket_path = Filesystem::resolve((char*)sock->sa_data, true);
                        int len = strlen(socket_path.full_path());
                        if (len >= 108) {
                            WARN("AF_UNIX path overflowed: %s %d", socket_path.full_path(), len);
                        }
                        sockaddr_un addr = {0};
                        addr.sun_family = AF_UNIX;
                        strncpy(addr.sun_path, socket_path.full_path(), sizeof(addr.sun_path) - 1);
                        size_t addrlen = offsetof(sockaddr_un, sun_path) + strlen(addr.sun_path) + 1;

                        result = ::bind(args[0], (sockaddr*)&addr, addrlen);
                    }
                }
                break;
            }
            case SYS_CONNECT: {
                if (g_config.no_rootfs) {
                    result = INTERRUPTIBLE_SYSCALL(connect, args[0], args[1], args[2]);
                } else {
                    auto sock = (sockaddr*)(u64)args[1];
                    if (args[2] <= 2 || sock->sa_family != AF_UNIX || (sock->sa_family == AF_UNIX && sock->sa_data[0] == 0)) {
                        result = INTERRUPTIBLE_SYSCALL(connect, args[0], args[1], args[2]);
                    } else {
                        FdPath socket_path = Filesystem::resolve((char*)sock->sa_data, true);
                        int len = strlen(socket_path.full_path());
                        if (len >= 108) {
                            WARN("AF_UNIX path overflowed: %s %d", socket_path.full_path(), len);
                        }
                        sockaddr_un addr = {0};
                        addr.sun_family = AF_UNIX;
                        strncpy(addr.sun_path, socket_path.full_path(), sizeof(addr.sun_path) - 1);
                        size_t addrlen = offsetof(sockaddr_un, sun_path) + strlen(addr.sun_path) + 1;

                        result = INTERRUPTIBLE_SYSCALL(connect, args[0], (u64)&addr, addrlen);
                    }
                }
                break;
            }
            case SYS_LISTEN: {
                result = ::listen(args[0], args[1]);
                break;
            }
            case SYS_ACCEPT: {
                result = INTERRUPTIBLE_SYSCALL(accept, args[0], args[1], args[2]);
                break;
            }
            case SYS_GETSOCKNAME: {
                result = ::getsockname(args[0], (sockaddr*)(u64)args[1], (socklen_t*)(u64)args[2]);
                break;
            }
            case SYS_GETPEERNAME: {
                result = ::getpeername(args[0], (sockaddr*)(u64)args[1], (socklen_t*)(u64)args[2]);
                break;
            }
            case SYS_SOCKETPAIR: {
                result = ::socketpair(args[0], args[1], args[2], (i32*)(u64)args[3]);
                break;
            }
            case SYS_SEND: {
                result = INTERRUPTIBLE_SYSCALL(sendto, args[0], args[1], args[2], args[3], 0, 0);
                break;
            }
            case SYS_RECV: {
                result = INTERRUPTIBLE_SYSCALL(recvfrom, args[0], args[1], args[2], args[3], 0, 0);
                break;
            }
            case SYS_SENDTO: {
                result = INTERRUPTIBLE_SYSCALL(sendto, args[0], args[1], args[2], args[3], args[4], args[5]);
                break;
            }
            case SYS_RECVFROM: {
                result = INTERRUPTIBLE_SYSCALL(recvfrom, args[0], args[1], args[2], args[3], args[4], args[5]);
                break;
            }
            case SYS_SHUTDOWN: {
                result = ::shutdown(args[0], args[1]);
                break;
            }
            case SYS_SETSOCKOPT: {
                result = ::setsockopt32(args[0], args[1], args[2], (char*)(u64)args[3], args[4]);
                break;
            }
            case SYS_GETSOCKOPT: {
                result = ::getsockopt32(args[0], args[1], args[2], (char*)(u64)args[3], (u32*)(u64)args[4]);
                break;
            }
            case SYS_SENDMSG: {
                result = ::sendmsg32(args[0], (x86_msghdr*)(u64)args[1], args[2]);
                break;
            }
            case SYS_RECVMSG: {
                result = ::recvmsg32(args[0], (x86_msghdr*)(u64)args[1], args[2]);
                break;
            }
            case SYS_ACCEPT4: {
                result = INTERRUPTIBLE_SYSCALL(accept4, args[0], args[1], args[2], args[3]);
                break;
            }
            case SYS_RECVMMSG: {
                auto* timeout = (x86_timespec*)(u64)args[4];
                timespec host_timeout{};
                if (timeout) {
                    host_timeout = {(i32)timeout->tv_sec, timeout->tv_nsec};
                }
                result = ::recvmmsg32(args[0], (x86_mmsghdr*)(u64)args[1], args[2], args[3], timeout ? &host_timeout : nullptr);
                if (timeout && result > 0) {
                    *timeout = host_timeout;
                }
                break;
            }
            case SYS_SENDMMSG: {
                result = ::sendmmsg32(args[0], (x86_mmsghdr*)(u64)args[1], args[2], args[3]);
                break;
            }
            default: {
                ERROR("Unimplemented socketcall command: %lu", arg1);
                result = -EINVAL;
                break;
            }
            }
            break;
        }
        default: {
            result = -ENOSYS;
            const char* name = x86_get_name(syscall_number);
            if (name) {
                IMPORTANT("Unimplemented syscall %s (%d)", name, (int)syscall_number);
            }
            break;
        }
        }
    }

    if (result == -FELIX86_ERESTARTNOINTR) {
        state->syscall_restart = SyscallRestart::RestartAlways;
        result = -EINTR;
    } else if (state->syscall_restart == SyscallRestart::Restartable && result == -EINTR) {
        state->syscall_restart = SyscallRestart::RestartIfSaRestart;
    } else {
        state->syscall_restart = SyscallRestart::None;
    }
    if (state->syscall_restart != SyscallRestart::None) {
        state->ctx.orig_rax = syscall_number;
    }

    state->SetGpr(X86_REF_RAX, result);

    syscall_exit_stop(state, result);

    if (g_config.strace || (g_config.strace_errors && (i64)result < 0)) {
        strace_syscall(trace32(syscall_number, arg1, arg2, arg3, arg4, arg5, arg6), result);
    }
}
