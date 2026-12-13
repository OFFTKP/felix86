#pragma once

#include <optional>
#include <Zydis/Zydis.h>
#include "felix86/common/types.hpp"

using OperandArray = ZydisDecodedOperand[ZYDIS_MAX_OPERAND_COUNT];

constexpr ZydisAccessedFlagsMask ALL_CPUFLAGS =
    ZYDIS_CPUFLAG_OF | ZYDIS_CPUFLAG_CF | ZYDIS_CPUFLAG_ZF | ZYDIS_CPUFLAG_SF | ZYDIS_CPUFLAG_AF | ZYDIS_CPUFLAG_PF;

struct BlockInstruction {
    ZydisDecodedInstruction instruction;
    OperandArray operands;
    u64 rip = 0;
    ZydisAccessedFlagsMask flags_needed = ALL_CPUFLAGS;
    ZydisAccessedFlagsMask flags_needed_after = ALL_CPUFLAGS;
    u16 elidable_zext32 = 0;
    u16 full_gpr_writes = 0xFFFF;
    // Target of backward branch, which needs a safepoint
    bool is_join = false;
    // An instruction that continues sequentially (Jcc included)
    bool falls_through = false;
    // Whether the instruction is reachable (e.g. instructions after a RET that aren't branched to are not reachable)
    bool reachable = false;
    std::optional<u32> join_offset;
};
