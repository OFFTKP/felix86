#include <array>
#include <csignal>
#include <cstring>
#include <bits/types/sigset_t.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/ucontext.h>
#include "biscuit/cpuinfo.hpp"
#include "felix86/common/config.hpp"
#include "felix86/common/feature.hpp"
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/print.hpp"
#include "felix86/common/qsbr.hpp"
#include "felix86/common/state.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/common/xsave.hpp"
#include "felix86/hle/mmap.hpp"
#include "felix86/hle/ptrace.hpp"
#include "felix86/hle/signals.hpp"
#include "felix86/v2/recompiler.hpp"
#undef si_pid

#define FP_XSTATE_MAGIC1 0x46505853U
#define FP_XSTATE_MAGIC2 0x46505845U
#ifndef FP_XSTATE_MAGIC2_SIZE
#define FP_XSTATE_MAGIC2_SIZE sizeof(FP_XSTATE_MAGIC2)
#endif
#define SA_IA32_ABI 0x02000000u
#define SA_X32_ABI 0x01000000u

#ifndef SS_AUTODISARM
#define SS_AUTODISARM (1U << 31)
#endif

#define UC_FP_XSTATE 0x1
#define UC_SIGCONTEXT_SS 0x2
#define UC_STRICT_RESTORE_SS 0x4

enum class SignalBehavior {
    Handler,
    Terminate,
    Ignore,
    Stop,
    Core,
};

static SignalBehavior get_default_behavior(int sig) {
    switch (sig) {
    case SIGHUP:
    case SIGALRM:
    case SIGINT:
    case SIGIO:
    case SIGPIPE:
    case SIGPROF:
    case SIGPWR:
    case SIGSTKFLT:
    case SIGTERM:
    case SIGUSR1:
    case SIGUSR2:
    case SIGVTALRM:
    case 32 ... 64: /* Realtime signals */ {
        return SignalBehavior::Terminate;
    }
    case SIGABRT:
    case SIGBUS:
    case SIGFPE:
    case SIGILL:
    case SIGQUIT:
    case SIGSEGV:
    case SIGSYS:
    case SIGTRAP:
    case SIGXCPU:
    case SIGXFSZ: {
        return SignalBehavior::Core;
    }
    case SIGCONT:
    case SIGURG:
    case SIGWINCH:
    case SIGCHLD: {
        return SignalBehavior::Ignore;
    }
    case SIGTSTP:
    case SIGTTIN:
    case SIGTTOU:
    case SIGSTOP: {
        return SignalBehavior::Stop;
    }
    default: {
        return SignalBehavior::Handler;
    }
    }
}

static u64* get_regs(void* ctx) {
#ifdef __riscv
    return (u64*)((ucontext_t*)ctx)->uc_mcontext.__gregs;
#else
    UNREACHABLE();
    return nullptr;
#endif
}

struct RegisteredHostSignal {
    int sig;                                                                            // ie SIGSEGV etc
    int code;                                                                           // stuff like BUS_ADRALN, 0 if all
    bool (*func)(ThreadState* current_state, siginfo_t* info, ucontext_t* ctx, u64 pc); // the function to call
};

[[maybe_unused]] static const char* signal_to_name(int sig) {
#define CASE(name)                                                                                                                                   \
    case name:                                                                                                                                       \
        return #name;
    switch (sig) {
        CASE(SIGHUP);
        CASE(SIGINT);
        CASE(SIGQUIT);
        CASE(SIGILL);
        CASE(SIGTRAP);
        CASE(SIGABRT);
        CASE(SIGBUS);
        CASE(SIGFPE);
        CASE(SIGKILL);
        CASE(SIGUSR1);
        CASE(SIGSEGV);
        CASE(SIGUSR2);
        CASE(SIGPIPE);
        CASE(SIGALRM);
        CASE(SIGTERM);
        CASE(SIGSTKFLT);
        CASE(SIGCHLD);
        CASE(SIGCONT);
        CASE(SIGSTOP);
        CASE(SIGTSTP);
        CASE(SIGTTIN);
        CASE(SIGTTOU);
        CASE(SIGURG);
        CASE(SIGXCPU);
        CASE(SIGXFSZ);
        CASE(SIGVTALRM);
        CASE(SIGPROF);
        CASE(SIGWINCH);
        CASE(SIGIO);
        CASE(SIGPWR);
        CASE(SIGSYS);
        CASE(32);
        CASE(33);
        CASE(34);
        CASE(35);
        CASE(36);
        CASE(37);
        CASE(38);
        CASE(39);
        CASE(40);
        CASE(41);
        CASE(42);
        CASE(43);
        CASE(44);
        CASE(45);
        CASE(46);
        CASE(47);
        CASE(48);
        CASE(49);
        CASE(50);
        CASE(51);
        CASE(52);
        CASE(53);
        CASE(54);
        CASE(55);
        CASE(56);
        CASE(57);
        CASE(58);
        CASE(59);
        CASE(60);
        CASE(61);
        CASE(62);
        CASE(63);
        CASE(64);
    default: {
        return "Unknown";
    }
    }
#undef CASE
}

struct x64_fpstate {
    fxsave_frame fxsave;
    // xsave frame follows here...
};
static_assert(sizeof(x64_fpstate) == 512);

struct x86_fpstate {
    fsave_frame_32 fsave;
    u16 status;
    u16 magic; /* 0xffff: regular FPU data only */
    /* 0x0000: FXSR FPU data */
    fxsave_frame fxsave;
};
static_assert(sizeof(x86_fpstate) == sizeof(fsave_frame_32) + sizeof(fxsave_frame) + 4 /* status and magic */);

static bool sigframe_has_xstate() {
    return is_feature_enabled(x86_feature::OSXSAVE);
}

static u32 sigframe_xstate_size() {
    u32 size = sizeof(fxsave_frame);
    if (sigframe_has_xstate()) {
        size += sizeof(xsave_header);
        if (felix86_xsave_contains_ymms()) {
            size += sizeof(ymm_hi);
        }
    }
    return size;
}

static u32 sigframe_fpstate_size() {
    u32 size = sigframe_xstate_size();
    if (sigframe_has_xstate()) {
        size += FP_XSTATE_MAGIC2_SIZE;
    }
    return size;
}

static u32 sigframe_uc_flags(bool ia32_frame) {
    u32 flags = 0;
    if (sigframe_has_xstate()) {
        flags |= UC_FP_XSTATE;
    }
    if (!ia32_frame) {
        flags |= UC_SIGCONTEXT_SS | UC_STRICT_RESTORE_SS;
    }
    return flags;
}

static void save_sigframe_xstate(ThreadState* state, fxsave_frame* fx, bool ia32_frame) {
    bool has_xstate = sigframe_has_xstate();
    u32 xstate_size = sigframe_xstate_size();
    xsave_header* header = (xsave_header*)((u8*)fx + sizeof(fxsave_frame));

    if (has_xstate) {
        memset(header, 0, sizeof(*header));
        felix86_xsave(state->ctx, fx, true);
    } else {
        felix86_fxsave(state->ctx, fx);
    }

    x64_fpx_sw_bytes& sw = fx->sw_reserved;
    sw.magic1 = FP_XSTATE_MAGIC1;
    sw.extended_size = xstate_size + FP_XSTATE_MAGIC2_SIZE;
    if (ia32_frame) {
        sw.extended_size += offsetof(x86_fpstate, fxsave);
    }
    sw.xfeatures = get_xfeature_enabled_mask();
    sw.xstate_size = xstate_size;
    memset(sw.padding, 0, sizeof(sw.padding));

    if (!has_xstate) {
        return;
    }

    u32 magic2 = FP_XSTATE_MAGIC2;
    memcpy((u8*)fx + xstate_size, &magic2, FP_XSTATE_MAGIC2_SIZE);
    header->xstate_bv |= 0b11;
}

static void restore_sigframe_xstate(ThreadState* state, fxsave_frame* fx, fsave_frame_32* fsave) {
    felix86_fxrstor(state->ctx, fx);
    if (fsave) {
        felix86_frstor_32(state->ctx, fsave); // x87 state comes from fsave block in legacy frames
    }
    if (!sigframe_has_xstate()) {
        return;
    }

    const x64_fpx_sw_bytes& sw = fx->sw_reserved;
    bool valid = sw.magic1 == FP_XSTATE_MAGIC1 && sw.xstate_size >= sizeof(fxsave_frame) + sizeof(xsave_header) &&
                 sw.xstate_size <= sigframe_xstate_size() && sw.xstate_size <= sw.extended_size;
    if (valid) {
        u32 magic2;
        memcpy(&magic2, (u8*)fx + sw.xstate_size, FP_XSTATE_MAGIC2_SIZE);
        valid = magic2 == FP_XSTATE_MAGIC2;
    }

    xsave_header* header = (xsave_header*)((u8*)fx + sizeof(fxsave_frame));
    u64 xfeatures = valid ? (sw.xfeatures & header->xstate_bv) : 0b11;
    xfeatures &= get_xfeature_enabled_mask();

    if (!(xfeatures & 0b001)) {
        felix86_x87_init(state->ctx);
    }
    if (!(xfeatures & 0b010)) {
        for (int i = 0; i < 16; i++) {
            state->ctx.xmm[i].data[0] = 0;
            state->ctx.xmm[i].data[1] = 0;
        }
    }
    if (!felix86_xsave_contains_ymms()) {
        return;
    }

    ymm_hi* ymm_storage = (ymm_hi*)((u8*)header + sizeof(xsave_header));
    for (int i = 0; i < 16; i++) {
        if (xfeatures & 0b100) {
            memcpy(&state->ctx.xmm[i].data[2], (u8*)ymm_storage->data + 16 * i, sizeof(u64) * 2);
        } else {
            state->ctx.xmm[i].data[2] = 0;
            state->ctx.xmm[i].data[3] = 0;
        }
    }
}

#ifndef __x86_64__
enum {
    REG_R8 = 0,
    REG_R9,
    REG_R10,
    REG_R11,
    REG_R12,
    REG_R13,
    REG_R14,
    REG_R15,
    REG_RDI,
    REG_RSI,
    REG_RBP,
    REG_RBX,
    REG_RDX,
    REG_RAX,
    REG_RCX,
    REG_RSP,
    REG_RIP,
    REG_EFL,
    REG_CSGSFS, /* Actually short cs, gs, fs, __pad0.  */
    REG_ERR,
    REG_TRAPNO,
    REG_OLDMASK,
    REG_CR2
};
#endif

struct x64_mcontext {
    u64 gregs[23];       // using the indices in the enum above
    x64_fpstate* fpregs; // it's a pointer, points to after the end of x64_rt_sigframe in stack
    u64 reserved[8];
};
static_assert(sizeof(x64_mcontext) == 256);

struct x64_ucontext {
    u64 uc_flags;
    x64_ucontext* uc_link;
    stack_t uc_stack;
    x64_mcontext uc_mcontext;
    sigset_t uc_sigmask;
};
static_assert(sizeof(x64_ucontext) == 424);

// https://github.com/torvalds/linux/blob/master/arch/x86/include/asm/sigframe.h#L59
struct x64_rt_sigframe {
    char* pretcode; // return address
    x64_ucontext uc;
    siginfo_t info;
    // fp state follows here
};

struct __attribute__((packed)) x86_sigcontext_32 {
    u16 gs, __gsh;
    u16 fs, __fsh;
    u16 es, __esh;
    u16 ds, __dsh;
    u32 di;
    u32 si;
    u32 bp;
    u32 sp;
    u32 bx;
    u32 dx;
    u32 cx;
    u32 ax;
    u32 trapno;
    u32 err;
    u32 ip;
    u16 cs, __csh;
    u32 flags;
    u32 sp_at_signal;
    u16 ss, __ssh;

    /*
     * fpstate is really (struct _fpstate *) or (struct _xstate *)
     * depending on the FP_XSTATE_MAGIC1 encoded in the SW reserved
     * bytes of (struct _fpstate) and FP_XSTATE_MAGIC2 present at the end
     * of extended memory layout. See comments at the definition of
     * (struct _fpx_sw_bytes)
     */
    u32 fpstate; /* Zero when no FPU/extended context */
    u32 oldmask;
    u32 cr2;
};

struct __attribute__((packed)) x86_ucontext {
    unsigned int uc_flags;
    unsigned int uc_link;
    x86_stack_t uc_stack;
    struct x86_sigcontext_32 uc_mcontext;
    sigset_t uc_sigmask; /* mask last for extensibility */
};

static_assert(offsetof(x86_ucontext, uc_mcontext) == 20);
static_assert(offsetof(x86_ucontext, uc_sigmask) == 108);

struct x86_legacy_sigframe {
    u32 pretcode;
    int sig;
    struct x86_sigcontext_32 sc;
    struct x86_fpstate fpstate_unused; // unused but we need the padding
    unsigned int extramask;
    char retcode[8];
    /* fp state follows here */
};

struct x86_rt_sigframe {
    u32 pretcode;
    int sig;
    u32 pinfo;
    u32 puc;
    x86_siginfo_t info;
    struct x86_ucontext uc;
    char retcode[8];
    /* fp state follows here */
};

static BlockMetadata* get_block_metadata(ThreadState* state, u64 host_pc) {
    return state->recompiler->getCodeCache().getBlockByHostPc(host_pc);
}

static size_t get_instruction_index(ThreadState* state, BlockMetadata& metadata, u64 fault_pc) {
    u64 host_address = (u64)state->recompiler->getCodeCache().getBlockCode(&metadata);
    size_t instruction_count = metadata.count;
    for (size_t i = 0; i < instruction_count; i++) {
        u64 host_address_end = host_address + metadata.translation_sizes[i].riscv_instructions_size;
        if (fault_pc >= host_address && fault_pc < host_address_end) {
            return i;
        }
        host_address = host_address_end;
    }
    return instruction_count;
}

static u8 get_instruction_length(ThreadState* state, BlockMetadata& metadata, u64 fault_pc) {
    size_t index = get_instruction_index(state, metadata, fault_pc);
    ASSERT(index < metadata.count);
    return metadata.translation_sizes[index].x86_instruction_size;
}

static u64 get_actual_rip(ThreadState* state, BlockMetadata& metadata, u64 fault_pc) {
    CodeCache& code_cache = state->recompiler->getCodeCache();
    const u64 rip = code_cache.getGuestRip(&metadata, fault_pc);
    if (rip == 0) {
        ERROR("Couldn't find RIP for block of RIP %lx and PC: %lx and fault PC: %lx", metadata.guest_address.rip(),
              (u64)code_cache.getBlockCode(&metadata), fault_pc);
    }
    return rip;
}

#ifndef REG_PC
#define REG_PC 0 // risc-v stores it in gpr 0
#endif

static void zext_dirty_upper_halves(ThreadState* state, BlockMetadata& metadata, u64 fault_pc, void* ctx) {
    const u16* dirty_upper_gprs = metadata.dirtyUpperGprs();
    if (!dirty_upper_gprs) {
        return;
    }

    size_t index = get_instruction_index(state, metadata, fault_pc);
    if (index >= metadata.count) {
        return;
    }

    for (int i = 0; i < 16; i++) {
        if (dirty_upper_gprs[index] & (1 << i)) {
            u64& reg = get_regs(ctx)[Allocations::allocatedGPR((x86_ref_e)(X86_REF_RAX + i)).Index()];
            reg = (u32)reg;
        }
    }
}

static int sa_ss_flags(ThreadState* state) {
    u64 rsp = state->GetGpr(X86_REF_RSP);
    if (!state->alt_stack.ss_size) {
        return SS_DISABLE;
    }
    if (state->alt_stack.ss_flags & SS_AUTODISARM) {
        return 0;
    }
    bool is_on_altstack = rsp > (u64)state->alt_stack.ss_sp && rsp - (u64)state->alt_stack.ss_sp <= state->alt_stack.ss_size;
    return is_on_altstack ? SS_ONSTACK : 0;
}

static u64 get_pc(void* ctx) {
#ifdef __riscv
    return (u64)((ucontext_t*)ctx)->uc_mcontext.__gregs[REG_PC];
#elif defined(__x86_64__)
    return ((ucontext_t*)ctx)->uc_mcontext.gregs[REG_RIP];
#else
    UNREACHABLE();
    return 0;
#endif
}

static void set_pc(void* ctx, u64 new_pc) {
#ifdef __riscv
    ((ucontext_t*)ctx)->uc_mcontext.__gregs[REG_PC] = new_pc;
#else
    UNREACHABLE();
#endif
}

static u32 get_reg_err(int sig, siginfo_t* info, ucontext_t* uctx) {
    if (sig != SIGSEGV) {
        return 0;
    }

    if (info->si_code == SI_KERNEL) {
        u32 expected_int_gp;
        {
            Assembler tas2((u8*)&expected_int_gp, sizeof(u32));
            tas2.SLTIU(x0, x0, FELIX86_HINT_INT_GP);
        }

        u32* host_pc = (u32*)get_pc(uctx);
        if (host_pc[1] == expected_int_gp) {
            u32 vector = host_pc[2] >> 20;
            return (vector << 3) | 2;
        }
        return 0;
    }

    if (info->si_code != SEGV_MAPERR && info->si_code != SEGV_ACCERR) {
        return 0;
    }

    VERBOSE("Preparing REG_ERR for signal");
    u64 pc = get_pc(uctx);
    ThreadState* state = ThreadState::Get();
    if (state->recompiler->isInNotExecThunk(pc)) {
        return 0x15;
    } else if (state->recompiler->isInNotMappedOrNotReadThunk(pc)) {
        return 0x14;
    }

    u32 err = 0;
    err |= 1 << 2; // user error

    if ((u64)info->si_addr == pc) {
        // Faulting address is the PC, can't read instruction there...
        VERBOSE("Couldn't fetch instruction to create REG_ERR");
        return err;
    }

    // TODO: This only covers SB/SH/SW/SD... Unfortunately unlike ARM/x86 we don't get any info
    // to tell us if this was a faulting write
    u32 faulting_instruction = *(u32*)pc;
    if ((faulting_instruction & 0x7F) == 0x23) {
        err |= 1 << 1; // is write
    }

    return err;
}

// TODO: for synchronous signals like hlt/int3 etc. we need custom trapno/err
static u32 get_reg_trapno(u64 host_pc, int sig, siginfo_t* info, ucontext_t* uctx) {
    // TODO: ugly hardcoding, make this better ...
    if (sig == SIGTRAP && (info->si_code == TRAP_TRACE || info->si_code == TRAP_BRKPT)) {
        return 1;
    }

    if (sig == SIGILL && info->si_code == ILL_ILLOPN) {
        return 6; // UD
    }

    if (sig != SIGSEGV) {
        return 0;
    }

    if (info->si_code == SI_KERNEL) {
        u32 expected_gp, expected_int_gp;
        {
            Assembler tas2((u8*)&expected_gp, sizeof(u32));
            tas2.SLTIU(x0, x0, FELIX86_HINT_GP);
        }
        {
            Assembler tas2((u8*)&expected_int_gp, sizeof(u32));
            tas2.SLTIU(x0, x0, FELIX86_HINT_INT_GP);
        }

        u32 next_instruction = *(((u32*)host_pc) + 1);
        if (next_instruction == expected_gp || next_instruction == expected_int_gp) {
            return 13; // General protection
        } else {
            WARN("SI_KERNEL but pc != hint_gp?");
        }
    }

    if (info->si_code != SEGV_MAPERR && info->si_code != SEGV_ACCERR) {
        return 0;
    }

    return 14; // Page fault
}

// arch/x86/kernel/signal.c, get_sigframe function prepares the signal frame
static sigset_t frame_signal_mask(ThreadState* state) {
    sigset_t old_mask;
    Signals::sigprocmask(state, SIG_SETMASK, nullptr, &old_mask);
    if (state->restore_saved_signal_mask) {
        old_mask = state->saved_signal_mask;
        state->restore_saved_signal_mask = false;
    }
    return old_mask;
}

static void restore_saved_signal_mask(ThreadState* state, ucontext_t* uctx) {
    if (!state->restore_saved_signal_mask) {
        return;
    }

    state->restore_saved_signal_mask = false;
    Signals::sigprocmask(state, SIG_SETMASK, &state->saved_signal_mask, nullptr);
    sigandset(&uctx->uc_sigmask, &state->signal_mask, Signals::hostSignalMask());
}

static void setupFrame_x64(RegisteredSignal& signal, int sig, ThreadState* state, siginfo_t* guest_info, ucontext_t* host_context) {
    u64 rsp = state->GetGpr(X86_REF_RSP);
    rsp = rsp - 128; // red zone
    bool use_altstack = signal.flags & SA_ONSTACK;
    if (use_altstack) {
        if (sa_ss_flags(state) == 0) {
            rsp = (u64)state->alt_stack.ss_sp + state->alt_stack.ss_size;
        }
    }

    if (rsp == 0) {
        WARN("RSP is null, use_altstack: %d... using original stack", use_altstack);
        rsp = state->GetGpr(X86_REF_RSP);
        ASSERT(rsp != 0);
    } else if (use_altstack) {
        VERBOSE("Altstack was established");
    }
    rsp = (rsp - sigframe_fpstate_size()) & ~63ull;

    x64_fpstate* fpstate = (x64_fpstate*)rsp;

    rsp = rsp - sizeof(x64_rt_sigframe);
    static_assert(sizeof(x64_rt_sigframe) % 16 == 0);

    rsp = (rsp & ~15ull) - 8;

    x64_rt_sigframe* frame = (x64_rt_sigframe*)rsp;

    ASSERT(signal.restorer);
    frame->pretcode = (char*)signal.restorer;

    frame->uc.uc_mcontext.fpregs = fpstate;

    frame->uc.uc_flags = sigframe_uc_flags(false);
    frame->uc.uc_link = 0;
    frame->info = *guest_info;

    frame->uc.uc_stack.ss_sp = state->alt_stack.ss_sp;
    frame->uc.uc_stack.ss_size = state->alt_stack.ss_size;
    frame->uc.uc_stack.ss_flags = state->alt_stack.ss_flags;

    if (state->alt_stack.ss_flags & SS_AUTODISARM) {
        state->alt_stack.ss_sp = 0;
        state->alt_stack.ss_size = 0;
        state->alt_stack.ss_flags = SS_DISABLE;
    }

    sigset_t old_mask = frame_signal_mask(state);
    frame->uc.uc_sigmask = old_mask;

    // Now we need to copy the state to the frame
    frame->uc.uc_mcontext.gregs[REG_RAX] = state->GetGpr(X86_REF_RAX);
    frame->uc.uc_mcontext.gregs[REG_RCX] = state->GetGpr(X86_REF_RCX);
    frame->uc.uc_mcontext.gregs[REG_RDX] = state->GetGpr(X86_REF_RDX);
    frame->uc.uc_mcontext.gregs[REG_RBX] = state->GetGpr(X86_REF_RBX);
    frame->uc.uc_mcontext.gregs[REG_RSP] = state->GetGpr(X86_REF_RSP);
    frame->uc.uc_mcontext.gregs[REG_RBP] = state->GetGpr(X86_REF_RBP);
    frame->uc.uc_mcontext.gregs[REG_RSI] = state->GetGpr(X86_REF_RSI);
    frame->uc.uc_mcontext.gregs[REG_RDI] = state->GetGpr(X86_REF_RDI);
    frame->uc.uc_mcontext.gregs[REG_R8] = state->GetGpr(X86_REF_R8);
    frame->uc.uc_mcontext.gregs[REG_R9] = state->GetGpr(X86_REF_R9);
    frame->uc.uc_mcontext.gregs[REG_R10] = state->GetGpr(X86_REF_R10);
    frame->uc.uc_mcontext.gregs[REG_R11] = state->GetGpr(X86_REF_R11);
    frame->uc.uc_mcontext.gregs[REG_R12] = state->GetGpr(X86_REF_R12);
    frame->uc.uc_mcontext.gregs[REG_R13] = state->GetGpr(X86_REF_R13);
    frame->uc.uc_mcontext.gregs[REG_R14] = state->GetGpr(X86_REF_R14);
    frame->uc.uc_mcontext.gregs[REG_R15] = state->GetGpr(X86_REF_R15);
    u64 csgsfs = (u64)state->ctx.cs | ((u64)state->ctx.gs << 16) | ((u64)state->ctx.fs << 32) | ((u64)state->ctx.ss << 48);
    frame->uc.uc_mcontext.gregs[REG_CSGSFS] = csgsfs;
    frame->uc.uc_mcontext.gregs[REG_RIP] = state->GetRip();
    frame->uc.uc_mcontext.gregs[REG_EFL] = state->GetFlags();
    frame->uc.uc_mcontext.gregs[REG_TRAPNO] = get_reg_trapno(get_pc(host_context), sig, guest_info, host_context);
    frame->uc.uc_mcontext.gregs[REG_ERR] = get_reg_err(sig, guest_info, host_context);
    frame->uc.uc_mcontext.gregs[REG_OLDMASK] = old_mask.__val[0];
    frame->uc.uc_mcontext.gregs[REG_CR2] = sig == SIGSEGV ? (u64)guest_info->si_addr : 0;

    save_sigframe_xstate(state, &frame->uc.uc_mcontext.fpregs->fxsave, false);

    state->SetGpr(X86_REF_RSP, (u64)frame);        // set the new stack pointer
    state->SetGpr(X86_REF_RDI, sig);               // set the signal
    state->SetGpr(X86_REF_RSI, (u64)&frame->info); // set the siginfo pointer
    state->SetGpr(X86_REF_RDX, (u64)&frame->uc);   // set the ucontext pointer
    state->SetGpr(X86_REF_RAX, 0);
    state->SetRip(signal.func);
    state->SetFlag(X86_REF_DF, 0);
    bool tf = state->GetFlag(X86_REF_TF);
    if (tf) {
        state->SetFlag(X86_REF_TF, 0);
        felix86_tf_changed(state, false);
    }
    state->SetFlag(X86_REF_RF, 0);

    // Also update the allocatable state in the registers
    u64* regs = get_regs(host_context);
    regs[Allocations::RSP().Index()] = state->GetGpr(X86_REF_RSP);
    regs[Allocations::RDI().Index()] = state->GetGpr(X86_REF_RDI);
    regs[Allocations::RSI().Index()] = state->GetGpr(X86_REF_RSI);
    regs[Allocations::RDX().Index()] = state->GetGpr(X86_REF_RDX);
    regs[Allocations::RAX().Index()] = state->GetGpr(X86_REF_RAX);
    regs[Allocations::RIP().Index()] = state->GetRip();
}

static void setupFrame_x86_rt(RegisteredSignal& signal, int sig, ThreadState* state, siginfo_t* guest_info, ucontext_t* host_context) {
    // sigreturn trampoline as it exists in the kernel
    // In x86_64 this doesn't exist and instead the user specifies a restorer
    static const struct {
        u8 movl;
        u32 val;
        u16 int80;
        u8 pad;
    } __attribute__((packed)) code = {
        0xb8,
        felix86_x86_32_rt_sigreturn,
        0x80cd,
        0,
    };

    if (!(signal.flags & SA_RESTORER) && signal.restorer) {
        WARN("Legacy altstack switching detected");
    }

    bool use_altstack = signal.flags & SA_ONSTACK;
    u64 rsp = state->GetGpr(X86_REF_RSP);
    if (use_altstack) {
        if (sa_ss_flags(state) == 0) {
            rsp = (u64)state->alt_stack.ss_sp + state->alt_stack.ss_size;
        }
    }

    if (rsp == 0) {
        WARN("RSP is null, use_altstack: %d... using original stack", use_altstack);
        rsp = state->GetGpr(X86_REF_RSP);
        ASSERT(rsp != 0);
    } else if (use_altstack) {
        VERBOSE("Altstack was established");
    }

    rsp = (rsp - sigframe_fpstate_size()) & ~63ull;
    rsp -= offsetof(x86_fpstate, fxsave);

    x86_fpstate* fpstate = (x86_fpstate*)rsp;
    ASSERT((u64)fpstate < UINT32_MAX);

    felix86_fsave_32(state->ctx, &fpstate->fsave);
    fpstate->fsave.cw_hi = 0xFFFF;
    fpstate->fsave.sw_hi = 0xFFFF;
    fpstate->fsave.tw_hi = 0xFFFF;
    fpstate->magic = 0; // extended state
    fpstate->status = state->ctx.fpu_sw;
    save_sigframe_xstate(state, &fpstate->fxsave, true);

    rsp -= sizeof(x86_rt_sigframe);

    rsp = ((rsp + 4) & -16ul) - 4;

    x86_rt_sigframe* frame = (x86_rt_sigframe*)rsp;
    ASSERT((u64)frame < UINT32_MAX);
    memcpy(frame->retcode, &code, sizeof(code));
    frame->pretcode = (u32)(u64)(char*)frame->retcode;
    if (signal.flags & SA_RESTORER) {
        frame->pretcode = signal.restorer;
    }

    frame->info = *guest_info;

    frame->uc.uc_mcontext.ax = state->GetGpr(X86_REF_RAX);
    frame->uc.uc_mcontext.cx = state->GetGpr(X86_REF_RCX);
    frame->uc.uc_mcontext.dx = state->GetGpr(X86_REF_RDX);
    frame->uc.uc_mcontext.bx = state->GetGpr(X86_REF_RBX);
    frame->uc.uc_mcontext.sp = state->GetGpr(X86_REF_RSP);
    frame->uc.uc_mcontext.bp = state->GetGpr(X86_REF_RBP);
    frame->uc.uc_mcontext.si = state->GetGpr(X86_REF_RSI);
    frame->uc.uc_mcontext.di = state->GetGpr(X86_REF_RDI);
    frame->uc.uc_mcontext.sp_at_signal = state->GetGpr(X86_REF_RSP);
    frame->uc.uc_mcontext.ip = state->GetRip();
    frame->uc.uc_mcontext.flags = state->GetFlags();
    frame->uc.uc_mcontext.fs = state->ctx.fs;
    frame->uc.uc_mcontext.gs = state->ctx.gs;
    frame->uc.uc_mcontext.cs = state->ctx.cs;
    frame->uc.uc_mcontext.ds = state->ctx.ds;
    frame->uc.uc_mcontext.ss = state->ctx.ss;
    frame->uc.uc_mcontext.es = state->ctx.es;
    frame->uc.uc_mcontext.__fsh = 0;
    frame->uc.uc_mcontext.__gsh = 0;
    frame->uc.uc_mcontext.__csh = 0;
    frame->uc.uc_mcontext.__dsh = 0;
    frame->uc.uc_mcontext.__ssh = 0;
    frame->uc.uc_mcontext.__esh = 0;
    frame->uc.uc_mcontext.cr2 = sig == SIGSEGV ? (u32)(u64)guest_info->si_addr : 0;
    frame->uc.uc_mcontext.trapno = get_reg_trapno(get_pc(host_context), sig, guest_info, host_context);
    frame->uc.uc_mcontext.err = get_reg_err(sig, guest_info, host_context);
    frame->uc.uc_flags = sigframe_uc_flags(true);
    frame->uc.uc_stack.ss_sp = (u32)(u64)state->alt_stack.ss_sp;
    frame->uc.uc_stack.ss_size = state->alt_stack.ss_size;
    frame->uc.uc_stack.ss_flags = state->alt_stack.ss_flags;
    if (state->alt_stack.ss_flags & SS_AUTODISARM) {
        state->alt_stack.ss_sp = 0;
        state->alt_stack.ss_size = 0;
        state->alt_stack.ss_flags = SS_DISABLE;
    }
    sigset_t old_mask = frame_signal_mask(state);
    frame->uc.uc_sigmask = old_mask;
    frame->uc.uc_mcontext.fpstate = (u32)(u64)fpstate;
    frame->uc.uc_mcontext.oldmask = (u32)old_mask.__val[0];

    // These are laid out in the frame in the argument order, we don't need to push any arguments
    frame->sig = sig;
    frame->pinfo = (u32)(u64)&frame->info;
    frame->puc = (u32)(u64)&frame->uc;

    state->SetGpr(X86_REF_RSP, (u64)frame); // set the new stack pointer
    state->SetGpr(X86_REF_RAX, 0);
    state->SetRip(signal.func);
    state->SetFlag(X86_REF_DF, 0);
    bool tf = state->GetFlag(X86_REF_TF);
    if (tf) {
        state->SetFlag(X86_REF_TF, 0);
        felix86_tf_changed(state, false);
    }
    state->SetFlag(X86_REF_RF, 0);
    state->ctx.ds = 0x2b;
    state->ctx.es = 0x2b;

    // Also update the allocatable state in the registers
    u64* regs = get_regs(host_context);
    regs[Allocations::RSP().Index()] = state->GetGpr(X86_REF_RSP);
    regs[Allocations::RAX().Index()] = state->GetGpr(X86_REF_RAX);
    regs[Allocations::RIP().Index()] = state->GetRip();
}

static void setupFrame_x86(RegisteredSignal& signal, int sig, ThreadState* state, siginfo_t* guest_info, ucontext_t* host_context) {
    static const struct {
        u16 poplmovl;
        u32 val;
        u16 int80;
    } __attribute__((packed)) code = {
        0xb858, /* popl %eax ; movl $...,%eax */
        felix86_x86_32_sigreturn,
        0x80cd, /* int $0x80 */
    };

    // Kernel mentions some legacy altstack switching method, ensure it's not used until we find a program that does
    ASSERT(!(state->ctx.ss != state->ctx.ds && !(signal.flags & SA_RESTORER) && signal.restorer));
    u64 rsp = state->GetGpr(X86_REF_RSP);
    bool use_altstack = signal.flags & SA_ONSTACK;
    if (use_altstack) {
        if (sa_ss_flags(state) == 0) {
            rsp = (u64)state->alt_stack.ss_sp + state->alt_stack.ss_size;
        }
    }

    if (rsp == 0) {
        WARN("RSP is null, use_altstack: %d... using original stack", use_altstack);
        rsp = state->GetGpr(X86_REF_RSP);
        ASSERT(rsp != 0);
    } else if (use_altstack) {
        VERBOSE("Altstack was established");
    }

    rsp = (rsp - sigframe_fpstate_size()) & ~63ull;
    rsp -= offsetof(x86_fpstate, fxsave);

    x86_fpstate* fpstate = (x86_fpstate*)rsp;
    rsp = rsp - sizeof(x86_legacy_sigframe);
    rsp = ((rsp + 4) & -16ul) - 4;

    x86_legacy_sigframe* frame = (x86_legacy_sigframe*)rsp;
    frame->sc.ax = state->GetGpr(X86_REF_RAX);
    frame->sc.cx = state->GetGpr(X86_REF_RCX);
    frame->sc.dx = state->GetGpr(X86_REF_RDX);
    frame->sc.bx = state->GetGpr(X86_REF_RBX);
    frame->sc.sp = state->GetGpr(X86_REF_RSP);
    frame->sc.bp = state->GetGpr(X86_REF_RBP);
    frame->sc.si = state->GetGpr(X86_REF_RSI);
    frame->sc.di = state->GetGpr(X86_REF_RDI);
    frame->sc.sp_at_signal = state->GetGpr(X86_REF_RSP);
    frame->sc.ip = state->GetRip();
    frame->sc.flags = state->GetFlags();
    frame->sc.fs = state->ctx.fs;
    frame->sc.gs = state->ctx.gs;
    frame->sc.cs = state->ctx.cs;
    frame->sc.ds = state->ctx.ds;
    frame->sc.ss = state->ctx.ss;
    frame->sc.es = state->ctx.es;
    frame->sc.__fsh = 0;
    frame->sc.__gsh = 0;
    frame->sc.__csh = 0;
    frame->sc.__dsh = 0;
    frame->sc.__ssh = 0;
    frame->sc.__esh = 0;
    frame->sc.cr2 = sig == SIGSEGV ? (u32)(u64)guest_info->si_addr : 0;
    frame->sc.trapno = get_reg_trapno(get_pc(host_context), sig, guest_info, host_context);
    frame->sc.err = get_reg_err(sig, guest_info, host_context);
    sigset_t old_mask = frame_signal_mask(state);
    frame->sc.oldmask = old_mask.__val[0];
    ASSERT((u64)frame < UINT32_MAX);
    memcpy(frame->retcode, &code, sizeof(code));
    frame->pretcode = (u32)(u64)(char*)frame->retcode;
    if (signal.flags & SA_RESTORER) {
        frame->pretcode = signal.restorer;
    }
    frame->sig = sig;
    frame->extramask = old_mask.__val[0] >> 32;
    felix86_fsave_32(state->ctx, &fpstate->fsave);
    fpstate->magic = 0; // extended state
    fpstate->status = state->ctx.fpu_sw;
    // Doesn't happen on FSAVE, only on signal
    fpstate->fsave.cw_hi = 0xFFFF;
    fpstate->fsave.sw_hi = 0xFFFF;
    fpstate->fsave.tw_hi = 0xFFFF;
    save_sigframe_xstate(state, &fpstate->fxsave, true);
    frame->sc.fpstate = (u32)(u64)fpstate;

    state->SetGpr(X86_REF_RSP, (u64)frame); // set the new stack pointer
    state->SetGpr(X86_REF_RAX, sig);
    state->SetGpr(X86_REF_RDX, 0);
    state->SetGpr(X86_REF_RCX, 0);
    state->SetRip(signal.func);
    state->SetFlag(X86_REF_DF, 0);
    bool tf = state->GetFlag(X86_REF_TF);
    if (tf) {
        state->SetFlag(X86_REF_TF, 0);
        felix86_tf_changed(state, false);
    }
    state->SetFlag(X86_REF_RF, 0);
    state->ctx.ds = 0x2b;
    state->ctx.es = 0x2b;

    // Also update the allocatable state in the registers
    u64* regs = get_regs(host_context);
    regs[Allocations::RSP().Index()] = state->GetGpr(X86_REF_RSP);
    regs[Allocations::RAX().Index()] = state->GetGpr(X86_REF_RAX);
    regs[Allocations::RDX().Index()] = state->GetGpr(X86_REF_RDX);
    regs[Allocations::RCX().Index()] = state->GetGpr(X86_REF_RCX);
    regs[Allocations::RIP().Index()] = state->GetRip();
}

static void setupFrame(RegisteredSignal& signal, int sig, ThreadState* state, siginfo_t* guest_info, ucontext_t* host_context) {
    VERBOSE("Preparing frame for sig %d with si_code=%d", sig, guest_info->si_code);
    if (!signal.mode32) {
        setupFrame_x64(signal, sig, state, guest_info, host_context);
    } else {
        if (signal.flags & SA_SIGINFO) {
            setupFrame_x86_rt(signal, sig, state, guest_info, host_context);
        } else {
            setupFrame_x86(signal, sig, state, guest_info, host_context);
        }
    }
    state->ctx.cs = signal.mode32 ? 0x23 : 0x33;
}

static void restore_sigcontext_32(ThreadState* state, x86_sigcontext_32* ctx) {
    state->SetGpr(X86_REF_RAX, ctx->ax);
    state->SetGpr(X86_REF_RCX, ctx->cx);
    state->SetGpr(X86_REF_RDX, ctx->dx);
    state->SetGpr(X86_REF_RBX, ctx->bx);
    state->SetGpr(X86_REF_RSP, ctx->sp);
    state->SetGpr(X86_REF_RBP, ctx->bp);
    state->SetGpr(X86_REF_RSI, ctx->si);
    state->SetGpr(X86_REF_RDI, ctx->di);
    state->SetRip(ctx->ip);

    u64 flags = ctx->flags;
    bool cf = (flags >> 0) & 1;
    bool pf = (flags >> 2) & 1;
    bool af = (flags >> 4) & 1;
    bool zf = (flags >> 6) & 1;
    bool sf = (flags >> 7) & 1;
    bool tf = (flags >> 8) & 1;
    bool of = (flags >> 11) & 1;
    bool df = (flags >> 10) & 1;
    state->SetFlag(X86_REF_CF, cf);
    state->SetFlag(X86_REF_PF, pf);
    state->SetFlag(X86_REF_AF, af);
    state->SetFlag(X86_REF_ZF, zf);
    state->SetFlag(X86_REF_SF, sf);
    state->SetFlag(X86_REF_OF, of);
    state->SetFlag(X86_REF_DF, df);
    bool old_tf = state->GetFlag(X86_REF_TF);
    if (old_tf != tf) {
        state->SetFlag(X86_REF_TF, tf);
        felix86_tf_changed(state, tf);
    }

    state->ctx.cs = ctx->cs;
    state->ctx.ss = ctx->ss;
    state->ctx.ds = ctx->ds;
    state->ctx.es = ctx->es;
    state->ctx.fs = ctx->fs;
    state->ctx.gs = ctx->gs;
}

void Signals::sigreturn(ThreadState* state, bool rt) {
    state->sigreturned = true;
    u64 rsp = state->GetGpr(X86_REF_RSP);

    if (state->ctx.Mode32()) {
        // In 32-bit mode, rt_sigreturn signals pop just the return address while legacy signals pop the sig value too, see trampoline
        rsp -= rt ? 4 : 8;
        x86_rt_sigframe* rt_frame = (x86_rt_sigframe*)rsp;
        x86_legacy_sigframe* legacy_frame = (x86_legacy_sigframe*)rsp;

        SIGLOG("------- 32-bit rt_sigreturn TID: %d returning to RIP=%lx -------", gettid(), state->GetRip());
        x86_sigcontext_32* ctx;
        if (rt) {
            ctx = &rt_frame->uc.uc_mcontext;
        } else {
            ctx = &legacy_frame->sc;
        }
        restore_sigcontext_32(state, ctx);
        x86_fpstate* fps = (x86_fpstate*)(u64)ctx->fpstate;
        restore_sigframe_xstate(state, &fps->fxsave, &fps->fsave);

        // Restore signal mask to what it was supposed to be outside of signal handler
        sigset_t new_set;
        if (rt) {
            new_set = rt_frame->uc.uc_sigmask;
        } else {
            sigemptyset(&new_set);
            new_set.__val[0] = legacy_frame->sc.oldmask | ((u64)legacy_frame->extramask << 32);
        }
        Signals::sigprocmask(state, SIG_SETMASK, &new_set, nullptr);
        if (rt) {
            stack_t host_stack = rt_frame->uc.uc_stack;
            Signals::sigaltstack(state, &host_stack, nullptr, 0);
        }
    } else {
        // When the signal handler returned, it popped the return address, which is the 8 bytes "pretcode" field in the sigframe
        // We need to adjust the rsp back before reading the entire struct.
        rsp -= 8;
        x64_rt_sigframe* frame = (x64_rt_sigframe*)rsp;
        rsp += sizeof(x64_rt_sigframe);

        // The registers need to be restored to what they were before the signal handler was called, or what the signal handler changed them to.
        state->SetGpr(X86_REF_RAX, frame->uc.uc_mcontext.gregs[REG_RAX]);
        state->SetGpr(X86_REF_RCX, frame->uc.uc_mcontext.gregs[REG_RCX]);
        state->SetGpr(X86_REF_RDX, frame->uc.uc_mcontext.gregs[REG_RDX]);
        state->SetGpr(X86_REF_RBX, frame->uc.uc_mcontext.gregs[REG_RBX]);
        state->SetGpr(X86_REF_RSP, frame->uc.uc_mcontext.gregs[REG_RSP]);
        state->SetGpr(X86_REF_RBP, frame->uc.uc_mcontext.gregs[REG_RBP]);
        state->SetGpr(X86_REF_RSI, frame->uc.uc_mcontext.gregs[REG_RSI]);
        state->SetGpr(X86_REF_RDI, frame->uc.uc_mcontext.gregs[REG_RDI]);
        state->SetGpr(X86_REF_R8, frame->uc.uc_mcontext.gregs[REG_R8]);
        state->SetGpr(X86_REF_R9, frame->uc.uc_mcontext.gregs[REG_R9]);
        state->SetGpr(X86_REF_R10, frame->uc.uc_mcontext.gregs[REG_R10]);
        state->SetGpr(X86_REF_R11, frame->uc.uc_mcontext.gregs[REG_R11]);
        state->SetGpr(X86_REF_R12, frame->uc.uc_mcontext.gregs[REG_R12]);
        state->SetGpr(X86_REF_R13, frame->uc.uc_mcontext.gregs[REG_R13]);
        state->SetGpr(X86_REF_R14, frame->uc.uc_mcontext.gregs[REG_R14]);
        state->SetGpr(X86_REF_R15, frame->uc.uc_mcontext.gregs[REG_R15]);
        state->SetRip(frame->uc.uc_mcontext.gregs[REG_RIP]);

        u64 csgsfs = frame->uc.uc_mcontext.gregs[REG_CSGSFS];
        state->ctx.cs = csgsfs & 0xFFFF;
        state->ctx.ss = (csgsfs >> 48) & 0xFFFF;
        if (state->ctx.Mode32()) {
            state->SetGpr(X86_REF_RSP, (u32)state->GetGpr(X86_REF_RSP));
        }

        SIGLOG("------- 64-bit rt_sigreturn TID: %d returning to RIP=%lx -------", gettid(), state->GetRip());

        u64 flags = frame->uc.uc_mcontext.gregs[REG_EFL];
        bool cf = (flags >> 0) & 1;
        bool pf = (flags >> 2) & 1;
        bool af = (flags >> 4) & 1;
        bool zf = (flags >> 6) & 1;
        bool sf = (flags >> 7) & 1;
        bool tf = (flags >> 8) & 1;
        bool of = (flags >> 11) & 1;
        bool df = (flags >> 10) & 1;
        state->SetFlag(X86_REF_CF, cf);
        state->SetFlag(X86_REF_PF, pf);
        state->SetFlag(X86_REF_AF, af);
        state->SetFlag(X86_REF_ZF, zf);
        state->SetFlag(X86_REF_SF, sf);
        state->SetFlag(X86_REF_OF, of);
        state->SetFlag(X86_REF_DF, df);
        bool old_tf = state->GetFlag(X86_REF_TF);
        if (old_tf != tf) {
            state->SetFlag(X86_REF_TF, tf);
            felix86_tf_changed(state, tf);
        }

        restore_sigframe_xstate(state, &frame->uc.uc_mcontext.fpregs->fxsave, nullptr);

        // Restore signal mask to what it was supposed to be outside of signal handler
        Signals::sigprocmask(state, SIG_SETMASK, &frame->uc.uc_sigmask, nullptr);
        Signals::sigaltstack(state, &frame->uc.uc_stack, nullptr, 0);
    }
}

struct riscv_v_state {
    unsigned long vstart;
    unsigned long vl;
    unsigned long vtype;
    unsigned long vcsr;
    unsigned long vlenb;
    void* datap;
};

[[maybe_unused]] static u64* get_fprs(void* ctx) {
#ifdef __riscv
    return (u64*)((ucontext_t*)ctx)->uc_mcontext.__fpregs.__d.__f;
#else
    UNREACHABLE();
    return nullptr;
#endif
}

static riscv_v_state* get_riscv_vector_state(void* ctx) {
#ifdef __riscv
    ucontext_t* context = (ucontext_t*)ctx;
    mcontext_t* mcontext = &context->uc_mcontext;
    unsigned int* reserved = mcontext->__fpregs.__q.__glibc_reserved;

    // Normally the glibc should have better support for this, but this will be fine for now
    if (reserved[1] != 0x53465457) { // RISC-V V extension magic number that indicates the presence of vector state
        return nullptr;              // old kernel version, unsupported, we can't get the vector state and the vector regs may be unstable
    }

    void* after_fpregs = reserved + 3;
    riscv_v_state* v_state = (riscv_v_state*)after_fpregs;
    return v_state;
#else
    return nullptr;
#endif
}

static void pull_registers_from_context(ThreadState* state, ucontext_t* uctx) {
    // Pull registers out from statically allocated registers and commit them to memory
    riscv_v_state* vector_state = get_riscv_vector_state(uctx);
    if (!vector_state) {
        ERROR("Kernel version too old, can't recover vector state");
    }

    std::array<XmmReg, 32> xmm_regs;
    u8* datap = (u8*)vector_state->datap;
    for (int i = 0; i < 32; i++) {
        xmm_regs[i] = *(XmmReg*)datap;
        datap += vector_state->vlenb;
    }

    for (int i = 0; i < 16; i++) {
        x86_ref_e ref = (x86_ref_e)(X86_REF_XMM0 + i);
        state->SetXmm(ref, xmm_regs[Allocations::allocatedXMM(ref).Index()]);
    }

    u64* regs = get_regs(uctx);
    for (int i = 0; i < 16; i++) {
        x86_ref_e ref = (x86_ref_e)(X86_REF_RAX + i);
        state->SetGpr(ref, regs[Allocations::allocatedGPR(ref).Index()]);
    }

    state->SetFlag(X86_REF_OF, regs[Allocations::OF().Index()]);
    state->SetFlag(X86_REF_CF, regs[Allocations::CF().Index()]);
    state->SetFlag(X86_REF_ZF, regs[Allocations::ZF().Index()]);
    state->SetFlag(X86_REF_SF, regs[Allocations::SF().Index()]);
    state->SetRip(regs[Allocations::RIP().Index()]);
    // The rest of the state is never statically allocated, so at safepoints it is always correct in memory
}

// Set ucontext_t register values in preparation of signal and setup the stack
// Afterwards we return from the signal handler normally. The RISC-V PC will be set to the
// dispatcher and the x86 RIP to the signal handler.
static void prepare_guest_signal(int sig, siginfo_t* guest_info, ucontext_t* uctx) {
    ThreadState* state = ThreadState::Get();

    // While we *could* just jump to the handler and let the registers be
    // we pull them to ThreadState so we can construct the signal context using ThreadState instead of ucontext_t
    // as it makes the code cleaner
    pull_registers_from_context(state, uctx);

    const bool traced = Ptrace::is_traced(state);
    if (traced) {
        int old_sig = sig;
        Ptrace::raise_stop(StopType::SignalDeliveryStop, sig, guest_info);
        if (sig == 0) {
            // Reload the registers from ThreadState as it may have been changed remotely by the tracer
            set_pc(uctx, state->recompiler->getRestoreState());
            restore_saved_signal_mask(state, uctx);
            GUESTPTRACELOG("Skipping signal %d", old_sig);
            return;
        } else if (old_sig != sig) {
            GUESTPTRACELOG("Tracer changed our signal from %d to %d", old_sig, sig);
        }
    }

    RegisteredSignal* handler = SignalHandlerTable::getRegisteredSignal(state->signal_table, sig);
    SignalBehavior behavior = SignalBehavior::Handler;
    // Normally we passthrough SIG_DFL and SIG_IGN to the kernel
    // However for signals used by the emulator we must install a signal handler, so we need to handle
    // the default behavior here. Also when a process is traced we capture and defer all signals so we need to manually
    // ignore them or handle their default behavior here too
    if (handler->func == 1) {
        SIGLOG("Got signal %d with SIG_IGN handler", sig);
        behavior = SignalBehavior::Ignore;
    } else if (handler->func == 0) {
        SIGLOG("Got signal %d with SIG_DFL handler", sig);
        behavior = get_default_behavior(sig);
    }

    switch (behavior) {
    case SignalBehavior::Handler: {
        // Continue below to handle it...
        break;
    }
    case SignalBehavior::Stop: {
        WARN("Signal %d with default behavior stop?", sig);
        [[fallthrough]];
    }
    case SignalBehavior::Terminate:
    case SignalBehavior::Core: {
        // Unblock signal and reraise it to get the default behavior
        // This will make processes that wait on this process to see the correct
        // result in waitpid & co
        WARN("Signal %d with default behavior, terminating...", sig);
        g_process_globals.shm_manager.unlink();
        struct sigaction sa;
        sa.sa_handler = SIG_DFL;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        int result = syscall(SYS_rt_sigaction, sig, &sa, nullptr, sizeof(u64));
        if (sig != SIGSTOP) { // can happen during ptrace scenarios
            ASSERT(result == 0);
            sigset_t set;
            sigemptyset(&set);
            sigaddset(&set, sig);
            ASSERT(syscall(SYS_rt_sigprocmask, SIG_UNBLOCK, &set, nullptr, sizeof(u64)) == 0);
        }
        state->ptrace_data.constants.is_terminating = true;
        syscall(SYS_tgkill, getpid(), gettid(), sig);
        ERROR("Our attempt to terminate with sig %d failed?", sig); // should not be skipped by tracer as is_terminating is set
        break;
    }
    case SignalBehavior::Ignore: {
        SIGLOG("Signal %d with ignore behavior, skipping...", sig);
        if (traced) {
            set_pc(uctx, state->recompiler->getRestoreState());
        }
        restore_saved_signal_mask(state, uctx);
        return;
    }
    }

    u64 rip = state->GetRip();

    setupFrame(*handler, sig, state, guest_info, uctx);

    sigset_t set;
    sigemptyset(&set);
    if (handler->flags & SA_NODEFER) {
        WARN("Preparing signal with SA_NODEFER");
    } else {
        sigaddset(&set, sig);
    }
    sigorset(&set, &set, (const sigset_t*)&handler->mask);
    int result = Signals::sigprocmask(state, SIG_BLOCK, &set, nullptr);
    ASSERT(result == 0);

    // Sigprocmask sets the mask inside the signal handler, set it outside too
    sigset_t host_new_mask = state->signal_mask;
    sigandset(&host_new_mask, &state->signal_mask, Signals::hostSignalMask());
    uctx->uc_sigmask = host_new_mask;

    SIGLOG("Preparing signal %s (%d) during RIP=%lx, RSP=%lx, handler at %lx", sigdescr_np(sig), sig, rip, state->ctx.gprs[X86_REF_RSP],
           handler->func);

    if (handler->flags & SA_RESETHAND) {
        Signals::registerSignalHandler(state, sig, (u64)SIG_DFL, handler->mask, handler->flags, handler->restorer);
    }
    set_pc(uctx, state->recompiler->getCompileNext(state->ctx.Mode32()));
}

static void prepare_synchronous_signal(ThreadState* state, int sig, siginfo_t* info, void* ctx, u64 rip) {
    // Set the RIP register to actual instruction that faulted so that prepare_guest_signal picks it up for the context
    get_regs(ctx)[Allocations::RIP().Index()] = rip;

    RegisteredSignal* handler = SignalHandlerTable::getRegisteredSignal(state->signal_table, sig);
    const bool blocked = sigismember(&state->signal_mask, sig);
    if (blocked || handler->func == (u64)SIG_IGN) {
        handler->func = (u64)SIG_DFL;
        if (blocked) {
            sigdelset(&state->signal_mask, sig);
        }
    }
    prepare_guest_signal(sig, info, (ucontext_t*)ctx);
}

static void defer_signal(ThreadState* state, int sig, siginfo_t* info, void* ctx) {
    // Asynchronous signal, defer
    // If we were in a safepoint, the signal would've been handled
    ASSERT(sig >= 1 && sig <= 64);
    u64 full = -1ull;
    ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &full, nullptr, sizeof(u64)) == 0);
    int index = sig - 1;
    u64 pc = get_pc(ctx);

    state->deferred_signals |= 1ull << index;
    if (index <= 30) {
        state->deferred_standard_info[index] = *info;
    } else {
        // NOTE: This is wasteful. However, we can't use e.g. std::vector::push_back or similar functions that depend
        // on malloc here, as we are in a signal handler that can happen whenever. A smarter implementation might allocate
        // arenas for these and save quite a bit of memory per signal, but it is quite rare we get many queued signals anyway
        // and this is a significantly simpler and foolproof implementation
        // TODO: one day consider using arenas for this
        void* mem = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        ASSERT(mem != MAP_FAILED);
        SignalQueueNode* new_node = (SignalQueueNode*)mem;
        new_node->info = *info;
        new_node->next = nullptr;
        // Since the host signal handler is always registered without SA_NODEFER, there's no
        // possibility of a race here as the same signal can't happen here
        SignalQueueNode* node = state->deferred_realtime_info[index - 31];
        if (!node) {
            state->deferred_realtime_info[index - 31] = new_node;
        } else {
            size_t count = 0;
            while (node->next) {
                node = node->next;
                count++;
            }
            if (count <= 32) {
                node->next = new_node;
            } else {
                IMPORTANT("Too many realtime signals of SIGRT%d, dropping signal", sig);
            }
        }
    }
    // Make our safepoints fault
    u64 effective_deferred_signals = state->deferred_signals & ~state->signal_mask.__val[0];
    if (effective_deferred_signals != 0) {
        state->ArmSafepoint();
    }
    state->effective_deferred_signals |= effective_deferred_signals;
    if (state->recompiler->isInInterruptibleSyscall(pc) &&
        // If there's no effective deferred signals then continue with the syscall
        state->effective_deferred_signals != 0) {
        set_pc(ctx, (u64)state->recompiler->getInterruptibleSyscallEintrAddress());
    }
    SIGLOG("Deferring signal %s (%d) during RIP=%lx", sigdescr_np(sig), sig, state->GetRip());
}

static bool handle_scan_ahead_fault(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    if (!current_state->in_scan_ahead) {
        return false;
    }

    if (info->si_code <= 0) {
        // Asynchronous sigsegv?
        return false;
    }

    u64 fault_addr = (u64)info->si_addr;
    if (fault_addr < current_state->scan_ahead_address || fault_addr >= current_state->scan_ahead_address + ZYDIS_MAX_INSTRUCTION_LENGTH) {
        // Unrelated fault?
        return false;
    }

    // If a SIGSEGV happens during scan ahead, that means the address we are scanning is not valid. While there
    // are other ways of checking (e.g. via /proc/self/maps or our mapper) they are slower than just assuming
    // we won't segfault and long jumping out in the extraordinarily rare chance it happens
    IMPORTANT("Scan ahead faulted at RIP=%lx with target=%lx", current_state->ctx.rip, fault_addr);
    siglongjmp(current_state->scan_ahead_buffer, SIGSEGV);
    UNREACHABLE();
}

static bool handle_safepoint(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    // We used to check if the faulting instruction is the safepoint instruction, but that can get patched away
    // if the block is invalidated, so check if we are at the deferred fault page address instead
    const bool normal = info->si_addr == (u8*)current_state + (i32)Safepoint::Normal;
    const bool loop_head = info->si_addr == (u8*)current_state + (i32)Safepoint::LoopHead;
    const bool after_syscall = info->si_addr == (u8*)current_state + (i32)Safepoint::AfterSyscall;
    if (!normal && !loop_head && !after_syscall) {
        // Not in a safepoint, don't handle signal now
        // Return. If no host signal handler picks up this signal, then it will be deferred
        return false;
    }

    if (!current_state->recompiler->isInJitCode(pc) && !current_state->recompiler->isInThunkArea(pc)) {
        // Not in JIT code, rare but possible
        SIGLOG("Not in jit code");
        return false;
    }

    // Mask signals until we are done messing with these
    u64 full = -1ull, old;
    ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &full, &old, sizeof(u64)) == 0);

    bool poked = current_state->TakePoke();

    int sig;
    siginfo_t guest_info;
    bool is_signal = current_state->effective_deferred_signals;
    if (is_signal) {
        // While the order of standard signals is unspecified, if standard and real-time signals are queued
        // standard signals are serviced first, and real-time signals follow a least to most order
        // Thus we just get the least significant set bit
        sig = __builtin_ctzll(current_state->effective_deferred_signals);

        if (current_state->syscall_restart == SyscallRestart::RestartAlways || current_state->syscall_restart == SyscallRestart::RestartIfSaRestart) {
            RegisteredSignal* signal = SignalHandlerTable::getRegisteredSignal(current_state->signal_table, sig + 1);
            bool restart = current_state->syscall_restart == SyscallRestart::RestartAlways || (signal->flags & SA_RESTART);
            if (restart) {
                ASSERT_MSG(after_syscall, "Not at syscall safepoint?");
                u64* regs = get_regs(context);
                // Set RIP to RIP - 2 to go back to the syscall instruction and restore the RAX
                // We do this in the context and then prepare_guest_signal will pick it up
                regs[Allocations::RIP().Index()] -= 2;
                u8* data = (u8*)regs[Allocations::RIP().Index()];
                ASSERT((data[0] == 0x0f && data[1] == 0x05) || (data[0] == 0xcd && data[1] == 0x80));
                regs[Allocations::RAX().Index()] = current_state->ctx.orig_rax;
            }
            current_state->syscall_restart = SyscallRestart::None;
        }

        // Since we block signals, race here due to another signal being deferred is not possible
        if (sig <= 30) {
            guest_info = current_state->deferred_standard_info[sig];
            current_state->deferred_signals = current_state->deferred_signals & ~(1ull << sig);
            current_state->effective_deferred_signals = current_state->effective_deferred_signals & ~(1ull << sig);
        } else {
            SignalQueueNode* node = current_state->deferred_realtime_info[sig - 31];
            ASSERT(node);
            guest_info = node->info;
            if (node->next == nullptr) {
                current_state->deferred_signals = current_state->deferred_signals & ~(1ull << sig);
                current_state->effective_deferred_signals = current_state->effective_deferred_signals & ~(1ull << sig);
            }
            current_state->deferred_realtime_info[sig - 31] = node->next;
            ASSERT(munmap(node, 4096) == 0);
        }
    }

    u64& ripreg = get_regs(context)[Allocations::RIP().Index()];
    const u64 block_ripreg = ripreg;
    if (loop_head && (is_signal || poked)) {
        BlockMetadata* metadata = get_block_metadata(current_state, pc);
        ASSERT(metadata);
        ripreg = get_actual_rip(current_state, *metadata, pc);
        zext_dirty_upper_halves(current_state, *metadata, pc, context);
    }

    if (poked) {
        QSBR::enter_quiescent_state();
    }

    // Restore safepoint as there's no signals
    if (current_state->effective_deferred_signals == 0) {
        current_state->DisarmSafepoint(true);
    }

    // Safe to restore our mask now
    ASSERT(syscall(SYS_rt_sigprocmask, SIG_SETMASK, &old, nullptr, sizeof(u64)) == 0);

    if (is_signal) {
        // This gives us a 0-indexed signal, but the actual signal number starts from 1
        sig += 1;

        // Handle signal...
        // In order to handle the signal, we need to set the context in such a way that the JIT will jump
        // to the dispatcher after returning, the stack will be well prepared. When finished, the code will naturally return to where it was supposed
        // to return because sigreturn will set the PC according to the ucontext. Or it will longjmp out, but we don't care because we are out of the
        // host signal handler. Being in a safepoint means we can do this PC manipulation without worrying about potential locks or stack overflows
        prepare_guest_signal(sig, &guest_info, context);
    }

    if (poked && get_pc(context) == pc) {
        // We were poked and there's no pending signal, go back to the dispatcher as our block may no longer exist
        set_pc(context, current_state->recompiler->getCompileNext(current_state->ctx.Mode32()));
    }

    if (loop_head && get_pc(context) == pc) {
        // If PC didn't change and we are returning to the code instead of the dispatcher
        // (which can happen if signal was ignored for example) then set the RIP back to
        // block start as is expected at loop heads
        ripreg = block_ripreg;
    }
    return true;
}

static bool handle_smc(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    // Some functions, like felix86_bts may modify guest memory so SMC may happen during them
    // This behavior is seen in Mortal Kombat 1
    bool in_rmw = current_state->in_rmw_function;
    if (!current_state->recompiler->isInJitCode(pc) && !in_rmw) {
        WARN("We hit a SIGSEGV ACCERR but PC is not in JIT code...");
        return false;
    }

    bool is_store = false;
    u8* bytes = (u8*)pc;
    u8 first_byte = bytes[0];
    if ((first_byte & 0x3) != 0x3) {
        u16 instr = first_byte | (bytes[1] << 8);
        u8 quadrant = instr & 0x3;
        u8 funct3 = (instr >> 13) & 0x7;
        if (quadrant == 0) {
            if (funct3 >= 5) {
                is_store = true;
            } else if (funct3 == 4) {
                u8 sub = (instr >> 10) & 0x7;
                is_store = sub == 2 || sub == 3;
            }
        }
    } else {
        switch (first_byte & 0x7f) {
        case 0x23: // STORE
        case 0x27: // STORE-FP
        case 0x2f: // AMO
            is_store = true;
            break;
        default:
            break;
        }
    }

    if (!is_store) {
        WARN("We hit a SIGSEGV ACCERR but instruction is not store");
        return false;
    }

    if (g_config.guest_memory_tracking_enabled) {
        std::optional<int> prot = g_mapper->get_region_protections(info->si_addr);
        if (prot.has_value() && (*prot & PROT_WRITE)) {
            // If a fault happens on store but the guest protections allow writing it must mean that it is SMC
            // as we modified the host protections to read-only when we recompiled the block
        } else {
            // If the guest protections don't allow writing then this fault should be passed to the guest
            return false;
        }
    }

#ifdef __riscv
    u64 rip = context->uc_mcontext.__gregs[Allocations::RIP().Index()];
    SMCLOG("Handling SMC on %lx during PC: %lx and RIP of block: %lx", (u64)info->si_addr, pc, rip);
#endif
    u64 write_address = (u64)info->si_addr & ~0xFFFull;
    {
        auto smc_guard = g_mapper->lock_smc();
        Recompiler::invalidateRangeGlobal(write_address, write_address + 1, "self-modifying code", InvalidationKind::Modify);
        g_mapper->mark_rw(write_address, 0x1000);
    }
    FELIX86_PROFILE_INSTANT_INCREMENT(current_state->thread_stats, AccumulatedSMCCount, 1);
    return true;
}

static bool handle_wild_sigsegv(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    if (g_config.abort_sigsegv) {
        // A bug that may pop up if we have issues in our address cache or code cache is an invalid address
        // These would usually manifest as jump to null page or to a bogus address with upper bits set
        // So we check those conditions here and collect important info that may be difficult to obtain
        // from inside the coredump
        if (pc < mmap_min_addr() || (pc & ~mmap_max_addr())) {
            WARN("Jump to bad address: %lx", pc);
            WARN("RIP: %lx", current_state->ctx.rip);
            TaggedAddress address = TaggedAddress::make(current_state->ctx.rip, current_state->ctx.Mode32());
            BlockMetadata* meta = current_state->recompiler->getCodeCache().getPublishedBlock(address);
            AddressCacheEntry& entry = current_state->getAddressCacheEntry(current_state->ctx.rip);
            if (meta) {
                u64 host_address = (u64)current_state->recompiler->getCodeCache().getBlockCode(meta);
                WARN("BlockMetadata: [%lx, %lx], address_cache: [%lx, %lx]", current_state->ctx.rip, host_address, entry.guest.raw, entry.host);
            } else {
                WARN("BlockMetadata: none for %lx, address_cache: [%lx, %lx]", current_state->ctx.rip, entry.guest.raw, entry.host);
            }
        }

        felix86_coredump();
    }

    // In many cases it's annoying to attach a debugger at the start of a program, because it may be spawning many processes which
    // can trip up gdb and it won't know which fork to follow. The "don't detach forks" mode is also kind of jittery as far as I can see.
    // The capture_sigsegv mode can help us sleep the process for a while to attach gdb and get a proper backtrace.
    bool in_jit_code = current_state->recompiler->isInJitCode(pc);
    bool capture_it = g_config.capture_sigsegv;
    if (capture_it) {
        int pid = gettid();
        PLAIN("I have been hit by a wild SIGSEGV%s! My TID is %d, you have 40 seconds to attach gdb using `gdb -p %d` to find out why! If you "
              "think "
              "this SIGSEGV was intended, disabled this mode by unsetting the `capture_sigsegv` option.",
              !in_jit_code ? ANSI_BOLD " in emulator code" ANSI_COLOR_RESET : "", pid, pid);

        if (g_config.calltrace) {
            LOG("Current RIP:");
            if (in_jit_code) {
                auto current_block = get_block_metadata(current_state, pc);
                if (current_block) {
                    u64 actual_rip = get_actual_rip(current_state, *current_block, pc);
                    print_address(actual_rip);
                } else {
#ifdef __riscv
                    WARN("Failed to get actual RIP, block: %lx", context->uc_mcontext.__gregs[Allocations::RIP().Index()]);
#endif
                }
            } else {
                print_address(current_state->ctx.rip);
            }
        }

        if (g_config.calltrace) {
            dump_states();
        }
        ::sleep(40);
        return true;
    } else {
        // TODO: we already have a path for default behavior terminating signals, but it only happens
        // on signals that are in jit code. Fix and replace this entire branch with return false
        if (in_jit_code) {
            return false;
        }

        if (info->si_code <= 0) {
            return false;
        }

        if (current_state->force_defer_synchronous) {
            return false;
        }

        RegisteredSignal* handler = SignalHandlerTable::getRegisteredSignal(current_state->signal_table, SIGSEGV);
        if (handler->func == (u64)SIG_DFL || handler->func == (u64)SIG_IGN || sigismember(&current_state->signal_mask, SIGSEGV)) {
            // We need to die from a SIGSEGV, set the handler to default and unmask it
            WARN("SIGSEGV with default behavior, terminating...");
            ASSERT((i64)signal(SIGSEGV, SIG_DFL) > 0);
            sigset_t set;
            sigemptyset(&set);
            sigaddset(&set, SIGSEGV);
            ASSERT(sigprocmask(SIG_UNBLOCK, &set, nullptr) == 0);
            raise(SIGSEGV);
            UNREACHABLE();
        }
        return true;
    }
}

static bool handle_wild_sigabrt(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    // Similar to SIGSEGV sleeping, SIGABRT can be nice to capture because it's called when guest errors like
    // stack smashing happen.
    bool in_jit_code = current_state->recompiler->isInJitCode(pc);
    if (g_config.capture_sigabrt) {
        int pid = gettid();
        PLAIN("I have been hit by a wild SIGABRT%s! My TID is %d, you have 40 seconds to attach gdb using `gdb -p %d` to find out why! If you "
              "think this SIGABRT was intended, disabled this mode by unsetting the `capture_sigabrt` option.",
              !in_jit_code ? ANSI_BOLD " in emulator code" ANSI_COLOR_RESET : "", pid, pid);

        if (g_config.calltrace) {
            LOG("Current RIP:");
            if (in_jit_code) {
                auto current_block = get_block_metadata(current_state, pc);
                if (current_block) {
                    u64 actual_rip = get_actual_rip(current_state, *current_block, pc);
                    print_address(actual_rip);
                } else {
#ifdef __riscv
                    WARN("Failed to get actual RIP, block: %lx", context->uc_mcontext.__gregs[Allocations::RIP().Index()]);
#endif
                }
            } else {
                print_address(current_state->ctx.rip);
            }
        }

        if (g_config.calltrace) {
            dump_states();
        }
        ::sleep(40);
        return true;
    } else {
        return false;
    }
}

static bool handle_synchronous(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    // We can't cause a SIGSEGV SI_KERNEL from RISC-V, so fix up info->si_code to match x86 behavior
    if (!current_state->recompiler->isInBadAddressThunk(pc) && !current_state->recompiler->isInJitCode(pc)) {
        return false;
    }

    u32 faulting_instruction = *(u32*)pc;
    u32 expected_instruction;
    Assembler tas((u8*)&expected_instruction, sizeof(u32));
    tas.SD(x0, 0, x0);
    if (faulting_instruction != expected_instruction) {
        return false;
    }

    // Check the hint right after to make sure this is a hlt
    u32 next_instruction = *(((u32*)pc) + 1);

    u32 expected_divzero, expected_int3, expected_int1, expected_ud2, expected_gp, expected_int_gp, expected_tf;
    u32 expected_not_mapped, expected_not_read, expected_not_exec;
    {
        Assembler tas2((u8*)&expected_divzero, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_DIVZERO);
    }
    {
        Assembler tas2((u8*)&expected_int3, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_INT3);
    }
    {
        Assembler tas2((u8*)&expected_int1, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_INT1);
    }
    {
        Assembler tas2((u8*)&expected_ud2, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_UD2);
    }
    {
        Assembler tas2((u8*)&expected_gp, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_GP);
    }
    {
        Assembler tas2((u8*)&expected_int_gp, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_INT_GP);
    }
    {
        Assembler tas2((u8*)&expected_tf, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_TF);
    }
    {
        Assembler tas2((u8*)&expected_not_mapped, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_NOT_MAPPED);
    }
    {
        Assembler tas2((u8*)&expected_not_read, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_NOT_READ);
    }
    {
        Assembler tas2((u8*)&expected_not_exec, sizeof(u32));
        tas2.SLTIU(x0, x0, FELIX86_HINT_NOT_EXEC);
    }

    u64 actual_rip;
    BlockMetadata* current_block = nullptr;
    if (next_instruction == expected_not_mapped || next_instruction == expected_not_read || next_instruction == expected_not_exec) {
        // In these scenarios there's no block, we are at the bad address thunks and we need to get the RIP from the allocated reg
        actual_rip = get_regs(context)[Allocations::RIP().Index()];
    } else if (next_instruction == expected_tf) {
        // In trap flag scenarios code cache is often cleared, so get_block_metadata won't work
        // However, since single stepping is enabled and ripreg is updated on every instruction
        // the actual rip is whatever the ripreg holds and points to the next instruction
        actual_rip = get_regs(context)[Allocations::RIP().Index()];
    } else {
        current_block = get_block_metadata(current_state, pc);
        ASSERT_MSG(current_block, "Failed to get current block during synchronous signal with PC=%lx, RIP=%lx", pc, current_state->ctx.rip);
        actual_rip = get_actual_rip(current_state, *current_block, pc);
        zext_dirty_upper_halves(current_state, *current_block, pc, context);
    }

    int sig;
    if (next_instruction == expected_divzero) {
        sig = SIGFPE;
        info->si_code = FPE_INTDIV;
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_int3) {
        sig = SIGTRAP;
        info->si_code = SI_KERNEL;
        info->si_addr = nullptr;
        SIGLOG("Hit INT3 instruction");
        // The stop happens after the INT3 instruction in x86
        ASSERT(current_block);
        actual_rip += get_instruction_length(current_state, *current_block, pc);
    } else if (next_instruction == expected_int1) {
        sig = SIGTRAP;
        info->si_code = TRAP_BRKPT;
        SIGLOG("Hit INT1 instruction");
        ASSERT(current_block);
        actual_rip += get_instruction_length(current_state, *current_block, pc);
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_ud2) {
        sig = SIGILL;
        info->si_code = ILL_ILLOPN;
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_gp || next_instruction == expected_int_gp) {
        sig = SIGSEGV;
        info->si_code = SI_KERNEL;
        info->si_addr = nullptr;
    } else if (next_instruction == expected_tf) {
        sig = SIGTRAP;
        info->si_code = TRAP_TRACE;
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_not_mapped) {
        sig = SIGSEGV;
        info->si_code = SEGV_MAPERR;
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_not_read) {
        sig = SIGSEGV;
        info->si_code = SEGV_ACCERR;
        info->si_addr = (void*)actual_rip;
    } else if (next_instruction == expected_not_exec) {
        sig = SIGSEGV;
        info->si_code = SEGV_ACCERR;
        info->si_addr = (void*)actual_rip;
    } else {
        return false;
    }
    info->si_signo = sig;

    prepare_synchronous_signal(current_state, sig, info, context, actual_rip);
    return true;
}

static bool handle_sigptrace(ThreadState* current_state, siginfo_t* info, ucontext_t* context, u64 pc) {
    if (!Ptrace::is_traced(current_state)) {
        WARN_ONCE("SIG53 but not a tracee?");
        return false;
    }

    int reason = info->si_code;
    switch (reason) {
    case FELIX86_PTRACE_CODE_INSTOP: {
        // These should not reach the tracee, as they are used by the tracee to notify
        // the tracer it has reached a stop and then skipped by the tracer
        ERROR("Process %d got sigptrace with reason == %d, this shouldn't happen", gettid(), reason);
        return false;
    }
    case FELIX86_PTRACE_CODE_DEFER: {
        // There's some signals that are captured by a tracer but can't or won't be captured by a tracee
        // These are signals like SIGSTOP and signals that are ignored or have a default behavior (ignore/stop/terminate).
        // We want to defer even an ignored signal, because it needs to cause a signal-delivery-stop on the tracer.
        // For these cases, we change the signal to sigptrace and pass the actual signal number in ptrace_page
        // This way we can manually defer the signal here and handle it in a safepoint
        bool deferred = __atomic_load_n(&current_state->ptrace_data.force_defer.deferred, __ATOMIC_SEQ_CST);
        if (!deferred) {
            WARN("FELIX86_PTRACE_CODE_SIGSTOP, but ptrace_data.force_defer.deferred == false?");
            return false;
        }

        // When the tracer defers a signal to this signal (for example, turns a SIGURG, default: ignore, into SIGPTRACE)
        // and we reach this point, there could be a race if then another signal happens and the tracer tries to defer
        // it too. For this reason, we block all tracee signals from the tracer side (using PTRACE_SETSIGMASK)
        // This way, when we are here, no other signal can happen until we exit the signal handler.
        // Except for one: SIGSTOP. To prevent the rare case that a SIGSTOP happens and it needs to be deferred,
        // the tracer will discard the SIGSTOP and wait for deferred to be false before sending it again
        // If this didn't happen, the tracer would overwrite the original_sig/original_info with the SIGSTOP info
        // before the tracee had a chance to defer the signal
        int actual_sig = current_state->ptrace_data.force_defer.original_sig;
        siginfo_t actual_info = current_state->ptrace_data.force_defer.original_info;
        // PTRACE_SETSIGMASK which blocks our signals will not cause the original mask to be restored
        // after we're done, so we need to make sure to restore it properly after the signal handler exits
        u64 actual_mask = current_state->ptrace_data.force_defer.original_mask;
        context->uc_sigmask.__val[0] = actual_mask;
        GUESTPTRACELOG("Deferring injected signal %d on thread %d", actual_sig, gettid());
        defer_signal(current_state, actual_sig, &actual_info, context);

        __atomic_store_n(&current_state->ptrace_data.force_defer.deferred, false, __ATOMIC_SEQ_CST);
        return true;
    }
    default: {
        WARN("This program uses sigptrace of unknown si_code: %d", info->si_code);
        return false;
    }
    }
}

constexpr static std::array<RegisteredHostSignal, 7> host_signals = {{
    {SIGSEGV, 0, handle_scan_ahead_fault},
    {SIGSEGV, SEGV_ACCERR, handle_safepoint},
    {SIGSEGV, SEGV_ACCERR, handle_smc},
    {SIGSEGV, SEGV_MAPERR, handle_synchronous},
    {FELIX86_PTRACE_SIGNAL, 0, handle_sigptrace},
    {SIGSEGV, 0, handle_wild_sigsegv}, // order matters, relevant sigsegvs are handled before this handler
    {SIGABRT, 0, handle_wild_sigabrt},
}};

static bool dispatch_host(int sig, siginfo_t* info, void* ctx) {
    ThreadState* state = ThreadState::Get();
    u64 pc = get_pc(ctx);
    int code = info->si_code;
    for (auto& handler : host_signals) {
        if (handler.sig == sig && (handler.code == code || handler.code == 0)) {
            // The host signal handler matches what we want, attempt it
            if (handler.func(state, info, (ucontext_t*)ctx, pc)) {
                return true;
            }
        }
    }

    return false;
}

// Main signal handler function, all signals come here
static void signal_handler(int sig, siginfo_t* info, void* ctx) {
    if (g_config.print_all_signals) {
        SIGLOG("------- Signal %s (%d) with code %d -------", sigdescr_np(sig), sig, info->si_code);
    }

    // First, check if this is a host signal
    bool handled;

    handled = dispatch_host(sig, info, ctx);
    if (handled) {
        // Ok it was a host signal
        return;
    }

    u64 pc = get_pc(ctx);
    ThreadState* state = ThreadState::Get();
    // Note: It's not enough to just check si_code > 0, for example SIGCHLD can be sent at any moment but it has a positive code
    // But we do need a si_code > 0 check, because si_code <= 0 means asynchronous and we can (unfortunately) be sent e.g. SIGSEGV from another
    // process via kill or whatever other method
    if (info->si_code > 0 && (sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGTRAP)) {
        // Synchronous signal, handle immediately
        if (state->recompiler->isInJitCode(pc)) {
            BlockMetadata* current_block = get_block_metadata(state, pc);
            ASSERT_MSG(current_block, "Failed to get current block during synchronous signal with PC=%lx, RIP=%lx", pc, state->ctx.rip);
            u64 actual_rip = get_actual_rip(state, *current_block, pc);
            zext_dirty_upper_halves(state, *current_block, pc, ctx);
            VERBOSE("Synchronous signal block: %lx, actual rip: %lx", current_block->guest_address.rip(), actual_rip);
            return prepare_synchronous_signal(state, sig, info, ctx, actual_rip);
        } else {
            AddressCacheEntry entry = state->getAddressCacheEntry(state->ctx.rip);
            if (!state->force_defer_synchronous) {
                ERROR("Synchronous signal %s with code %d but not in JIT code during RIP=%lx, PC=%lx, RA=%lx, address_cache entry: [%lx, %lx]",
                      sigdescr_np(sig), info->si_code, state->ctx.rip, pc, get_regs(ctx)[1], entry.guest.raw, entry.host);
            } else {
                state->force_defer_mask = ((ucontext_t*)ctx)->uc_sigmask.__val[0];
                defer_signal(state, sig, info, ctx);
                siglongjmp(state->force_defer_buffer, sig);
                UNREACHABLE();
            }
        }
    } else {
        defer_signal(state, sig, info, ctx);
    }
}

void Signals::initialize() {
    struct sigaction sa;
    sa.sa_sigaction = signal_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);

    for (auto& handler : host_signals) {
        if ((u64)handler.func == (u64)&handle_wild_sigsegv && !g_config.capture_sigsegv && !g_config.abort_sigsegv) {
            continue;
        }

        if ((u64)handler.func == (u64)&handle_wild_sigabrt && !g_config.capture_sigabrt) {
            continue;
        }

        ASSERT(sigaction(handler.sig, &sa, nullptr) == 0);
    }
}

void Signals::registerSignalHandler(ThreadState* state, int sig, u64 handler, u64 mask, int flags, u64 restorer) {
    ASSERT(sig >= 1 && sig <= 64);

    SignalHandlerTable::registerSignal(state, sig, handler, mask, flags, restorer);

    // If not SIG_DFL or SIG_IGN, register the host signal handler to capture the signal
    // If SIG_DFL or SIG_IGN, we want to passthrough the handler to the kernel
    // However, we can't do that for signals used by the emulator
    u64 bit = 1ull << (sig - 1);
    struct riscv_sigaction sa;
    if ((handler != (u64)SIG_DFL && handler != (u64)SIG_IGN) || (bit & ~hostSignalMask()->__val[0])) {
        sa.sigaction = signal_handler;
        sa.sa_flags = SA_SIGINFO;
        if (flags & SA_RESTART) {
            VERBOSE("Installing signal handler for %s (%d) with SA_RESTART", sigdescr_np(sig), sig);
        }
    } else {
        sa.sigaction = (decltype(sa.sigaction))handler;
        sa.sa_flags = 0;
    }

    sa.restorer = nullptr;
    sa.sa_mask = 0;

    // The libc `sigaction` function fails when you try to modify handlers for SIG33 for example
    if (syscall(SYS_rt_sigaction, sig, &sa, nullptr, 8) != 0) {
        WARN("Failed when setting signal handler for signal: %d (%s)", sig, strsignal(sig));
    }
}

int Signals::sigprocmask(ThreadState* state, int how, sigset_t* set, sigset_t* oldset) {
    sigset_t old_guest_set = state->signal_mask;
    int result = 0;
    if (set) {
        if (!felix86_address_check(set)) {
            WARN("Bad address for set during sigprocmask: %lx", (u64)set);
            return -EFAULT;
        }

        if (how == SIG_BLOCK) {
            sigorset(&state->signal_mask, &state->signal_mask, set);
        } else if (how == SIG_UNBLOCK) {
            sigset_t not_set;
            sigfillset(&not_set);
            u16 bit_size = sizeof(sigset_t) * 8;
            for (u16 i = 0; i < bit_size; i++) {
                if (sigismember(set, i)) {
                    sigdelset(&state->signal_mask, i);
                }
            }
            sigandset(&state->signal_mask, &state->signal_mask, &not_set);
        } else if (how == SIG_SETMASK) {
            memcpy(&state->signal_mask, set, sizeof(u64)); // copying the entire struct segfaults sometimes
        } else {
            return -EINVAL;
        }

        // Host mask needs to not block some signals used by the emulator
        sigset_t host_mask;
        sigandset(&host_mask, &state->signal_mask, Signals::hostSignalMask());

        sigdelset(&state->signal_mask, SIGKILL);
        sigdelset(&state->signal_mask, SIGSTOP);

        // Temporarily block all signals so we can safely check state->deferred_signals and set the page
        // without worrying of a signal happening
        u64 full = -1ull;
        ASSERT(syscall(SYS_rt_sigprocmask, SIG_BLOCK, &full, nullptr, sizeof(full)) == 0);

        // If any deferred signals become unmasked, make the page PROT_NONE
        // Otherwise, make it read/write
        state->effective_deferred_signals = state->deferred_signals & ~state->signal_mask.__val[0];
        if (state->effective_deferred_signals != 0) {
            state->ArmSafepoint();
        } else {
            state->DisarmSafepoint();
        }

        // Finally, set our new host mask
        result = syscall(SYS_rt_sigprocmask, SIG_SETMASK, &host_mask.__val[0], nullptr, sizeof(u64));
        ASSERT(result == 0);
    }

    if (oldset) {
        if (!felix86_address_check(oldset)) {
            WARN("Bad address for oldset during sigprocmask: %lx", (u64)oldset);
            return -EFAULT;
        }

        memcpy(oldset, &old_guest_set, sizeof(u64));
    }

    return result;
}

int Signals::sigaltstack(ThreadState* state, stack_t* new_ss, stack_t* old_ss, int flags) {
    VERBOSE("----- sigaltstack was called -----");
    u64 current_rsp = state->ctx.gprs[X86_REF_RSP];

    bool on_stack = state->alt_stack.ss_size && current_rsp > (u64)state->alt_stack.ss_sp &&
                    current_rsp - (u64)state->alt_stack.ss_sp <= state->alt_stack.ss_size;
    if (!(state->alt_stack.ss_flags & SS_DISABLE) && current_rsp >= (u64)state->alt_stack.ss_sp &&
        current_rsp < (u64)state->alt_stack.ss_sp + state->alt_stack.ss_size) {
        on_stack = true;
    }

    if (old_ss) {
        old_ss->ss_sp = state->alt_stack.ss_sp;
        old_ss->ss_size = state->alt_stack.ss_size;

        if (!state->alt_stack.ss_size) {
            old_ss->ss_flags = SS_DISABLE;
        } else {
            old_ss->ss_flags = on_stack ? SS_ONSTACK : 0;
        }
        old_ss->ss_flags |= state->alt_stack.ss_flags & SS_AUTODISARM;
    }

    if (new_ss) {
        if (on_stack) {
            WARN("Tried to set sigaltstack while using it");
            errno = EPERM; // TODO: remove when result rewrite
            return -EPERM;
        }

        int flags = new_ss->ss_flags & ~SS_AUTODISARM;
        if (flags != SS_DISABLE && flags != SS_ONSTACK && flags != 0) {
            return -EINVAL;
        }

        void* new_stack = new_ss->ss_sp;
        u64 new_size = new_ss->ss_size;
        if (flags == SS_DISABLE) {
            new_stack = nullptr;
            new_size = 0;
        } else if (new_size < 2048 /* MINSIGSTKSZ */) {
            return -ENOMEM;
        }

        state->alt_stack.ss_sp = new_stack;
        state->alt_stack.ss_size = new_size;
        state->alt_stack.ss_flags = new_ss->ss_flags;
        VERBOSE("New altstack: %lx", (u64)new_ss->ss_sp);
    }

    return 0;
}
