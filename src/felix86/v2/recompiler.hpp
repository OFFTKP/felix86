#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <Zydis/Utils.h>
#include "Zydis/Decoder.h"
#include "biscuit/assembler.hpp"
#include "biscuit/registers.hpp"
#include "felix86/common/config.hpp"
#include "felix86/common/frame.hpp"
#include "felix86/common/state.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/common/zydis_types.hpp"
#include "felix86/v2/allocations.hpp"
#include "felix86/v2/code_cache.hpp"
#include "felix86/v2/optimizer.hpp"
#include "felix86/v2/scratch_allocator.hpp"
#include "felix86/v2/shared_code_cache.hpp"

#define FELIX86_HINT_GP 0x86
#define FELIX86_HINT_INT_GP 0x1d
#define FELIX86_HINT_DIVZERO 0xd0
#define FELIX86_HINT_INT3 0xc3
#define FELIX86_HINT_INT1 0xf1
#define FELIX86_HINT_UD2 0xd2
#define FELIX86_HINT_TF 0x7f

constexpr u64 staging_buffer_size = 256 * 1024;

constexpr int scan_ahead_count = 64;
constexpr int scan_ahead_budget = 512;
constexpr int scan_ahead_depth = 2;

enum class SequenceResult {
    Compiled,
    Modified,
    Overran,
    SideExitOutOfRange,
    // We predict what the instruction widths will be like (because we don't know until we emit the code)
    // and if our prediction breaks we need to try to compile again
    WidthsMisprediction,
    SegmentRetired,
};

struct AllocatedX87Reg {
    biscuit::FPR reg;
    bool loaded = false;
    bool dirty = false;
    bool modify_tag = false;
    bool is32bit = false;
};

struct AllocatedMMXReg {
    biscuit::Vec reg;
    bool loaded = false;
    bool dirty = false;
};

struct X87RegCache {
    std::array<AllocatedX87Reg, 8> x87{};
    std::array<AllocatedMMXReg, 8> mmx{};

    X87RegCache() {
        for (int i = 0; i < 8; i++) {
            x87[i].reg = biscuit::FPR(biscuit::ft0.Index() + i);
            mmx[i].reg = biscuit::Vec(biscuit::v8.Index() + i);
        }
    }

    void reset() {
        for (int i = 0; i < 8; i++) {
            x87[i].loaded = false;
            x87[i].dirty = false;
            x87[i].modify_tag = false;
            x87[i].is32bit = false;
            mmx[i].loaded = false;
            mmx[i].dirty = false;
        }
    }

    bool isReset() const {
        for (int i = 0; i < 8; i++) {
            if (x87[i].loaded || x87[i].dirty || x87[i].modify_tag || x87[i].is32bit || mmx[i].loaded || mmx[i].dirty) {
                return false;
            }
        }
        return true;
    }

    AllocatedX87Reg& loadedEntry(biscuit::FPR reg) {
        for (auto& entry : x87) {
            if (entry.loaded && entry.reg == reg) {
                return entry;
            }
        }
        UNREACHABLE();
    }
};

enum class FlagMode {
    Default,
    AlwaysEmit,
    NeverEmit,
};

enum class BranchCond {
    EQ,
    NE,
    LTU,
    GEU,
    LT,
    GE,
    Always,
};

// This struct is for indicating within a block at which points a register contains a value of a guest register,
// and when it is just undefined. For example within a block, the register that represents RAX is not valid until it's loaded
// for the first time, and then when it's written back it becomes invalid again because it may change due to a syscall or something.
struct RegisterAccess {
    u64 address; // address where the load or writeback happened
    bool valid;  // true if loaded and potentially modified, false if written back to memory and allocated register holds garbage
};

struct ZextFacts {
    u16 below8 = 0;
    u16 below16 = 0;
    u16 below32 = 0;

    u8 width(int index) const {
        u16 bit = 1 << index;
        if (below8 & bit) {
            return 8;
        }
        if (below16 & bit) {
            return 16;
        }
        if (below32 & bit) {
            return 32;
        }
        return 64;
    }

    void set(int index, u8 width) {
        u16 bit = 1 << index;
        below8 = width <= 8 ? (below8 | bit) : (below8 & ~bit);
        below16 = width <= 16 ? (below16 | bit) : (below16 & ~bit);
        below32 = width <= 32 ? (below32 | bit) : (below32 & ~bit);
    }

    void meet(const ZextFacts& other) {
        below8 &= other.below8;
        below16 &= other.below16;
        below32 &= other.below32;
    }
};

struct BlockState {
    u64 ripreg_value;
    i16 pushpop_offset = 0;
    SEW sew = SEW::E1024;
    u8 vlen = 0;
    LMUL grouping = LMUL::M1;
    // Whether we already set ThreadState::x87_state to a value or not
    x87State x87_state = x87State::Unknown;
    bool fsrm_sse = true;
    bool v0_has_mask = false;
    ZextFacts zext{};
    u16 dirty_upper_gprs = 0;
};

struct SideExit {
    biscuit::Label label;
    ptrdiff_t branch_offset;
    u64 target;
    const BlockInstruction* join;
    BlockState block_state;
    bool x87_reset;
    bool unconditional;

    bool canReach(ptrdiff_t target_offset) const {
        const ptrdiff_t distance = target_offset - branch_offset;
        return unconditional ? IsValidJTypeImm(distance) : IsValidBTypeImm(distance);
    }
};

struct CompileState {
    BlockState block_state;

    ScratchAllocator scratches;

    std::vector<BlockInstruction> instructions;
    ZydisDecodedInstruction* instruction{};
    ZydisDecodedOperand* operands{};
    u64 rip{};
    u64 instruction_index = 0;
    bool instruction_on_stack = false;
    bool block_big = false;
    u64 block_start_rip = 0;
    u64 block_start = 0;
    bool block_self_validating = false;
    u64 scan_end = 0;
    u64 lowest_rip_write = UINT64_MAX;
    bool mode32 = false;
    bool decoder_initialized = false;

    std::vector<SideExit> side_exits;
    bool superblocks_disabled = false;
    bool has_loop_heads = false;
    bool widths_mispredicted = false;
    std::vector<ZextFacts> predicted_widths;
    ZydisBookkeeping zydis_bookkeeping{};

    std::vector<LinkSite> link_sites;
    std::vector<TranslationSize> translation_sizes;
    std::vector<u16> dirty_upper_gprs;
    bool self_validating = false;
    bool track_smc = false;
    std::vector<u32> smc_trackers;

    u64 self_validating_start = 0;
    std::vector<u8> self_validating_bytes{};

    u64 deferred_fip = 0;

    biscuit::GPR cached_lea = x0;
    const ZydisDecodedOperand* cached_lea_operand{};
    i64 cached_lea_offset = 0;

    bool lock_handled = false;
    bool skip_next = false;
    int pushed_this_block = 0;

    X87RegCache x87_cache{};

    SingleStepMode single_step_mode = SingleStepMode::None;

    BlockInstruction* findInstruction(u64 rip);

    const BlockInstruction* findJoin(u64 rip);
};

// WARN: don't allocate this struct on the stack as it's quite big due to address_cache and can lead to stack overflow
struct Recompiler {
    // Relocatable means only emit position independent code
    // This is disabled by default as it is worse for performance since it also disables linking
    // But enabled for some utilities like the instruction generator so that the code is always the same
    explicit Recompiler(bool relocatable = false, bool use_shared_cache = true);
    ~Recompiler();
    Recompiler(const Recompiler&) = delete;
    Recompiler& operator=(const Recompiler&) = delete;
    Recompiler(Recompiler&&) = delete;
    Recompiler& operator=(Recompiler&&) = delete;

    u64 compile(ThreadState* state, u64 rip);

    inline Assembler& getAssembler() {
        return as;
    }

    biscuit::GPR scratch();

    biscuit::Vec scratchVec();

    biscuit::Vec scratchVecM2();

    biscuit::FPR scratchFPR();

    ZydisMnemonic decode(u64 rip, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, bool ok_to_fail = false);

    void popScratch();

    void popScratchVec();

    void popScratchFPR();

    void resetScratch();

    void resetBlockState(u64 rip);

    void resetEntryState(u64 rip);

    void resetTrackedState();

    void flushBlockState(u64 rip);

    void loadRoundingMode(bool sse);

    void loadSSERoundingMode();

    biscuit::GPR getTOP();

    void setTOP(biscuit::GPR top);

    biscuit::FPR getST(int index, bool dirty = true, bool convert_to_64_bit = true);

    biscuit::FPR getST(ZydisDecodedOperand* operand, bool dirty = true, bool convert_to_64_bit = true);

    void setST(int index, biscuit::FPR value, bool is32bit = false);

    void setST(ZydisDecodedOperand* operand, biscuit::FPR value, bool is32bit = false);

    x86_size_e getSize(const ZydisDecodedOperand* operand);

    biscuit::GPR getGPR(const ZydisDecodedOperand* operand);

    biscuit::GPR getGPR(const ZydisDecodedOperand* operand, x86_size_e size);

    biscuit::GPR getGPR(x86_ref_e ref, x86_size_e size);

    biscuit::GPR getGPR(ZydisRegister reg);

    biscuit::GPR getGPRSigned(x86_ref_e ref, x86_size_e size, bool dont_sext32 = false);

    biscuit::GPR getGPRSigned(const ZydisDecodedOperand* operand, bool dont_sext32 = false);

    bool isKnownZext(x86_ref_e ref, x86_size_e size);

    u8 knownZextWidth(x86_ref_e ref);

    u8 knownZextWidth(const ZydisDecodedOperand& operand);

    void markGPR(x86_ref_e ref, x86_size_e size, u8 known_width = 64);

    void markGPR(const ZydisDecodedOperand* operand, u8 known_width = 64);

    void markGPRJoin(x86_ref_e ref, u8 old_width);

    biscuit::Vec getVec(const ZydisDecodedOperand* operand);

    biscuit::Vec getVec(ZydisRegister reg);

    biscuit::Vec getVec(x86_ref_e ref);
    biscuit::FPR getElementFPR(ZydisDecodedOperand* operand, x86_size_e size, int element);

    void setGPR(const ZydisDecodedOperand* operand, biscuit::GPR reg, u8 known_width = 64);

    void setVec(const ZydisDecodedOperand* operand, biscuit::Vec reg);

    void setGPR(x86_ref_e ref, x86_size_e size, biscuit::GPR reg, u8 known_width = 64);

    void setGPR(ZydisRegister ref, x86_size_e size, biscuit::GPR reg, u8 known_width = 64) {
        return setGPR(zydisToRef(ref), size, reg, known_width);
    }

    void setVec(x86_ref_e ref, biscuit::Vec vec);

    biscuit::GPR lea(const ZydisDecodedOperand* operand, bool use_temp = true, biscuit::GPR forced_dst = x0, i64* offset = nullptr);

    biscuit::GPR leaOffset(const ZydisDecodedOperand* operand, i64& offset);

    void shadd(biscuit::GPR dst, biscuit::GPR base, biscuit::GPR index, u8 scale);

    void backToDispatcher(bool mode32, bool return_hint = false, bool skip_lookup = false);

    void writebackState();

    void restoreState();

    void enterDispatcher(ThreadState* state);

    void addBreakpoint(int index, u64 address);

    void clearBreakpoints();

    [[noreturn]] void exitDispatcher(felix86_frame* state);

    bool shouldEmitFlag(u64 rip, x86_ref_e ref);

    bool anyFlagNeededAfter(u64 rip, ZydisAccessedFlagsMask mask = ALL_CPUFLAGS);

    u64 getCurrentScanEnd() {
        return compile_state.scan_end;
    }

    void emitSideExit(BranchCond cond, biscuit::GPR lhs, biscuit::GPR rhs, u64 rip_true);

    bool jumpToJoin(u64 rip);

    bool isLaterInstruction(u64 target) {
        if (target <= compile_state.rip || target >= compile_state.scan_end) {
            return false;
        }
        const auto* entry =
            compile_state.findInstruction(target); // target could be in the middle of an instruction, so ensure its an actual instruction too
        return entry && entry->flow != Flow::Unreachable;
    }

    void zext(biscuit::GPR dest, biscuit::GPR src, x86_size_e size);

    u64 zextImmediate(u64 imm, ZyanU8 size);

    u64 sextImmediate(u64 imm, ZyanU8 size);

    void addi(biscuit::GPR dest, biscuit::GPR src, u64 imm);

    void andi(biscuit::GPR dest, biscuit::GPR src, u64 imm);

    void ori(biscuit::GPR dest, biscuit::GPR src, u64 imm);
    void xori(biscuit::GPR dest, biscuit::GPR src, u64 imm);

    void insertLow16(biscuit::GPR dest, biscuit::GPR value16);

    biscuit::GPR flag(x86_ref_e ref);

    void updateParity(biscuit::GPR result);

    void updateZero(biscuit::GPR result, x86_size_e size);

    void updateSign(biscuit::GPR result, x86_size_e size);

    int getBitSize(x86_size_e size);

    void jumpAndLink(u64 rip, bool mode32, bool return_hint = false, bool skip_lookup = false);

    void jumpAndLink(TaggedAddress address, bool return_hint = false, bool skip_lookup = false);

    void jumpAndLinkConditional(biscuit::GPR condition, u64 rip_true, u64 rip_false);

    void jumpAndLinkConditional(BranchCond cond, biscuit::GPR lhs, biscuit::GPR rhs, u64 rip_true, u64 rip_false);

    void linkPublishedBlock(const BlockMetadata* metadata, const PublishInfo& info);

    bool isInStagingBuffer(const u8* pointer) const {
        return pointer >= (const u8*)staging_buffer && pointer < (const u8*)staging_buffer + staging_buffer_size;
    }

    static u32 patchedBlockEntryWord();

    static bool patchBlockEntry(u64 host_address);

    static bool isBlockEntryPatched(u64 host_address);

    static void patchLoopHeads(const BlockMetadata* block, u64 code);

    static bool shouldSelfValidate(u64 start, u64 end);

    static void addSmcHit(u64 rip);

    void emitSelfValidation(biscuit::Label* expected_bytes);

    const u8* selfValidatingBytes(u64 rip, u64 length);

    void insertSafepoint(Safepoint safepoint = Safepoint::Normal);

    static void invalidateRangeGlobal(u64 start, u64 end, const char* reason, InvalidationKind kind = InvalidationKind::Reset);

    CodeCache* getPrivateCodeCache() const {
        return __atomic_load_n(&private_cache, __ATOMIC_ACQUIRE);
    }

    void lockCodeCachesBeforeFork();

    void unlockCodeCachesAfterFork();

    bool isSingleStepping() const {
        return g_config.single_step || compile_state.single_step_mode != SingleStepMode::None;
    }

    void setPendingCacheClear(ThreadState* state) {
        state->pending_cache_clear = true;
        clearAddressCache();
    }

    void exitIfPendingCacheClear();

    void storeReturnTarget(biscuit::GPR return_address, u64 return_rip, biscuit::Label* return_target, bool mode32);

    bool canPredictReturns() const {
        return g_config.return_address_hint && !relocatable && !isSingleStepping();
    }

    // TODO: move these elsewhere
    static x86_ref_e zydisToRef(ZydisRegister reg);

    static x86_size_e zydisToSize(ZydisRegister reg);

    static x86_size_e zydisToSize(ZyanU8 size);

    static constexpr x86_ref_e ymmToXmm(x86_ref_e reg) {
        ASSERT(reg >= X86_REF_YMM0 && reg <= X86_REF_YMM15);
        return x86_ref_e(X86_REF_XMM0 + (reg - X86_REF_YMM0));
    }

    biscuit::Vec allocatedVec(x86_ref_e reg) {
        switch (reg) {
        case X86_REF_XMM0 ... X86_REF_XMM15: {
            return Allocations::allocatedXMM(reg);
        }
        case X86_REF_YMM0 ... X86_REF_YMM15: {
            return Allocations::allocatedXMM(ymmToXmm(reg));
        }
        case X86_REF_MM0 ... X86_REF_MM7: {
            int index = reg - X86_REF_MM0;
            AllocatedMMXReg& entry = compile_state.x87_cache.mmx[index];
            if (entry.loaded) {
                return entry.reg;
            }

            // We don't statically allocate MMX registers because they are so rare
            // to justify loading/storing them on every VM enter/exit
            biscuit::GPR address = scratch();
            as.ADDI(address, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.st) + index * sizeof(Float80));
            setVectorState(SEW::E64, 1);
            as.VLE64(entry.reg, address);
            popScratch();
            entry.loaded = true;
            return entry.reg;
        }
        default: {
            UNREACHABLE();
            return v0;
        }
        }
    }

    void cmov(biscuit::GPR dst, biscuit::GPR true_value, biscuit::GPR false_value, biscuit::GPR cond) {
        biscuit::GPR tmp1 = scratch();
        biscuit::GPR tmp2 = scratch();
        as.CZERO_NEZ(tmp1, false_value, cond);
        as.CZERO_EQZ(tmp2, true_value, cond);
        as.OR(dst, tmp1, tmp2);
        popScratch();
        popScratch();
    }

    bool setVectorState(SEW sew, int elem_count, LMUL grouping = LMUL::M1);

    void sextb(biscuit::GPR dest, biscuit::GPR src);

    void sexth(biscuit::GPR dest, biscuit::GPR src);

    void sext(biscuit::GPR dest, biscuit::GPR src, x86_size_e size);

    biscuit::GPR getCond(int cond);

    // Return a GPR and whether it needs to be inverted
    std::pair<biscuit::GPR, bool> getCondNoInvert(int cond);

    bool canSkipTso() const;

    bool needsTsoFence() const;

    bool needsTsoStoreFence() const;

    void readMemorySigned(biscuit::GPR dest, biscuit::GPR address, i64 offset, x86_size_e size);

    void readMemory(biscuit::GPR dest, biscuit::GPR address, i64 offset, x86_size_e size);

    void readMemory(biscuit::Vec dest, biscuit::GPR address, int size);

    void writeMemory(biscuit::GPR src, biscuit::GPR address, i64 offset, x86_size_e size);

    void repPrologue(Label* loop_end, biscuit::GPR rcx);

    void repEpilogue(Label* loop_body, biscuit::GPR rcx);

    void repzEpilogue(Label* loop_body, Label* loop_end, biscuit::GPR rcx, bool is_repz);

    bool isGPR(ZydisRegister reg);

    void vsplat(biscuit::Vec vec, u64 imm);

    void vloadTopBitsMask();

    void vzeroTopBits(biscuit::Vec dst, biscuit::Vec src);

    void v0Modified() {
        compile_state.block_state.v0_has_mask = false;
    }

    bool v0HasMask() {
        return compile_state.block_state.v0_has_mask;
    }

    void setLockHandled() {
        compile_state.lock_handled = true;
    }

    biscuit::GPR getFlags();

    u64 getImmediate(ZydisDecodedOperand* operand);

    CodeCache& getCodeCache() {
        return *code_cache;
    }

    u64 getRestoreState() {
        return code_cache->getPointers().restore_state;
    }

    static void invalidateAt(ThreadState* state, u8* linked_block, u8* invalid_block);

    static void* compileNext(ThreadState* state) {
        u64 next_block = state->recompiler->getCompiledBlock(state, state->GetRip());
        ASSERT_MSG(next_block != 0, "getCompiledBlock returned null?");
        return (void*)next_block;
    }

    u64 getCompileNext(bool mode32) {
        const CodeCachePointers& pointers = code_cache->getPointers();
        return mode32 ? pointers.compile_next_32 : pointers.compile_next;
    }

    static bool isAddressable(u64 rip) {
        return (rip & ~mmap_max_addr()) == 0;
    }

    u64 getCompiledBlock(ThreadState* state, u64 rip) {
        if (state->pending_cache_clear) {
            clearCodeCache(state);
        }

        if (hasSharedCache()) {
            const bool use_private = needsPrivateCodeCache(state);
            if (use_private != isUsingPrivateCache()) {
                selectCodeCache(use_private);
            }
        }

        if (!isAddressable(rip)) {
            return code_cache->getPointers().not_mapped;
        }

        bool mode32 = state->ctx.Mode32();
        TaggedAddress address = TaggedAddress::make(rip, mode32);
        FELIX86_PROFILE_INSTANT_INCREMENT(state->thread_stats, AccumulatedCacheMissCount, 1);
        BlockMetadata* published = nullptr;
        {
            FELIX86_PROFILE_ACCUMULATION(state->thread_stats, AccumulatedCacheReadLockTime);
            published = code_cache->getPublishedBlock(address);
        }

        if (published) {
            u64 host_address = (u64)code_cache->getBlockCode(published);
            AddressCacheEntry& entry = state->getAddressCacheEntry(rip);
            entry.guest = address;
            entry.host = host_address;
            return host_address;
        }

        return compile(state, rip);
    }

    u8 stackPointerSize() {
        return compile_state.mode32 ? 4 : 8;
    }

    x86_size_e stackWidth() {
        return compile_state.mode32 ? X86_SIZE_DWORD : X86_SIZE_QWORD;
    }

    void setCurrentMode32(bool mode) {
        compile_state.mode32 = mode;
    }

    bool isMode32() {
        return compile_state.mode32;
    }

    void updateOverflowAdd(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size);

    void updateOverflowSub(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size);

    void updateOverflowAdc(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size);

    void updateOverflowSbb(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result, x86_size_e size);

    void updateCarryAdd(biscuit::GPR lhs, biscuit::GPR result, x86_size_e size);

    void updateCarrySub(biscuit::GPR lhs, biscuit::GPR rhs);

    void updateAuxiliaryAdd(biscuit::GPR lhs, biscuit::GPR result);

    void updateAuxiliarySub(biscuit::GPR lhs, biscuit::GPR rhs);

    void updateAuxiliaryAdc(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result);

    void updateAuxiliarySbb(biscuit::GPR lhs, biscuit::GPR rhs, biscuit::GPR result);

    void updateCarryAdc(biscuit::GPR dst, biscuit::GPR result, biscuit::GPR result_2, x86_size_e size);

    void clearFlag(x86_ref_e flag);

    void setFlag(x86_ref_e flag);

    void clearCodeCache(ThreadState* state);

    void clearAddressCache();

    void resetVectorState() {
        compile_state.block_state.sew = SEW::E1024;
        compile_state.block_state.vlen = 0;
        compile_state.block_state.grouping = LMUL::M1;
    }

    void callPointer(u64 offset) {
        ASSERT(offset >= offsetof(ThreadState, f64_to_80_mem));
        ASSERT(offset < offsetof(ThreadState, clear_tid_address));
        ASSERT(ScratchAllocator::isScratch(t4));
        as.LD(t4, offset, Allocations::threadStatePointer());
        as.JALR(t4);
    }

    bool isRelocatable() {
        return relocatable;
    }

    void alignLinkSite() {
        if ((u64)as.GetCursorPointer() & 0x2) {
            as.C_NOP();
        }
    }

    void callSyscallThunk() {
        ASSERT(ScratchAllocator::isScratch(t4));
        as.LD(t4, offsetof(felix86_frame, syscall_thunk_ptr), sp);
        as.JALR(t4);
    }

    bool hasSharedCache() const {
        return shared_cache != nullptr;
    }

    bool isInThunkArea(u64 pc) const {
        return (hasSharedCache() && shared_cache->isInThunkArea(pc)) || (private_cache && private_cache->isInThunkArea(pc));
    }

    void pushCalltrace() {
        if (g_config.calltrace) {
            ASSERT(ScratchAllocator::isScratch(t4));
            writebackState();
            as.LI(t4, (u64)push_calltrace);
            as.MV(a0, Allocations::threadStatePointer());
            as.LI(a1, compile_state.rip);
            as.JALR(t4);
            restoreState();
        }
    }

    void popCalltrace() {
        if (g_config.calltrace) {
            ASSERT(ScratchAllocator::isScratch(t4));
            writebackState();
            as.LI(t4, (u64)pop_calltrace);
            as.MV(a0, Allocations::threadStatePointer());
            as.JALR(t4);
            restoreState();
        }
    }

    u8* getCursor() const {
        return (u8*)as.GetCursorPointer();
    }

    void rewindStagingBuffer() {
        as.RewindBuffer();
    }

    void disableSuperblocks() {
        compile_state.superblocks_disabled = true;
    }

    bool isInJitCode(u64 pc) const {
        return code_cache->isInUsedArea(pc);
    }

    static bool isXMM(x86_ref_e ref) {
        return ref >= X86_REF_XMM0 && ref <= X86_REF_XMM15;
    }

    static bool isMM(x86_ref_e ref) {
        return ref >= X86_REF_MM0 && ref <= X86_REF_MM7;
    }

    static bool isYMM(x86_ref_e ref) {
        return ref >= X86_REF_YMM0 && ref <= X86_REF_YMM15;
    }

    // return true if SEW and VL add up to 128 bits
    bool isCurrentLength128() {
        switch (compile_state.block_state.grouping) {
        case LMUL::M1: {
            break;
        }
        case LMUL::MF2: {
            if (Extensions::VLEN / 2 < 128) {
                return false;
            }
            break;
        }
        default: {
            return false;
        }
        }

        switch (compile_state.block_state.sew) {
        case biscuit::SEW::E64: {
            return compile_state.block_state.vlen == 2;
        }
        case biscuit::SEW::E32: {
            return compile_state.block_state.vlen == 4;
        }
        case biscuit::SEW::E16: {
            return compile_state.block_state.vlen == 8;
        }
        case biscuit::SEW::E8: {
            return compile_state.block_state.vlen == 16;
        }
        default: {
            break;
        }
        }

        return false;
    }

    // Return true if SEW and VL add up to 256 bits
    bool isCurrentLength256() {
        if (compile_state.block_state.grouping != LMUL::M1) {
            return false;
        }

        switch (compile_state.block_state.sew) {
        case biscuit::SEW::E64: {
            return compile_state.block_state.vlen == 4;
        }
        case biscuit::SEW::E32: {
            return compile_state.block_state.vlen == 8;
        }
        case biscuit::SEW::E16: {
            return compile_state.block_state.vlen == 16;
        }
        case biscuit::SEW::E8: {
            return compile_state.block_state.vlen == 32;
        }
        default: {
            break;
        }
        }

        return false;
    }

    bool canUseVectorState(int size) {
        if (!Extensions::Zicclsm && compile_state.block_state.sew != SEW::E8) {
            return false;
        }
        return size == 256 ? isCurrentLength256() : isCurrentLength128();
    }

    // Returns whether the compilation succeeded (fails if SMC happens during compilation)
    SequenceResult compileSequence(bool mode32, u64 rip, u64* protect_end);

    void compileInstruction(ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, u64 rip);

    void setFlagMode(FlagMode mode) {
        flag_mode = mode;
    }

    std::deque<u64>& getCalltrace() {
        return calltrace;
    }

    biscuit::FPR pushX87();

    void popX87();

    void flushX87();

    void resetX87() {
        compile_state.x87_cache.reset();
        compile_state.pushed_this_block = 0;
        compile_state.deferred_fip = 0;
    }

    bool isX87Reset() const {
        return compile_state.x87_cache.isReset() && compile_state.pushed_this_block == 0 && compile_state.deferred_fip == 0;
    }

    void markX87RegAs32Bit(biscuit::FPR reg) {
        compile_state.x87_cache.loadedEntry(reg).is32bit = true;
    }

    void markX87RegAs64Bit(biscuit::FPR reg) {
        AllocatedX87Reg& entry = compile_state.x87_cache.loadedEntry(reg);
        if (entry.is32bit) {
            as.FCVT_D_S(reg, reg);
        }
        entry.is32bit = false;
    }

    void setX87RegPrecision(biscuit::FPR reg, bool is32bit) {
        compile_state.x87_cache.loadedEntry(reg).is32bit = is32bit;
    }

    bool isX87Reg32Bit(biscuit::FPR reg) {
        return compile_state.x87_cache.loadedEntry(reg).is32bit;
    }

    void switchToMMX();

    void switchToX87();

    u64 getCurrentRip() const {
        return compile_state.rip;
    }

    u64 getBlockStart() const {
        return compile_state.block_start;
    }

    const std::vector<TranslationSize>& getTranslationSizes() const {
        return compile_state.translation_sizes;
    }

    void setFsrmSSE(bool is_sse) {
        compile_state.block_state.fsrm_sse = is_sse;
    }

    bool isFsrmSSE() {
        return compile_state.block_state.fsrm_sse;
    }

    void skipNext();

    u64 getCurrentRipregValue() {
        return compile_state.block_state.ripreg_value;
    }

    void setCurrentRipregValue(u64 value) {
        compile_state.block_state.ripreg_value = value;
    }

    std::optional<std::pair<ZydisDecodedInstruction*, ZydisDecodedOperand*>> getNextInstruction();

    i16 getCurrentPushpopOffset() {
        return compile_state.block_state.pushpop_offset;
    }

    void setCurrentPushpopOffset(i16 value) {
        compile_state.block_state.pushpop_offset = value;
    }

    void flushPushpop() {
        i16 pushpop_offset = getCurrentPushpopOffset();
        if (pushpop_offset != 0) {
            ASSERT(IsValidSigned12BitImm(pushpop_offset));
            setCurrentPushpopOffset(0);
            biscuit::GPR rsp = getGPR(X86_REF_RSP, stackWidth());
            as.ADDI(rsp, rsp, pushpop_offset);
            setGPR(X86_REF_RSP, stackWidth(), rsp);
        }
    }

    void addressCacheLookup(biscuit::GPR guest_address, void on_hit(Assembler&, biscuit::GPR), bool mode32, bool use_ra = false);

    i64 interruptibleSyscall(u64* signals, u64 nr, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5, u64 arg6) {
        const CodeCachePointers& pointers = code_cache->getPointers();
        ASSERT(pointers.interruptible_syscall);
        return pointers.interruptible_syscall(signals, nr, arg1, arg2, arg3, arg4, arg5, arg6);
    }

    bool isInInterruptibleSyscall(u64 pc) {
        const CodeCachePointers& pointers = code_cache->getPointers();
        return pc >= (u64)pointers.interruptible_syscall && pc <= pointers.interruptible_syscall_ecall;
    }

    u64 getInterruptibleSyscallEintrAddress() {
        return code_cache->getPointers().interruptible_syscall_eintr;
    }

    bool isInNotMappedOrNotReadThunk(u64 pc) {
        const auto& pointers = code_cache->getPointers();
        return pc == pointers.not_mapped || pc == pointers.not_read;
    }

    bool isInNotExecThunk(u64 pc) {
        return pc == code_cache->getPointers().not_exec;
    }

    bool isInBadAddressThunk(u64 pc) {
        return isInNotMappedOrNotReadThunk(pc) || isInNotExecThunk(pc);
    }

private:
    SequenceResult compileSequenceAttempt(bool mode32, u64 rip, u64* protect_end, unsigned attempt);

    bool scanAhead(u64 rip);

    bool discoverInstructions(u64 rip, bool& superblocks);

    void analyzeFlags(bool scan_branches);

    void markLoopHeads(bool superblocks);

    u32 scanBranchFlags(const BlockInstruction& branch, int& instrs_left);

    BlockMetadata* publishBlock(PublishInfo& info, u64 protect_end);

    static void writeDirectLink(u8* location, u64 target, bool return_link);

    static void emitDispatcherExit(Assembler& as, bool mode32, bool return_hint, bool skip_lookup);

    static void writeDispatcherExit(u8* location, bool mode32, bool return_hint, bool skip_lookup);

    void addPendingLink(u8* link_location, TaggedAddress target, bool return_hint);

    static int dispatcherHandlerOffset(bool mode32, bool skip_lookup);

    static u64 encodePendingLink(u8* link_location, bool return_hint);

    u32 scanLandingBlock(ThreadState* state, u64 initial_rip, u64 rip_ahead, int depth, int& instrs_left);

    void expirePendingLinks(TaggedAddress address);

    int getBreakpointIndex(u64 rip);

    bool checkIfBreakpoint(u64 rip);

    void emitBreakpoint(u64 rip, u64 start_pc, u8 instruction_length);

    void bindSideExits(u64 rip, bool fallthrough);

    void flushDirtyUpperGprs(u16 mask = 0xFFFF);

    void setRipreg(u64 rip);

    void checkLoopWidths(const BlockInstruction& head, const BlockState& edge);
    void emitJoin(BlockInstruction& block_instruction);

    void emitJumpToJoin(u32 join_offset, const BlockState& state);

    bool emitSideExitStubs();

    void discardSideExits();

    bool canCompileSpeculatively(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand* operands);

    void computeElidableZext32();

    bool elideZext32(x86_ref_e ref);

    bool isUsingPrivateCache() const {
        return code_cache == private_cache;
    }

    bool isUsingSharedCache() const {
        return code_cache == shared_cache;
    }

    CodeCache* createPrivateCodeCache();

    bool hasEnabledBreakpoints() const;

    bool needsPrivateCodeCache(ThreadState* state) const;

    void selectCodeCache(bool use_private);

    CodeCache* code_cache = nullptr;
    SharedCodeCache* shared_cache = nullptr;
    CodeCache* private_cache = nullptr;
    biscuit::Assembler as{};
    ZydisDecoder decoder{};

    std::array<std::pair<bool, u64>, 4> breakpoints;

    CompileState compile_state{};

    std::deque<u64> calltrace{};

    FlagMode flag_mode = FlagMode::Default;

    int optimization_guard_counter = 0; // see OptimizationGuard

    bool relocatable = false;

    void* staging_buffer = nullptr;
};
