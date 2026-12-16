#include <cerrno>
#include <ctime>
#include <sched.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#include "felix86/common/log.hpp"
#include "felix86/common/state.hpp"
#include "felix86/hle/vdso.hpp"

extern "C" {
extern unsigned char x64_linux_vdso_so_1[];
extern unsigned int x64_linux_vdso_so_1_len;
}

std::span<u8> VDSO::getObject64() {
    return std::span<u8>{x64_linux_vdso_so_1, x64_linux_vdso_so_1_len};
}

static i64 result(i64 value) {
    return value == -1 ? -errno : value;
}

void VDSO::dispatch(ThreadState* state, u64 function) {
    u64 arg1 = state->GetGpr(X86_REF_RDI);
    u64 arg2 = state->GetGpr(X86_REF_RSI);
    i64 ret;
    switch ((VDSOFunction)function) {
    case VDSOFunction::ClockGettime: {
        ret = result(clock_gettime((clockid_t)arg1, (timespec*)arg2));
        break;
    }
    case VDSOFunction::Gettimeofday: {
        if (arg2) {
            ret = result(syscall(SYS_gettimeofday, arg1, arg2));
        } else {
            ret = result(gettimeofday((timeval*)arg1, nullptr));
        }
        break;
    }
    case VDSOFunction::ClockGetres: {
        ret = result(clock_getres((clockid_t)arg1, (timespec*)arg2));
        break;
    }
    case VDSOFunction::Getcpu: {
        ret = result(getcpu((unsigned*)arg1, (unsigned*)arg2));
        break;
    }
    case VDSOFunction::Time: {
        ret = result(time((time_t*)arg1));
        break;
    }
    default: {
        ERROR("Unknown vDSO function %lu", function);
        break;
    }
    }
    state->SetGpr(X86_REF_RAX, ret);
}
