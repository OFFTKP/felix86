#include <algorithm>
#include <bit>
#include <cstdint>
#include <linux/fs.h>
#include <queue>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <unistd.h>
#include "Zycore/Status.h"
#include "Zydis/Disassembler.h"
#include "Zydis/SharedTypes.h"
#include "biscuit/registers.hpp"
#include "felix86/common/config.hpp"
#include "felix86/common/frame.hpp"
#include "felix86/common/gdbjit.hpp"
#include "felix86/common/global.hpp"
#include "felix86/common/optimization_guard.hpp"
#include "felix86/common/perf.hpp"
#include "felix86/common/qsbr.hpp"
#include "felix86/common/state.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/common/volatile.hpp"
#include "felix86/hle/mmap.hpp"
#include "felix86/hle/ptrace.hpp"
#include "felix86/hle/syscall.hpp"
#include "felix86/v2/common_emit.hpp"
#include "felix86/v2/dispatcher.hpp"
#include "felix86/v2/handlers.hpp"
#include "felix86/v2/optimizer.hpp"
#include "felix86/v2/recompiler.hpp"
#include "fmt/format.h"

static constexpr int max_side_exits = 64;
static constexpr size_t max_superblock_instructions = 256;
static constexpr u64 max_forward_gap = 128;
static constexpr u16 rsp_bit = 1 << (X86_REF_RSP - X86_REF_RAX);

static void assertJoinEdge(const BlockState& state, bool x87_reset, u16 allowed_dirty) {
    ASSERT(x87_reset);
    ASSERT(state.fsrm_sse);
    ASSERT(state.pushpop_offset == 0);
    ASSERT((state.dirty_upper_gprs & ~allowed_dirty) == 0);
}

static bool fitsInScanPage(u64 rip, u64 start_page) {
    return (rip & ~0xFFFull) == start_page && rip + ZYDIS_MAX_INSTRUCTION_LENGTH <= start_page + 0x1000;
}

// Some instructions modify the flags conditionally or sometimes they don't modify them at all.
// This needs to be marked as a usage of the flag as it can be passed through if they don't modify,
// and previous instructions need to know that.
static bool flag_passthrough(const ZydisDecodedInstruction& instruction) {
    switch (instruction.mnemonic) {
    case ZYDIS_MNEMONIC_SHL:
    case ZYDIS_MNEMONIC_SHLD:
    case ZYDIS_MNEMONIC_SHR:
    case ZYDIS_MNEMONIC_SHRD:
    case ZYDIS_MNEMONIC_SAR: {
        const auto& count = instruction.raw.imm[0];
        if (count.size == 0) {
            // Shift-by-1 opcodes
            return instruction.opcode != 0xD0 && instruction.opcode != 0xD1;
        }
        const u8 mask = instruction.operand_width == 64 ? 63 : 31;
        return (count.value.u & mask) == 0;
    }
    case ZYDIS_MNEMONIC_ROL:
    case ZYDIS_MNEMONIC_ROR:
    case ZYDIS_MNEMONIC_RCL:
    case ZYDIS_MNEMONIC_RCR: {
        return true;
    }
    case ZYDIS_MNEMONIC_CMPSB:
    case ZYDIS_MNEMONIC_CMPSW:
    case ZYDIS_MNEMONIC_CMPSD:
    case ZYDIS_MNEMONIC_CMPSQ:
    case ZYDIS_MNEMONIC_SCASB:
    case ZYDIS_MNEMONIC_SCASW:
    case ZYDIS_MNEMONIC_SCASD:
    case ZYDIS_MNEMONIC_SCASQ: {
        return instruction.attributes & (ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPZ | ZYDIS_ATTRIB_HAS_REPNZ);
    }
    case ZYDIS_MNEMONIC_SYSCALL: {
        return true;
    }
    default: {
        return false;
    }
    }
}

static bool is_register(const ZydisDecodedOperand& operand, ZydisRegister first, ZydisRegister last) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && operand.reg.value >= first && operand.reg.value <= last;
}

static bool is_mmx_operand(const ZydisDecodedOperand& operand) {
    return is_register(operand, ZYDIS_REGISTER_MM0, ZYDIS_REGISTER_MM7);
}

static bool is_sse_or_avx_operand(const ZydisDecodedOperand& operand) {
    return is_register(operand, ZYDIS_REGISTER_XMM0, ZYDIS_REGISTER_XMM15) || is_register(operand, ZYDIS_REGISTER_YMM0, ZYDIS_REGISTER_YMM15);
}

static bool is_sse_convert_to_integer(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_CVTSS2SI:
    case ZYDIS_MNEMONIC_CVTSD2SI:
    case ZYDIS_MNEMONIC_VCVTSS2SI:
    case ZYDIS_MNEMONIC_VCVTSD2SI:
    case ZYDIS_MNEMONIC_CVTPS2PI:
    case ZYDIS_MNEMONIC_CVTPD2PI: {
        return true;
    }
    default: {
        return false;
    }
    }
}

static bool is_mov_control_or_debug(const ZydisDecodedInstruction& instruction) {
    return instruction.mnemonic == ZYDIS_MNEMONIC_MOV && instruction.opcode_map == ZYDIS_OPCODE_MAP_0F && instruction.opcode >= 0x20 &&
           instruction.opcode <= 0x23;
}

static bool always_faults(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_UD2:
    case ZYDIS_MNEMONIC_VMCALL:
    case ZYDIS_MNEMONIC_VMMCALL:
    case ZYDIS_MNEMONIC_VMFUNC:
    case ZYDIS_MNEMONIC_INSB:
    case ZYDIS_MNEMONIC_INSW:
    case ZYDIS_MNEMONIC_INSD:
    case ZYDIS_MNEMONIC_OUTSB:
    case ZYDIS_MNEMONIC_OUTSW:
    case ZYDIS_MNEMONIC_OUTSD:
    case ZYDIS_MNEMONIC_IN:
    case ZYDIS_MNEMONIC_OUT:
    case ZYDIS_MNEMONIC_HLT:
    case ZYDIS_MNEMONIC_CLI:
    case ZYDIS_MNEMONIC_STI:
    case ZYDIS_MNEMONIC_WBINVD:
    case ZYDIS_MNEMONIC_INVD:
    case ZYDIS_MNEMONIC_FEMMS:
    case ZYDIS_MNEMONIC_SYSEXIT:
    case ZYDIS_MNEMONIC_SYSENTER:
    case ZYDIS_MNEMONIC_CLTS:
    case ZYDIS_MNEMONIC_LGDT:
    case ZYDIS_MNEMONIC_LIDT:
    case ZYDIS_MNEMONIC_LLDT:
    case ZYDIS_MNEMONIC_LMSW:
    case ZYDIS_MNEMONIC_LTR:
    case ZYDIS_MNEMONIC_RDMSR:
    case ZYDIS_MNEMONIC_WRMSR:
    case ZYDIS_MNEMONIC_RDPMC:
    case ZYDIS_MNEMONIC_SWAPGS:
    case ZYDIS_MNEMONIC_XSETBV:
    case ZYDIS_MNEMONIC_SYSRET:
        return true;
    default:
        return false;
    }
}

struct BlockEnd {
    bool jump;
    bool ret;
    bool call;
    bool illegal;
    bool int3;
};

static BlockEnd get_block_end(const ZydisDecodedInstruction& instruction, bool mode32) {
    const ZydisMnemonic mnemonic = instruction.mnemonic;
    const u64 vector = mnemonic == ZYDIS_MNEMONIC_INT ? instruction.raw.imm[0].value.u : 0;
    BlockEnd end;
    end.jump = instruction.meta.branch_type != ZYDIS_BRANCH_TYPE_NONE;
    end.ret =
        mnemonic == ZYDIS_MNEMONIC_RET || mnemonic == ZYDIS_MNEMONIC_IRET || mnemonic == ZYDIS_MNEMONIC_IRETD || mnemonic == ZYDIS_MNEMONIC_IRETQ;
    end.call = mnemonic == ZYDIS_MNEMONIC_CALL;
    end.int3 = mnemonic == ZYDIS_MNEMONIC_INT3 || (mnemonic == ZYDIS_MNEMONIC_INT && vector == 3);
    end.illegal = always_faults(mnemonic) || !Handlers::isImplemented(mnemonic) || is_mov_control_or_debug(instruction) ||
                  (mnemonic == ZYDIS_MNEMONIC_SYSCALL && mode32) || mnemonic == ZYDIS_MNEMONIC_INT1 ||
                  (mnemonic == ZYDIS_MNEMONIC_INT && vector != 3 && vector != 0x80);
    return end;
}

static bool isDirectJump(const BlockInstruction& current) {
    const auto mnemonic = current.instruction.mnemonic;
    return mnemonic >= ZYDIS_MNEMONIC_JB && mnemonic <= ZYDIS_MNEMONIC_JZ && current.operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
}

static u64 jumpTarget(const BlockInstruction& current) {
    return current.rip + current.instruction.length + current.operands[0].imm.value.s;
}

static bool isBackwardJcc(const BlockInstruction& current) {
    return current.flow == Flow::Inline && isDirectJump(current) && jumpTarget(current) < current.rip;
}

static u64 getForwardRipRelativeWrite(const BlockInstruction& current) {
    const u64 next = current.rip + current.instruction.length;
    u64 first = UINT64_MAX;
    for (int i = 0; i < std::min<int>(current.instruction.operand_count, 2); i++) {
        const auto& operand = current.operands[i];
        if (operand.type != ZYDIS_OPERAND_TYPE_MEMORY || !(operand.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE)) {
            continue;
        }
        if (operand.mem.base != ZYDIS_REGISTER_RIP && operand.mem.base != ZYDIS_REGISTER_EIP) {
            continue;
        }
        u64 target = next + operand.mem.disp.value;
        if (operand.mem.base == ZYDIS_REGISTER_EIP) {
            target = (u32)target;
        }
        if (target >= next) {
            first = std::min(first, target);
        }
    }
    return first;
}

static u64 invlpg_data_size(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand* operands, u64 rip) {
    if (instruction.mnemonic != ZYDIS_MNEMONIC_INVLPG) {
        return 0;
    }

    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    if (operands[0].mem.base == ZYDIS_REGISTER_RAX) {
        // Super hack! After invlpg [rax] comes a string which the recompiler skips and we also need to skip here.
        const char* string = (const char*)(rip + instruction.length);
        size_t size = strlen(string);
        ASSERT(size > 0);
        return size + 1; // don't forget null terminator
    } else if (operands[0].mem.base == ZYDIS_REGISTER_RCX) {
        // Super hack! After invlpg [rcx] comes an address and a string which the recompiler skips and we also need to skip here.
        const char* signature = (const char*)(rip + instruction.length + 8);
        size_t signature_size = strlen(signature);
        const char* name = (const char*)(rip + instruction.length + 8 + signature_size + 1);
        size_t name_size = strlen(name);
        ASSERT(signature_size > 0);
        ASSERT(name_size > 0);
        return 8 + signature_size + 1 + name_size + 1; // don't forget null terminator
    }

    return 0;
}

static bool is_stack_operand(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_MEMORY && (operand.mem.base == ZYDIS_REGISTER_RSP || operand.mem.base == ZYDIS_REGISTER_ESP);
}

static bool isGPRClass(ZydisRegister reg) {
    switch (ZydisRegisterGetClass(reg)) {
    case ZYDIS_REGCLASS_GPR8:
    case ZYDIS_REGCLASS_GPR16:
    case ZYDIS_REGCLASS_GPR32:
    case ZYDIS_REGCLASS_GPR64: {
        return true;
    }
    default: {
        return false;
    }
    }
}

static bool isAlwaysWritten(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand& operand, int index) {
    if (index == 0 && (instruction.mnemonic == ZYDIS_MNEMONIC_BSF || instruction.mnemonic == ZYDIS_MNEMONIC_BSR)) {
        return false;
    }

    return operand.actions & ZYDIS_OPERAND_ACTION_WRITE;
}

static bool readsOnlyLowHalfOf32BitOperands(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand* operands) {
    switch (instruction.mnemonic) {
    case ZYDIS_MNEMONIC_ADD:
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_OR:
    case ZYDIS_MNEMONIC_XOR:
    case ZYDIS_MNEMONIC_MOV:
    case ZYDIS_MNEMONIC_LEA:
    case ZYDIS_MNEMONIC_SHL:
    case ZYDIS_MNEMONIC_SHR:
    case ZYDIS_MNEMONIC_SAR:
    case ZYDIS_MNEMONIC_CMP:
    case ZYDIS_MNEMONIC_TEST:
    case ZYDIS_MNEMONIC_IMUL:
    case ZYDIS_MNEMONIC_MOVZX:
    case ZYDIS_MNEMONIC_MOVSX:
    case ZYDIS_MNEMONIC_MOVSXD:
    case ZYDIS_MNEMONIC_NEG:
    case ZYDIS_MNEMONIC_NOT:
    case ZYDIS_MNEMONIC_RORX:
    case ZYDIS_MNEMONIC_ANDN:
    case ZYDIS_MNEMONIC_PUSH:
    case ZYDIS_MNEMONIC_POP:
    case ZYDIS_MNEMONIC_NOP: {
        break;
    }
    default: {
        return false;
    }
    }

    for (int i = 0; i < instruction.operand_count; i++) {
        if (operands[i].type != ZYDIS_OPERAND_TYPE_REGISTER) {
            continue;
        }

        ZydisRegisterClass reg_class = ZydisRegisterGetClass(operands[i].reg.value);
        if (!isGPRClass(operands[i].reg.value) && reg_class != ZYDIS_REGCLASS_FLAGS && reg_class != ZYDIS_REGCLASS_IP) {
            return false;
        }
    }

    return true;
}

static int segmentBaseOffset(ZydisRegister segment) {
    switch (segment) {
    case ZYDIS_REGISTER_FS: {
        return offsetof(ThreadState, ctx.fsbase);
    }
    case ZYDIS_REGISTER_GS: {
        return offsetof(ThreadState, ctx.gsbase);
    }
    case ZYDIS_REGISTER_SS: {
        return offsetof(ThreadState, ctx.ssbase);
    }
    case ZYDIS_REGISTER_ES: {
        return offsetof(ThreadState, ctx.esbase);
    }
    case ZYDIS_REGISTER_DS: {
        return offsetof(ThreadState, ctx.dsbase);
    }
    case ZYDIS_REGISTER_CS: {
        return offsetof(ThreadState, ctx.csbase);
    }
    default: {
        UNREACHABLE();
        return 0;
    }
    }
}

template <typename Target>
static void emitBranch(Assembler& as, BranchCond cond, biscuit::GPR lhs, biscuit::GPR rhs, Target target) {
    switch (cond) {
    case BranchCond::Always: {
        as.J(target);
        break;
    }
    case BranchCond::EQ: {
        as.BEQ(lhs, rhs, target);
        break;
    }
    case BranchCond::NE: {
        as.BNE(lhs, rhs, target);
        break;
    }
    case BranchCond::LTU: {
        as.BLTU(lhs, rhs, target);
        break;
    }
    case BranchCond::GEU: {
        as.BGEU(lhs, rhs, target);
        break;
    }
    case BranchCond::LT: {
        as.BLT(lhs, rhs, target);
        break;
    }
    case BranchCond::GE: {
        as.BGE(lhs, rhs, target);
        break;
    }
    }
}

static int liCost(u64 imm) {
    u32 buffer[16];
    biscuit::Assembler counter((u8*)buffer, sizeof(buffer));
    counter.LI(biscuit::t0, imm);
    return counter.GetCodeBuffer().GetSizeInBytes() / 4;
}

Recompiler::Recompiler(bool relocatable, bool use_shared_cache) : relocatable(relocatable) {
    staging_buffer = mmap(nullptr, staging_buffer_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_MSG(staging_buffer != MAP_FAILED, "Failed to map staging buffer with %d", errno);

    as = Assembler((u8*)staging_buffer, staging_buffer_size);

    if (g_config.auto_compress) {
        as.EnableOptimization(Optimization::AutoCompress);
    }
    as.EnableOptimization(Optimization::UseBitManipulation);

    shared_cache = use_shared_cache ? g_process_globals.shared_code_cache : nullptr;
    code_cache = hasSharedCache() ? shared_cache : createPrivateCodeCache();
}

Recompiler::~Recompiler() {
    munmap(staging_buffer, staging_buffer_size);

    delete private_cache;
}

CodeCache* Recompiler::createPrivateCodeCache() {
    CodeCache* cache = CodeCacheManager::createPrivate();
    Dispatcher::emitDispatcher(cache->getThunkArea(), CodeCache::thunk_area_size, cache->getPointers(), relocatable);
    __atomic_store_n(&private_cache, cache, __ATOMIC_RELEASE);
    return cache;
}

bool Recompiler::needsPrivateCodeCache(ThreadState* state) const {
    return g_config.single_step || state->single_step_mode != SingleStepMode::None || hasEnabledBreakpoints() ||
           (g_config.guest_memory_tracking_enabled && (state->persona & READ_IMPLIES_EXEC));
}

bool Recompiler::hasEnabledBreakpoints() const {
    for (const auto& [enabled, address] : breakpoints) {
        if (enabled) {
            return true;
        }
    }
    return false;
}

void Recompiler::selectCodeCache(bool use_private) {
    if (use_private) {
        clearAddressCache();
        QSBR::mark_offline();
        if (private_cache) {
            private_cache->clear();
        } else {
            createPrivateCodeCache();
        }
        code_cache = private_cache;
    } else {
        QSBR::mark_online();
        code_cache = shared_cache;
        clearAddressCache();
    }
}

// Note: This function is important. When we invalidate a block range, our choices are either iterate every block that links
// to this block and unlink it, this is expensive both performance wise and memory wise, or we can instead insert a piece
// of code that invalidates the block and also unlinks the caller. See invalidate_caller_thunk.
// This comes with the slight downside that every place that links to a block needs to set t5 to its own address
// so that when we reach invalidate_caller_thunk, we know who the caller is.
// When possible, we use JAL to link to t5. In other cases we use AUIPC.
void Recompiler::invalidateAt(ThreadState* state, u8* linked_block, u8* invalid_block) {
    CodeCache& code_cache = *state->recompiler->code_cache;

    // Check if we are not at the start of the block, which would mean we are at a loop head
    BlockMetadata* block = code_cache.getBlockByHostPc((u64)invalid_block);
    const bool at_loop_head = block && code_cache.getBlockCode(block) != invalid_block;
    if (at_loop_head) {
        // In this case we need to correct the RIP, as it holds the block start. There's no block to invalidate
        // or caller to unlink, so just return afterwards.
        u32 index = 0;
        const u64 loop_head_rip = code_cache.getGuestRip(block, (u64)invalid_block, &index);
        ASSERT(loop_head_rip != 0);
        state->SetRip(loop_head_rip);
        const u16* dirty = block->dirtyUpperGprs();
        if (dirty) {
            for (int i = 0; i < 16; i++) {
                if ((dirty[index] >> i) & 1) {
                    state->ctx.gprs[i] = (u32)state->ctx.gprs[i];
                }
            }
        }
        return;
    }

    u64 rip = state->ctx.rip;
    bool mode32 = state->ctx.Mode32();
    TaggedAddress address = TaggedAddress::make(rip, mode32);
    Recompiler* recompiler = state->recompiler;
    BlockMetadata* metadata = code_cache.getPublishedBlock(address);
    if (metadata && recompiler->code_cache->getBlockCode(metadata) == invalid_block) {
        ASSERT(invalid_block);
        // In a shared code cache scenario a new block could've been compiled, so only clear it
        // if it's still the same pointer. And the pointer can't be reused until we enter a QS
        bool cleared = code_cache.clearPublishedBlock(metadata);
        if (cleared && metadata->self_validating) {
            // If it's not already patched, then invalid_block is a self-validating block
            // that jumped here because the bytes mismatched. In other cases, the self-validating
            // block was invalidated via e.g. munmap or mprotect, and we don't want to count an SMC hit
            // for those here, as it was already handled in invalidateRangesGlobal
            bool already_patched = isBlockEntryPatched((u64)invalid_block);
            if (!already_patched) {
                if (g_config.print_invalidations) {
                    WARN("Self-validation failed for block at %lx", rip);
                }
                // TODO: This makes the start of the self-validating block get a hit at its start page, and if
                // the block crosses guest pages this may not be the page the SMC actually happened.
                // This isn't a correctness issue but a bad SMC hit
                addSmcHit(rip);
                patchBlockEntry((u64)invalid_block);
                recompiler->code_cache->flushCode((u64)invalid_block, (u64)invalid_block + 4);
                recompiler->code_cache->removeBlockFromPages(metadata);
            }
        }
        AddressCacheEntry& entry = state->getAddressCacheEntry(rip);
        entry.guest = TaggedAddress::invalid(rip);
        entry.host = -1ull;
    }

    if (linked_block && recompiler->isUsingPrivateCache()) {
        // This was jumped to by a link. We need to unlink the caller so it doesn't jump here again.
        ASSERT_MSG(recompiler->isInJitCode((u64)linked_block - sizeof(u32)), "Link from %p is not in the code cache", linked_block);

        u32 auipc, addi;
        {
            Assembler tas((u8*)&auipc, sizeof(u32));
            tas.AUIPC(t5, 0);
        }
        {
            Assembler tas((u8*)&addi, sizeof(u32));
            tas.ADDI(t5, t5, 8);
        }

        u32 previous_instruction = *(u32*)(linked_block - sizeof(u32));
        u32 previous_opcode = previous_instruction & 0x7f;
        u32 previous_rd = (previous_instruction >> 7) & 0x1f;
        bool linked_by_jump = ((previous_opcode == 0x6f || previous_opcode == 0x67) && previous_rd == t5.Index()) || previous_instruction == addi;
        // The second argument (which we got from t5) is going to be one instruction before the link point
        // To confirm this, we can check that it truly is an AUIPC(t5, 0):
        bool linked_after_auipc = recompiler->isInJitCode((u64)linked_block) && *(u32*)linked_block == auipc;
        ASSERT_MSG(linked_by_jump != linked_after_auipc, "Bad link at %p", linked_block);

        // In RSB CALL we use AUIPC, as JAL link register is taken by x1, in other cases we use JAL or AUIPC+ADDI so t5
        // points right after the link location
        u8* link_location = linked_by_jump ? linked_block - 2 * sizeof(u32) : linked_block + sizeof(u32);

        // And here we need to mark the block for linking again. This will either link if the block is already compiled
        // or jump back to dispatcher that will link when the block gets compiled.
        // Because there was a writebackState before entering this function, state->rip contains the guest address that we tried
        // to jump to before getting hit by this invalidation. So we can jumpAndLink there.
        u32 link_instruction = *(u32*)(link_location + sizeof(u32));
        bool return_hint = ((link_instruction >> 7) & 0x1f) == ra.Index();
        // Don't make the jump go to address cache, if this is a CALL return target the entry points here so it would jump to itself
        recompiler->compile_state.single_step_mode = state->single_step_mode;
        BlockMetadata* target_block = recompiler->code_cache->getPublishedBlock(address);
        if (recompiler->isSingleStepping()) {
            writeDispatcherExit(link_location, mode32, return_hint, true);
        } else if (target_block) {
            writeDirectLink(link_location, (u64)recompiler->code_cache->getBlockCode(target_block), return_hint);
        } else {
            writeDispatcherExit(link_location, mode32, return_hint, true);
            recompiler->addPendingLink(link_location, address, return_hint);
        }
        recompiler->code_cache->flushCode((u64)link_location, (u64)link_location + 4096);
    } else if (linked_block && invalid_block && recompiler->isInJitCode((u64)linked_block)) {
        recompiler->shared_cache->relinkInvalidatedSite(linked_block, invalid_block);
    } else {
        // The dispatcher makes sure the third argument is set to 0 if we get here not from a link
    }
}

void Recompiler::clearCodeCache(ThreadState* state) {
    state->pending_cache_clear = false;
    if (isUsingPrivateCache()) {
        WARN("Clearing cache on thread %u", gettid());
        code_cache->clear();
    }
    clearAddressCache();
}

void Recompiler::clearAddressCache() {
    ThreadState::Get()->clearAddressCache();
}

void Recompiler::exitIfPendingCacheClear() {
    biscuit::Label no_pending;
    biscuit::GPR pending = scratch();
    as.LBU(pending, offsetof(ThreadState, pending_cache_clear), Allocations::threadStatePointer());
    as.BEQZ(pending, &no_pending);
    popScratch();
    backToDispatcher(compile_state.mode32, false, true);
    as.Bind(&no_pending);
}

u64 Recompiler::compile(ThreadState* state, u64 rip) {
    FELIX86_PROFILE_ACCUMULATION(state->thread_stats, AccumulatedJITTime);
    FELIX86_PROFILE_INSTANT_INCREMENT(state->thread_stats, AccumulatedJITCount, 1);
    if (g_config.guest_memory_tracking_enabled) {
        // If memory region isn't mapped or doesn't have the correct protections
        // return a thunk that is in JIT code that will fault and get handled as
        // a guest signal. This way we don't have to jump from here to JIT code
        // and no block gets registered either.
        // TODO: Currently this only checks the landing page and not further pages that the block
        // might extend to, which is a known inaccuracy
        const std::optional<int> prot = g_mapper->get_region_protections((void*)rip);
        const bool mapped = prot.has_value();
        const bool readable = mapped && *prot & PROT_READ;
        const bool executable = mapped && ((*prot & PROT_EXEC) || ((state->persona & READ_IMPLIES_EXEC) && readable));
        const CodeCachePointers& pointers = code_cache->getPointers();
        if (mapped) {
            if (executable) {
                // Continue compiling...
            } else {
                return (*prot & (PROT_READ | PROT_WRITE)) ? pointers.not_exec : pointers.not_read;
            }
        } else {
            int maps_fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
            procmap_query q{};
            q.size = sizeof(q);
            q.query_addr = rip;
            q.query_flags = 0;
            bool unmapped = false;
            if (maps_fd >= 0) {
                if (ioctl(maps_fd, PROCMAP_QUERY, &q) == 0) {
                    unmapped = !(q.vma_flags & PROCMAP_QUERY_VMA_READABLE);
                } else if (errno == ENOENT) {
                    unmapped = true;
                }
                close(maps_fd);
            }

            if (!unmapped) {
                // Continue compiling, may be one of our thunk trampolines
            } else {
                return pointers.not_mapped;
            }
        }
    } else {
        // Probe the address before we change the protections to read-only
        // If it's going to fault it will at least fault early
        // This path will be removed when we make guest memory tracking be always on
        (void)*(volatile u8*)rip;
    }

    if (state->unaligned_atomics_counter) {
        WARN_ONCE("This program has unaligned atomics that we can't emulate atomically");
    }

    const u64 start_rip = rip;
    const bool mode32 = state->ctx.Mode32();
    const TaggedAddress address = TaggedAddress::make(rip, mode32);

    compile_state.single_step_mode = state->single_step_mode;

    // Map it immediately so we can optimize conditional branch to self

    // A sequence of code (ie. basic block). This is so that we can also call it recursively later.
    int overruns = 0;
    u64 protect_end = 0;
    SequenceResult result;
    PublishInfo info{};
    BlockMetadata* published = nullptr;
    do {
        as.RewindBuffer();
        result = compileSequence(mode32, rip, &protect_end);
        if (result == SequenceResult::Compiled) {
            published = publishBlock(info, protect_end);
            if (!published) {
                result = SequenceResult::Modified;
            } else {
                FELIX86_PROFILE_ACCUMULATION(state->thread_stats, AccumulatedCacheWriteLockTime);
                const u64 code = (u64)code_cache->getBlockCode(published);
                const u64 generation = isUsingSharedCache() ? shared_cache->codeGeneration(code) : 0;
                if (!code_cache->setPublishedBlock(address, published, generation)) {
                    result = SequenceResult::SegmentRetired;
                }
            }
        }

        if (result == SequenceResult::SideExitOutOfRange) {
            ASSERT(!compile_state.superblocks_disabled);
            // Retry without superblocks, as the block gets too big and the side exits out of range
            compile_state.superblocks_disabled = true;
        } else if (result == SequenceResult::Overran) {
            ASSERT_MSG(++overruns < 16, "Block at %016lx keeps compiling past its protected pages", rip);
        } else if (result == SequenceResult::Modified) {
            // TODO: this should hit where the SMC happened, not `rip`. `rip` could be on a different
            // page than where the SMC would happen, which is not a correctness issue but would
            // add an smc hit on a wrong page
            addSmcHit(rip);
        }
    } while (result != SequenceResult::Compiled);
    compile_state.superblocks_disabled = false;

    const u64 block_host_address = (u64)code_cache->getBlockCode(published);
    const u64 host_address_end = block_host_address + info.size;

    AddressCacheEntry& entry = state->getAddressCacheEntry(start_rip);
    entry.host = block_host_address;
    entry.guest = address;

    // If other blocks were waiting for this block to be linked, link them now
    if (isUsingPrivateCache()) {
        expirePendingLinks(address);
    } else {
        shared_cache->linkPendingSites(address, published);
    }

    if (state->single_step_mode == SingleStepMode::PtraceSinglestep) {
        state->single_step_mode = SingleStepMode::None;
        compile_state.single_step_mode = SingleStepMode::None;
        setPendingCacheClear(state);
    }

    if (g_config.gdb) {
        const TranslationSize* translation_sizes = published->translation_sizes;
        size_t inst_count = published->count;
        while (inst_count > 0 && translation_sizes[inst_count - 1].x86_instruction_size == 0) {
            inst_count--;
        }
        felix86_jit_block_t* gdb_block = GDBJIT::createBlock(inst_count);
        u64 host_address = block_host_address;
        u64 guest_address = start_rip;
        for (size_t i = 0; i < inst_count; i++) {
            ZydisDisassembledInstruction inst;
            ZydisDisassembleIntel(decoder.machine_mode, guest_address, (void*)guest_address, 15, &inst);
            int size = strlen(inst.text);
            inst.text[size] = '\n';
            fwrite(inst.text, size + 1, 1, gdb_block->file);
            gdb_block->lines[i].line = 1 + i;
            gdb_block->lines[i].pc = host_address;
            guest_address += inst.info.length;
            host_address += translation_sizes[i].riscv_instructions_size;
        }

        gdb_block->host_start = block_host_address;
        gdb_block->host_end = host_address_end;
        gdb_block->guest_address = start_rip;
        gdb_block->line_count = inst_count;

        fclose(gdb_block->file);
        g_gdbjit->fire(gdb_block);
    }

    if (g_config.perf_blocks || g_config.perf_symbols || g_config.perf_jitdump) {
        std::string symbol;
        size_t size = host_address_end - block_host_address;
        if (g_config.perf_symbols) {
            if (!has_region(rip)) {
                // Executed region not found, update the symbols
                update_symbols();
            }

            symbol = get_perf_symbol(rip);
        } else {
            symbol = fmt::format("block_0x{:x}", start_rip);
        }
        g_process_globals.perf->addToFile(block_host_address, size, symbol);
        g_process_globals.perf->addCode(block_host_address, size, symbol);
    }

    if (g_config.perf_libs) {
        if (!has_region(rip)) {
            // Executed region not found, update the symbols
            update_symbols();
        }

        std::filesystem::path symbol = get_region(rip);
        size_t size = host_address_end - block_host_address;
        g_process_globals.perf->addToFile(block_host_address, size, "guest " + symbol.filename().string());
    }

    return block_host_address;
}

BlockMetadata* Recompiler::publishBlock(PublishInfo& info, u64 protect_end) {
    info.riscv_code = (void*)getBlockStart();
    info.size = (u64)as.GetCursorPointer() - getBlockStart();
    info.guest_rip = compile_state.block_start_rip;
    info.mode32 = compile_state.mode32;
    info.self_validating = compile_state.self_validating;
    info.has_loop_heads = compile_state.has_loop_heads;
    info.translation_sizes = compile_state.translation_sizes.data();
    info.translation_count = compile_state.translation_sizes.size();
    if (compile_state.dirty_upper_gprs.empty()) {
        info.dirty_upper_gprs = nullptr;
    } else {
        compile_state.dirty_upper_gprs.resize(info.translation_count);
        info.dirty_upper_gprs = compile_state.dirty_upper_gprs.data();
    }

    ASSERT(info.size >= 8); // At least 2 instructions, so that our unlinking logic works
    ASSERT((getBlockStart() & (block_code_alignment - 1)) == 0);

    BlockMetadata* published = code_cache->copyBlock(info);
    if (!published) {
        clearCodeCache(ThreadState::Get());
        published = code_cache->copyBlock(info);
        ASSERT(published);
    }
    code_cache->addHostPcLookup((u64)code_cache->getBlockCode(published) + info.size - 1, published);
    code_cache->addBlockToPages(published);

    if (compile_state.track_smc && g_mapper->check_smc_trackers(info.guest_rip, protect_end - info.guest_rip, compile_state.smc_trackers)) {
        code_cache->removeBlockFromPages(published);
        return nullptr;
    }

    linkPublishedBlock(published, info);

    u64 code = (u64)code_cache->getBlockCode(published);
    code_cache->flushCode(code, code + info.size);

    return published;
}

void Recompiler::insertSafepoint(Safepoint safepoint) {
    // This instruction must be 4 bytes, see invalidateBlock for reason
    OptimizationGuard guard(as, optimization_guard_counter);
    as.LD(x0, (i32)safepoint, Allocations::threadStatePointer());
}

void Recompiler::loadRoundingMode(bool sse) {
    CommonEmit::loadRoundingMode(as, compile_state.scratches, sse);
}

void Recompiler::loadSSERoundingMode() {
    if (!isFsrmSSE()) {
        loadRoundingMode(true);
        setFsrmSSE(true);
    }
}

SequenceResult Recompiler::compileSequence(bool mode32, u64 rip, u64* protect_end) {
    const ptrdiff_t start = as.GetCodeBuffer().GetCursorOffset();
    for (unsigned attempt = 0;; attempt++) {
        ASSERT(attempt < 3);
        const auto result = compileSequenceAttempt(mode32, rip, protect_end, attempt);
        if (result != SequenceResult::WidthsMisprediction) {
            return result;
        }
        as.RewindBuffer(start);
    }
}

SequenceResult Recompiler::compileSequenceAttempt(bool mode32, u64 rip, u64* protect_end, unsigned attempt) {
    const u64 start_rip = rip;
    const bool is_single_step = isSingleStepping();
    compile_state.link_sites.clear();
    compile_state.block_start_rip = start_rip;

    // When invalidating from other threads we need to do it in a single atomic instruction, thus block starts
    // need to be aligned to 4 bytes
    switch ((u64)as.GetCursorPointer() & 0x3) {
    case 0: {
        break;
    }
    case 2: {
        as.C_NOP();
        break;
    }
    }

    ASSERT(((u64)as.GetCursorPointer() & 0x2) == 0);
    compile_state.block_start = (u64)as.GetCursorPointer();

    compile_state.mode32 = mode32;
    compile_state.decoder_initialized = false; // TODO: don't invalidate if same mode32 as before
    bool is_self_validating =
        g_config.self_validating_blocks && protect_end && shouldSelfValidate(rip, std::max(*protect_end, rip + 1)) && !checkIfBreakpoint(rip);
    if (is_self_validating) {
        compile_state.block_self_validating = true;
        compile_state.self_validating_start = rip;
        compile_state.self_validating_bytes.clear();
        // Disable self-validation if scanAhead reaches illegal instruction as we don't know
        // how many bytes ahead to self-validate
        is_self_validating = scanAhead(rip);
        compile_state.block_self_validating = false;
    }

    if (g_config.always_flags || g_config.paranoid) {
        setFlagMode(FlagMode::AlwaysEmit);
    }

    compile_state.self_validating = is_self_validating;
    if (is_self_validating && g_config.print_invalidations) {
        WARN("Compiling self-validating block at %lx", rip);
    }
    const bool track_smc = protect_end && !is_self_validating;
    u64 end_page = 0;
    compile_state.track_smc = track_smc;
    compile_state.smc_trackers.clear();
    if (track_smc) {
        if (*protect_end <= rip) {
            *protect_end = rip + 1;
        }
        end_page = (*protect_end - 1) & ~0xFFF;
        compile_state.smc_trackers = g_mapper->get_smc_trackers(rip, *protect_end - rip);
    }

    if (!is_self_validating) {
        scanAhead(rip);
    }

    if (track_smc && ((compile_state.scan_end - 1) & ~0xFFFull) > end_page) {
        // RIP goes further than the protected pages, retry with the rest of the block protected
        *protect_end = compile_state.scan_end;
        return SequenceResult::Overran;
    }

    ASSERT((u64)as.GetCursorPointer() == getBlockStart());
    compile_state.translation_sizes.assign(compile_state.instructions.size(), TranslationSize{});
    compile_state.dirty_upper_gprs.clear();

    resetBlockState(rip);
    compile_state.widths_mispredicted = false;
    switch (attempt) {
    case 0: {
        compile_state.predicted_widths.clear();
        [[fallthrough]];
    }
    case 1: {
        if (compile_state.has_loop_heads && !g_config.paranoid) {
            compile_state.predicted_widths.resize(compile_state.instructions.size(), ZextFacts{0xFFFF, 0xFFFF, 0xFFFF});
        }
        break;
    }
    default: {
        compile_state.predicted_widths.clear();
        break;
    }
    }
    computeElidableZext32();

    bool ran_mmx_once = false;

    // Insert a safepoint at the start of the block, as it's easier than doing it at the end of the block
    // Also, this means that when a signal returns it will find a compiled block instead of needing to compile a new one
    // TODO: insert safepoints within the block every N instructions, needs to flushx87 too
    insertSafepoint();
    if (compile_state.instructions.front().is_join) {
        emitJoin(compile_state.instructions.front());
    }

    Label expected_bytes;
    if (is_self_validating) {
        emitSelfValidation(&expected_bytes);
    }

    for (auto& index = compile_state.instruction_index; index < compile_state.instructions.size(); index++) {
        BlockInstruction& block_instruction = compile_state.instructions[index];
        ZydisDecodedInstruction& instruction = block_instruction.instruction;
        ASSERT(instruction.length <= 15);
        // If we are on a dead path (e.g. after RET/JMP, and no previous or later branch jumps here)
        // then add the instruction to the translation sizes and move on
        compile_state.translation_sizes[index].x86_instruction_size = instruction.length;
        if (block_instruction.flow == Flow::Unreachable || compile_state.skip_next) {
            compile_state.skip_next = false;
            continue;
        }
        rip = block_instruction.rip;
        OperandArray& operands = block_instruction.operands;

        const bool implemented = Handlers::isImplemented(instruction.mnemonic);
        bool is_mmx = implemented && (is_mmx_operand(operands[0]) || is_mmx_operand(operands[1]));
        bool is_x87 = implemented && (instruction.meta.isa_ext == ZYDIS_ISA_EXT_X87 || instruction.mnemonic == ZYDIS_MNEMONIC_FISTTP);
        bool is_sse = is_sse_or_avx_operand(operands[0]) || is_sse_or_avx_operand(operands[1]) || is_sse_convert_to_integer(instruction.mnemonic);

        bool push_pop_reg = (instruction.mnemonic == ZYDIS_MNEMONIC_PUSH || instruction.mnemonic == ZYDIS_MNEMONIC_POP) &&
                            operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
        compile_state.instruction_on_stack =
            push_pop_reg || is_stack_operand(operands[0]) || is_stack_operand(operands[1]) || is_stack_operand(operands[2]);

        if (instruction.mnemonic == ZYDIS_MNEMONIC_EMMS) {
            ran_mmx_once = false; // if we run another mmx instruction, set tag to valid again
        }

        // Make sure we factor in the safepoint for the first instruction
        u64 start_pc = index == 0 ? getBlockStart() : (u64)as.GetCursorPointer();

        if (checkIfBreakpoint(rip)) {
            emitBreakpoint(rip, start_pc, instruction.length);
            ASSERT_MSG(index + 1 == compile_state.instructions.size(), "Block at %lx stopped before the end of its scanned instructions", start_rip);
            break;
        }

        resetScratch();
        ASSERT(!ran_mmx_once || compile_state.side_exits.empty());
        if (index != 0) {
            const bool previous_was_fallthrough = compile_state.instructions[index - 1].flow == Flow::Inline;
            bindSideExits(rip, previous_was_fallthrough);
        }

        if (block_instruction.is_join && index != 0) {
            emitJoin(block_instruction);
            // Move any C.NOP/ADDI or other instructions that came from emitJoin before the safepoint to the instruction size of the previous
            // instruction. This way the loop head instruction starts with a safepoint which can be easily found in patchLoopHeads
            const u64 join_pc = getBlockStart() + *block_instruction.join_offset;
            TranslationSize& previous = compile_state.translation_sizes[index - 1];
            const u64 previous_size = previous.riscv_instructions_size + (join_pc - start_pc);
            ASSERT(previous_size < 1 << 12);
            previous.riscv_instructions_size = previous_size;
            start_pc = join_pc;
        }

        if (g_config.optimization_pass) {
            Optimizer::zydis_instruction_pass(compile_state.zydis_bookkeeping, instruction, operands);
        }

        if (is_mmx) {
            if (!ran_mmx_once) {
                // Set FPU tag word to valid for the first MMX instruction in this block
                biscuit::GPR ones = scratch();
                as.LI(ones, -1);
                as.SB(ones, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
                popScratch();
            }
            ran_mmx_once = true;
            WARN_ONCE("This program makes use of MMX");
            if (compile_state.block_state.x87_state != x87State::MMX) {
                if (compile_state.block_state.x87_state == x87State::x87) {
                    flushX87();
                }
                switchToMMX();
            }

            if (is_mmx_operand(operands[0]) && operands[0].actions & ZYDIS_OPERAND_ACTION_WRITE) {
                int index = operands[0].reg.value - ZYDIS_REGISTER_MM0;
                compile_state.x87_cache.mmx[index].dirty = true;
            }
        }

        if (is_x87) {
            if (compile_state.block_state.x87_state == x87State::MMX) {
                WARN("x87 and MMX mixed in a block?");
                flushX87();
            }

            ZydisMnemonic mnemonic = instruction.mnemonic;
            bool is_save_restore = mnemonic == ZYDIS_MNEMONIC_FNSAVE || mnemonic == ZYDIS_MNEMONIC_FRSTOR || mnemonic == ZYDIS_MNEMONIC_FXSAVE ||
                                   mnemonic == ZYDIS_MNEMONIC_FXSAVE64 || mnemonic == ZYDIS_MNEMONIC_FXRSTOR || mnemonic == ZYDIS_MNEMONIC_FXRSTOR64;
            if (!is_save_restore && compile_state.block_state.x87_state != x87State::x87) {
                switchToX87();
            }

            bool dont_change = mnemonic == ZYDIS_MNEMONIC_FNCLEX || mnemonic == ZYDIS_MNEMONIC_FLDCW || mnemonic == ZYDIS_MNEMONIC_FNSTCW ||
                               mnemonic == ZYDIS_MNEMONIC_FNSTSW || mnemonic == ZYDIS_MNEMONIC_FNSTENV || mnemonic == ZYDIS_MNEMONIC_FLDENV ||
                               mnemonic == ZYDIS_MNEMONIC_FWAIT || mnemonic == ZYDIS_MNEMONIC_FNSAVE || mnemonic == ZYDIS_MNEMONIC_FRSTOR;
            if (!dont_change) {
                compile_state.deferred_fip = rip;
            }
        }

        if (is_x87 && isFsrmSSE() && g_config.reduced_precision) {
            // An x87 instruction, load the x87 rounding mode
            loadRoundingMode(false);
            setFsrmSSE(false);
        } else if (is_sse) {
            loadSSERoundingMode();
        }

        // Last instruction before block ends with a jumping instruction, flush x87
        if (!compile_state.block_big && !is_single_step && index == compile_state.instructions.size() - 1) {
            ASSERT(!is_mmx && !is_x87);
            resetScratch();
            flushX87();
            loadSSERoundingMode();
        }

        ASSERT(!block_instruction.is_join || compile_state.block_state.dirty_upper_gprs == block_instruction.loop_dirty_upper_gprs);
        if (compile_state.block_state.dirty_upper_gprs) {
            compile_state.dirty_upper_gprs.resize(compile_state.translation_sizes.size());
            compile_state.dirty_upper_gprs[index] = compile_state.block_state.dirty_upper_gprs;
        }

        // Clean any 32-bit or 64-bit GPRs this instruction writes to
        // We do it before the instruction compiles, thus if this instruction does elideZext32
        // the dirty bit will not be cleared which would happen if we did it after it compiled
        // We don't clear it from the dirty_upper_gprs array, because that's the signal state that
        // needs to keep it as dirty in case we fault in this instruction
        compile_state.block_state.dirty_upper_gprs &= ~block_instruction.full_gpr_writes;
        compileInstruction(instruction, operands, rip);

        const u64 size = (u64)as.GetCursorPointer() - start_pc;
        ASSERT(size < 1 << 12);
        compile_state.translation_sizes[index].riscv_instructions_size = size;
    }

    rip = compile_state.scan_end;
    if (compile_state.block_big) {
        if (!is_single_step) {
            VERBOSE("Block at %lx exceeded max instruction count", start_rip);
        }
        flushBlockState(rip);
        jumpAndLink(rip, compile_state.mode32);
    }

    if (!compile_state.side_exits.empty()) {
        if (!emitSideExitStubs()) {
            // Retry compilation. This should be rare
            return SequenceResult::SideExitOutOfRange;
        }
    }

    resetScratch();

    if (g_config.optimization_pass && (g_config.always_tso || g_config.volatile_metadata) && !g_is_single_thread && !Extensions::TSO) {
        Optimizer::native_pass((u8*)getBlockStart(), (u64)as.GetCursorPointer() - getBlockStart());
    }

    compile_state.block_state.x87_state = x87State::Unknown; // we don't know what ThreadState::x87_state is at runtime

    if (is_self_validating) {
        ASSERT(rip > start_rip && rip - start_rip <= compile_state.self_validating_bytes.size());
        compile_state.self_validating_bytes.resize(rip - start_rip);
        while ((u64)as.GetCursorPointer() & 0x3) {
            as.GetCodeBuffer().Emit(u8(0));
        }
        as.GetCodeBuffer().Emit<u32>(compile_state.self_validating_bytes.size());
        as.Bind(&expected_bytes);
        for (u8 byte : compile_state.self_validating_bytes) {
            as.GetCodeBuffer().Emit(byte);
        }
        while ((u64)as.GetCursorPointer() & 0x3) {
            as.GetCodeBuffer().Emit(u8(0));
        }
    }

    return compile_state.widths_mispredicted ? SequenceResult::WidthsMisprediction : SequenceResult::Compiled;
}

std::optional<std::pair<ZydisDecodedInstruction*, ZydisDecodedOperand*>> Recompiler::getNextInstruction() {
    if (compile_state.instruction_index + 1 < compile_state.instructions.size()) {
        BlockInstruction& next = compile_state.instructions[compile_state.instruction_index + 1];
        if (next.is_join) {
            // Don't fuse if next instruction is a join point...
            return std::nullopt;
        }
        return std::make_pair(&next.instruction, next.operands);
    } else {
        return std::nullopt;
    }
}

void Recompiler::skipNext() {
    compile_state.skip_next = true;
}

void Recompiler::flushX87() {
    biscuit::GPR top;
    biscuit::GPR tag_word = x0;
    biscuit::GPR temp = x0;
    bool top_got = false;
    bool x87_dirty = false;
    bool tag_dirty = false;
    biscuit::FPR temp_fpr = scratchFPR();
    if (g_config.reduced_precision) {
        for (int i = 0; i < 8; i++) {
            if (compile_state.x87_cache.x87[i].dirty) {
                if (!top_got) {
                    temp = scratch();
                    top = getTOP();
                    tag_word = scratch();
                    if (compile_state.x87_cache.x87[i].modify_tag) {
                        as.LBU(tag_word, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
                        tag_dirty = true;
                    }
                    top_got = true;
                }
                ASSERT(compile_state.x87_cache.x87[i].loaded);
                int index = i - compile_state.pushed_this_block;
                as.ADDI(temp, top, index);
                as.ANDI(temp, temp, 0b111);

                if (compile_state.x87_cache.x87[i].modify_tag) {
                    ASSERT(compile_state.pushed_this_block > 0);
                    ASSERT(tag_word != x0);
                    as.BSET(tag_word, tag_word, temp);
                }

                // Quick multiply by sizeof(Float80)
                as.SH2ADD(temp, temp, temp);
                as.SLLI(temp, temp, 1);
                static_assert(sizeof(ThreadState::ctx.st[0]) == sizeof(Float80) && sizeof(Float80) == 10);
                as.ADD(temp, temp, Allocations::threadStatePointer());
                biscuit::FPR value = compile_state.x87_cache.x87[i].reg;
                if (compile_state.x87_cache.x87[i].is32bit) {
                    as.FCVT_D_S(temp_fpr, value);
                    value = temp_fpr;
                }
                as.FSD(value, offsetof(ThreadState, ctx.st), temp);
                x87_dirty = true;
            }
        }

        if (compile_state.pushed_this_block > 0) {
            ASSERT(top_got);
            as.ADDI(top, top, -compile_state.pushed_this_block);
            as.ANDI(top, top, 0b111);
            as.SB(top, offsetof(ThreadState, ctx.fpu_top), Allocations::threadStatePointer());
        }
    }

    for (int i = 0; i < 8; i++) {
        if (compile_state.x87_cache.mmx[i].dirty) {
            ASSERT(!x87_dirty);
            ASSERT(compile_state.x87_cache.mmx[i].loaded);
            if (temp == x0) {
                temp = scratch();
            }
            setVectorState(SEW::E64, 1);
            biscuit::Vec vec = compile_state.x87_cache.mmx[i].reg;
            as.ADDI(temp, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.st) + i * sizeof(Float80));
            as.VSE64(vec, temp);
            as.LI(temp, -1);
            as.SH(temp, offsetof(ThreadState, ctx.st) + i * sizeof(Float80) + sizeof(u64), Allocations::threadStatePointer());
        }
    }

    if (top_got) {
        if (tag_dirty) {
            as.SB(tag_word, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
        }
        popScratch();
        popScratch();
    }

    if (temp != x0) {
        popScratch();
    }
    popScratchFPR();

    if (compile_state.deferred_fip != 0) {
        biscuit::GPR temp = scratch();
        addi(temp, Allocations::RIP(), compile_state.deferred_fip - getCurrentRipregValue());
        as.SD(temp, offsetof(ThreadState, ctx.fpu_ip), Allocations::threadStatePointer());
        popScratch();
    }

    resetX87();
}

void Recompiler::compileInstruction(ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, u64 rip) {
    compile_state.instruction = &instruction;
    compile_state.operands = operands;
    compile_state.rip = rip;
    resetScratch();

    ZydisMnemonic mnemonic = instruction.mnemonic;

    if (g_config.no_sse2 && (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE2)) {
        ERROR("SSE2 instruction %s at %016lx when FELIX86_NO_SSE2 is enabled", ZydisMnemonicGetString(mnemonic), rip);
    }

    if (g_config.no_sse3 && (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE3)) {
        ERROR("SSE3 instruction %s at %016lx when FELIX86_NO_SSE3 is enabled", ZydisMnemonicGetString(mnemonic), rip);
    }

    if (g_config.no_ssse3 && (instruction.meta.isa_set == ZYDIS_ISA_SET_SSSE3)) {
        ERROR("SSSE3 instruction %s at %016lx when FELIX86_NO_SSSE3 is enabled", ZydisMnemonicGetString(mnemonic), rip);
    }

    if (g_config.no_sse4_1 && (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE4)) {
        ERROR("SSE4.1 instruction %s at %016lx when FELIX86_NO_SSE4_1 is enabled", ZydisMnemonicGetString(mnemonic), rip);
    }

    if (g_config.no_sse4_2 && (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE4)) {
        ERROR("SSE4.2 instruction %s at %016lx when FELIX86_NO_SSE4_2 is enabled", ZydisMnemonicGetString(mnemonic), rip);
    }

    compile_state.lock_handled = false;
    switch (mnemonic) {
#define X(name)                                                                                                                                      \
    case ZYDIS_MNEMONIC_##name:                                                                                                                      \
        Handlers::ptr_##name(*this, as, compile_state);                                                                                              \
        break;
#define SIMD(name) X(name)
#define X87(name) X(name)
#include "felix86/v2/mnemonics.inc"
#undef X
#undef SIMD
#undef X87
    default: {
        ASSERT_MSG(false, "Bad mnemonic? Shouldn't get here");
        break;
    }
    }

    if ((instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) && !compile_state.lock_handled) {
        WARN("Didn't properly handle lock instruction: %s", disassemble_one(compile_state.mode32, rip).c_str());
    }
}

biscuit::GPR Recompiler::scratch() {
    return compile_state.scratches.scratch();
}

biscuit::Vec Recompiler::scratchVec() {
    return compile_state.scratches.scratchVec();
}

biscuit::Vec Recompiler::scratchVecM2() {
    return compile_state.scratches.scratchVecM2();
}

biscuit::FPR Recompiler::scratchFPR() {
    return compile_state.scratches.scratchFPR();
}

void Recompiler::popScratchVec() {
    compile_state.scratches.popScratchVec();
}

void Recompiler::popScratch() {
    biscuit::GPR freed = compile_state.scratches.popScratch();

    if (freed == compile_state.cached_lea) {
        compile_state.cached_lea = x0;
        compile_state.cached_lea_operand = nullptr;
    }
}

void Recompiler::popScratchFPR() {
    compile_state.scratches.popScratchFPR();
}

void Recompiler::resetTrackedState() {
    resetScratch();
    resetVectorState();
    compile_state.block_state.x87_state = x87State::Unknown; // we don't know what ThreadState::x87_state is at runtime
    compile_state.block_state.v0_has_mask = false;
    compile_state.block_state.zext = {};
    if (compile_state.mode32 && !g_config.paranoid) {
        // Zeroed on 32-bit mode entry
        compile_state.block_state.zext.set(X86_REF_RSP - X86_REF_RAX, 32);
    }
    compile_state.zydis_bookkeeping.reset();
}

void Recompiler::resetEntryState(u64 rip) {
    resetTrackedState();
    resetX87();
    compile_state.block_state.fsrm_sse = true; // dispatcher loads SSE rounding mode as a default
    compile_state.block_state.dirty_upper_gprs = 0;

    // may change in a syscall to check for safepoints, or after a set amount of instructions in the future
    setCurrentRipregValue(rip);
    compile_state.block_state.pushpop_offset = 0;
}

void Recompiler::resetBlockState(u64 rip) {
    resetEntryState(rip);
    compile_state.instruction_index = 0;
    compile_state.side_exits.clear();
}

void Recompiler::flushBlockState(u64 rip) {
    resetScratch();
    flushPushpop();
    flushX87();
    loadSSERoundingMode();
    biscuit::GPR ripreg = Allocations::RIP();
    u64 offset = rip - getCurrentRipregValue();
    setCurrentRipregValue(rip);
    addi(ripreg, ripreg, offset);
}

void Recompiler::resetScratch() {
    compile_state.scratches.resetScratch();
    compile_state.cached_lea = x0;
    compile_state.cached_lea_operand = nullptr;
}

x86_ref_e Recompiler::zydisToRef(ZydisRegister reg) {
    x86_ref_e ref;
    switch (reg) {
    case ZYDIS_REGISTER_AL:
    case ZYDIS_REGISTER_AH:
    case ZYDIS_REGISTER_AX:
    case ZYDIS_REGISTER_EAX:
    case ZYDIS_REGISTER_RAX: {
        ref = X86_REF_RAX;
        break;
    }
    case ZYDIS_REGISTER_CL:
    case ZYDIS_REGISTER_CH:
    case ZYDIS_REGISTER_CX:
    case ZYDIS_REGISTER_ECX:
    case ZYDIS_REGISTER_RCX: {
        ref = X86_REF_RCX;
        break;
    }
    case ZYDIS_REGISTER_DL:
    case ZYDIS_REGISTER_DH:
    case ZYDIS_REGISTER_DX:
    case ZYDIS_REGISTER_EDX:
    case ZYDIS_REGISTER_RDX: {
        ref = X86_REF_RDX;
        break;
    }
    case ZYDIS_REGISTER_BL:
    case ZYDIS_REGISTER_BH:
    case ZYDIS_REGISTER_BX:
    case ZYDIS_REGISTER_EBX:
    case ZYDIS_REGISTER_RBX: {
        ref = X86_REF_RBX;
        break;
    }
    case ZYDIS_REGISTER_SPL:
    case ZYDIS_REGISTER_SP:
    case ZYDIS_REGISTER_ESP:
    case ZYDIS_REGISTER_RSP: {
        ref = X86_REF_RSP;
        break;
    }
    case ZYDIS_REGISTER_BPL:
    case ZYDIS_REGISTER_BP:
    case ZYDIS_REGISTER_EBP:
    case ZYDIS_REGISTER_RBP: {
        ref = X86_REF_RBP;
        break;
    }
    case ZYDIS_REGISTER_SIL:
    case ZYDIS_REGISTER_SI:
    case ZYDIS_REGISTER_ESI:
    case ZYDIS_REGISTER_RSI: {
        ref = X86_REF_RSI;
        break;
    }
    case ZYDIS_REGISTER_DIL:
    case ZYDIS_REGISTER_DI:
    case ZYDIS_REGISTER_EDI:
    case ZYDIS_REGISTER_RDI: {
        ref = X86_REF_RDI;
        break;
    }
    case ZYDIS_REGISTER_R8B:
    case ZYDIS_REGISTER_R8W:
    case ZYDIS_REGISTER_R8D:
    case ZYDIS_REGISTER_R8: {
        ref = X86_REF_R8;
        break;
    }
    case ZYDIS_REGISTER_R9B:
    case ZYDIS_REGISTER_R9W:
    case ZYDIS_REGISTER_R9D:
    case ZYDIS_REGISTER_R9: {
        ref = X86_REF_R9;
        break;
    }
    case ZYDIS_REGISTER_R10B:
    case ZYDIS_REGISTER_R10W:
    case ZYDIS_REGISTER_R10D:
    case ZYDIS_REGISTER_R10: {
        ref = X86_REF_R10;
        break;
    }
    case ZYDIS_REGISTER_R11B:
    case ZYDIS_REGISTER_R11W:
    case ZYDIS_REGISTER_R11D:
    case ZYDIS_REGISTER_R11: {
        ref = X86_REF_R11;
        break;
    }
    case ZYDIS_REGISTER_R12B:
    case ZYDIS_REGISTER_R12W:
    case ZYDIS_REGISTER_R12D:
    case ZYDIS_REGISTER_R12: {
        ref = X86_REF_R12;
        break;
    }
    case ZYDIS_REGISTER_R13B:
    case ZYDIS_REGISTER_R13W:
    case ZYDIS_REGISTER_R13D:
    case ZYDIS_REGISTER_R13: {
        ref = X86_REF_R13;
        break;
    }
    case ZYDIS_REGISTER_R14B:
    case ZYDIS_REGISTER_R14W:
    case ZYDIS_REGISTER_R14D:
    case ZYDIS_REGISTER_R14: {
        ref = X86_REF_R14;
        break;
    }
    case ZYDIS_REGISTER_R15B:
    case ZYDIS_REGISTER_R15W:
    case ZYDIS_REGISTER_R15D:
    case ZYDIS_REGISTER_R15: {
        ref = X86_REF_R15;
        break;
    }
    case ZYDIS_REGISTER_XMM0 ... ZYDIS_REGISTER_XMM15: {
        ref = (x86_ref_e)(X86_REF_XMM0 + (reg - ZYDIS_REGISTER_XMM0));
        break;
    }
    case ZYDIS_REGISTER_YMM0 ... ZYDIS_REGISTER_YMM15: {
        ref = (x86_ref_e)(X86_REF_YMM0 + (reg - ZYDIS_REGISTER_YMM0));
        break;
    }
    case ZYDIS_REGISTER_MM0 ... ZYDIS_REGISTER_MM7: {
        ref = (x86_ref_e)(X86_REF_MM0 + (reg - ZYDIS_REGISTER_MM0));
        break;
    }
    case ZYDIS_REGISTER_RIP: {
        return X86_REF_RIP;
    }
    case ZYDIS_REGISTER_ST0 ... ZYDIS_REGISTER_ST7: {
        return (x86_ref_e)(X86_REF_ST0 + (reg - ZYDIS_REGISTER_ST0));
    }
    case ZYDIS_REGISTER_CS: {
        return X86_REF_CS;
    }
    case ZYDIS_REGISTER_DS: {
        return X86_REF_DS;
    }
    case ZYDIS_REGISTER_SS: {
        return X86_REF_SS;
    }
    case ZYDIS_REGISTER_ES: {
        return X86_REF_ES;
    }
    default: {
        ERROR("Unhandled register %s", ZydisRegisterGetString(reg));
        ref = X86_REF_RAX;
        break;
    }
    }

    return ref;
}

x86_size_e Recompiler::zydisToSize(ZydisRegister reg) {
    switch (reg) {
    case ZYDIS_REGISTER_AL:
    case ZYDIS_REGISTER_CL:
    case ZYDIS_REGISTER_DL:
    case ZYDIS_REGISTER_BL:
    case ZYDIS_REGISTER_SPL:
    case ZYDIS_REGISTER_BPL:
    case ZYDIS_REGISTER_SIL:
    case ZYDIS_REGISTER_DIL:
    case ZYDIS_REGISTER_R8B:
    case ZYDIS_REGISTER_R9B:
    case ZYDIS_REGISTER_R10B:
    case ZYDIS_REGISTER_R11B:
    case ZYDIS_REGISTER_R12B:
    case ZYDIS_REGISTER_R13B:
    case ZYDIS_REGISTER_R14B:
    case ZYDIS_REGISTER_R15B: {
        return X86_SIZE_BYTE;
    }
    case ZYDIS_REGISTER_AH:
    case ZYDIS_REGISTER_CH:
    case ZYDIS_REGISTER_DH:
    case ZYDIS_REGISTER_BH: {
        return X86_SIZE_BYTE_HIGH;
    }
    case ZYDIS_REGISTER_AX ... ZYDIS_REGISTER_R15W: {
        return X86_SIZE_WORD;
    }
    case ZYDIS_REGISTER_EAX ... ZYDIS_REGISTER_R15D: {
        return X86_SIZE_DWORD;
    }
    case ZYDIS_REGISTER_RAX ... ZYDIS_REGISTER_R15: {
        return X86_SIZE_QWORD;
    }
    case ZYDIS_REGISTER_XMM0 ... ZYDIS_REGISTER_XMM15: {
        return X86_SIZE_XMM;
    }
    case ZYDIS_REGISTER_MM0 ... ZYDIS_REGISTER_MM7: {
        return X86_SIZE_QWORD;
    }
    default: {
        UNREACHABLE();
        return X86_SIZE_BYTE;
    }
    }
}

biscuit::GPR Recompiler::getGPR(ZydisRegister reg) {
    x86_ref_e ref = zydisToRef(reg);
    x86_size_e size = zydisToSize(reg);
    return getGPR(ref, size);
}

biscuit::Vec Recompiler::getVec(ZydisRegister reg) {
    ASSERT((reg >= ZYDIS_REGISTER_XMM0 && reg <= ZYDIS_REGISTER_XMM15) || (reg >= ZYDIS_REGISTER_MM0 && reg <= ZYDIS_REGISTER_MM7) ||
           (reg >= ZYDIS_REGISTER_YMM0 && reg <= ZYDIS_REGISTER_YMM15));
    x86_ref_e ref = zydisToRef(reg);
    return getVec(ref);
}

ZydisMnemonic Recompiler::decode(u64 rip, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, bool ok_to_fail) {
    if (!compile_state.decoder_initialized) {
        ZydisMachineMode mode = compile_state.mode32 ? ZYDIS_MACHINE_MODE_LONG_COMPAT_32 : ZYDIS_MACHINE_MODE_LONG_64;
        ZydisStackWidth stack_width = compile_state.mode32 ? ZYDIS_STACK_WIDTH_32 : ZYDIS_STACK_WIDTH_64;

        ZydisDecoderInit(&decoder, mode, stack_width);
        ZydisDecoderEnableMode(&decoder, ZYDIS_DECODER_MODE_AMD_BRANCHES, ZYAN_TRUE);
        compile_state.decoder_initialized = true;
    }

    if (operands) {
        ZyanStatus status;
        if (compile_state.block_self_validating) {
            u64 length = std::min<u64>(ZYDIS_MAX_INSTRUCTION_LENGTH, 0x1000 - (rip & 0xFFF));
            status = ZydisDecoderDecodeFull(&decoder, selfValidatingBytes(rip, length), length, &instruction, operands);
            if (status == ZYDIS_STATUS_NO_MORE_DATA && length < ZYDIS_MAX_INSTRUCTION_LENGTH) {
                length = ZYDIS_MAX_INSTRUCTION_LENGTH;
                status = ZydisDecoderDecodeFull(&decoder, selfValidatingBytes(rip, length), length, &instruction, operands);
            }
        } else {
            status = ZydisDecoderDecodeFull(&decoder, (void*)rip, 15, &instruction, operands);
        }
        if (!ZYAN_SUCCESS(status)) {
            if (ok_to_fail) {
                WARN("Failed to decode instruction at 0x%016lx", rip);
                return ZYDIS_MNEMONIC_INVALID;
            }
            ERROR("Failed to decode instruction at 0x%016lx", rip);
        }
    } else {
        ASSERT(!compile_state.block_self_validating);
        ZydisDecoderContext context;
        ZyanStatus status = ZydisDecoderDecodeInstruction(&decoder, &context, (void*)rip, 15, &instruction);
        if (!ZYAN_SUCCESS(status)) {
            if (ok_to_fail) {
                WARN("Failed to decode instruction at 0x%016lx", rip);
                return ZYDIS_MNEMONIC_INVALID;
            }
            ERROR("Failed to decode instruction at 0x%016lx", rip);
        }
    }
    return instruction.mnemonic;
}

const u8* Recompiler::selfValidatingBytes(u64 rip, u64 length) {
    ASSERT(rip >= compile_state.self_validating_start);
    const u64 offset = rip - compile_state.self_validating_start;
    const u64 copied = compile_state.self_validating_bytes.size();
    if (offset + length > copied) {
        compile_state.self_validating_bytes.resize(offset + length);
        memcpy(compile_state.self_validating_bytes.data() + copied, (u8*)(compile_state.self_validating_start + copied), offset + length - copied);
    }
    return compile_state.self_validating_bytes.data() + offset;
}

x86_size_e Recompiler::getSize(const ZydisDecodedOperand* operand) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        return zydisToSize(operand->reg.value);
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        switch (operand->size) {
        case 8:
            return X86_SIZE_BYTE;
        case 16:
            return X86_SIZE_WORD;
        case 32:
            return X86_SIZE_DWORD;
        case 64:
            return X86_SIZE_QWORD;
        case 128:
            return X86_SIZE_XMM;
        default:
            UNREACHABLE();
            return X86_SIZE_BYTE;
        }
    }
    case ZYDIS_OPERAND_TYPE_IMMEDIATE: {
        switch (operand->imm.size) {
        case 8:
            return X86_SIZE_BYTE;
        case 16:
            return X86_SIZE_WORD;
        case 32:
            return X86_SIZE_DWORD;
        case 64:
            return X86_SIZE_QWORD;
        default:
            UNREACHABLE();
            return X86_SIZE_BYTE;
        }
    }
    default: {
        UNREACHABLE();
        return X86_SIZE_BYTE;
    }
    }
}

biscuit::GPR Recompiler::getGPR(const ZydisDecodedOperand* operand) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        biscuit::GPR reg = getGPR(operand->reg.value);
        return reg;
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::GPR dest = scratch();
        i64 offset;
        biscuit::GPR address = leaOffset(operand, offset);
        readMemory(dest, address, offset, zydisToSize(operand->size));
        return dest;
    }
    case ZYDIS_OPERAND_TYPE_IMMEDIATE: {
        u64 value = operand->imm.value.s;
        biscuit::GPR imm = scratch();
        as.LI(imm, value);
        return imm;
    }
    default: {
        UNREACHABLE();
        return x0;
    }
    }
}

biscuit::GPR Recompiler::getGPRSigned(x86_ref_e ref, x86_size_e size, bool dont_sext32) {
    biscuit::GPR gpr = Allocations::allocatedGPR(ref);

    switch (size) {
    case X86_SIZE_BYTE: {
        biscuit::GPR gpr8 = scratch();
        sext(gpr8, gpr, X86_SIZE_BYTE);
        return gpr8;
    }
    case X86_SIZE_BYTE_HIGH: {
        biscuit::GPR gpr8 = scratch();
        as.SRLI(gpr8, gpr, 8);
        sext(gpr8, gpr8, X86_SIZE_BYTE);
        return gpr8;
    }
    case X86_SIZE_WORD: {
        biscuit::GPR gpr16 = scratch();
        sext(gpr16, gpr, X86_SIZE_WORD);
        return gpr16;
    }
    case X86_SIZE_DWORD: {
        if (!dont_sext32) {
            biscuit::GPR gpr32 = scratch();
            sext(gpr32, gpr, X86_SIZE_DWORD);
            return gpr32;
        } else {
            return gpr;
        }
    }
    case X86_SIZE_QWORD: {
        return gpr;
    }
    default: {
        UNREACHABLE();
        return x0;
    }
    }
}

u8 Recompiler::knownZextWidth(x86_ref_e ref) {
    if (ref < X86_REF_RAX || ref > X86_REF_R15) {
        return 64;
    }

    return compile_state.block_state.zext.width(ref - X86_REF_RAX);
}

u8 Recompiler::knownZextWidth(const ZydisDecodedOperand& operand) {
    if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY) {
        return operand.size;
    }

    if (operand.type != ZYDIS_OPERAND_TYPE_REGISTER || !isGPRClass(operand.reg.value)) {
        return 64;
    }

    return knownZextWidth(zydisToRef(operand.reg.value));
}

bool Recompiler::isKnownZext(x86_ref_e ref, x86_size_e size) {
    return size != X86_SIZE_BYTE_HIGH && knownZextWidth(ref) <= getBitSize(size);
}

void Recompiler::markGPR(x86_ref_e ref, x86_size_e size, u8 known_width) {
    if (ref < X86_REF_RAX || ref > X86_REF_R15 || g_config.paranoid) {
        return;
    }

    int index = ref - X86_REF_RAX;
    ZextFacts& facts = compile_state.block_state.zext;
    switch (size) {
    case X86_SIZE_BYTE: {
        // This doesn't lower the width as a byte write in x86 preserves the upper bits
        break;
    }
    case X86_SIZE_BYTE_HIGH:
    case X86_SIZE_WORD: {
        // If width was marked at 8 we raise it to 16, otherwise leave as is
        facts.set(index, std::max<u8>(facts.width(index), 16));
        break;
    }
    case X86_SIZE_DWORD: {
        // Here a known_width that's less than 32 could lower this register's width
        // For example, on mov eax, 0xFF we know that eax holds a value that fits in 8 bits,
        // so then on getGPR of al, it won't use a ZEXT.B
        facts.set(index, std::min<u8>(known_width, 32));
        break;
    }
    case X86_SIZE_QWORD: {
        // Same as above
        facts.set(index, known_width);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

void Recompiler::markGPR(const ZydisDecodedOperand* operand, u8 known_width) {
    if (operand->type == ZYDIS_OPERAND_TYPE_REGISTER) {
        markGPR(zydisToRef(operand->reg.value), zydisToSize(operand->reg.value), known_width);
    }
}

// When an instruction could take two separate paths, such as in BSF, we join the old width with the new width
// For example, BSF will set the register to a small value that fits in 8 bits, or leave the register untouched
// So if the register was -1ull, we can't just mark it as 8-bit width, because if source was zero it would be untouched
// and the true width would be 64. So we join it with what the width was initially
void Recompiler::markGPRJoin(x86_ref_e ref, u8 old_width) {
    if (ref < X86_REF_RAX || ref > X86_REF_R15) {
        return;
    }

    ZextFacts& facts = compile_state.block_state.zext;
    facts.set(ref - X86_REF_RAX, std::max<u8>(facts.width(ref - X86_REF_RAX), old_width));
}

void Recompiler::computeElidableZext32() {
    if (g_config.paranoid) {
        return;
    }

    u16 upper_live = 0xFFFF;
    u16 elided = 0;
    for (size_t i = compile_state.instructions.size(); i-- > 0;) {
        BlockInstruction& block_instruction = compile_state.instructions[i];
        if (block_instruction.flow == Flow::Unreachable) {
            continue;
        }
        const ZydisDecodedInstruction& instruction = block_instruction.instruction;
        const OperandArray& operands = block_instruction.operands;
        if (!compile_state.predicted_widths.empty() && isBackwardJcc(block_instruction) && compile_state.findJoin(jumpTarget(block_instruction))) {
            for (int j = 0; j < instruction.operand_count; j++) {
                ASSERT(operands[j].type != ZYDIS_OPERAND_TYPE_REGISTER || !isGPRClass(operands[j].reg.value));
            }
            block_instruction.full_gpr_writes = 0;
            upper_live = 0;
            elided = 0;
            continue;
        }
        if (!readsOnlyLowHalfOf32BitOperands(instruction, operands)) {
            elided = 0;
            upper_live = 0xFFFF;
            continue;
        }

        bool lea32 = instruction.mnemonic == ZYDIS_MNEMONIC_LEA && instruction.operand_width == 32;
        u16 defs = 0;
        u16 defs32 = 0;
        u16 uses = 0;
        for (int j = 0; j < instruction.operand_count; j++) {
            const ZydisDecodedOperand& operand = operands[j];
            if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && !lea32) {
                for (ZydisRegister reg : {operand.mem.base, operand.mem.index}) {
                    if (isGPRClass(reg)) {
                        uses |= 1 << (zydisToRef(reg) - X86_REF_RAX);
                    }
                }
                continue;
            }

            if (operand.type != ZYDIS_OPERAND_TYPE_REGISTER) {
                continue;
            }

            ZydisRegisterClass reg_class = ZydisRegisterGetClass(operand.reg.value);
            if (reg_class != ZYDIS_REGCLASS_GPR32 && reg_class != ZYDIS_REGCLASS_GPR64) {
                continue;
            }

            u16 bit = 1 << (zydisToRef(operand.reg.value) - X86_REF_RAX);
            if (reg_class == ZYDIS_REGCLASS_GPR64 && (operand.actions & ZYDIS_OPERAND_ACTION_MASK_READ)) {
                uses |= bit;
            }

            if (isAlwaysWritten(instruction, operand, j)) {
                defs |= bit;
                if (reg_class == ZYDIS_REGCLASS_GPR32) {
                    defs32 |= bit;
                }
            }
        }

        block_instruction.elidable_zext32 = defs32 & ~upper_live;
        block_instruction.full_gpr_writes = defs;
        upper_live = (upper_live & ~defs) | uses;
        elided |= block_instruction.elidable_zext32;
        if (block_instruction.is_join && !compile_state.predicted_widths.empty()) {
            block_instruction.loop_dirty_upper_gprs = elided & ~upper_live & ~rsp_bit;
            elided = 0;
        }
    }
}

bool Recompiler::elideZext32(x86_ref_e ref) {
    const size_t index = compile_state.instruction_index + compile_state.skip_next;
    if (ref < X86_REF_RAX || ref > X86_REF_R15 || index >= compile_state.instructions.size()) {
        return false;
    }

    u16 bit = 1 << (ref - X86_REF_RAX);
    if (!(compile_state.instructions[index].elidable_zext32 & bit)) {
        return false;
    }

    compile_state.block_state.zext.set(ref - X86_REF_RAX, 64);
    compile_state.block_state.dirty_upper_gprs |= bit;
    return true;
}

biscuit::GPR Recompiler::getGPRSigned(const ZydisDecodedOperand* operand, bool dont_sext32) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        ZydisRegister reg = operand->reg.value;
        x86_ref_e ref = zydisToRef(reg);
        x86_size_e size = zydisToSize(reg);
        return getGPRSigned(ref, size, dont_sext32);
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::GPR dest = scratch();
        i64 offset;
        biscuit::GPR address = leaOffset(operand, offset);
        readMemorySigned(dest, address, offset, zydisToSize(operand->size));
        return dest;
    }
    case ZYDIS_OPERAND_TYPE_IMMEDIATE: {
        u64 value = operand->imm.value.s;
        biscuit::GPR imm = scratch();
        as.LI(imm, value);
        return imm;
    }
    default: {
        UNREACHABLE();
    }
    }
}

biscuit::Vec Recompiler::getVec(const ZydisDecodedOperand* operand) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        biscuit::Vec reg = getVec(operand->reg.value);
        return reg;
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::Vec vec = scratchVec();
        biscuit::GPR address = lea(operand, false);

        readMemory(vec, address, operand->size);

        if (ScratchAllocator::isScratch(address)) {
            popScratch(); // pop lea scratch
        }

        return vec;
    }
    default: {
        UNREACHABLE();
        return v0;
    }
    }
}

void Recompiler::addBreakpoint(int index, u64 address) {
    ASSERT(index >= 0 && index <= 3);
    breakpoints[index] = {true, address};
}

void Recompiler::clearBreakpoints() {
    for (auto& bp : breakpoints) {
        bp.first = false;
        bp.second = 0;
    }
}

int Recompiler::getBreakpointIndex(u64 rip) {
    for (size_t i = 0; i < breakpoints.size(); i++) {
        if (rip == breakpoints[i].second) {
            return i;
        }
    }
    return -1;
}

bool Recompiler::checkIfBreakpoint(u64 rip) {
    return getBreakpointIndex(rip) != -1;
}

void Recompiler::flushDirtyUpperGprs(u16 mask) {
    for (int ref = X86_REF_RAX; ref <= X86_REF_R15; ref++) {
        u16 bit = 1 << (ref - X86_REF_RAX);
        if (compile_state.block_state.dirty_upper_gprs & mask & bit) {
            biscuit::GPR reg = Allocations::allocatedGPR((x86_ref_e)ref);
            as.ZEXTW(reg, reg);
            compile_state.block_state.dirty_upper_gprs &= ~bit;
            compile_state.block_state.zext.set(ref - X86_REF_RAX, 32);
        }
    }
}

void Recompiler::emitBreakpoint(u64 rip, u64 start_pc, u8 instruction_length) {
    int i = getBreakpointIndex(rip);
    ASSERT(i != -1);

    flushDirtyUpperGprs();

    writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    as.LI(a1, rip);
    as.LI(a2, i);
    callPointer(offsetof(ThreadState, felix86_raise_hardware_breakpoint));
    restoreState();
    backToDispatcher(compile_state.mode32, false, true);

    u64 size = (u64)as.GetCursorPointer() - start_pc;
    ASSERT(size < 1 << 12);
    compile_state.translation_sizes[compile_state.instruction_index].x86_instruction_size = instruction_length;
    compile_state.translation_sizes[compile_state.instruction_index].riscv_instructions_size = size;
}

biscuit::FPR Recompiler::getElementFPR(ZydisDecodedOperand* operand, x86_size_e size, int element) {
    biscuit::GPR address;
    int offset;
    if (operand->type == ZYDIS_OPERAND_TYPE_REGISTER) {
        ASSERT(operand->reg.value >= ZYDIS_REGISTER_XMM0 && operand->reg.value <= ZYDIS_REGISTER_XMM15);
        x86_ref_e ref = zydisToRef(operand->reg.value);
        offset = offsetof(ThreadState, ctx.xmm) + (ref - X86_REF_XMM0) * sizeof(XmmReg) + (getBitSize(size) / 8) * element;
        address = Allocations::threadStatePointer();
    } else if (operand->type == ZYDIS_OPERAND_TYPE_MEMORY) {
        address = lea(operand, false);
        offset = (getBitSize(size) / 8) * element;
    } else {
        UNREACHABLE();
    }

    biscuit::FPR temp = scratchFPR();
    switch (size) {
    case X86_SIZE_DWORD: {
        as.FLW(temp, offset, address);
        break;
    }
    case X86_SIZE_QWORD: {
        as.FLD(temp, offset, address);
        break;
    }
    default: {
        UNREACHABLE();
    }
    }
    return temp;
}

u64 Recompiler::getImmediate(ZydisDecodedOperand* operand) {
    ASSERT(operand->type == ZYDIS_OPERAND_TYPE_IMMEDIATE);
    return operand->imm.value.u;
}

biscuit::GPR Recompiler::flag(x86_ref_e ref) {
    if (ref == X86_REF_PF) {
        biscuit::GPR reg = scratch();
        as.LBU(reg, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
        return reg;
    } else if (ref == X86_REF_AF) {
        biscuit::GPR reg = scratch();
        as.LBU(reg, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
        return reg;
    }

    biscuit::GPR reg = Allocations::allocatedGPR(ref);
    return reg;
}

biscuit::GPR Recompiler::getGPR(const ZydisDecodedOperand* operand, x86_size_e size) {
    ASSERT(operand->type == ZYDIS_OPERAND_TYPE_REGISTER);
    return getGPR(zydisToRef(operand->reg.value), size);
}

biscuit::GPR Recompiler::getGPR(x86_ref_e ref, x86_size_e size) {
    biscuit::GPR gpr = Allocations::allocatedGPR(ref);

    switch (size) {
    case X86_SIZE_BYTE: {
        biscuit::GPR gpr8 = scratch();
        zext(gpr8, gpr, X86_SIZE_BYTE);
        return gpr8;
    }
    case X86_SIZE_BYTE_HIGH: {
        biscuit::GPR gpr8 = scratch();
        as.SRLI(gpr8, gpr, 8);
        zext(gpr8, gpr8, X86_SIZE_BYTE);
        return gpr8;
    }
    case X86_SIZE_WORD: {
        biscuit::GPR gpr16 = scratch();
        zext(gpr16, gpr, X86_SIZE_WORD);
        return gpr16;
    }
    case X86_SIZE_DWORD: {
        if (!isKnownZext(ref, size)) {
            // Need to zext and store in scratch
            biscuit::GPR gpr32 = scratch();
            zext(gpr32, gpr, X86_SIZE_DWORD);
            return gpr32;
        } else {
            // Already loaded as 32-bit zero-extended register
            return gpr;
        }
    }
    case X86_SIZE_QWORD: {
        return gpr;
    }
    default: {
        UNREACHABLE();
        return x0;
    }
    }
}

bool Recompiler::isGPR(ZydisRegister reg) {
    return zydisToRef(reg) >= X86_REF_RAX && zydisToRef(reg) <= X86_REF_R15;
}

void Recompiler::vsplat(biscuit::Vec vec, u64 imm) {
    if (imm <= 0xF) {
        as.VMV(vec, imm);
    } else {
        biscuit::GPR temp = scratch();
        as.LI(temp, imm);
        as.VMV(vec, temp);
    }
}

void Recompiler::vloadTopBitsMask() {
    if (!compile_state.block_state.v0_has_mask) {
        as.VMV(v0, -4); // 0b1100
        compile_state.block_state.v0_has_mask = true;
    }
}

void Recompiler::vzeroTopBits(biscuit::Vec dst, biscuit::Vec src) {
    setVectorState(SEW::E64, 4);
    vloadTopBitsMask();
    as.VMERGE(dst, src, 0);
}

biscuit::Vec Recompiler::getVec(x86_ref_e ref) {
    biscuit::Vec vec = allocatedVec(ref);
    return vec;
}

void Recompiler::setGPR(x86_ref_e ref, x86_size_e size, biscuit::GPR reg, u8 known_width) {
    switch (size) {
    case X86_SIZE_BYTE: {
        markGPR(ref, size, known_width);
        if (isKnownZext(ref, size)) {
            // If ref is 8-bit sized, there's no upper bits to preserve. So we can just and/mv it
            // instead of ORing it to place
            biscuit::GPR dest = Allocations::allocatedGPR(ref);
            if (known_width > 8) {
                as.ANDI(dest, reg, 0xFF);
            } else if (dest != reg) {
                as.MV(dest, reg);
            }
            break;
        }
        ASSERT(reg != Allocations::allocatedGPR(ref));
        biscuit::GPR dest = getGPR(ref, X86_SIZE_QWORD);
        biscuit::GPR gpr8 = reg;
        if (known_width > 8) {
            gpr8 = scratch();
            as.ANDI(gpr8, reg, 0xff);
        }
        as.ANDI(dest, dest, ~0xff);
        if (gpr8 != x0) {
            as.OR(dest, dest, gpr8);
        }
        if (known_width > 8) {
            popScratch();
        }
        break;
    }
    case X86_SIZE_BYTE_HIGH: {
        markGPR(ref, size, known_width);
        ASSERT(reg != Allocations::allocatedGPR(ref));
        biscuit::GPR dest = getGPR(ref, X86_SIZE_QWORD);
        biscuit::GPR gpr8 = reg;
        if (known_width > 8) {
            gpr8 = scratch();
            as.ANDI(gpr8, reg, 0xFF);
        }
        as.RORI(dest, dest, 8);
        as.ANDI(dest, dest, ~0xFF);
        if (gpr8 != x0) {
            as.OR(dest, dest, gpr8);
        }
        as.RORI(dest, dest, 56);
        if (known_width > 8) {
            popScratch();
        }
        break;
    }
    case X86_SIZE_WORD: {
        markGPR(ref, size, known_width);
        if (isKnownZext(ref, size)) {
            // Same as X86_SIZE_BYTE
            biscuit::GPR dest = Allocations::allocatedGPR(ref);
            if (known_width > 16) {
                as.ZEXTH(dest, reg);
            } else if (dest != reg) {
                as.MV(dest, reg);
            }
            break;
        }
        ASSERT(reg != Allocations::allocatedGPR(ref));
        biscuit::GPR dest = getGPR(ref, X86_SIZE_QWORD);
        biscuit::GPR gpr16 = reg;
        if (known_width > 16) {
            gpr16 = scratch();
            as.ZEXTH(gpr16, reg);
        }
        insertLow16(dest, gpr16);
        if (known_width > 16) {
            popScratch();
        }
        break;
    }
    case X86_SIZE_DWORD: {
        biscuit::GPR dest = Allocations::allocatedGPR(ref); // don't need to load as the entire register is overwritten
        markGPR(ref, size, known_width);
        if (known_width > 32 && !elideZext32(ref)) {
            as.ZEXTW(dest, reg);
        } else if (dest != reg) {
            as.MV(dest, reg);
        }
        break;
    }
    case X86_SIZE_QWORD: {
        biscuit::GPR dest = Allocations::allocatedGPR(ref); // don't need to load as the entire register is overwritten
        markGPR(ref, size, known_width);
        if (dest != reg)
            as.MV(dest, reg);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

void Recompiler::setVec(x86_ref_e ref, biscuit::Vec vec) {
    biscuit::Vec dest = allocatedVec(ref);

    if (isMM(ref)) {
        compile_state.x87_cache.mmx[ref - X86_REF_MM0].loaded = true;
    }

    if (dest != vec) {
        if (Extensions::VLEN == 128) {
            ASSERT_MSG(isXMM(ref) || isMM(ref), "setVec dealing with YMM registers but your VLEN is 128");
            as.VMV1R(dest, vec);
        } else if (Extensions::VLEN >= 256) {
            if (isMM(ref)) {
                as.VMV1R(dest, vec);
            } else if (isXMM(ref)) {
                bool avx_instruction = compile_state.instruction->encoding == ZYDIS_INSTRUCTION_ENCODING_VEX;
                if (avx_instruction) {
                    vzeroTopBits(dest, vec);
                } else {
                    if (!isCurrentLength128()) {
                        setVectorState(SEW::E64, 2);
                    }

                    // Retain top bits
                    as.VMV(dest, vec);
                }
            } else if (isYMM(ref)) {
                as.VMV1R(dest, vec);
            } else {
                UNREACHABLE();
            }
        } else {
            UNREACHABLE();
        }
    }
}

void Recompiler::setGPR(const ZydisDecodedOperand* operand, biscuit::GPR reg, u8 known_width) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        x86_ref_e ref = zydisToRef(operand->reg.value);
        x86_size_e size = zydisToSize(operand->reg.value);
        setGPR(ref, size, reg, known_width);
        break;
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        i64 offset;
        biscuit::GPR address = leaOffset(operand, offset);
        writeMemory(reg, address, offset, zydisToSize(operand->size));
        break;
    }
    default: {
        UNREACHABLE();
    }
    }
}

void Recompiler::setVec(const ZydisDecodedOperand* operand, biscuit::Vec vec) {
    switch (operand->type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        x86_ref_e ref = zydisToRef(operand->reg.value);
        setVec(ref, vec);
        break;
    }
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::GPR address = lea(operand, false);

        switch (operand->size) {
        case 128:
        case 256: {
            if (!canUseVectorState(operand->size)) {
                setVectorState(SEW::E8, operand->size / 8);
            }
            switch (compile_state.block_state.sew) {
            case SEW::E8: {
                as.VSE8(vec, address);
                break;
            }
            case SEW::E16: {
                as.VSE16(vec, address);
                break;
            }
            case SEW::E32: {
                as.VSE32(vec, address);
                break;
            }
            case SEW::E64: {
                as.VSE64(vec, address);
                break;
            }
            default: {
                UNREACHABLE();
            }
            }
            break;
        }
        case 64: {
            if (Extensions::Zicclsm && compile_state.block_state.grouping == LMUL::M1 &&
                compile_state.block_state.vlen * (8u << (u32)compile_state.block_state.sew) >= 64) {
                if (compile_state.block_state.vlen == 1) {
                    as.VSE64(vec, address);
                } else if (compile_state.block_state.vlen == 2) {
                    as.VSE32(vec, address);
                } else if (compile_state.block_state.vlen == 4) {
                    as.VSE16(vec, address);
                } else if (compile_state.block_state.vlen == 8) {
                    as.VSE8(vec, address);
                } else {
                    setVectorState(SEW::E8, 64 / 8);
                    as.VSE8(vec, address);
                }
            } else {
                setVectorState(SEW::E8, 64 / 8);
                as.VSE8(vec, address);
            }
            break;
        }
        case 32: {
            if (Extensions::Zicclsm && compile_state.block_state.grouping == LMUL::M1 &&
                compile_state.block_state.vlen * (8u << (u32)compile_state.block_state.sew) >= 32) {
                if (compile_state.block_state.vlen == 1) {
                    as.VSE32(vec, address);
                } else if (compile_state.block_state.vlen == 2) {
                    as.VSE16(vec, address);
                } else if (compile_state.block_state.vlen == 4) {
                    as.VSE8(vec, address);
                } else {
                    setVectorState(SEW::E8, 32 / 8);
                    as.VSE8(vec, address);
                }
            } else {
                setVectorState(SEW::E8, 32 / 8);
                as.VSE8(vec, address);
            }
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        break;
    }
    default: {
        UNREACHABLE();
    }
    }
}

bool Recompiler::setVectorState(SEW sew, int vlen, LMUL grouping) {
    if (compile_state.block_state.sew == sew && compile_state.block_state.vlen == vlen && compile_state.block_state.grouping == grouping &&
        !g_config.paranoid) {
        return false;
    }

    compile_state.block_state.sew = sew;
    compile_state.block_state.vlen = vlen;
    compile_state.block_state.grouping = grouping;

    // TODO: One day when we have chips that perform better with VTA::Yes, enable it
    // TODO: If we don't enable AVX, or if vectors only go up to 128, enable tail/mask agnostic for most cases
    // WARN: If changed, change the isCurrentLength128 & similar functions to make sure VTA/VMA are No
    if (vlen <= 31) {
        as.VSETIVLI(x0, vlen, sew, grouping, VTA::No, VMA::No);
    } else {
        bool fractional = (u32)grouping & 0b100;
        biscuit::GPR vl = scratch();
        if (!fractional && vlen == (Extensions::VLEN >> (3 + (int)sew)) << (int)grouping) {
            as.VSETVLI(vl, x0, sew, grouping);
        } else {
            as.LI(vl, vlen);
            as.VSETVLI(x0, vl, sew, grouping);
        }
        popScratch();
    }
    return true;
}

void Recompiler::shadd(biscuit::GPR dst, biscuit::GPR base, biscuit::GPR index, u8 scale) {
    switch (scale) {
    case 1:
        as.ADD(dst, base, index);
        break;
    case 2:
        as.SH1ADD(dst, index, base);
        break;
    case 4:
        as.SH2ADD(dst, index, base);
        break;
    case 8:
        as.SH3ADD(dst, index, base);
        break;
    default:
        UNREACHABLE();
        break;
    }
}

biscuit::GPR Recompiler::leaOffset(const ZydisDecodedOperand* operand, i64& offset) {
    return lea(operand, false, x0, &offset);
}

biscuit::GPR Recompiler::lea(const ZydisDecodedOperand* operand, bool use_temp, biscuit::GPR forced_dst, i64* offset) {
    if (offset) {
        *offset = 0;
    }

    if (compile_state.cached_lea_operand == operand && (offset || compile_state.cached_lea_offset == 0)) {
        ASSERT(compile_state.cached_lea_operand->mem.base == operand->mem.base);
        ASSERT(compile_state.cached_lea_operand->mem.index == operand->mem.index);
        ASSERT(compile_state.cached_lea_operand->mem.scale == operand->mem.scale);
        ASSERT(compile_state.cached_lea_operand->mem.disp.value == operand->mem.disp.value);
        ASSERT(compile_state.cached_lea_operand->mem.segment == operand->mem.segment);
        if (offset) {
            *offset = compile_state.cached_lea_offset;
        }
        return compile_state.cached_lea;
    }

    ASSERT(operand->type == ZYDIS_OPERAND_TYPE_MEMORY);

    bool has_base = operand->mem.base != ZYDIS_REGISTER_NONE;
    bool has_index = operand->mem.index != ZYDIS_REGISTER_NONE;
    bool has_segment = compile_state.instruction->attributes & ZYDIS_ATTRIB_HAS_SEGMENT;
    ASSERT(!has_segment || compile_state.mode32 || operand->mem.segment == ZYDIS_REGISTER_FS || operand->mem.segment == ZYDIS_REGISTER_GS);
    i64 disp = operand->mem.disp.value;
    bool addressing32 = compile_state.mode32 || (compile_state.instruction->attributes & ZYDIS_ATTRIB_HAS_ADDRESSSIZE);
    bool rip_relative = operand->mem.base == ZYDIS_REGISTER_RIP || operand->mem.base == ZYDIS_REGISTER_EIP;
    bool can_fold = offset && disp != 0 && !has_segment && !g_config.paranoid && (g_config.no_address_overflow || !addressing32);
    bool fold_disp = can_fold && IsValidSigned12BitImm(disp);
    if (fold_disp) {
        *offset = disp;
        disp = 0;
    } else if (can_fold && !rip_relative) {
        i64 low = (i64)((u64)disp << 52) >> 52;
        i64 high = disp - low;
        if (low != 0 && high >= INT32_MIN && high <= INT32_MAX) {
            fold_disp = true;
            *offset = low;
            disp = high;
        }
    }
    bool has_disp = disp != 0;
    if (!use_temp && forced_dst == x0 && !has_segment && !has_disp && !rip_relative) {
        if (has_base && !has_index) {
            return getGPR(operand->mem.base);
        }

        if (!has_base && has_index && operand->mem.scale == 1) {
            return getGPR(operand->mem.index);
        }
    }

    biscuit::GPR address = forced_dst == x0 ? scratch() : forced_dst;
    compile_state.cached_lea = address;
    compile_state.cached_lea_operand = operand;
    compile_state.cached_lea_offset = fold_disp ? *offset : 0;

    biscuit::GPR base, index;

    if (rip_relative) {
        ASSERT(!compile_state.mode32);
        u64 offset_from_start = (compile_state.rip - getCurrentRipregValue()) + compile_state.instruction->length + (u64)disp;
        biscuit::GPR ripreg = getGPR(X86_REF_RIP, X86_SIZE_QWORD);
        addi(address, ripreg, offset_from_start);
    } else if (!has_base && !has_index) {
        if (has_disp) {
            as.LI(address, disp);
        } else if (has_segment) {
            // Cover the case of just a segment register
            as.LD(address, segmentBaseOffset(operand->mem.segment), Allocations::threadStatePointer());
            return address;
        } else {
            // We only get here if there's no base or index or segment and immediate == 0
            WARN("Compiling null memory access");
            return x0;
        }
    } else if (has_disp && !IsValidSigned12BitImm(disp)) {
        // Load the displacement first
        as.LI(address, disp);
        if (has_base) {
            base = Allocations::allocatedGPR(zydisToRef(operand->mem.base));
            as.ADD(address, address, base);
        }
        if (has_index) {
            index = Allocations::allocatedGPR(zydisToRef(operand->mem.index));
            shadd(address, address, index, operand->mem.scale);
        }
    } else {
        biscuit::GPR sum = address;
        if (has_index) {
            index = Allocations::allocatedGPR(zydisToRef(operand->mem.index));
            u8 scale = operand->mem.scale;
            if (has_base) {
                base = Allocations::allocatedGPR(zydisToRef(operand->mem.base));
                shadd(address, base, index, scale);
            } else if (scale == 1) {
                sum = index;
            } else {
                ASSERT(scale == 2 || scale == 4 || scale == 8);
                as.SLLI(address, index, std::countr_zero(scale));
            }
        } else {
            sum = Allocations::allocatedGPR(zydisToRef(operand->mem.base));
        }

        if (has_disp) {
            as.ADDI(address, sum, disp);
        } else if (sum != address) {
            as.MV(address, sum);
        }
    }

    // Address override prefix, this needs to happen before adding the segment override
    if (compile_state.instruction->attributes & ZYDIS_ATTRIB_HAS_ADDRESSSIZE) {
        if (compile_state.instruction->address_width == 16) {
            WARN("16-bit addressing");
        }
        zext(address, address, zydisToSize(compile_state.instruction->address_width));
    }

    if (has_segment) {
        // Whether or not there's a displacement, at this point it's guaranteed that there's something in `address`
        biscuit::GPR seg = scratch();
        as.LD(seg, segmentBaseOffset(operand->mem.segment), Allocations::threadStatePointer());
        as.ADD(address, address, seg);
        popScratch();
    }

    if (compile_state.mode32) {
        // The additions may have overflown the address
        as.ZEXTW(address, address);
    }

    return address;
}

void Recompiler::writebackState() {
    const ScratchAllocator saved_scratches = compile_state.scratches;
    v0Modified();
    resetVectorState();

    flushPushpop();
    flushX87();

    CommonEmit::writebackGuestState(as, compile_state.scratches);

    resetVectorState();
    compile_state.cached_lea_operand = nullptr;
    compile_state.scratches = saved_scratches;
}

void Recompiler::restoreState() {
    const ScratchAllocator saved_scratches = compile_state.scratches;
    resetVectorState();
    compile_state.block_state.zext = {};
    if (compile_state.mode32 && !g_config.paranoid && !(compile_state.block_state.dirty_upper_gprs & rsp_bit)) {
        compile_state.block_state.zext.set(X86_REF_RSP - X86_REF_RAX, 32);
    }

    CommonEmit::restoreGuestState(as, compile_state.scratches, compile_state.block_state.fsrm_sse);

    resetVectorState();
    compile_state.cached_lea_operand = nullptr;
    v0Modified();
    compile_state.scratches = saved_scratches;
}

void Recompiler::addPendingLink(u8* link_location, TaggedAddress target, bool return_hint) {
    code_cache->addPendingLink(target, encodePendingLink(link_location, return_hint));
}

u64 Recompiler::encodePendingLink(u8* link_location, bool return_hint) {
    // The top 7 bits are used as flags.
    u64 link = (u64)link_location & (((u64)1 << 57) - 1);
    if (return_hint)
        link |= (u64)PendingLinkFlags::HasReturnHint;
    return link;
}

int Recompiler::dispatcherHandlerOffset(bool mode32, bool skip_lookup) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
    if (skip_lookup) {
        return offsetof(felix86_frame, compile_next_skip_address_cache_ptr);
    }
    return mode32 ? offsetof(felix86_frame, compile_next_32_handler_ptr) : offsetof(felix86_frame, compile_next_handler_ptr);
#pragma GCC diagnostic pop
}

void Recompiler::backToDispatcher(bool mode32, bool return_hint, bool skip_lookup) {
    OptimizationGuard guard(as, optimization_guard_counter);
    const bool is_single_step = compile_state.single_step_mode != SingleStepMode::None;
    if (is_single_step) {
        as.SD(x0, 0, x0);
        as.SLTIU(x0, x0, FELIX86_HINT_TF);
        // Unreachable
    } else {
        emitDispatcherExit(as, mode32, return_hint, skip_lookup);
    }
}

void Recompiler::emitDispatcherExit(Assembler& as, bool mode32, bool return_hint, bool skip_lookup) {
    ASSERT(ScratchAllocator::isScratch(t6));
    as.LD(t6, dispatcherHandlerOffset(mode32, skip_lookup), sp);
    if (return_hint)
        as.JALR(x1, 0, t6);
    else
        as.JALR(t5, 0, t6); // t5 is used to mark a link location, see invalidateAt
}

void Recompiler::writeDispatcherExit(u8* location, bool mode32, bool return_hint, bool skip_lookup) {
    Assembler patcher(location, 2 * sizeof(u32));
    emitDispatcherExit(patcher, mode32, return_hint, skip_lookup);
}

void Recompiler::enterDispatcher(ThreadState* state) {
    code_cache->getPointers().enter_dispatcher(state);
}

void Recompiler::exitDispatcher(felix86_frame* frame) {
    code_cache->getPointers().exit_dispatcher(frame);
    __builtin_unreachable();
}

u32 Recompiler::scanLandingBlock(ThreadState* state, u64 initial_rip, u64 rip_ahead, int depth, int& instrs_left) {
    bool jump_to_self = rip_ahead == initial_rip;
    ZydisDecodedInstruction instruction_ahead;
    ZydisDecodedOperand operands_ahead_storage[10];
    ZydisDecodedOperand* operands_ahead = operands_ahead_storage;
    u32 changed_this_block = 0;
    u32 used_this_block = 0;
    u32 flags_we_care_about = ALL_CPUFLAGS;
    // 64 is heuristically picked, some games have a big slide of SSE instructions that follow a cmp/jcc
    // and usually this big of a number is good enough
    // If we go too high we risk messing our performance
    // TODO: some benchmarking may be in order
    for (size_t i = 0; i < scan_ahead_count; i++) {
        if (instrs_left <= 0) {
            break;
        }
        instrs_left--;

        ZydisMnemonic mnemonic;
        state->scan_ahead_address = rip_ahead;
        if (jump_to_self) {
            // Jump to self, we already decoded the instructions
            ASSERT(i < compile_state.instructions.size());
            instruction_ahead = compile_state.instructions[i].instruction;
            operands_ahead = compile_state.instructions[i].operands;
            mnemonic = instruction_ahead.mnemonic;
        } else {
            mnemonic = decode(rip_ahead, instruction_ahead, nullptr, true);
            if (mnemonic == ZYDIS_MNEMONIC_INVALID) {
                // If this path is hit the instructions will be invalid
                // One may assume this means that we can assume flags won't be used in this path
                // But in reality it could be the case this path gets self-modified to use the flags
                // Since this scenario that one path contains invalid instructions is very rare, we just emit
                // all the flags to be safe
                return 0u;
            }
        }
        if (rip_ahead + instruction_ahead.length > compile_state.lowest_rip_write) {
            break;
        }
        const BlockEnd end = get_block_end(instruction_ahead, compile_state.mode32);
        bool is_jump = end.jump;
        bool is_ret = end.ret;
        bool is_call = end.call;
        bool is_illegal = end.illegal || mnemonic == ZYDIS_MNEMONIC_INVLPG;
        bool is_int3 = end.int3;

        u32 changed = instruction_ahead.cpu_flags->modified | instruction_ahead.cpu_flags->set_0 | instruction_ahead.cpu_flags->set_1 |
                      instruction_ahead.cpu_flags->undefined;
        u32 used = instruction_ahead.cpu_flags->tested;
        if (flag_passthrough(instruction_ahead)) {
            // Act as if this instruction didn't change any flags, since it may not if shift == 0
            changed = 0;
        }

        u32 used_not_previously_changed = used & ~changed_this_block;
        used_this_block |= used_not_previously_changed;
        changed_this_block |= changed;

        u32 changed_and_not_used = changed_this_block & ~used_this_block;
        if (changed_and_not_used == flags_we_care_about) {
            // All flags changed already, break early
            break;
        }

        if (is_call || is_ret) {
            if (g_config.unsafe_flags && !g_config.paranoid) {
                // Pretend call and ret overwrites all flags
                changed_this_block = ALL_CPUFLAGS;
            }

            break;
        }

        if (is_jump || is_illegal || is_int3) {
            // Check if we can follow the jump trivially
            if (mnemonic == ZYDIS_MNEMONIC_JMP && !jump_to_self) {
                operands_ahead = operands_ahead_storage;
                decode(rip_ahead, instruction_ahead, operands_ahead);
            }

            if (mnemonic == ZYDIS_MNEMONIC_JMP && operands_ahead[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                u64 displacement = sextImmediate(getImmediate(&operands_ahead[0]), operands_ahead[0].imm.size);
                rip_ahead += instruction_ahead.length + displacement;
                jump_to_self = false; // stop using our cached instructions
                continue;
            }

            bool is_jcc = mnemonic >= ZYDIS_MNEMONIC_JB && mnemonic <= ZYDIS_MNEMONIC_JZ && mnemonic != ZYDIS_MNEMONIC_JMP &&
                          mnemonic != ZYDIS_MNEMONIC_JKZD && mnemonic != ZYDIS_MNEMONIC_JKNZD;
            if (is_jcc && depth > 0 && instrs_left > 0) {
                if (!jump_to_self) {
                    operands_ahead = operands_ahead_storage;
                    decode(rip_ahead, instruction_ahead, operands_ahead);
                }

                if (operands_ahead[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                    u64 displacement = sextImmediate(getImmediate(&operands_ahead[0]), operands_ahead[0].imm.size);
                    u64 rip_false = rip_ahead + instruction_ahead.length;
                    u64 rip_true = rip_false + displacement;
                    u32 dead_after = scanLandingBlock(state, initial_rip, rip_false, depth - 1, instrs_left) &
                                     scanLandingBlock(state, initial_rip, rip_true, depth - 1, instrs_left);
                    return (changed_this_block | dead_after) & ~used_this_block;
                }
            }

            // Block ahead ended in <= 10 instructions so let's break
            break;
        }

        rip_ahead += instruction_ahead.length;
    }

    // Now every flag in the changed_this_block set but not in the used_this_block set
    // doesn't have to be calculated, return this
    return changed_this_block & ~used_this_block;
}

bool Recompiler::discoverInstructions(u64 rip, bool& superblocks) {
    auto& instructions = compile_state.instructions;
    instructions.clear();
    compile_state.block_big = false;
    compile_state.scan_end = rip;
    const u64 start_page = rip & ~0xFFFull;
    const u64 limit = std::min<u64>(g_config.max_block_size, 500);
    const bool single_step = isSingleStepping();
    auto& lowest_rip_write = compile_state.lowest_rip_write;
    lowest_rip_write = UINT64_MAX;
    bool decode_failed = false;
    bool speculative = false;
    bool can_grow = true;
    size_t first_exit = 0;
    int side_exits = 0;
    std::priority_queue<u64, std::vector<u64>, std::greater<u64>> pending;

    const auto decode_next = [&]() {
        if (!instructions.empty() && checkIfBreakpoint(rip)) {
            return false;
        }
        if (speculative && !fitsInScanPage(rip, start_page)) {
            // We don't want to speculatively compile into the next page, that gets into headaches because the protections
            // may be different and we don't really wanna have to worry about that or have to check
            return false;
        }

        auto& current = instructions.emplace_back();
        current.index = instructions.size() - 1;
        current.rip = rip;
        auto& instruction = current.instruction;
        const auto mnemonic = decode(rip, instruction, current.operands, true);
        if (speculative && (mnemonic == ZYDIS_MNEMONIC_INVALID || !canCompileSpeculatively(instruction, current.operands))) {
            // Also stop speculatively compiling on weird or invalid instructions as we may be compiling garbage
            instructions.pop_back();
            return false;
        }
        if (mnemonic == ZYDIS_MNEMONIC_INVALID) {
            instruction.mnemonic = ZYDIS_MNEMONIC_UD2;
            instruction.length = 1;
            decode_failed = true;
        }

        if (rip + instruction.length > lowest_rip_write) {
            IMPORTANT("Inline SMC detected, block at %lx writes to %lx", compile_state.block_start_rip, lowest_rip_write);
            instructions.pop_back();
            return false;
        }
        rip += instruction.length + invlpg_data_size(instruction, current.operands, rip);
        return true;
    };

    const auto next_path = [&]() -> std::optional<size_t> {
        while (!pending.empty()) {
            const u64 target = pending.top();
            pending.pop();
            if (target < rip) {
                auto* entry = compile_state.findInstruction(target);
                if (entry && entry->flow == Flow::Unreachable) {
                    return entry - instructions.data();
                }
                continue;
            }
            if (!can_grow || target - rip > max_forward_gap) {
                return std::nullopt;
            }
            while (rip < target) {
                if (instructions.size() > limit || !decode_next()) {
                    return std::nullopt;
                }
            }
            if (rip != target || instructions.size() > limit) {
                return std::nullopt;
            }
            return instructions.size();
        }
        return std::nullopt;
    };

    const auto end_at_first_exit = [&]() {
        ASSERT(first_exit > 0);
        instructions.resize(first_exit);
        instructions.back().flow = Flow::Exit;
        compile_state.scan_end = instructions.back().rip + instructions.back().instruction.length;
        compile_state.block_big = false;
    };

    for (std::optional<size_t> start = 0; start; start = next_path()) {
        for (size_t index = *start;; index++) {
            if (index == instructions.size() && !decode_next()) {
                can_grow = false;
                break;
            }
            auto& current = instructions[index];
            if (current.flow != Flow::Unreachable) {
                break;
            }
            const bool at_end = index + 1 == instructions.size();
            if (at_end) {
                compile_state.scan_end = rip;
            }
            const auto& instruction = current.instruction;
            const auto& operands = current.operands;
            const auto mnemonic = instruction.mnemonic;
            const BlockEnd end = get_block_end(instruction, compile_state.mode32);
            const bool guest_exit = mnemonic == ZYDIS_MNEMONIC_INVLPG && operands[0].mem.base == ZYDIS_REGISTER_RDX;
            const bool terminal = end.jump || end.ret || end.call || end.illegal || end.int3 || guest_exit;
            current.flow = terminal ? Flow::Exit : Flow::Inline;
            if (single_step || checkIfBreakpoint(current.rip) || decode_failed) {
                can_grow = false;
                break;
            }

            lowest_rip_write = std::min(lowest_rip_write, getForwardRipRelativeWrite(current));
            if (lowest_rip_write < rip) {
                end_at_first_exit();
                return true;
            }

            const bool is_x87 = instruction.meta.isa_ext == ZYDIS_ISA_EXT_X87 || mnemonic == ZYDIS_MNEMONIC_FISTTP;
            if (is_x87 || is_mmx_operand(operands[0]) || is_mmx_operand(operands[1])) {
                // Disable superblocks on x87 for now
                superblocks = false;
            }
            if (!terminal) {
                if (at_end && instructions.size() > limit) {
                    // Similar to jumps, all flags will be calculated as the scanned instructions end here
                    can_grow = false;
                    break;
                }
                continue;
            }

            if (!first_exit) {
                first_exit = index + 1;
            }
            const bool is_jmp = mnemonic == ZYDIS_MNEMONIC_JMP;
            const bool is_cxz = mnemonic == ZYDIS_MNEMONIC_JCXZ || mnemonic == ZYDIS_MNEMONIC_JECXZ || mnemonic == ZYDIS_MNEMONIC_JRCXZ;
            const bool is_jcc = isDirectJump(current) && !is_jmp && !is_cxz;
            const bool within_limits = index + 1 <= limit && index + 1 < max_superblock_instructions;
            const bool can_extend =
                superblocks && g_config.scan_ahead_multi && within_limits && instruction.meta.branch_type != ZYDIS_BRANCH_TYPE_FAR;
            const bool needs_exit = is_jcc || is_jmp;
            const bool at_exit_limit = needs_exit && side_exits == max_side_exits;
            if (!can_extend || at_exit_limit || (!needs_exit && !end.ret)) {
                if (at_end) {
                    can_grow = false;
                } else if (at_exit_limit || (end.jump && !end.ret && !end.call && !is_jmp)) {
                    end_at_first_exit();
                    return true;
                }
                break;
            }

            if (needs_exit) {
                side_exits++;
                if (isDirectJump(current)) {
                    const u64 target = jumpTarget(current);
                    if (target > compile_state.block_start_rip && fitsInScanPage(target, start_page)) {
                        pending.push(target);
                    }
                }
            }

            speculative = true;
            if (!is_jcc) {
                break;
            }
            current.flow = Flow::Inline;
        }
    }

    while (instructions.back().flow == Flow::Unreachable) {
        instructions.pop_back();
    }
    auto& last = instructions.back();
    if (isDirectJump(last)) {
        last.flow = Flow::Exit;
    }
    // If a jump/ret/call/... that would end the block anyway, don't mark this block as big
    // This way if current_block_big == true we know that it doesn't end in a block-ending instruction
    compile_state.block_big = last.flow == Flow::Inline && !checkIfBreakpoint(last.rip);
    return !decode_failed;
}

bool Recompiler::scanAhead(u64 rip) {
    const bool allow_speculation = !g_config.paranoid && !compile_state.block_self_validating;
    bool superblocks = allow_speculation && g_config.superblocks && !compile_state.superblocks_disabled;
    const bool decoded = discoverInstructions(rip, superblocks);
    analyzeFlags(allow_speculation && g_config.scan_ahead_multi);
    markLoopHeads(superblocks);
    return decoded;
}

void Recompiler::markLoopHeads(bool superblocks) {
    compile_state.has_loop_heads = false;
    if (compile_state.block_self_validating || isSingleStepping()) {
        return;
    }
    for (const auto& current : compile_state.instructions) {
        if (current.flow == Flow::Unreachable) {
            continue;
        }
        const auto& instruction = current.instruction;
        if (instruction.meta.branch_type == ZYDIS_BRANCH_TYPE_NONE || instruction.mnemonic == ZYDIS_MNEMONIC_CALL ||
            current.operands[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            continue;
        }
        const u64 target = jumpTarget(current);
        if (target != compile_state.block_start_rip && (!superblocks || !isDirectJump(current) || target > current.rip)) {
            continue;
        }
        if (auto* entry = compile_state.findInstruction(target); entry && entry->flow != Flow::Unreachable) {
            entry->is_join = true;
            compile_state.has_loop_heads = true;
        }
    }
}

u32 Recompiler::scanBranchFlags(const BlockInstruction& branch, int& instrs_left) {
    ThreadState* state = ThreadState::Get();
    // In some cases, the program may deliberately jump to a bad location
    // This was seen in a Ubisoft installer, for example. Now, we could use Mapper::is_guest_address,
    // but these cases are so exceptionally rare that it is not worth the locked semaphore
    // So instead, set a jump buffer so that if our scan ahead faults we skip it.
    if (sigsetjmp(state->scan_ahead_buffer, 0) != 0) {
        // The scan ahead faulted
        state->in_scan_ahead = false;
        state->scan_ahead_address = 0;
        u64 sigsegv = 1 << (SIGSEGV - 1);
        // We don't save signal mask in sigsetjmp as it would cost a syscall per block, we just
        // unblock the SIGSEGV signal that the signal handler blocked on fault
        ASSERT(syscall(SYS_rt_sigprocmask, SIG_UNBLOCK, &sigsegv, nullptr, sizeof(u64)) == 0);
        return ALL_CPUFLAGS;
    }

    // We need to see where the jump will land, and scan some of its instructions
    // If all the landing places overwrite the flags (1 landing spot for jmp, 2 for jcc)
    // then we can skip those flag calculations
    const u64 start = compile_state.block_start_rip;
    const u64 next = branch.rip + branch.instruction.length;
    state->in_scan_ahead = true;
    u32 changed = scanLandingBlock(state, start, jumpTarget(branch), scan_ahead_depth, instrs_left);
    if (branch.instruction.mnemonic != ZYDIS_MNEMONIC_JMP && next == compile_state.scan_end) {
        // For the flags to not be calculated they need to be overwritten in both paths
        changed &= scanLandingBlock(state, start, next, scan_ahead_depth, instrs_left);
    }
    state->scan_ahead_address = 0;
    state->in_scan_ahead = false;
    return ALL_CPUFLAGS & ~changed;
}

void Recompiler::analyzeFlags(bool scan_branches) {
    auto& instructions = compile_state.instructions;
    if (scan_branches && !isSingleStepping()) {
        int instrs_left = scan_ahead_budget;
        for (auto& current : instructions) {
            if (current.flow != Flow::Unreachable && isDirectJump(current) && instrs_left > 0) {
                current.flags_needed_after = scanBranchFlags(current, instrs_left);
            }
        }
    }

    ZydisAccessedFlagsMask live = ALL_CPUFLAGS;
    for (size_t i = instructions.size(); i-- > 0;) {
        auto& current = instructions[i];
        if (current.flow == Flow::Unreachable) {
            continue;
        }
        const auto& instruction = current.instruction;
        if (current.flow != Flow::Inline || i + 1 == instructions.size()) {
            live = current.flags_needed_after;
        } else if (isDirectJump(current)) {
            live |= current.flags_needed_after;
        }
        current.flags_needed = live;
        current.flags_needed_after = live;
        // Pretend that the call/ret changes the flags so that we don't calculate the flags
        // This is most often the case so it's a good optimization.
        const bool call_or_ret = instruction.mnemonic == ZYDIS_MNEMONIC_CALL || instruction.mnemonic == ZYDIS_MNEMONIC_RET;
        if (!g_config.paranoid && ((g_config.unsafe_flags && call_or_ret) || instruction.mnemonic == ZYDIS_MNEMONIC_INVLPG)) {
            // Don't calculate any flags
            live = 0;
        } else if (instruction.attributes & ZYDIS_ATTRIB_CPUFLAG_ACCESS) {
            const auto& flags = *instruction.cpu_flags;
            if (!flag_passthrough(instruction)) {
                live &= ~(flags.modified | flags.set_0 | flags.set_1 | flags.undefined);
            }
            live |= flags.tested & ALL_CPUFLAGS;
        }
    }
}

bool Recompiler::shouldEmitFlag(u64 rip, x86_ref_e ref) {
    if (flag_mode == FlagMode::AlwaysEmit || g_config.single_step) {
        return true;
    } else if (flag_mode == FlagMode::NeverEmit) {
        return false;
    }

    ZydisAccessedFlagsMask mask = 0;
    switch (ref) {
    case X86_REF_CF:
        mask = ZYDIS_CPUFLAG_CF;
        break;
    case X86_REF_PF:
        mask = ZYDIS_CPUFLAG_PF;
        break;
    case X86_REF_AF:
        mask = ZYDIS_CPUFLAG_AF;
        break;
    case X86_REF_ZF:
        mask = ZYDIS_CPUFLAG_ZF;
        break;
    case X86_REF_SF:
        mask = ZYDIS_CPUFLAG_SF;
        break;
    case X86_REF_OF:
        mask = ZYDIS_CPUFLAG_OF;
        break;
    default:
        UNREACHABLE();
        break;
    }

    ASSERT(compile_state.instruction_index < compile_state.instructions.size());
    const BlockInstruction& current = compile_state.instructions[compile_state.instruction_index];
    ASSERT(current.rip == rip);
    return (current.flags_needed & mask) != 0;
}

bool Recompiler::anyFlagNeededAfter(u64 rip, ZydisAccessedFlagsMask mask) {
    if (flag_mode == FlagMode::AlwaysEmit || g_config.single_step) {
        return true;
    } else if (flag_mode == FlagMode::NeverEmit) {
        return false;
    }

    ASSERT(compile_state.instruction_index + 1 < compile_state.instructions.size());
    const BlockInstruction& next = compile_state.instructions[compile_state.instruction_index + 1];
    ASSERT(next.rip == rip);
    return (next.flags_needed_after & mask) != 0;
}

void Recompiler::updateOverflowSub(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size_e) {
    int size = getBitSize(size_e);
    biscuit::GPR of = flag(X86_REF_OF);
    biscuit::GPR temp = scratch();
    if (size_e == X86_SIZE_QWORD) {
        as.SGTZ(of, rhs);
        as.SLT(temp, result, lhs);
        as.XOR(of, of, temp);
    } else {
        as.XOR(temp, lhs, rhs);
        as.XOR(of, lhs, result);
        as.AND(of, of, temp);
        as.BEXTI(of, of, size - 1);
    }
    popScratch();
}

void Recompiler::updateOverflowAdd(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size_e) {
    int size = getBitSize(size_e);
    biscuit::GPR of = flag(X86_REF_OF);
    biscuit::GPR temp = scratch();
    if (size_e == X86_SIZE_QWORD) {
        as.SLT(of, result, lhs);
        as.SLTI(temp, rhs, 0);
        as.XOR(of, of, temp);
    } else {
        as.XOR(temp, lhs, result);
        as.XOR(of, rhs, result);
        as.AND(of, of, temp);
        as.BEXTI(of, of, size - 1);
    }
    popScratch();
}

void Recompiler::updateOverflowSbb(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size_e) {
    int size = getBitSize(size_e);
    biscuit::GPR of = flag(X86_REF_OF);
    biscuit::GPR temp = scratch();
    as.NOT(temp, lhs);
    as.OR(of, temp, rhs);
    as.AND(of, of, result);
    as.AND(temp, temp, rhs);
    as.OR(of, of, temp);
    as.SRLI(temp, of, size - 2);
    as.SRLI(of, of, size - 1);
    as.XOR(of, of, temp);
    as.ANDI(of, of, 1);
    popScratch();
}

void Recompiler::updateOverflowAdc(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size_e) {
    int size = getBitSize(size_e);
    biscuit::GPR of = flag(X86_REF_OF);
    biscuit::GPR temp = scratch();
    as.OR(of, lhs, rhs);
    as.NOT(temp, result);
    as.AND(of, temp, of);
    as.AND(temp, lhs, rhs);
    as.OR(of, of, temp);
    as.SRLI(temp, of, size - 2);
    as.SRLI(of, of, size - 1);
    as.XOR(of, of, temp);
    as.ANDI(of, of, 1);
    popScratch();
}

void Recompiler::updateAuxiliaryAdd(biscuit::GPR lhs, biscuit::GPR result) {
    biscuit::GPR af = scratch();
    biscuit::GPR temp = scratch();
    as.ANDI(af, result, 0xF);
    as.ANDI(temp, lhs, 0xF);
    as.SLTU(af, af, temp);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    popScratch();
    popScratch();
}

void Recompiler::updateAuxiliarySub(biscuit::GPR lhs, biscuit::GPR rhs) {
    biscuit::GPR af = scratch();
    biscuit::GPR temp = scratch();
    as.ANDI(af, rhs, 0xF);
    as.ANDI(temp, lhs, 0xF);
    as.SLTU(af, temp, af);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    popScratch();
    popScratch();
}

void Recompiler::updateAuxiliaryAdc(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result) {
    biscuit::GPR af = scratch();
    as.XOR(af, lhs, rhs);
    as.XOR(af, af, result);
    as.SRLI(af, af, 4);
    as.ANDI(af, af, 1);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    popScratch();
}

void Recompiler::updateAuxiliarySbb(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result) {
    biscuit::GPR af = scratch();
    as.XOR(af, lhs, rhs);
    as.XOR(af, af, result);
    as.SRLI(af, af, 4);
    as.ANDI(af, af, 1);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    popScratch();
}

void Recompiler::updateCarryAdd(biscuit::GPR lhs, biscuit::GPR result, x86_size_e size) {
    biscuit::GPR cf = flag(X86_REF_CF);
    if (size == X86_SIZE_QWORD) {
        as.SLTU(cf, result, lhs);
    } else {
        zext(cf, result, size);
        as.SLTU(cf, cf, lhs);
    }
}

void Recompiler::updateCarrySub(biscuit::GPR lhs, biscuit::GPR rhs) {
    biscuit::GPR cf = flag(X86_REF_CF);
    as.SLTU(cf, lhs, rhs);
}

void Recompiler::updateCarryAdc(biscuit::GPR lhs, biscuit::GPR result, biscuit::GPR result_2, x86_size_e size) {
    biscuit::GPR cf = flag(X86_REF_CF);
    biscuit::GPR temp = scratch();
    if (size == X86_SIZE_QWORD) {
        as.SLTU(temp, result_2, cf);
        as.SLTU(cf, result, lhs);
    } else {
        zext(temp, result_2, size);
        as.SLTU(temp, temp, cf);
        zext(cf, result, size);
        as.SLTU(cf, cf, lhs);
    }
    as.OR(cf, cf, temp);
    popScratch();
}

void Recompiler::clearFlag(x86_ref_e ref) {
    if (ref == X86_REF_PF) {
        as.SB(x0, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
        return;
    } else if (ref == X86_REF_AF) {
        as.SB(x0, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
        return;
    }

    biscuit::GPR f = flag(ref);
    as.LI(f, 0);
}

void Recompiler::setFlag(x86_ref_e ref) {
    if (ref == X86_REF_PF) {
        biscuit::GPR one = scratch();
        as.LI(one, 1);
        as.SB(one, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
        return;
    } else if (ref == X86_REF_AF) {
        biscuit::GPR one = scratch();
        as.LI(one, 1);
        as.SB(one, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
        return;
    }

    biscuit::GPR f = flag(ref);
    as.LI(f, 1);
}

void Recompiler::zext(biscuit::GPR dest, biscuit::GPR src, x86_size_e size) {
    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH: {
        as.ANDI(dest, src, 0xff);
        break;
    }
    case X86_SIZE_WORD: {
        as.ZEXTH(dest, src);
        break;
    }
    case X86_SIZE_DWORD: {
        as.ZEXTW(dest, src);
        break;
    }
    case X86_SIZE_QWORD: {
        if (dest != src)
            as.MV(dest, src);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

int Recompiler::getBitSize(x86_size_e size) {
    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH:
        return 8;
    case X86_SIZE_WORD:
        return 16;
    case X86_SIZE_DWORD:
        return 32;
    case X86_SIZE_QWORD:
        return 64;
    case X86_SIZE_XMM:
        return 128;
    default:
        UNREACHABLE();
        return 0;
    }
}

void Recompiler::updateParity(biscuit::GPR result) {
    biscuit::GPR pf = scratch();
    as.ANDI(pf, result, 0xFF);
    as.CPOPW(pf, pf);
    as.ANDI(pf, pf, 1);
    as.XORI(pf, pf, 1);
    as.SB(pf, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    popScratch();
}

void Recompiler::updateZero(biscuit::GPR result, x86_size_e size) {
    biscuit::GPR zf = flag(X86_REF_ZF);
    if (size != X86_SIZE_QWORD) {
        zext(zf, result, size);
        as.SEQZ(zf, zf);
    } else {
        as.SEQZ(zf, result);
    }
}

void Recompiler::updateSign(biscuit::GPR result, x86_size_e size) {
    biscuit::GPR sf = flag(X86_REF_SF);
    switch (getBitSize(size)) {
    case 64: {
        as.SRLI(sf, result, 63);
        break;
    }
    case 32: {
        as.SRLIW(sf, result, 31);
        break;
    }
    case 16: {
        as.BEXTI(sf, result, 15);
        break;
    }
    case 8: {
        as.BEXTI(sf, result, 7);
        break;
    }
    default: {
        UNREACHABLE();
    }
    }
}

void Recompiler::jumpAndLink(u64 rip, bool mode32, bool return_link, bool skip_lookup) {
    if (!isAddressable(rip)) {
        backToDispatcher(mode32, return_link, skip_lookup);
        return;
    }

    jumpAndLink(TaggedAddress::make(rip, mode32), return_link, skip_lookup);
}

void Recompiler::jumpAndLink(TaggedAddress address, bool return_link, bool skip_lookup) {
    OptimizationGuard guard(as, optimization_guard_counter);
    const bool mode32 = address.mode32();
    const bool is_single_step = isSingleStepping();
    if (is_single_step || relocatable) {
        // Just emit jump to dispatcher
        backToDispatcher(mode32, return_link, skip_lookup);
        return;
    }

    alignLinkSite();

    u8* start = as.GetCursorPointer();
    const ptrdiff_t start_offset = as.GetCodeBuffer().GetCursorOffset();
    ASSERT(isInStagingBuffer(start));
    LinkSite& site = compile_state.link_sites.emplace_back();
    site.offset = (u64)start - getBlockStart();
    site.return_hint = return_link;
    site.target = address;
    backToDispatcher(mode32, return_link, skip_lookup);

    // These jumps are always 2 instructions to keep consistent when backpatching is needed
    ASSERT(as.GetCodeBuffer().GetCursorOffset() - start_offset == 2 * 4);
}

void Recompiler::writeDirectLink(u8* location, u64 target, bool return_link) {
    Assembler as(location, 2 * sizeof(u32));
    const ptrdiff_t start_offset = as.GetCodeBuffer().GetCursorOffset();
    u64 offset = target - (u64)location;
    if (IsValidJTypeImm(offset - 4)) {
        if (offset - 4 == 4) {
            as.AUIPC(t5, 0);
            // Point t5 where the JAL would point
            as.ADDI(t5, t5, 8);
        } else {
            as.NOP();
            if (return_link)
                as.JAL(x1, offset - 4);
            else
                as.JAL(t5, offset - 4);
        }
    } else {
        // Too far for a regular jump, use AUIPC+JR
        ASSERT(IsValid2GBImm(offset));
        const auto hi20 = static_cast<int32_t>(((static_cast<uint32_t>(offset) + 0x800) >> 12) & 0xFFFFF);
        const auto lo12 = static_cast<int32_t>(offset << 20) >> 20;

        ASSERT(ScratchAllocator::isScratch(t4));
        ASSERT(ScratchAllocator::isScratch(t5));
        as.AUIPC(t4, hi20);
        if (return_link)
            as.JALR(x1, lo12, t4);
        else
            as.JALR(t5, lo12, t4);
    }

    ASSERT(as.GetCodeBuffer().GetCursorOffset() - start_offset == 2 * 4);
}

void Recompiler::jumpAndLinkConditional(biscuit::GPR condition, u64 rip_true, u64 rip_false) {
    jumpAndLinkConditional(BranchCond::NE, condition, x0, rip_true, rip_false);
}

void Recompiler::jumpAndLinkConditional(BranchCond cond, biscuit::GPR lhs, biscuit::GPR rhs, u64 rip_true, u64 rip_false) {
    OptimizationGuard guard(as, optimization_guard_counter);
    emitSideExit(cond, lhs, rhs, rip_true);

    biscuit::GPR ripreg = Allocations::RIP();
    u64 rip_false_offset = rip_false - getCurrentRipregValue();
    addi(ripreg, ripreg, rip_false_offset);
    if (compile_state.mode32) {
        zext(ripreg, ripreg, X86_SIZE_DWORD);
        rip_false = (u32)rip_false;
    }

    jumpAndLink(rip_false, compile_state.mode32);
}

void Recompiler::emitSideExit(BranchCond cond, biscuit::GPR lhs, biscuit::GPR rhs, u64 rip_true) {
    OptimizationGuard guard(as, optimization_guard_counter);
    if (getCurrentPushpopOffset() != 0) {
        flushPushpop();
    }

    const bool unconditional = cond == BranchCond::Always;
    const BlockInstruction* join = compile_state.findJoin(rip_true);
    auto emitSideExitBranch = [&] {
        SideExit& side_exit = compile_state.side_exits.emplace_back();
        side_exit.branch_offset = as.GetCodeBuffer().GetCursorOffset();
        side_exit.target = rip_true;
        side_exit.join = join;
        side_exit.block_state = compile_state.block_state;
        side_exit.x87_reset = isX87Reset();
        side_exit.unconditional = unconditional;
        emitBranch(as, cond, lhs, rhs, &side_exit.label);
    };

    if (join && join->join_offset) {
        ASSERT(lhs != Allocations::RIP() && rhs != Allocations::RIP());
        // We are about to jump to a loop head, set ripreg to block start if not already so
        // which can happen if a syscall happened previously. We don't set it to the rip of the loop head itself,
        // because then tight loops would need extra ripreg fixup instructions
        setRipreg(compile_state.block_start_rip);
        checkLoopWidths(*join, compile_state.block_state);
        flushDirtyUpperGprs(~join->loop_dirty_upper_gprs);
        assertJoinEdge(compile_state.block_state, isX87Reset(), join->loop_dirty_upper_gprs);
        const u32 join_offset = *join->join_offset;
        const i64 offset = (i64)(getBlockStart() + join_offset) - (i64)as.GetCursorPointer();
        if (unconditional ? IsValidJTypeImm(offset) : IsValidBTypeImm(offset)) {
            emitBranch(as, cond, lhs, rhs, (i32)offset);
            flushDirtyUpperGprs();
        } else {
            flushDirtyUpperGprs();
            emitSideExitBranch();
        }
    } else {
        emitSideExitBranch();
    }
}

void Recompiler::bindSideExits(u64 rip, bool fallthrough) {
    BlockState& state = compile_state.block_state;
    if (fallthrough && (state.pushpop_offset != 0 || state.dirty_upper_gprs != 0 || !isX87Reset())) {
        return;
    }

    bool bound = false;
    const ptrdiff_t offset = as.GetCodeBuffer().GetCursorOffset();
    for (SideExit& side_exit : compile_state.side_exits) {
        const BlockState& other = side_exit.block_state;
        if (side_exit.label.IsBound() || side_exit.target != rip) {
            continue;
        }
        if (!side_exit.x87_reset || other.pushpop_offset != 0 || !side_exit.canReach(offset)) {
            continue;
        }
        if (!fallthrough && !bound) {
            if (other.dirty_upper_gprs != 0) {
                continue;
            }
            state = other;
        } else if (other.ripreg_value != state.ripreg_value || other.x87_state != state.x87_state || other.fsrm_sse != state.fsrm_sse) {
            continue;
        }

        as.Bind(&side_exit.label);
        state.zext.meet(other.zext);
        state.v0_has_mask = state.v0_has_mask && other.v0_has_mask;
        if (other.sew != state.sew || other.vlen != state.vlen || other.grouping != state.grouping) {
            resetVectorState();
        }
        bound = true;
    }

    if (bound) {
        compile_state.zydis_bookkeeping.reset();
    } else if (!fallthrough) {
        resetEntryState(compile_state.block_start_rip);
    }
}

bool Recompiler::emitSideExitStubs() {
    OptimizationGuard guard(as, optimization_guard_counter);
    biscuit::GPR ripreg = Allocations::RIP();
    for (SideExit& side_exit : compile_state.side_exits) {
        if (side_exit.label.IsBound()) {
            continue;
        }

        if (!side_exit.canReach(as.GetCodeBuffer().GetCursorOffset())) {
            discardSideExits();
            return false;
        }

        as.Bind(&side_exit.label);
        if (side_exit.join) {
            ASSERT(side_exit.join->join_offset.has_value());
            assertJoinEdge(side_exit.block_state, side_exit.x87_reset, 0);
            checkLoopWidths(*side_exit.join, side_exit.block_state);
            emitJumpToJoin(*side_exit.join->join_offset, side_exit.block_state);
            continue;
        }

        u64 target = side_exit.target;
        addi(ripreg, ripreg, target - side_exit.block_state.ripreg_value);
        if (compile_state.mode32) {
            zext(ripreg, ripreg, X86_SIZE_DWORD);
            target = (u32)target;
        }

        jumpAndLink(target, compile_state.mode32);
    }
    compile_state.side_exits.clear();
    return true;
}

BlockInstruction* CompileState::findInstruction(u64 rip) {
    auto it = std::lower_bound(instructions.begin(), instructions.end(), rip,
                               [](const BlockInstruction& block_instruction, u64 rip) { return block_instruction.rip < rip; });
    if (it == instructions.end() || it->rip != rip) {
        return nullptr;
    }
    return &*it;
}

const BlockInstruction* CompileState::findJoin(u64 rip) {
    if (rip == block_start_rip) {
        return instructions.front().join_offset ? &instructions.front() : nullptr;
    }
    if (!has_loop_heads || rip < block_start_rip || rip >= scan_end) {
        return nullptr;
    }
    const BlockInstruction* block_instruction = findInstruction(rip);
    return block_instruction && block_instruction->is_join ? block_instruction : nullptr;
}

void Recompiler::setRipreg(u64 rip) {
    if (getCurrentRipregValue() == rip) {
        return;
    }

    biscuit::GPR ripreg = Allocations::RIP();
    addi(ripreg, ripreg, rip - getCurrentRipregValue());
    if (compile_state.mode32) {
        zext(ripreg, ripreg, X86_SIZE_DWORD);
        rip = (u32)rip;
    }
    setCurrentRipregValue(rip);
}

void Recompiler::checkLoopWidths(const BlockInstruction& head, const BlockState& edge) {
    if (compile_state.predicted_widths.empty()) {
        return;
    }
    auto& expected = compile_state.predicted_widths[head.index];
    auto incoming = edge.zext;
    incoming.below32 |= edge.dirty_upper_gprs;
    compile_state.widths_mispredicted |=
        (expected.below8 & ~incoming.below8) | (expected.below16 & ~incoming.below16) | (expected.below32 & ~incoming.below32);
    expected.meet(incoming);
}

void Recompiler::emitJoin(BlockInstruction& block_instruction) {
    assertJoinEdge(compile_state.block_state, isX87Reset(), 0xFFFF);
    flushDirtyUpperGprs();
    setRipreg(compile_state.block_start_rip);
    const auto facts = compile_state.block_state.zext;
    resetTrackedState();
    if (!compile_state.predicted_widths.empty()) {
        auto& widths = compile_state.predicted_widths[compile_state.instruction_index];
        widths.meet(facts);
        block_instruction.loop_dirty_upper_gprs &= widths.below32;
        const u16 clean = ~block_instruction.loop_dirty_upper_gprs;
        auto& instructions = compile_state.instructions;
        for (size_t i = compile_state.instruction_index + 1; i < instructions.size(); i++) {
            if (!isBackwardJcc(instructions[i]) || jumpTarget(instructions[i]) != block_instruction.rip) {
                continue;
            }
            u16 flushed = clean;
            for (size_t j = i; j > compile_state.instruction_index; j--) {
                auto& previous = instructions[j - 1];
                if (flushed == 0 || isDirectJump(previous)) {
                    break;
                }
                previous.elidable_zext32 &= ~flushed;
                flushed &= ~previous.full_gpr_writes;
            }
        }
        widths.meet({clean, clean, 0xFFFF});
        compile_state.block_state.zext = widths;
        compile_state.block_state.zext.below32 &= clean;
        compile_state.block_state.dirty_upper_gprs = block_instruction.loop_dirty_upper_gprs;
    }
    ASSERT((compile_state.block_state.dirty_upper_gprs & compile_state.block_state.zext.below32) == 0);
    ASSERT((block_instruction.loop_dirty_upper_gprs & rsp_bit) == 0);
    if ((u64)as.GetCursorPointer() & 0x2) {
        as.C_NOP();
    }

    block_instruction.join_offset = (u64)as.GetCursorPointer() - getBlockStart();
    ASSERT((*block_instruction.join_offset & 0x3) == 0);
    insertSafepoint(Safepoint::LoopHead);
}

bool Recompiler::jumpToJoin(u64 rip) {
    const BlockInstruction* join = compile_state.findJoin(rip);
    if (!join || !join->join_offset) {
        return false;
    }

    assertJoinEdge(compile_state.block_state, isX87Reset(), 0);
    checkLoopWidths(*join, compile_state.block_state);
    emitJumpToJoin(*join->join_offset, compile_state.block_state);
    return true;
}

void Recompiler::emitJumpToJoin(u32 join_offset, const BlockState& state) {
    ASSERT(state.pushpop_offset == 0 && state.dirty_upper_gprs == 0);
    ASSERT(!compile_state.mode32 || compile_state.block_start_rip <= UINT32_MAX);
    if (state.ripreg_value != compile_state.block_start_rip) {
        biscuit::GPR ripreg = Allocations::RIP();
        addi(ripreg, ripreg, compile_state.block_start_rip - state.ripreg_value);
    }
    const i64 offset = (i64)(getBlockStart() + join_offset) - (i64)as.GetCursorPointer();
    ASSERT(IsValidJTypeImm(offset));
    as.J((i32)offset);
}

void Recompiler::discardSideExits() {
    u8* cursor = as.GetCursorPointer();
    for (SideExit& side_exit : compile_state.side_exits) {
        if (!side_exit.label.IsBound()) {
            // Allow the label to be safely discarded by hackily binding it into itself
            as.RewindBuffer(side_exit.branch_offset);
            as.Bind(&side_exit.label);
            as.SetCursorPointer(cursor);
        }
    }
    compile_state.side_exits.clear();
}

// Disable speculative compilation for a few classes of instructions. Particularly, things we don't implement or things
// that would trigger assertions. Code after JCC may never run on e.g. DRM software, so if we speculatively compile code
// after a JCC it may be garbage that triggers these.
// TODO: Eventually, we should ensure that no handler can assert no matter what and probably remove at least part of this function
bool Recompiler::canCompileSpeculatively(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand* operands) {
    if (!Handlers::isImplemented(instruction.mnemonic)) {
        return false;
    }

    if (instruction.meta.branch_type == ZYDIS_BRANCH_TYPE_FAR) {
        return false;
    }

    switch (instruction.meta.category) {
    case ZYDIS_CATEGORY_SYSTEM:
    case ZYDIS_CATEGORY_SYSCALL:
    case ZYDIS_CATEGORY_INTERRUPT:
    case ZYDIS_CATEGORY_IO:
    case ZYDIS_CATEGORY_IOSTRINGOP:
    case ZYDIS_CATEGORY_SEGOP:
    case ZYDIS_CATEGORY_X87_ALU:
    case ZYDIS_CATEGORY_MMX: {
        return false;
    }
    default: {
        break;
    }
    }

    switch (instruction.mnemonic) {
    case ZYDIS_MNEMONIC_CPUID:
    case ZYDIS_MNEMONIC_IRET:
    case ZYDIS_MNEMONIC_IRETD:
    case ZYDIS_MNEMONIC_IRETQ:
    case ZYDIS_MNEMONIC_SERIALIZE:
    case ZYDIS_MNEMONIC_INVLPG: {
        return false;
    }
    default: {
        break;
    }
    }

    if (instruction.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY && instruction.encoding != ZYDIS_INSTRUCTION_ENCODING_VEX) {
        return false;
    }

    if (instruction.encoding == ZYDIS_INSTRUCTION_ENCODING_VEX && (Extensions::VLEN < 256 || g_config.no_avx)) {
        return false;
    }

    if (instruction.address_width == 16) {
        return false;
    }

    bool sse_disabled = (g_config.no_sse2 && instruction.meta.isa_set == ZYDIS_ISA_SET_SSE2) ||
                        (g_config.no_sse3 && instruction.meta.isa_set == ZYDIS_ISA_SET_SSE3) ||
                        (g_config.no_ssse3 && instruction.meta.isa_set == ZYDIS_ISA_SET_SSSE3) ||
                        ((g_config.no_sse4_1 || g_config.no_sse4_2) && instruction.meta.isa_set == ZYDIS_ISA_SET_SSE4);
    if (sse_disabled) {
        return false;
    }

    for (int i = 0; i < instruction.operand_count; i++) {
        const ZydisDecodedOperand& operand = operands[i];
        if (operand.type == ZYDIS_OPERAND_TYPE_REGISTER) {
            switch (ZydisRegisterGetClass(operand.reg.value)) {
            case ZYDIS_REGCLASS_SEGMENT:
            case ZYDIS_REGCLASS_CONTROL:
            case ZYDIS_REGCLASS_DEBUG:
            case ZYDIS_REGCLASS_MASK:
            case ZYDIS_REGCLASS_BOUND:
            case ZYDIS_REGCLASS_TABLE:
            case ZYDIS_REGCLASS_TEST:
            case ZYDIS_REGCLASS_TMM:
            case ZYDIS_REGCLASS_MMX:
            case ZYDIS_REGCLASS_X87:
            case ZYDIS_REGCLASS_ZMM: {
                return false;
            }
            default: {
                break;
            }
            }
        }
    }

    return true;
}

void Recompiler::linkPublishedBlock(const BlockMetadata* metadata, const PublishInfo& info) {
    if (compile_state.link_sites.empty()) {
        return;
    }

    u8* code = code_cache->getBlockCode(metadata);
    if (isUsingSharedCache()) {
        shared_cache->linkSites(code, info.size, compile_state.link_sites);
        return;
    }

    for (const LinkSite& site : compile_state.link_sites) {
        ASSERT(site.offset + 2 * sizeof(u32) <= info.size);
        u8* link_location = code + site.offset;
        ASSERT(((u64)link_location & 0x3) == 0);
        BlockMetadata* target = code_cache->getPublishedBlock(site.target);
        if (!target) {
            addPendingLink(link_location, site.target, site.return_hint);
            continue;
        }

        writeDirectLink(link_location, (u64)code_cache->getBlockCode(target), site.return_hint);
    }
}

void Recompiler::expirePendingLinks(TaggedAddress address) {
    if (relocatable) {
        return;
    }

    BlockMetadata* block = code_cache->getPublishedBlock(address);
    if (!block) {
        return;
    }

    u64 min = -1ull;
    u64 max = 0;
    std::vector<u64> links = code_cache->takePendingLinks(address);
    if (links.empty()) {
        return;
    }

    const u64 target = (u64)code_cache->getBlockCode(block);
    for (uintptr_t link : links) {
        bool has_return_hint = link & (u64)PendingLinkFlags::HasReturnHint;

        intptr_t signed_link = link;
        u8* link_addr = (u8*)((signed_link << 7) >> 7);
        writeDirectLink(link_addr, target, has_return_hint);

        u64 addr = (u64)link_addr;
        if (addr < min) {
            min = addr;
        }
        if (addr > max) {
            max = addr;
        }
    }

    code_cache->flushCode(min, max + 4096);
}

u64 Recompiler::zextImmediate(u64 imm, ZyanU8 size) {
    switch (size) {
    case 8: {
        return (u64)(u8)imm;
    }
    case 16: {
        return (u64)(u16)imm;
    }
    case 32: {
        return (u64)(u32)imm;
    }
    case 64: {
        return imm;
    }
    default: {
        UNREACHABLE();
        return 0;
    }
    }
}

u64 Recompiler::sextImmediate(u64 imm, ZyanU8 size) {
    switch (size) {
    case 8: {
        return (i64)(i8)imm;
    }
    case 16: {
        return (i64)(i16)imm;
    }
    case 32: {
        return (i64)(i32)imm;
    }
    case 64: {
        return imm;
    }
    default: {
        UNREACHABLE();
        return 0;
    }
    }
}

void Recompiler::addi(biscuit::GPR dst, biscuit::GPR src, u64 imm) {
    if (imm == 0 && dst == src) {
        return;
    }

    if ((i64)imm >= -2048 && (i64)imm < 2048) {
        as.ADDI(dst, src, imm);
    } else {
        biscuit::GPR reg = scratch();
        as.LI(reg, imm);
        as.ADD(dst, src, reg);
        popScratch();
    }
}

void Recompiler::andi(biscuit::GPR dst, biscuit::GPR src, u64 imm) {
    if (imm == -1ull && dst == src) {
        return;
    }

    if ((i64)imm >= -2048 && (i64)imm < 2048) {
        as.ANDI(dst, src, imm);
    } else if (imm == 0xFFFF) {
        as.ZEXTH(dst, src);
    } else if (imm == 0xFFFF'FFFF) {
        as.ZEXTW(dst, src);
    } else if ((imm & (imm + 1)) == 0) {
        int shift = std::countl_zero(imm);
        as.SLLI(dst, src, shift);
        as.SRLI(dst, dst, shift);
    } else if (std::has_single_bit(~imm)) {
        as.BCLRI(dst, src, std::countr_zero(~imm));
    } else if (liCost(~imm) < liCost(imm)) {
        biscuit::GPR reg = scratch();
        as.LI(reg, ~imm);
        as.ANDN(dst, src, reg);
        popScratch();
    } else {
        biscuit::GPR reg = scratch();
        as.LI(reg, imm);
        as.AND(dst, src, reg);
        popScratch();
    }
}

void Recompiler::ori(biscuit::GPR dst, biscuit::GPR src, u64 imm) {
    if (imm == 0 && dst == src) {
        return;
    }

    if ((i64)imm >= -2048 && (i64)imm < 2048) {
        as.ORI(dst, src, imm);
    } else if (std::has_single_bit(imm)) {
        as.BSETI(dst, src, std::countr_zero(imm));
    } else if (liCost(~imm) < liCost(imm)) {
        biscuit::GPR reg = scratch();
        as.LI(reg, ~imm);
        as.ORN(dst, src, reg);
        popScratch();
    } else {
        biscuit::GPR reg = scratch();
        as.LI(reg, imm);
        as.OR(dst, src, reg);
        popScratch();
    }
}

void Recompiler::insertLow16(biscuit::GPR dest, biscuit::GPR value16) {
    if (!compile_state.scratches.hasScratch()) {
        as.SRLI(dest, dest, 16);
        as.SLLI(dest, dest, 16);
    } else {
        biscuit::GPR mask = scratch();
        as.LUI(mask, 0xFFFF0);
        as.AND(dest, dest, mask);
        popScratch();
    }

    if (value16 != x0) {
        as.OR(dest, dest, value16);
    }
}

void Recompiler::xori(biscuit::GPR dst, biscuit::GPR src, u64 imm) {
    if (imm == 0 && dst == src) {
        return;
    }

    if ((i64)imm >= -2048 && (i64)imm < 2048) {
        as.XORI(dst, src, imm);
    } else if (std::has_single_bit(imm)) {
        as.BINVI(dst, src, std::countr_zero(imm));
    } else if (liCost(~imm) < liCost(imm)) {
        biscuit::GPR reg = scratch();
        as.LI(reg, ~imm);
        as.XNOR(dst, src, reg);
        popScratch();
    } else {
        biscuit::GPR reg = scratch();
        as.LI(reg, imm);
        as.XOR(dst, src, reg);
        popScratch();
    }
}

void Recompiler::sextb(biscuit::GPR dest, biscuit::GPR src) {
    as.SEXTB(dest, src);
}

void Recompiler::sexth(biscuit::GPR dest, biscuit::GPR src) {
    as.SEXTH(dest, src);
}

std::pair<biscuit::GPR, bool> Recompiler::getCondNoInvert(int cond) {
    switch (cond & 0xF) {
    case 0:
        return {flag(X86_REF_OF), false};
    case 1: {
        return {flag(X86_REF_OF), true};
    }
    case 2:
        return {flag(X86_REF_CF), false};
    case 3: {
        return {flag(X86_REF_CF), true};
    }
    case 4:
        return {flag(X86_REF_ZF), false};
    case 5: {
        return {flag(X86_REF_ZF), true};
    }
    case 6: {
        biscuit::GPR cond = scratch();
        as.OR(cond, flag(X86_REF_CF), flag(X86_REF_ZF));
        return {cond, false};
    }
    case 7: {
        biscuit::GPR cond = scratch();
        as.OR(cond, flag(X86_REF_CF), flag(X86_REF_ZF));
        return {cond, true};
    }
    case 8:
        return {flag(X86_REF_SF), false};
    case 9: {
        return {flag(X86_REF_SF), true};
    }
    case 10:
        return {flag(X86_REF_PF), false};
    case 11: {
        biscuit::GPR pf = flag(X86_REF_PF);
        return {pf, true};
    }
    case 12: {
        biscuit::GPR cond = scratch();
        as.XOR(cond, flag(X86_REF_SF), flag(X86_REF_OF));
        return {cond, false};
    }
    case 13: {
        biscuit::GPR cond = scratch();
        as.XOR(cond, flag(X86_REF_SF), flag(X86_REF_OF));
        return {cond, true};
    }
    case 14: {
        biscuit::GPR cond = scratch();
        as.XOR(cond, flag(X86_REF_SF), flag(X86_REF_OF));
        as.OR(cond, cond, flag(X86_REF_ZF));
        return {cond, false};
    }
    case 15: {
        biscuit::GPR cond = scratch();
        as.XOR(cond, flag(X86_REF_SF), flag(X86_REF_OF));
        as.OR(cond, cond, flag(X86_REF_ZF));
        return {cond, true};
    }
    }

    UNREACHABLE();
    return {x0, false};
}

biscuit::GPR Recompiler::getCond(int cond) {
    auto [reg, needs_invert] = getCondNoInvert(cond);
    if (needs_invert) {
        if (ScratchAllocator::isScratch(reg)) {
            as.XORI(reg, reg, 1);
        } else {
            biscuit::GPR temp = scratch();
            as.XORI(temp, reg, 1);
            return temp;
        }
    }
    return reg;
}

bool Recompiler::canSkipTso() const {
    return g_is_single_thread || Extensions::TSO || (g_config.no_tso_stack && compile_state.instruction_on_stack && !g_config.paranoid);
}

bool Recompiler::needsTsoFence() const {
    return !canSkipTso() && (g_config.always_tso || (g_config.volatile_metadata && g_volatile.AdrIsVolatile(compile_state.rip)));
}

bool Recompiler::needsTsoStoreFence() const {
    return needsTsoFence() || (g_config.only_store_tso && !canSkipTso());
}

void Recompiler::readMemory(biscuit::GPR dest, biscuit::GPR address, i64 offset, x86_size_e size) {
    // Warning: Don't change the LBU->LB etc. here, they must zero extend
    switch (size) {
    case X86_SIZE_BYTE: {
        as.LBU(dest, offset, address);
        break;
    }
    case X86_SIZE_WORD: {
        as.LHU(dest, offset, address);
        break;
    }
    case X86_SIZE_DWORD: {
        as.LWU(dest, offset, address);
        break;
    }
    case X86_SIZE_QWORD: {
        as.LD(dest, offset, address);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    if (needsTsoFence()) {
        as.FENCE(FenceOrder::R, FenceOrder::RW);
    }
}

void Recompiler::readMemorySigned(biscuit::GPR dest, biscuit::GPR address, i64 offset, x86_size_e size) {
    switch (size) {
    case X86_SIZE_BYTE: {
        as.LB(dest, offset, address);
        break;
    }
    case X86_SIZE_WORD: {
        as.LH(dest, offset, address);
        break;
    }
    case X86_SIZE_DWORD: {
        as.LW(dest, offset, address);
        break;
    }
    case X86_SIZE_QWORD: {
        as.LD(dest, offset, address);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    if (needsTsoFence()) {
        as.FENCE(FenceOrder::R, FenceOrder::RW);
    }
}

void Recompiler::readMemory(biscuit::Vec vec, biscuit::GPR address, int size) {
    switch (size) {
    case 8: {
        setVectorState(SEW::E8, 1);
        as.VLE8(vec, address); // These won't need to be patched as they can't be unaligned
        break;
    }
    case 16: {
        setVectorState(SEW::E8, 2);
        as.VLE8(vec, address);
        break;
    }
    case 32: {
        if (Extensions::Zicclsm && compile_state.block_state.sew == SEW::E32 && compile_state.block_state.vlen == 1 &&
            compile_state.block_state.grouping == LMUL::M1) {
            as.VLE32(vec, address);
        } else {
            setVectorState(SEW::E8, 4);
            as.VLE8(vec, address);
        }
        break;
    }
    case 64: {
        if (Extensions::Zicclsm && compile_state.block_state.sew == SEW::E64 && compile_state.block_state.vlen == 1 &&
            compile_state.block_state.grouping == LMUL::M1) {
            as.VLE64(vec, address);
        } else {
            setVectorState(SEW::E8, 8);
            as.VLE8(vec, address);
        }
        break;
    }
    case 128:
    case 256: {
        if (!canUseVectorState(size)) {
            setVectorState(SEW::E8, size / 8);
        }
        switch (compile_state.block_state.sew) {
        case SEW::E8: {
            as.VLE8(vec, address);
            break;
        }
        case SEW::E16: {
            as.VLE16(vec, address);
            break;
        }
        case SEW::E32: {
            as.VLE32(vec, address);
            break;
        }
        case SEW::E64: {
            as.VLE64(vec, address);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

void Recompiler::writeMemory(biscuit::GPR src, biscuit::GPR address, i64 offset, x86_size_e size) {
    if (needsTsoStoreFence()) {
        as.FENCE(FenceOrder::RW, FenceOrder::W);
    }

    switch (size) {
    case X86_SIZE_BYTE: {
        as.SB(src, offset, address);
        break;
    }
    case X86_SIZE_WORD: {
        as.SH(src, offset, address);
        break;
    }
    case X86_SIZE_DWORD: {
        as.SW(src, offset, address);
        break;
    }
    case X86_SIZE_QWORD: {
        as.SD(src, offset, address);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

x86_size_e Recompiler::zydisToSize(ZyanU8 size) {
    switch (size) {
    case 8:
        return X86_SIZE_BYTE;
    case 16:
        return X86_SIZE_WORD;
    case 32:
        return X86_SIZE_DWORD;
    case 64:
        return X86_SIZE_QWORD;
    case 80:
        return X86_SIZE_ST;
    case 128:
        return X86_SIZE_XMM;
    default:
        UNREACHABLE();
        return X86_SIZE_BYTE;
    }
}

void Recompiler::repPrologue(Label* loop_end, biscuit::GPR rcx) {
    // Signal handling would get tricky if we had to account for this looping mess of an instruction
    as.BEQZ(rcx, loop_end);
}

void Recompiler::repEpilogue(Label* loop_body, biscuit::GPR rcx) {
    as.ADDI(rcx, rcx, -1);
    as.BNEZ(rcx, loop_body);
}

void Recompiler::repzEpilogue(Label* loop_body, Label* loop_end, biscuit::GPR rcx, bool is_repz) {
    as.ADDI(rcx, rcx, -1);
    as.BEQZ(rcx, loop_end);

    if (is_repz) {
        biscuit::GPR zf = flag(X86_REF_ZF);
        as.BNEZ(zf, loop_body);
    } else {
        biscuit::GPR zf = flag(X86_REF_ZF);
        as.BEQZ(zf, loop_body);
    }
}

void Recompiler::sext(biscuit::GPR dst, biscuit::GPR src, x86_size_e size) {
    switch (size) {
    case X86_SIZE_BYTE: {
        sextb(dst, src);
        break;
    }
    case X86_SIZE_WORD: {
        sexth(dst, src);
        break;
    }
    case X86_SIZE_DWORD: {
        as.ADDIW(dst, src, 0);
        break;
    }
    case X86_SIZE_QWORD: {
        as.MV(dst, src);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

biscuit::GPR Recompiler::getFlags() {
    biscuit::GPR reg = scratch();
    biscuit::GPR temp = scratch();
    biscuit::GPR cf = flag(X86_REF_CF);
    biscuit::GPR pf = flag(X86_REF_PF);
    biscuit::GPR af = flag(X86_REF_AF);
    biscuit::GPR zf = flag(X86_REF_ZF);
    biscuit::GPR sf = flag(X86_REF_SF);
    biscuit::GPR of = flag(X86_REF_OF);
    as.LBU(temp, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());
    as.SLLI(temp, temp, 10);
    as.SLLI(reg, of, 11);
    as.OR(reg, reg, temp);
    as.SLLI(temp, sf, 7);
    as.OR(reg, reg, temp);
    as.SLLI(temp, zf, 6);
    as.OR(reg, reg, temp);
    as.SLLI(temp, af, 4);
    as.OR(reg, reg, temp);
    as.SLLI(temp, pf, 2);
    as.OR(reg, reg, temp);
    as.OR(reg, reg, cf);
    as.ORI(reg, reg, 0b10);  // bit 1 always set in flags
    as.ORI(reg, reg, 0x200); // IE bit
    as.LBU(temp, offsetof(ThreadState, cpuid_bit), Allocations::threadStatePointer());
    as.SLLI(temp, temp, 21);
    as.OR(reg, reg, temp);
    as.LBU(temp, offsetof(ThreadState, ac_bit), Allocations::threadStatePointer());
    as.SLLI(temp, temp, 18);
    as.OR(reg, reg, temp);
    as.LBU(temp, offsetof(ThreadState, ctx.tf), Allocations::threadStatePointer());
    as.SLLI(temp, temp, 8);
    as.OR(reg, reg, temp);
    as.LBU(temp, offsetof(ThreadState, ctx.rf), Allocations::threadStatePointer());
    as.SLLI(temp, temp, 16);
    as.OR(reg, reg, temp);
    popScratch();
    return reg;
}

biscuit::GPR Recompiler::getTOP() {
    biscuit::GPR top = scratch();
    as.LBU(top, offsetof(ThreadState, ctx.fpu_top), Allocations::threadStatePointer());
    return top;
}

biscuit::FPR Recompiler::getST(int index, bool dirty, bool convert_to_64_bit) {
    if (compile_state.x87_cache.x87[index].loaded) {
        biscuit::FPR reg = compile_state.x87_cache.x87[index].reg;
        if (g_config.reduced_precision >= 2 && convert_to_64_bit) {
            markX87RegAs64Bit(reg);
        }
        return reg;
    }

    // The ST in memory needs to adjust for the regs we have pushed but not yet
    // written back
    // For example, if we load 2 regs, then access ST2, in memory this ST2
    // will be ST0 (the ST at the top)
    biscuit::GPR address = scratch();
    biscuit::GPR top = getTOP();
    ASSERT(index - compile_state.pushed_this_block >= 0); // negative wouldn't make sense as it would be cached
    if (index - compile_state.pushed_this_block != 0) {
        as.ADDI(top, top, index - compile_state.pushed_this_block);
        as.ANDI(top, top, 0b111);
    }
    // Quick multiply by sizeof(Float80)
    as.SH2ADD(top, top, top);
    as.SLLI(top, top, 1);
    static_assert(sizeof(ThreadState::ctx.st[0]) == sizeof(Float80) && sizeof(Float80) == 10);
    as.ADD(address, top, Allocations::threadStatePointer());
    as.FLD(compile_state.x87_cache.x87[index].reg, offsetof(ThreadState, ctx.st), address);

    popScratch();
    popScratch();

    compile_state.x87_cache.x87[index].loaded = true;
    compile_state.x87_cache.x87[index].dirty = dirty;
    return compile_state.x87_cache.x87[index].reg;
}

biscuit::FPR Recompiler::getST(ZydisDecodedOperand* operand, bool dirty, bool convert_to_64_bit) {
    if (operand->type == ZYDIS_OPERAND_TYPE_REGISTER) {
        ASSERT(operand->reg.value >= ZYDIS_REGISTER_ST0 && operand->reg.value <= ZYDIS_REGISTER_ST7);
        return getST(operand->reg.value - ZYDIS_REGISTER_ST0, dirty, convert_to_64_bit);
    } else if (operand->type == ZYDIS_OPERAND_TYPE_MEMORY) {
        switch (operand->size) {
        case 32: {
            biscuit::FPR st = scratchFPR();
            biscuit::GPR address;
            i64 offset;
            address = leaOffset(operand, offset);
            as.FLW(st, offset, address);
            if (convert_to_64_bit) {
                as.FCVT_D_S(st, st);
            }
            return st;
        }
        case 64: {
            biscuit::FPR st = scratchFPR();
            biscuit::GPR address;
            i64 offset;
            address = leaOffset(operand, offset);
            as.FLD(st, offset, address);
            return st;
        }
        case 80: {
            UNREACHABLE();
            return ft0;
        }
        default: {
            UNREACHABLE();
            return f0;
        }
        }
    } else {
        UNREACHABLE();
        return f0;
    }
}

void Recompiler::setST(int index, biscuit::FPR st, bool is32bit) {
    biscuit::FPR stN = getST(index, true, false);
    if (stN != st) {
        as.FMV_D(stN, st);
        setX87RegPrecision(stN, is32bit);
    } else if (is32bit) {
        markX87RegAs32Bit(stN);
    } else {
        markX87RegAs64Bit(stN);
    }
}

void Recompiler::setST(ZydisDecodedOperand* operand, biscuit::FPR value, bool is32bit) {
    if (operand->type == ZYDIS_OPERAND_TYPE_REGISTER) {
        ASSERT(operand->reg.value >= ZYDIS_REGISTER_ST0 && operand->reg.value <= ZYDIS_REGISTER_ST7);
        return setST(operand->reg.value - ZYDIS_REGISTER_ST0, value, is32bit);
    } else if (operand->type == ZYDIS_OPERAND_TYPE_MEMORY) {
        switch (operand->size) {
        case 32: {
            biscuit::FPR temp = value;
            biscuit::GPR address;
            if (!is32bit) {
                temp = scratchFPR();
                as.FCVT_S_D(temp, value);
            }
            i64 offset;
            address = leaOffset(operand, offset);
            as.FSW(temp, offset, address);
            break;
        }
        case 64: {
            biscuit::GPR address;
            if (is32bit) {
                biscuit::FPR temp = scratchFPR();
                as.FCVT_D_S(temp, value);
                value = temp;
            }
            i64 offset;
            address = leaOffset(operand, offset);
            as.FSD(value, offset, address);
            break;
        }
        case 80: {
            biscuit::GPR address = lea(operand, false);
            writebackState();
            as.MV(a0, address);
            if (is32bit) {
                as.FCVT_D_S(fa0, value);
            } else {
                as.FMV_D(fa0, value);
            }
            callPointer(offsetof(ThreadState, f64_to_80_mem));
            restoreState();
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
    } else {
        UNREACHABLE();
    }
}

void Recompiler::setTOP(biscuit::GPR new_top) {
    as.SB(new_top, offsetof(ThreadState, ctx.fpu_top), Allocations::threadStatePointer());
}

u32 Recompiler::patchedBlockEntryWord() {
    u32 storage;
    Assembler tas((u8*)&storage, 4);
    static_assert(ScratchAllocator::isScratch(t4));
    static_assert(ScratchAllocator::isScratch(ra));
    // It is important we use two compressed instructions here
    // Previously we would use two non-compressed instructions
    // But there's the scenario of one thread being about to run the second instruction
    // and another thread invalidating the block. In that case only the second instruction would be run
    // and jump to a bogus place. By being two compressed instructions and ensuring the first instruction
    // of a block (the safepoint) is a 4-byte instruction, either the first instruction of the block executes
    // or the two invalidation instructions execute, there's no in-between
    // We would prefer to load the literal from ThreadState or AUIPC like before, but compressed can't do that
    // so we use C.LDSP here
    tas.C_LDSP(t4, offsetof(felix86_frame, invalidate_caller_thunk_ptr));
    tas.C_JALR(t4); // ra is used in invalidate_caller_thunk
    return storage;
}

bool Recompiler::patchBlockEntry(u64 host_address) {
    u32* address = (u32*)host_address;
    ASSERT(((u64)address & 0x3) == 0);
    const u32 word = patchedBlockEntryWord();
    return __atomic_exchange_n(address, word, __ATOMIC_SEQ_CST) != word;
}

void Recompiler::patchLoopHeads(const BlockMetadata* block, u64 code) {
    u32 safepoint;
    Assembler tas((u8*)&safepoint, 4);
    tas.LD(x0, (i32)Safepoint::LoopHead, Allocations::threadStatePointer());
    const u32 word = patchedBlockEntryWord();
    u64 host_address = code;
    for (u32 i = 0; i < block->count; i++) {
        // On the first instruction, skip the entry safepoint to check for a loop head safepoint
        const u64 rip = i == 0 ? code + sizeof(u32) : host_address;
        const bool aligned = (rip & 0x3) == 0;
        const bool is_loop_head = aligned && __atomic_load_n((u32*)rip, __ATOMIC_RELAXED) == safepoint;
        if (is_loop_head) {
            __atomic_store_n((u32*)rip, word, __ATOMIC_SEQ_CST);
        }
        host_address += block->translation_sizes[i].riscv_instructions_size;
    }
}

bool Recompiler::isBlockEntryPatched(u64 host_address) {
    return __atomic_load_n((u32*)host_address, __ATOMIC_ACQUIRE) == patchedBlockEntryWord();
}

bool Recompiler::shouldSelfValidate(u64 start, u64 end) {
    return g_mapper->is_smc_hot(start, end);
}

void Recompiler::addSmcHit(u64 rip) {
    g_mapper->add_smc_hit(rip & ~0xFFFull);
}

void Recompiler::emitSelfValidation(biscuit::Label* expected_bytes) {
    OptimizationGuard guard(as, optimization_guard_counter);
    biscuit::GPR remaining = scratch();
    biscuit::GPR count = scratch();
    biscuit::GPR address_block = scratch();
    biscuit::GPR address_bytes = scratch();
    biscuit::Vec block_bytes = scratchVecM2();
    biscuit::Vec compiled_bytes = scratchVecM2();
    biscuit::Vec not_equal = scratchVec();
    ASSERT(remaining != t5 && count != t5 && address_block != t5 && address_bytes != t5);

    Label loop, mismatch, valid;
    as.MV(address_block, Allocations::RIP());
    as.LILabel(address_bytes, expected_bytes);
    as.LWU(remaining, -4, address_bytes);
    as.Bind(&loop);
    as.VSETVLI(count, remaining, SEW::E8, LMUL::M2);
    as.VLE8(block_bytes, address_block);
    as.VLE8(compiled_bytes, address_bytes);
    as.VMSNE(not_equal, block_bytes, compiled_bytes);
    as.ADD(address_block, address_block, count);
    as.ADD(address_bytes, address_bytes, count);
    as.SUB(remaining, remaining, count);
    as.VPOPC(count, not_equal);
    as.BNEZ(count, &mismatch);
    as.BEQZ(remaining, &valid);
    as.J(&loop);

    as.Bind(&mismatch);
    const i64 offset = (i64)(getBlockStart() + 4) - (i64)as.GetCursorPointer();
    ASSERT(IsValid2GBImm(offset));
    const auto hi20 = static_cast<int32_t>(((static_cast<uint32_t>(offset) + 0x800) >> 12) & 0xFFFFF);
    const auto lo12 = static_cast<int32_t>(offset << 20) >> 20;
    as.AUIPC(ra, hi20);
    as.ADDI(ra, ra, lo12);
    as.LD(t4, offsetof(felix86_frame, invalidate_caller_thunk_ptr), sp);
    as.JR(t4);
    as.Bind(&valid);

    resetVectorState();
    resetScratch();
}

void Recompiler::lockCodeCachesBeforeFork() {
    CodeCache* shared = g_process_globals.shared_code_cache;
    if (shared) {
        shared->lockBeforeFork();
    }
    if (private_cache) {
        private_cache->lockBeforeFork();
    }
}

void Recompiler::unlockCodeCachesAfterFork() {
    if (private_cache) {
        private_cache->unlockAfterFork();
    }
    CodeCache* shared = g_process_globals.shared_code_cache;
    if (shared) {
        shared->unlockAfterFork();
    }
}

void Recompiler::invalidateRangeGlobal(u64 start, u64 end, const char* reason, InvalidationKind kind) {
    // Get all the pages in this range, search all thread states for these pages, invalidate the blocks in those pages
    auto states_guard = g_process_globals.states_lock.lock();
    start &= ~0xFFFull;
    end = (end + 0xFFF) & ~0xFFFull;
    g_mapper->bump_smc(start, end);
    u64 min = UINT64_MAX;
    u64 max = 0;
    u64 blocks = 0;
    std::vector<u64> smc_pages;
    auto invalidate = [&](CodeCache* cache) {
        int count = cache->invalidateRange(start, end, kind, smc_pages);
        if (count == 0) {
            return;
        }

        blocks += count;
        min = std::min(min, (u64)cache->getBlockArea());
        max = std::max(max, (u64)cache->getBlockArea() + cache->getBlockAreaSize());
    };

    CodeCache* shared = g_process_globals.shared_code_cache;
    if (shared) {
        invalidate(shared);
    }

    for (ThreadState* state : g_process_globals.states) {
        CodeCache* private_code_cache = state->recompiler->getPrivateCodeCache();
        if (private_code_cache) {
            invalidate(private_code_cache);
        }
    }

    if (kind == InvalidationKind::Reset) {
        g_mapper->reset_smc_hits(start, end);
    } else {
        // Remove duplicate entries across ThreadStates
        std::sort(smc_pages.begin(), smc_pages.end());
        smc_pages.erase(std::unique(smc_pages.begin(), smc_pages.end()), smc_pages.end());
        g_mapper->add_smc_hits(smc_pages);
    }

    if (blocks > 0) {
        if (g_config.print_invalidations) {
            WARN("Invalidated %lu blocks for reason: %s", blocks, reason);
        }
        // Flush the entire affected range in one syscall
        flush_icache_global(min, max);
    }
}

biscuit::FPR Recompiler::pushX87() {
    if (compile_state.x87_cache.x87[7].loaded) {
        WARN("Pushing while ST7 was previously used in block");
    }

    std::rotate(compile_state.x87_cache.x87.begin(), compile_state.x87_cache.x87.end() - 1, compile_state.x87_cache.x87.end());

    compile_state.pushed_this_block++;
    compile_state.x87_cache.x87[0].loaded = true;
    compile_state.x87_cache.x87[0].dirty = true;
    compile_state.x87_cache.x87[0].modify_tag = true;
    compile_state.x87_cache.x87[0].is32bit = false;
    return compile_state.x87_cache.x87[0].reg;
}

void Recompiler::popX87() {
    if (compile_state.pushed_this_block > 0) {
        compile_state.pushed_this_block--;
    } else {
        // Popping more than we push, needs manual top/ftw adjustment
        biscuit::GPR ftw = scratch();
        biscuit::GPR top = getTOP();

        as.LBU(ftw, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
        as.BCLR(ftw, ftw, top);
        as.SB(ftw, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());

        as.ADDI(top, top, 1);
        as.ANDI(top, top, 0b111);
        setTOP(top);

        popScratch();
        popScratch();
    }

    compile_state.x87_cache.x87[0].loaded = false;
    compile_state.x87_cache.x87[0].dirty = false;
    compile_state.x87_cache.x87[0].modify_tag = false;
    compile_state.x87_cache.x87[0].is32bit = false;

    std::rotate(compile_state.x87_cache.x87.begin(), compile_state.x87_cache.x87.begin() + 1, compile_state.x87_cache.x87.end());
}

// Move from x87 registers to MMX registers and switch the x87_state flag
void Recompiler::switchToMMX() {
    // Per the manual, MMX instructions set the TOP to 0
    setTOP(x0);

    biscuit::GPR val = scratch();
    as.LI(val, (int)x87State::MMX);
    as.SB(val, offsetof(ThreadState, ctx.x87_state), Allocations::threadStatePointer());
    popScratch();

    compile_state.block_state.x87_state = x87State::MMX;
}

void Recompiler::switchToX87() {
    biscuit::GPR val = scratch();
    as.LI(val, (int)x87State::x87);
    as.SB(val, offsetof(ThreadState, ctx.x87_state), Allocations::threadStatePointer());
    popScratch();

    compile_state.block_state.x87_state = x87State::x87;
}

void Recompiler::storeReturnTarget(biscuit::GPR return_address, u64 return_rip, biscuit::Label* return_target, bool mode32) {
    static_assert(address_cache_offset % sizeof(AddressCacheEntry) == 0);
    static_assert(sizeof(AddressCacheEntry) == 16 && offsetof(AddressCacheEntry, host) == 0 && offsetof(AddressCacheEntry, guest) == 8);
    OptimizationGuard guard(as, optimization_guard_counter);
    const u64 index = return_rip & ((1ull << address_cache_bits) - 1);
    const i64 offset = (i64)(index * sizeof(AddressCacheEntry)) - (i64)address_cache_offset;
    const i32 lo12 = (i32)(((offset & 0xFFF) ^ 0x800) - 0x800);
    const i64 hi = offset - lo12;
    ASSERT(lo12 + 8 <= 2047 && (hi & 0xFFF) == 0 && IsValid2GBImm(hi));
    biscuit::GPR entry = scratch();
    biscuit::GPR value = scratch();
    as.LUI(entry, (u32)((hi >> 12) & 0xFFFFF));
    as.ADD(entry, entry, Allocations::threadStatePointer());
    as.LILabel(value, return_target);
    as.SD(value, lo12, entry);
    if (mode32) {
        as.NOT(value, return_address);
        as.SD(value, lo12 + 8, entry);
    } else {
        as.SD(return_address, lo12 + 8, entry);
    }
    popScratch();
    popScratch();
}

void Recompiler::addressCacheLookup(biscuit::GPR guest_address, void on_hit(Assembler&, biscuit::GPR), bool mode32, bool use_ra) {
    CommonEmit::addressCacheLookup(as, compile_state.scratches, guest_address, on_hit, mode32, use_ra);
    compile_state.cached_lea = x0;
    compile_state.cached_lea_operand = nullptr;
}
