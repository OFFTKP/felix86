#pragma once

#include <optional>
#include <Zydis/Zydis.h>
#include "felix86/common/types.hpp"

using OperandArray = ZydisDecodedOperand[ZYDIS_MAX_OPERAND_COUNT];

constexpr ZydisAccessedFlagsMask ALL_CPUFLAGS =
    ZYDIS_CPUFLAG_OF | ZYDIS_CPUFLAG_CF | ZYDIS_CPUFLAG_ZF | ZYDIS_CPUFLAG_SF | ZYDIS_CPUFLAG_AF | ZYDIS_CPUFLAG_PF;

enum class Flow : u8 {
    // Decoded but not reachable, e.g. instructions after a RET/JMP that nothing jumps to
    Unreachable,
    // Reachable, but execution does not continue into the next instruction in the block
    Exit,
    // Reachable, and execution continues into the next instruction in the block, including Jcc
    Inline,
};

struct BlockInstruction {
    ZydisDecodedInstruction instruction;
    OperandArray operands;
    u64 rip = 0;
    u32 index = 0;
    ZydisAccessedFlagsMask flags_needed = ALL_CPUFLAGS;
    ZydisAccessedFlagsMask flags_needed_after = ALL_CPUFLAGS;
    u16 elidable_zext32 = 0;
    u16 full_gpr_writes = 0xFFFF;
    u16 loop_dirty_upper_gprs = 0;
    // Target of backward branch, which needs a safepoint
    bool is_join = false;
    Flow flow = Flow::Unreachable;
    std::optional<u32> join_offset;
};
