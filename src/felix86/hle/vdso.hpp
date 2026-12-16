#pragma once

#include <span>
#include "felix86/common/types.hpp"

struct ThreadState;

enum class VDSOFunction : u8 {
    ClockGettime = 0,
    Gettimeofday = 1,
    ClockGetres = 2,
    Getcpu = 3,
    Time = 4,
};

struct VDSO {
    static std::span<u8> getObject64();

    static void dispatch(ThreadState* state, u64 function);

private:
    VDSO() = delete;
};
