#pragma once

#include <array>
#include <csetjmp>
#include <sys/mman.h>
#include "biscuit/isa.hpp"
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/shm_stats.hpp"
#include "felix86/common/tagged_address.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/common/x86_ref.hpp"
#include "felix86/common/x87.hpp"
#include "felix86/hle/cpuid.hpp"
#include "felix86/hle/guest_types.hpp"
#include "felix86/hle/ptrace.hpp"
#include "felix86/hle/syscall.hpp"

struct AddressCacheEntry {
    u64 host{};
    TaggedAddress guest{};
};

constexpr int address_cache_bits = 17;
constexpr u64 address_cache_size = (1 << address_cache_bits) * sizeof(AddressCacheEntry);
constexpr u64 deferred_fault_page_offset = 4096;
constexpr u64 address_cache_offset = address_cache_size + deferred_fault_page_offset;

enum class Safepoint : i32 {
    // Regular safepoint
    Normal = -8,
    // Safepoint in the middle of a block on a backedge
    // In these safepoints the RIP is not correct (so as to avoid addi instructions on backedge jumps)
    // and needs to be corrected in the signal handler. Also patchLoopHeads searches these safepoints to replace
    // when code is invalidated.
    LoopHead = -16,
    // Safepoint after a syscall instruction
    // Used to restart the syscall when interrupted if necessary
    AfterSyscall = -24,
};

// We statically allocate 8 FPRs and 8 Vecs for x87 and MMX. But in x86 they share the same registers.
// For this reason we need to have a way to communicate to signal handlers which registers hold the correct values.
// For now, the dispatcher will always assume FPRs hold the correct values so blocks must restore state to x87 when finished.
enum class x87State : u8 {
    Unknown = 0,
    x87 = 1,
    MMX = 2,
};

enum class SyscallRestart : u8 {
    None,
    Restartable,
    RestartIfSaRestart,
    RestartAlways,
};

struct SignalQueueNode {
    siginfo_t info = {};
    SignalQueueNode* next = nullptr;
};

#define C0_BIT (1 << 8)
#define C1_BIT (1 << 9)
#define C2_BIT (1 << 10)
#define C3_BIT (1 << 14)

struct Recompiler;
struct ThreadState;
struct SignalHandlerTable;

// NOTE: Only append to the end of this macro from now on, so that offsets are kept the way they are
#define FUNCTION_POINTERS                                                                                                                            \
    X(f64_to_80_mem)                                                                                                                                 \
    X(f80_to_64)                                                                                                                                     \
    X(felix86_fsin)                                                                                                                                  \
    X(felix86_fcos)                                                                                                                                  \
    X(felix86_fsincos)                                                                                                                               \
    X(felix86_fpatan)                                                                                                                                \
    X(felix86_fptan)                                                                                                                                 \
    X(felix86_fprem)                                                                                                                                 \
    X(felix86_f2xm1)                                                                                                                                 \
    X(felix86_fscale)                                                                                                                                \
    X(felix86_fyl2x)                                                                                                                                 \
    X(felix86_fyl2xp1)                                                                                                                               \
    X(felix86_fxam)                                                                                                                                  \
    X(felix86_fstenv_16)                                                                                                                             \
    X(felix86_fstenv_32)                                                                                                                             \
    X(felix86_fldenv_16)                                                                                                                             \
    X(felix86_fldenv_32)                                                                                                                             \
    X(felix86_fsave_16)                                                                                                                              \
    X(felix86_fsave_32)                                                                                                                              \
    X(felix86_frstor_16)                                                                                                                             \
    X(felix86_frstor_32)                                                                                                                             \
    X(felix86_set_segment)                                                                                                                           \
    X(felix86_iret)                                                                                                                                  \
    X(felix86_divu128)                                                                                                                               \
    X(felix86_div128)                                                                                                                                \
    X(felix86_cpuid)                                                                                                                                 \
    X(felix86_syscall)                                                                                                                               \
    X(felix86_syscall32)                                                                                                                             \
    X(felix86_fxsave)                                                                                                                                \
    X(felix86_fxrstor)                                                                                                                               \
    X(felix86_xsave)                                                                                                                                 \
    X(felix86_xrstor)                                                                                                                                \
    X(felix86_pcmpxstrx)                                                                                                                             \
    X(felix86_mpsadbw)                                                                                                                               \
    X(felix86_tf_changed)                                                                                                                            \
    X(felix86_aeskeygenassist)                                                                                                                       \
    X(felix86_sha1rnds4)                                                                                                                             \
    X(felix86_btr)                                                                                                                                   \
    X(felix86_bts)                                                                                                                                   \
    X(felix86_btc)                                                                                                                                   \
    X(felix86_warn_unaligned_atomic)                                                                                                                 \
    X(felix86_crash_and_burn)                                                                                                                        \
    X(felix86_raise_hardware_breakpoint)                                                                                                             \
    X(felix86_x87_FLD)                                                                                                                               \
    X(felix86_x87_FADD)                                                                                                                              \
    X(felix86_x87_FIADD)                                                                                                                             \
    X(felix86_x87_FADDP)                                                                                                                             \
    X(felix86_x87_FSUB)                                                                                                                              \
    X(felix86_x87_FSUBP)                                                                                                                             \
    X(felix86_x87_FISUB)                                                                                                                             \
    X(felix86_x87_FSUBR)                                                                                                                             \
    X(felix86_x87_FSUBRP)                                                                                                                            \
    X(felix86_x87_FISUBR)                                                                                                                            \
    X(felix86_x87_FMUL)                                                                                                                              \
    X(felix86_x87_FMULP)                                                                                                                             \
    X(felix86_x87_FIMUL)                                                                                                                             \
    X(felix86_x87_FDIV)                                                                                                                              \
    X(felix86_x87_FDIVP)                                                                                                                             \
    X(felix86_x87_FIDIV)                                                                                                                             \
    X(felix86_x87_FDIVR)                                                                                                                             \
    X(felix86_x87_FDIVRP)                                                                                                                            \
    X(felix86_x87_FIDIVR)                                                                                                                            \
    X(felix86_x87_FST)                                                                                                                               \
    X(felix86_x87_FSTP)                                                                                                                              \
    X(felix86_x87_FLDZ)                                                                                                                              \
    X(felix86_x87_FLD1)                                                                                                                              \
    X(felix86_x87_FLDL2T)                                                                                                                            \
    X(felix86_x87_FLDL2E)                                                                                                                            \
    X(felix86_x87_FLDPI)                                                                                                                             \
    X(felix86_x87_FLDLG2)                                                                                                                            \
    X(felix86_x87_FLDLN2)                                                                                                                            \
    X(felix86_x87_FABS)                                                                                                                              \
    X(felix86_x87_FCHS)                                                                                                                              \
    X(felix86_x87_FXCH)                                                                                                                              \
    X(felix86_x87_FTST)                                                                                                                              \
    X(felix86_x87_FRNDINT)                                                                                                                           \
    X(felix86_x87_FSQRT)                                                                                                                             \
    X(felix86_x87_FILD)                                                                                                                              \
    X(felix86_x87_FIST)                                                                                                                              \
    X(felix86_x87_FISTP)                                                                                                                             \
    X(felix86_x87_FISTTP)                                                                                                                            \
    X(felix86_x87_FUCOM)                                                                                                                             \
    X(felix86_x87_FUCOMP)                                                                                                                            \
    X(felix86_x87_FUCOMPP)                                                                                                                           \
    X(felix86_x87_FCOM)                                                                                                                              \
    X(felix86_x87_FCOMP)                                                                                                                             \
    X(felix86_x87_FCOMPP)                                                                                                                            \
    X(felix86_x87_FUCOMI)                                                                                                                            \
    X(felix86_x87_FUCOMIP)                                                                                                                           \
    X(felix86_x87_FCOMI)                                                                                                                             \
    X(felix86_x87_FCOMIP)                                                                                                                            \
    X(felix86_x87_FICOM)                                                                                                                             \
    X(felix86_x87_FICOMP)                                                                                                                            \
    X(felix86_x87_FSIN)                                                                                                                              \
    X(felix86_x87_FCOS)                                                                                                                              \
    X(felix86_x87_FYL2X)                                                                                                                             \
    X(felix86_x87_FYL2XP1)                                                                                                                           \
    X(felix86_x87_F2XM1)                                                                                                                             \
    X(felix86_x87_FPATAN)                                                                                                                            \
    X(felix86_x87_FPREM)                                                                                                                             \
    X(felix86_x87_FPREM1)                                                                                                                            \
    X(felix86_x87_FSCALE)                                                                                                                            \
    X(felix86_x87_FPTAN)                                                                                                                             \
    X(felix86_x87_FSINCOS)                                                                                                                           \
    X(felix86_x87_FXTRACT)                                                                                                                           \
    X(felix86_x87_FFREEP)                                                                                                                            \
    X(felix86_x87_FINCSTP)                                                                                                                           \
    X(felix86_x87_FDECSTP)                                                                                                                           \
    X(felix86_x87_FBLD)                                                                                                                              \
    X(felix86_x87_FBSTP)                                                                                                                             \
    X(felix86_x87_FXAM)                                                                                                                              \
    X(felix86_exit_dispatcher)                                                                                                                       \
    X(felix86_load_far_pointer)                                                                                                                      \
    X(felix86_load_segment)                                                                                                                          \
    X(felix86_lsl)

struct X87Sw {
    u16 full;

#define GETSET(name, bit)                                                                                                                            \
    inline bool name() {                                                                                                                             \
        return (this->full & (1 << bit)) != 0;                                                                                                       \
    }                                                                                                                                                \
                                                                                                                                                     \
    inline void set_##name(bool value) {                                                                                                             \
        u16 b = 1 << bit;                                                                                                                            \
        this->full &= ~b;                                                                                                                            \
        this->full |= b * value;                                                                                                                     \
    }

    GETSET(pe, 5)
    GETSET(ue, 4)
    GETSET(oe, 3)
    GETSET(de, 1)
    GETSET(ie, 0)
#undef GETSET
};

struct UserContext {
    u64 gprs[16]{};
    u64 rip{};
    Float80 st[8]{};
    XmmReg xmm[16]{};
    bool cf{};
    bool pf{};
    bool af{};
    bool zf{};
    bool sf{};
    bool of{};
    bool df{};
    bool tf{};
    bool rf{};
    // Actual segment values
    // These are 64-bit here to simplify our life in PTRACE_POKEUSER emulation
    // Since host is 64-bit but guest can be 32-bit, it's nice to be able to use host PTRACE_POKEDATA that does 64-bit write
    // instead of going with process_vm_writev
    u64 gs{};
    u64 fs{};
    u64 cs{};
    u64 ds{};
    u64 ss = (5 << 3 | 3);
    u64 es{};
    // Base addresses (either fsbase/gsbase on 64-bit mode or all of them set by ie. mov gs, ax & on set_thread_area in 32-bit mode)
    u64 gsbase{};
    u64 fsbase{};
    u64 csbase{};
    u64 dsbase{};
    u64 ssbase{};
    u64 esbase{};
    u32 mxcsr{0x1F80}; // default value
    bool fpu_ignore_flags_but_inexact{};
    u16 fpu_cw{0x37F};
    X87Sw fpu_sw{};
    u8 fpu_tw = 0;
    u8 fpu_top{};
    u64 fpu_ip{};
    u64 orig_rax{};

    u64 debug_register[4]{};
    u64 debug_status = 0xFFFF0FF0;
    u64 debug_control = 0x400;

    // This is important so that we know whether the current values in the fp array are MMX registers or x87 registers
    // Because if they are x87 registers we need to f64_to_f80 them when saving using fsave or when reading from signal handlers
    x87State x87_state = x87State::MMX;
    biscuit::RMode rmode_sse{biscuit::RMode::RNE};
    biscuit::RMode rmode_x87{biscuit::RMode::RNE};

    u64 GetFlags() const {
        u64 flags = 0;
        flags |= cf;
        flags |= 1 << 1;
        flags |= pf << 2;
        flags |= af << 4;
        flags |= zf << 6;
        flags |= sf << 7;
        flags |= tf << 8;
        flags |= 1 << 9;
        flags |= df << 10;
        flags |= of << 11;
        flags |= rf << 16;
        return flags;
    }

    bool Mode32() {
        if (cs == 0x23) {
            return true;
        } else if (cs == 0x33) {
            return false;
        } else {
            UNREACHABLE();
            return false;
        }
    }

    void SetFlags(u64 flags) {
        cf = flags & 1;
        pf = (flags >> 2) & 1;
        af = (flags >> 4) & 1;
        zf = (flags >> 6) & 1;
        sf = (flags >> 7) & 1;
        tf = (flags >> 8) & 1;
        df = (flags >> 10) & 1;
        of = (flags >> 11) & 1;
        rf = (flags >> 16) & 1;
    }
};

enum class SingleStepMode : u8 {
    None,
    TrapFlag,
    PtraceSinglestep,
};

// TODO: Please make me standard layout type? offsetof warnings...
struct ThreadState {
    UserContext ctx{};

    Recompiler* recompiler;

#define X(name) u64 name = (u64)::name;
    // We don't want our code to hardcode pointers in order to be reusable (cached)
    FUNCTION_POINTERS;
#undef X

    // clear_tid_address is the first member after FUNCTION_POINTERS, asserted in callPointer
    pid_t* clear_tid_address = nullptr;
    pthread_t thread{}; // The pthread this state belongs to
    stack_t alt_stack{};
    bool cpuid_bit{}; // stupid rflags bit that is modifiable when cpuid is present, so we need to store its state here. SDL2 modifies it to
                      // check presence of cpuid... on x86-64 processors... lol...
    bool ac_bit{};    // this is checked by Java to see if it's i386 or not
    bool pending_cache_clear{};
    bool sigreturned{};
    SingleStepMode single_step_mode = SingleStepMode::None;

    u32 robust_list{};

    // Counts the amount of atomic instructions that end up on a non-atomic path due to being unaligned
    // This is a cheap and quick way of checking if a program uses unaligned non-atomic atomics
    // Example: RMW on 16-bit data in the end of a 64-bit address (address & 0b111 == 0b111). Can't be atomically emulated with a lr.d/sc.d combo
    u64 unaligned_atomics_counter = 0;

    // Two processes can share the same signal handler table
    SignalHandlerTable* signal_table{};

    // TODO: make it a u64
    sigset_t signal_mask{};
    sigset_t saved_signal_mask{};
    bool restore_saved_signal_mask = false;

    u32 gdt[32]{};

    u64 persona = 0;

    u64 deferred_signals = 0;
    // Deferred signals that are not masked by the guest mask during the time of the signal
    // Importantly, this isn't deferred_signals & ~signal_mask, but deferred_signals & ~signal_mask_at_time_of_signal
    // This distinction is important for when a signal happens during sigsuspend
    u64 effective_deferred_signals = 0;
    std::array<siginfo_t, 31> deferred_standard_info{};
    std::array<SignalQueueNode*, 33> deferred_realtime_info{};
    SyscallRestart syscall_restart = SyscallRestart::None;
    bool in_rmw_function = false;

    bool force_defer_synchronous = false;
    sigjmp_buf force_defer_buffer{};
    bool in_scan_ahead = false;
    u64 scan_ahead_address = 0;
    sigjmp_buf scan_ahead_buffer{};

    bool use_precision_control = false;

    void* host_stack = nullptr;

    PtraceData ptrace_data;

    FEXCore::SHMStats::ThreadStats* thread_stats = nullptr;

    void* reservation_base = nullptr;

    u64 local_qsbr_epoch = 0;
    bool offline = true;
    bool poked = false;

    u64 GetEpoch() const {
        return __atomic_load_n(&local_qsbr_epoch, __ATOMIC_ACQUIRE);
    }

    u64 ExchangeEpoch(u64 epoch) {
        return __atomic_exchange_n(&local_qsbr_epoch, epoch, __ATOMIC_RELEASE);
    }

    bool IsOffline() const {
        return __atomic_load_n(&offline, __ATOMIC_ACQUIRE);
    }

    void SetOffline(bool value) {
        __atomic_store_n(&offline, value, __ATOMIC_RELEASE);
    }

    bool TakePoke() {
        return __atomic_exchange_n(&poked, false, __ATOMIC_SEQ_CST);
    }

    void ArmSafepoint() {
        ASSERT(mprotect(getDeferredFaultPage(), 4096, PROT_NONE) == 0);
    }

    void Poke() {
        __atomic_store_n(&poked, true, __ATOMIC_SEQ_CST);
        ArmSafepoint();
    }

    void DisarmSafepoint() {
        ASSERT(mprotect(getDeferredFaultPage(), 4096, PROT_READ | PROT_WRITE) == 0);
        // We disarm safepoints when all signals are masked for the thread, so no new signals can enter while we protect
        // However, poked can still be set from other threads and then we could mark as RW and ruin our safepoint PROT_NONE for poking
        // So we check if poked is set and re-arm the safepoint
        if (__atomic_load_n(&poked, __ATOMIC_SEQ_CST)) {
            ArmSafepoint();
        }
    }

    u64 GetGpr(x86_ref_e ref) const {
        if (ref < X86_REF_RAX || ref > X86_REF_R15) {
            ERROR("Invalid GPR reference: %d", ref);
            return 0;
        }

        return ctx.gprs[ref - X86_REF_RAX];
    }

    void SetGpr(x86_ref_e ref, u64 value) {
        if (ref < X86_REF_RAX || ref > X86_REF_R15) {
            ERROR("Invalid GPR reference: %d", ref);
        }

        ctx.gprs[ref - X86_REF_RAX] = value;
    }

    bool GetFlag(x86_ref_e flag) const {
        switch (flag) {
        case X86_REF_CF:
            return ctx.cf;
        case X86_REF_PF:
            return ctx.pf;
        case X86_REF_AF:
            return ctx.af;
        case X86_REF_ZF:
            return ctx.zf;
        case X86_REF_SF:
            return ctx.sf;
        case X86_REF_DF:
            return ctx.df;
        case X86_REF_OF:
            return ctx.of;
        case X86_REF_TF:
            return ctx.tf;
        default:
            ERROR("Invalid flag reference: %d", flag);
            return false;
        }
    }

    void SetFlag(x86_ref_e flag, bool value) {
        switch (flag) {
        case X86_REF_CF:
            ctx.cf = value;
            break;
        case X86_REF_PF:
            ctx.pf = value;
            break;
        case X86_REF_AF:
            ctx.af = value;
            break;
        case X86_REF_ZF:
            ctx.zf = value;
            break;
        case X86_REF_SF:
            ctx.sf = value;
            break;
        case X86_REF_DF:
            ctx.df = value;
            break;
        case X86_REF_OF:
            ctx.of = value;
            break;
        case X86_REF_TF:
            ctx.tf = value;
            break;
        case X86_REF_RF:
            ctx.rf = value;
            break;
        default:
            ERROR("Invalid flag reference: %d", flag);
        }
    }

    XmmReg GetXmm(x86_ref_e ref) const {
        if (ref < X86_REF_XMM0 || ref > X86_REF_XMM15) {
            ERROR("Invalid XMM register reference: %d", ref);
            return {};
        }

        return ctx.xmm[ref - X86_REF_XMM0];
    }

    void SetXmm(x86_ref_e ref, const XmmReg& value) {
        if (ref < X86_REF_XMM0 || ref > X86_REF_XMM15) {
            ERROR("Invalid XMM register reference: %d", ref);
            return;
        }

        ctx.xmm[ref - X86_REF_XMM0] = value;
    }

    u64 GetMm(x86_ref_e ref) const {
        if (ref < X86_REF_MM0 || ref > X86_REF_MM7) {
            ERROR("Invalid MM register reference: %d", ref);
            return {};
        }

        return ctx.st[ref - X86_REF_MM0].significand;
    }

    void SetMm(x86_ref_e ref, u64 value) {
        if (ref < X86_REF_MM0 || ref > X86_REF_MM7) {
            ERROR("Invalid MM register reference: %d", ref);
            return;
        }

        ctx.st[ref - X86_REF_MM0].significand = value;
    }

    u64 GetRip() const {
        return ctx.rip;
    }

    void SetRip(u64 value) {
        ctx.rip = value;
    }

    void SetTLS(u64 address) {
        if (ctx.Mode32()) {
            ASSERT(SetUserDesc((x86_user_desc*)address) == 0);
        } else {
            ctx.fsbase = address;
        }
    }

    int SetUserDesc(x86_user_desc* udesc) {
        ASSERT(udesc);
        u32 index = udesc->entry_number;
        if (index == -1u) {
            for (int i = 12; i < 15; i++) {
                if (gdt[i] == 0) {
                    index = i;
                    break;
                }
            }

            if (index == -1u) {
                WARN("Failed search for empty gdt slot");
                return -ESRCH;
            }
        }

        if (index < 12 || index > 14) {
            return -EINVAL;
        }

        gdt[index] = udesc->base_addr;
        udesc->entry_number = index;

#define CHECK_SEG(name)                                                                                                                              \
    if ((name >> 3) == index) {                                                                                                                      \
        name##base = udesc->base_addr;                                                                                                               \
    }
        CHECK_SEG(ctx.fs);
        CHECK_SEG(ctx.gs);
        CHECK_SEG(ctx.es);
        CHECK_SEG(ctx.ss);
        CHECK_SEG(ctx.cs);
        CHECK_SEG(ctx.ds);
#undef CHECK_SEG

        return 0;
    }

    u64 GetFlags() {
        return ctx.GetFlags();
    }

    static ThreadState* Create(ThreadState* copy_state = nullptr);

    static void Set(ThreadState* state);

    static ThreadState* Get();

    static void Destroy(ThreadState* state);

    void* getDeferredFaultPage() {
        return ((u8*)this - deferred_fault_page_offset);
    }

    AddressCacheEntry* getAddressCache() {
        return (AddressCacheEntry*)((u64)this - address_cache_offset);
    }

    AddressCacheEntry& getAddressCacheEntry(u64 rip) {
        return getAddressCache()[rip & ((1 << address_cache_bits) - 1)];
    }

    void clearAddressCache() {
        AddressCacheEntry* address_cache = getAddressCache();
        for (size_t i = 0; i < (1 << address_cache_bits); i++) {
            address_cache[i] = AddressCacheEntry{};
        }
        address_cache[0].guest = TaggedAddress::invalid(0);
    }
};

static_assert(offsetof(ThreadState, unaligned_atomics_counter) < 2048);
