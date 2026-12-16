#include <cmath>
#include <cstdint>
#include <Zydis/Zydis.h>
#include "Zydis/DecoderTypes.h"
#include "Zydis/SharedTypes.h"
#include "biscuit/assembler.hpp"
#include "biscuit/isa.hpp"
#include "biscuit/label.hpp"
#include "biscuit/registers.hpp"
#include "biscuit/vector.hpp"
#include "felix86/common/config.hpp"
#include "felix86/common/feature.hpp"
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/state.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/common/x86_ref.hpp"
#include "felix86/hle/seccomp.hpp"
#include "felix86/hle/thunks.hpp"
#include "felix86/hle/vdso.hpp"
#include "felix86/v2/common_emit.hpp"
#include "felix86/v2/handlers.hpp"
#include "felix86/v2/recompiler.hpp"

#define MODE32 (rec.isMode32())

void felix86_syscall(felix86_frame* frame);

void felix86_syscall32(felix86_frame* frame, u64 rip_next);

void felix86_cpuid(ThreadState* state);

[[nodiscard]] constexpr static int sew_to_bits(SEW sew) {
    return 8 << static_cast<int>(sew);
}

#define FAST_HANDLE(name)                                                                                                                            \
    static void fast_##name##_impl(Recompiler& rec, Assembler& as, const CompileState& state, u64 rip, ZydisDecodedInstruction& instruction,         \
                                   ZydisDecodedOperand* operands);                                                                                   \
    static void fast_##name(Recompiler& rec, Assembler& as, const CompileState& state) {                                                             \
        fast_##name##_impl(rec, as, state, state.rip, *state.instruction, state.operands);                                                           \
    }                                                                                                                                                \
    static void fast_##name##_impl(Recompiler& rec, Assembler& as, const CompileState& state, u64 rip, ZydisDecodedInstruction& instruction,         \
                                   ZydisDecodedOperand* operands)

#define HAS_VEX (instruction.attributes & (ZYDIS_ATTRIB_HAS_VEX))

#define HAS_REP (instruction.attributes & (ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPZ | ZYDIS_ATTRIB_HAS_REPNZ))

static void EmitUD(Recompiler& rec, Assembler& as);

static void UnimplementedHandler(Recompiler& rec, biscuit::Assembler& as, const CompileState& state) {
    const u64 rip = state.rip;
    const ZydisDecodedInstruction& instruction = *state.instruction;
    ZydisDisassembledInstruction disassembled;
    auto mode = MODE32 ? ZYDIS_MACHINE_MODE_LONG_COMPAT_32 : ZYDIS_MACHINE_MODE_LONG_64;
    if (ZYAN_SUCCESS(ZydisDisassembleIntel(mode, rip, (u8*)rip, 15, &disassembled))) {
        IMPORTANT("Unhandled instruction %s (%02x) at %016lx", disassembled.text, (int)instruction.opcode, rip);
    } else {
        IMPORTANT("Unhandled instruction %s (%02x) at %016lx", ZydisMnemonicGetString(instruction.mnemonic), (int)instruction.opcode, rip);
    }

    EmitUD(rec, as);
}

#define X(name) HandlerPtr Handlers::ptr_##name = UnimplementedHandler;
#include "mnemonics.inc"
#undef X

static void SetCmpFlags(u64 rip, Recompiler& rec, Assembler& as, biscuit::GPR dst, biscuit::GPR src, biscuit::GPR result, x86_size_e size,
                        bool zext_src = false, bool always_emit = false) {
    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR test = rec.scratch();
        if (zext_src) {
            rec.zext(test, src, size);
        } else {
            test = src;
        }
        rec.updateCarrySub(dst, test);
        rec.popScratch();
    }

    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_PF)) {
        ASSERT(result != x0);
        rec.updateParity(result);
    }

    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.updateAuxiliarySub(dst, src);
    }

    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        ASSERT(result != x0);
        rec.updateZero(result, size);
    }

    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_SF)) {
        ASSERT(result != x0);
        rec.updateSign(result, size);
    }

    if (always_emit || rec.shouldEmitFlag(rip, X86_REF_OF)) {
        ASSERT(result != x0);
        rec.updateOverflowSub(dst, src, result, size);
    }
}

static void EmitUD(Recompiler& rec, Assembler& as) {
    as.SD(x0, 0, x0);
    // This hint will tell the handle_synchronous signal handler to change si_code to SI_KERNEL
    // which is the behavior on x86
    as.SLTIU(x0, x0, FELIX86_HINT_UD2);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

static void EmitGP(Assembler& as) {
    as.SD(x0, 0, x0);
    // This hint will tell the handle_synchronous signal handler to change si_code from SEGV_MAPERR to SI_KERNEL
    // which is the behavior on x86
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

static void EmitDivideError(Assembler& as) {
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_DIVZERO);
    as.C_UNDEF();
    as.C_UNDEF();
}

static void CMOV(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, biscuit::GPR cond,
                 bool needs_invert) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src;
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER)
        src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    else
        src = rec.getGPR(&operands[1]);
    if (instruction.operand_width == 16) {
        biscuit::GPR diff = rec.scratch();
        as.XOR(diff, dst, src);
        as.ZEXTH(diff, diff);
        if (needs_invert) {
            as.CZERO_NEZ(diff, diff, cond);
        } else {
            as.CZERO_EQZ(diff, diff, cond);
        }
        as.XOR(dst, dst, diff);
        rec.markGPR(&operands[0]);
        return;
    }
    // Write directly to dst to save a move
    biscuit::GPR result = dst;

    biscuit::GPR tmp1 = rec.scratch();
    biscuit::GPR tmp2 = rec.scratch();
    if (needs_invert) {
        std::swap(dst, src);
    }
    as.CZERO_NEZ(tmp1, dst, cond);
    as.CZERO_EQZ(tmp2, src, cond);
    as.OR(result, tmp1, tmp2);

    rec.setGPR(&operands[0], result, std::max(rec.knownZextWidth(operands[0]), rec.knownZextWidth(operands[1])));
}

static void JCC(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, BranchCond cond,
                biscuit::GPR lhs, biscuit::GPR rhs) {
    u64 immediate = rec.sextImmediate(rec.getImmediate(&operands[0]), operands[0].imm.size);
    u64 address_false = rip + instruction.length;
    u64 address_true = address_false + immediate;
    if (address_false != rec.getCurrentScanEnd()) {
        rec.emitSideExit(cond, lhs, rhs, address_true);
        return;
    }

    rec.jumpAndLinkConditional(cond, lhs, rhs, address_true, address_false);
}

const uint64_t f64_int32_max = 0x41E0000000000000;
const uint64_t f64_int64_max = 0x43E0000000000000;
const uint64_t f32_int32_max = 0x4F000000;
const uint64_t f32_int64_max = 0x5F000000;

/// Potentially modifies `dst`.
static void CVT_indefiniteCheck(Recompiler& rec, Assembler& as, x86_size_e dst_size, biscuit::GPR dst, x86_size_e src_size, biscuit::FPR src,
                                biscuit::RMode rmode = RMode::DYN) {
    ASSERT(src_size == X86_SIZE_DWORD || src_size == X86_SIZE_QWORD);
    ASSERT(dst_size == X86_SIZE_DWORD || dst_size == X86_SIZE_QWORD);
    ASSERT(rmode == RMode::DYN || rmode == RMode::RTZ);

    Label no_indefinite;
    biscuit::GPR tmp = rec.scratch();

    uint64_t intmax = dst_size == X86_SIZE_DWORD ? (src_size == X86_SIZE_DWORD ? f32_int32_max : f64_int32_max)
                                                 : (src_size == X86_SIZE_DWORD ? f32_int64_max : f64_int64_max);
    uint64_t indefinite = dst_size == X86_SIZE_DWORD ? (uint64_t)1 << 31 : (uint64_t)1 << 63;

    if (src_size == X86_SIZE_QWORD && dst_size == X86_SIZE_DWORD) {
        biscuit::GPR int64 = rec.scratch();
        as.LI(tmp, (uint64_t)INT32_MAX + 1);
        as.FCVT_L_D(int64, src, rmode);
        as.SLT(tmp, int64, tmp);
    } else if (src_size == X86_SIZE_DWORD) {
        biscuit::FPR cmp_f = rec.scratchFPR();
        as.LI(tmp, intmax);
        as.FMV_W_X(cmp_f, tmp);
        as.FLT_S(tmp, src, cmp_f);
    } else {
        biscuit::FPR cmp_f = rec.scratchFPR();
        as.LI(tmp, intmax);
        as.FMV_D_X(cmp_f, tmp);
        as.FLT_D(tmp, src, cmp_f);
    }
    as.BNEZ(tmp, &no_indefinite);
    as.LI(dst, indefinite);
    as.Bind(&no_indefinite);
}

/// Potentially modifies `dst`.
static void VCVT_indefiniteCheck(Recompiler& rec, Assembler& as, x86_size_e dst_size, biscuit::Vec dst, x86_size_e src_size, biscuit::Vec src,
                                 int element_count, biscuit::RMode rmode = RMode::DYN) {
    ASSERT(src_size == X86_SIZE_DWORD || src_size == X86_SIZE_QWORD);
    ASSERT(dst_size == X86_SIZE_DWORD || dst_size == X86_SIZE_QWORD);
    ASSERT(rmode == RMode::DYN || rmode == RMode::RTZ);

    uint64_t intmax = dst_size == X86_SIZE_DWORD ? (src_size == X86_SIZE_DWORD ? f32_int32_max : f64_int32_max)
                                                 : (src_size == X86_SIZE_DWORD ? f32_int64_max : f64_int64_max);
    uint64_t indefinite = dst_size == X86_SIZE_DWORD ? (uint64_t)1 << 31 : (uint64_t)1 << 63;

    biscuit::GPR indefinite_r = rec.scratch();
    as.LI(indefinite_r, indefinite);

    if (src_size == X86_SIZE_QWORD && dst_size == X86_SIZE_DWORD) {
        biscuit::Vec cvt = rec.scratchVec();
        biscuit::GPR largest_int = rec.scratch();
        rec.setVectorState(SEW::E64, element_count);
        as.LI(largest_int, INT32_MAX);
        if (rmode == RMode::RTZ)
            as.VFCVT_RTZ_X_F(cvt, src);
        else
            as.VFCVT_X_F(cvt, src);
        as.VMSLE(v0, cvt, largest_int);
        as.VNOT(v0, v0);
    } else if (src_size == X86_SIZE_DWORD) {
        biscuit::GPR largest_int = rec.scratch();
        biscuit::FPR largest_int_f = rec.scratchFPR();
        as.LI(largest_int, intmax);
        rec.setVectorState(SEW::E32, element_count);
        as.FMV_W_X(largest_int_f, largest_int);
        as.VMFLT(v0, src, largest_int_f);
        as.VNOT(v0, v0);
    } else {
        biscuit::GPR largest_int = rec.scratch();
        biscuit::FPR largest_int_f = rec.scratchFPR();
        as.LI(largest_int, intmax);
        rec.setVectorState(SEW::E64, element_count);
        as.FMV_D_X(largest_int_f, largest_int);
        as.VMFLT(v0, src, largest_int_f);
        as.VNOT(v0, v0);
    }
    if (dst_size == X86_SIZE_DWORD && dst_size != src_size)
        rec.setVectorState(SEW::E32, element_count);
    as.VMERGE(dst, dst, indefinite_r);
    rec.v0Modified();
}

enum class FusedCompare {
    Equal,
    Unsigned,
    Signed,
};

struct FusedJcc {
    BranchCond cond;
    FusedCompare kind;
    bool swap = false;
};

static std::optional<FusedJcc> getFusedJcc(ZydisMnemonic jump_mnemonic, ZydisMnemonic flag_mnemonic) {
    bool is_cmp = flag_mnemonic == ZYDIS_MNEMONIC_CMP || flag_mnemonic == ZYDIS_MNEMONIC_SUB;
    bool is_test = flag_mnemonic == ZYDIS_MNEMONIC_TEST;
    switch (jump_mnemonic) {
    case ZYDIS_MNEMONIC_JZ: {
        return FusedJcc{BranchCond::EQ, FusedCompare::Equal};
    }
    case ZYDIS_MNEMONIC_JNZ: {
        return FusedJcc{BranchCond::NE, FusedCompare::Equal};
    }
    case ZYDIS_MNEMONIC_JB: {
        if (!is_cmp) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::LTU, FusedCompare::Unsigned};
    }
    case ZYDIS_MNEMONIC_JNB: {
        if (!is_cmp) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::GEU, FusedCompare::Unsigned};
    }
    case ZYDIS_MNEMONIC_JBE: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        if (is_test) {
            return FusedJcc{BranchCond::EQ, FusedCompare::Equal};
        }
        return FusedJcc{BranchCond::GEU, FusedCompare::Unsigned, true};
    }
    case ZYDIS_MNEMONIC_JNBE: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        if (is_test) {
            return FusedJcc{BranchCond::NE, FusedCompare::Equal};
        }
        return FusedJcc{BranchCond::LTU, FusedCompare::Unsigned, true};
    }
    case ZYDIS_MNEMONIC_JS: {
        if (!is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::LT, FusedCompare::Signed};
    }
    case ZYDIS_MNEMONIC_JNS: {
        if (!is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::GE, FusedCompare::Signed};
    }
    case ZYDIS_MNEMONIC_JL: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::LT, FusedCompare::Signed};
    }
    case ZYDIS_MNEMONIC_JNL: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::GE, FusedCompare::Signed};
    }
    case ZYDIS_MNEMONIC_JLE: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::GE, FusedCompare::Signed, true};
    }
    case ZYDIS_MNEMONIC_JNLE: {
        if (!is_cmp && !is_test) {
            return std::nullopt;
        }
        return FusedJcc{BranchCond::LT, FusedCompare::Signed, true};
    }
    default: {
        return std::nullopt;
    }
    }
}

static biscuit::GPR getCompareGPR(Recompiler& rec, ZydisDecodedOperand* operand) {
    if (operand->type == ZYDIS_OPERAND_TYPE_REGISTER && rec.isKnownZext(rec.zydisToRef(operand->reg.value), rec.zydisToSize(operand->reg.value))) {
        return rec.getGPR(operand, X86_SIZE_QWORD);
    }
    return rec.getGPR(operand);
}

static std::optional<i32> getFusedOperands(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, ZydisMnemonic flag_mnemonic,
                                           const FusedJcc& fused, biscuit::GPR& lhs, biscuit::GPR& rhs, bool allow_imm = false) {
    bool is_test = flag_mnemonic == ZYDIS_MNEMONIC_TEST;
    bool is_inc = flag_mnemonic == ZYDIS_MNEMONIC_INC;
    bool is_add = flag_mnemonic == ZYDIS_MNEMONIC_ADD;
    bool is_dec = flag_mnemonic == ZYDIS_MNEMONIC_DEC;
    bool is_sub = flag_mnemonic == ZYDIS_MNEMONIC_SUB;
    x86_size_e size = rec.getSize(&operands[0]);
    bool same_register = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                         operands[0].reg.value == operands[1].reg.value;
    bool is_imm = operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
    rhs = x0;

    if (is_test) {
        if (is_imm) {
            u64 imm = rec.zextImmediate(operands[1].imm.value.u, operands[0].size);
            bool is_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
            bool high_byte = is_reg && size == X86_SIZE_BYTE_HIGH;
            biscuit::GPR value = is_reg ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
            biscuit::GPR result = rec.scratch();
            if (fused.kind == FusedCompare::Equal && std::has_single_bit(imm)) {
                as.BEXTI(result, value, std::countr_zero(imm) + (high_byte ? 8 : 0));
            } else {
                if (high_byte) {
                    biscuit::GPR shifted = rec.scratch();
                    as.SRLI(shifted, value, 8);
                    value = shifted;
                }
                if (IsValidSigned12BitImm((i64)imm)) {
                    as.ANDI(result, value, (i64)imm);
                } else {
                    as.LI(result, imm);
                    as.AND(result, value, result);
                }
            }
            lhs = result;
        } else {
            bool sexted_after = fused.kind == FusedCompare::Signed && size != X86_SIZE_QWORD;
            auto get = [&](ZydisDecodedOperand* operand) {
                bool raw =
                    sexted_after && operand->type == ZYDIS_OPERAND_TYPE_REGISTER && Recompiler::zydisToSize(operand->reg.value) != X86_SIZE_BYTE_HIGH;
                return raw ? rec.getGPR(operand, X86_SIZE_QWORD) : getCompareGPR(rec, operand);
            };
            lhs = get(&operands[0]);
            if (!same_register) {
                biscuit::GPR src = get(&operands[1]);
                biscuit::GPR result = rec.scratch();
                as.AND(result, lhs, src);
                lhs = result;
            }
        }

        if (fused.kind == FusedCompare::Signed && size != X86_SIZE_QWORD) {
            biscuit::GPR result = rec.scratch();
            rec.sext(result, lhs, size == X86_SIZE_BYTE_HIGH ? X86_SIZE_BYTE : size);
            lhs = result;
        }
    } else if (fused.kind == FusedCompare::Equal && (is_add || is_sub || is_inc || is_dec)) {
        u64 imm = (is_inc || is_dec) ? 1 : rec.sextImmediate(operands[1].imm.value.u, operands[0].size);
        if (is_sub || is_dec) {
            imm = -imm;
        }
        x86_ref_e ref = Recompiler::zydisToRef(operands[0].reg.value);
        biscuit::GPR full = rec.getGPR(ref, X86_SIZE_QWORD);
        if (size == X86_SIZE_QWORD) {
            rec.addi(full, full, imm);
            rec.markGPR(ref, size);
            lhs = full;
        } else if (size == X86_SIZE_DWORD) {
            rec.addi(full, full, imm);
            as.ZEXTW(full, full);
            rec.markGPR(ref, size, 32);
            lhs = full;
        } else {
            biscuit::GPR result = rec.scratch();
            if (size == X86_SIZE_BYTE_HIGH) {
                as.SRLI(result, full, 8);
                rec.addi(result, result, imm);
            } else {
                rec.addi(result, full, imm);
            }
            rec.zext(result, result, size);
            rec.setGPR(ref, size, result, rec.getBitSize(size));
            lhs = result;
        }
    } else if (fused.kind == FusedCompare::Equal) {
        lhs = getCompareGPR(rec, &operands[0]);
        if (is_imm) {
            u64 imm = rec.zextImmediate(operands[1].imm.value.u, operands[0].size);
            if (imm != 0) {
                biscuit::GPR result = rec.scratch();
                if (IsValidSigned12BitImm(-(i64)imm)) {
                    as.ADDI(result, lhs, -(i64)imm);
                    lhs = result;
                } else {
                    as.LI(result, imm);
                    rhs = result;
                }
            }
        } else if (same_register) {
            lhs = x0;
        } else {
            rhs = getCompareGPR(rec, &operands[1]);
        }
    } else {
        bool is_signed = fused.kind == FusedCompare::Signed;
        lhs = is_signed ? rec.getGPRSigned(&operands[0], false) : getCompareGPR(rec, &operands[0]);
        if (is_imm) {
            u64 imm = is_signed ? rec.sextImmediate(operands[1].imm.value.u, operands[0].size)
                                : rec.zextImmediate(operands[1].imm.value.u, operands[0].size);
            if (imm != 0) {
                if (allow_imm && flag_mnemonic == ZYDIS_MNEMONIC_CMP) {
                    const u64 adjusted_imm = fused.swap ? imm + 1 : imm;
                    if ((is_signed || adjusted_imm != 0) && IsValidSigned12BitImm((i64)adjusted_imm)) {
                        return (i32)adjusted_imm;
                    }
                }
                rhs = rec.scratch();
                as.LI(rhs, imm);
            }
        } else if (same_register) {
            rhs = lhs;
        } else {
            rhs = is_signed ? rec.getGPRSigned(&operands[1], false) : getCompareGPR(rec, &operands[1]);
        }

        if (is_sub) {
            biscuit::GPR original = lhs;
            if (!ScratchAllocator::isScratch(lhs)) {
                biscuit::GPR copy = rec.scratch();
                as.MV(copy, lhs);
                lhs = copy;
            }
            biscuit::GPR result = operands[0].size == 64 ? original : rec.scratch();
            as.SUB(result, lhs, rhs);
            rec.setGPR(&operands[0], result);
        }
    }

    if (fused.swap) {
        std::swap(lhs, rhs);
    }
    return std::nullopt;
}

static ZydisAccessedFlagsMask flagsWritten(const ZydisDecodedInstruction& instruction) {
    if (!instruction.cpu_flags) {
        return ALL_CPUFLAGS;
    }

    const ZydisAccessedFlags* flags = instruction.cpu_flags;
    return (flags->modified | flags->set_0 | flags->set_1 | flags->undefined) & ALL_CPUFLAGS;
}

static bool AttemptJccFusing(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands) {
    auto opt = rec.getNextInstruction();
    if (!opt) {
        return false;
    }

    const ZydisMnemonic mnemonic = instruction.mnemonic;
    auto [next_instruction, next_operands] = *opt;
    std::optional<FusedJcc> fused = getFusedJcc(next_instruction->mnemonic, mnemonic);
    if (!fused) {
        return false;
    }

    if (mnemonic == ZYDIS_MNEMONIC_ADD || mnemonic == ZYDIS_MNEMONIC_SUB) {
        if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER || operands[1].type != ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            return false;
        }
    }

    if (mnemonic == ZYDIS_MNEMONIC_INC || mnemonic == ZYDIS_MNEMONIC_DEC) {
        if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER) {
            return false;
        }
    }

    u64 next_rip = rip + instruction.length;
    if (rec.anyFlagNeededAfter(next_rip, flagsWritten(instruction))) {
        return false;
    }

    rec.flushX87();
    rec.loadSSERoundingMode();
    rec.resetScratch();

    // A branch like cmp reg, 0xfffff with jbe/ja, or a cmp reg, 0x100000 with jb/jae can be fused into shift with beqz/bnez
    if (mnemonic == ZYDIS_MNEMONIC_CMP && fused->kind == FusedCompare::Unsigned && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
        (operands[0].size == 32 || operands[0].size == 64)) {
        u64 imm = rec.zextImmediate(operands[1].imm.value.u, operands[0].size);
        ZydisMnemonic jcc = next_instruction->mnemonic;
        bool equals = jcc == ZYDIS_MNEMONIC_JNBE || jcc == ZYDIS_MNEMONIC_JBE;
        bool above = jcc == ZYDIS_MNEMONIC_JNBE || jcc == ZYDIS_MNEMONIC_JNB;
        // If jbe/ja, add one to convert to single bit, otherwise check if it's already single bit to perform the optimization
        u64 bits = equals ? imm + 1 : imm;
        if (operands[0].size == 32) {
            bits = (u32)bits;
        }
        bool cmp_with_zero = equals && imm == 0;
        bool is_single_bit = std::has_single_bit(bits);
        if (!cmp_with_zero && is_single_bit) {
            int k = std::countr_zero(bits);
            biscuit::GPR shifted = rec.scratch();
            if (operands[0].size == 32) {
                biscuit::GPR value =
                    operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
                as.SRLIW(shifted, value, k);
            } else {
                biscuit::GPR value = rec.getGPR(&operands[0]);
                as.SRLI(shifted, value, k);
            }
            JCC(rec, next_rip, as, *next_instruction, next_operands, above ? BranchCond::NE : BranchCond::EQ, shifted, x0);
            rec.skipNext();
            return true;
        }
    }

    biscuit::GPR lhs;
    biscuit::GPR rhs;
    getFusedOperands(rec, as, operands, mnemonic, *fused, lhs, rhs);

    JCC(rec, next_rip, as, *next_instruction, next_operands, fused->cond, lhs, rhs);
    rec.skipNext();
    return true;
}

struct FusedSetccCmov {
    ZydisMnemonic jcc;
    bool is_cmov;
};

static std::optional<FusedSetccCmov> getFusedSetccCmov(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_SETZ:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JZ, false};
    case ZYDIS_MNEMONIC_SETNZ:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNZ, false};
    case ZYDIS_MNEMONIC_SETB:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JB, false};
    case ZYDIS_MNEMONIC_SETNB:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNB, false};
    case ZYDIS_MNEMONIC_SETBE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JBE, false};
    case ZYDIS_MNEMONIC_SETNBE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNBE, false};
    case ZYDIS_MNEMONIC_SETS:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JS, false};
    case ZYDIS_MNEMONIC_SETNS:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNS, false};
    case ZYDIS_MNEMONIC_SETL:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JL, false};
    case ZYDIS_MNEMONIC_SETNL:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNL, false};
    case ZYDIS_MNEMONIC_SETLE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JLE, false};
    case ZYDIS_MNEMONIC_SETNLE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNLE, false};
    case ZYDIS_MNEMONIC_CMOVZ:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JZ, true};
    case ZYDIS_MNEMONIC_CMOVNZ:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNZ, true};
    case ZYDIS_MNEMONIC_CMOVB:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JB, true};
    case ZYDIS_MNEMONIC_CMOVNB:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNB, true};
    case ZYDIS_MNEMONIC_CMOVBE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JBE, true};
    case ZYDIS_MNEMONIC_CMOVNBE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNBE, true};
    case ZYDIS_MNEMONIC_CMOVS:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JS, true};
    case ZYDIS_MNEMONIC_CMOVNS:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNS, true};
    case ZYDIS_MNEMONIC_CMOVL:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JL, true};
    case ZYDIS_MNEMONIC_CMOVNL:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNL, true};
    case ZYDIS_MNEMONIC_CMOVLE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JLE, true};
    case ZYDIS_MNEMONIC_CMOVNLE:
        return FusedSetccCmov{ZYDIS_MNEMONIC_JNLE, true};
    default:
        return std::nullopt;
    }
}

static bool AttemptSetccCmovFusing(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands) {
    // Sometimes we hit instructions like
    //     cmp ...
    //     cmovl
    // CMOVL uses the OF flag. This makes sense if your architecture is x86 and you have flags, but in RISC-V
    // OF calculation can be 8-9 instructions. And the effect of CMOVL is that it just checks the 'less than' condition
    // There's instructions that can do this way better like SLT(U) in RISC-V. We must make sure the other flags aren't used
    // and fuse the cmp+cmovl (and others eventually) into fewer instructions
    auto opt = rec.getNextInstruction();
    if (!opt) {
        return false;
    }

    const ZydisMnemonic mnemonic = instruction.mnemonic;
    auto [next_instruction, next_operands] = *opt;
    std::optional<FusedSetccCmov> consumer = getFusedSetccCmov(next_instruction->mnemonic);
    if (!consumer) {
        return false;
    }

    if (consumer->is_cmov ? next_operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY : next_operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        return false;
    }

    std::optional<FusedJcc> fused = getFusedJcc(consumer->jcc, mnemonic);
    if (!fused) {
        return false;
    }

    if (mnemonic == ZYDIS_MNEMONIC_ADD || mnemonic == ZYDIS_MNEMONIC_SUB) {
        if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER || operands[1].type != ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            return false;
        }
    }

    if (mnemonic == ZYDIS_MNEMONIC_INC || mnemonic == ZYDIS_MNEMONIC_DEC) {
        if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER) {
            return false;
        }
    }

    u64 next_rip = rip + instruction.length;
    if (rec.anyFlagNeededAfter(next_rip, flagsWritten(instruction))) {
        return false;
    }

    rec.flushX87();
    rec.resetScratch();

    biscuit::GPR cond = rec.scratch();
    biscuit::GPR lhs;
    biscuit::GPR rhs;
    const auto imm = getFusedOperands(rec, as, operands, mnemonic, *fused, lhs, rhs, true);

    if (!consumer->is_cmov && next_operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && rec.zydisToSize(next_operands[0].reg.value) == X86_SIZE_BYTE) {
        if (rec.knownZextWidth(next_operands[0]) == 8) {
            // This way setcc on e.g. zeroed register can write the condition directly to the register and save a MV
            cond = rec.getGPR(&next_operands[0], X86_SIZE_QWORD);
        }
    }

    biscuit::GPR value = cond;
    bool inverted = false;
    bool is_equality = fused->cond == BranchCond::EQ || fused->cond == BranchCond::NE;
    switch (fused->cond) {
    case BranchCond::Always: {
        UNREACHABLE();
        break;
    }
    case BranchCond::EQ:
    case BranchCond::NE: {
        inverted = fused->cond == BranchCond::EQ;
        if (rhs == x0) {
            value = lhs;
        } else {
            as.XOR(cond, lhs, rhs);
        }
        break;
    }
    case BranchCond::LT:
    case BranchCond::GE: {
        inverted = fused->cond == BranchCond::GE;
        if (imm) {
            as.SLTI(cond, lhs, *imm);
        } else {
            as.SLT(cond, lhs, rhs);
        }
        break;
    }
    case BranchCond::LTU:
    case BranchCond::GEU: {
        inverted = fused->cond == BranchCond::GEU;
        if (imm) {
            as.SLTIU(cond, lhs, *imm);
        } else {
            as.SLTU(cond, lhs, rhs);
        }
        break;
    }
    }

    if (imm && fused->swap) {
        inverted = !inverted;
    }

    if (!consumer->is_cmov) {
        if (inverted) {
            as.SEQZ(cond, value);
        } else if (is_equality) {
            as.SNEZ(cond, value);
        }
        value = cond;
        inverted = false;
    } else if (ScratchAllocator::isScratch(value) && value != cond) {
        as.MV(cond, value);
        value = cond;
    }

    rec.resetScratch();
    rec.scratch();

    if (consumer->is_cmov) {
        CMOV(rec, rip, as, *next_instruction, next_operands, value, inverted);
    } else {
        rec.setGPR(&next_operands[0], value, 8);
    }
    rec.skipNext();
    return true;
}

static bool is_segment(ZydisDecodedOperand& operand) {
    if (operand.type != ZYDIS_OPERAND_TYPE_REGISTER) {
        return false;
    }

    if (operand.reg.value >= ZYDIS_REGISTER_ES && operand.reg.value <= ZYDIS_REGISTER_GS) {
        return true;
    }

    return false;
}

static int size_to_bytes(int size) {
    switch (size) {
    case 8: {
        return 1;
    }
    case 16: {
        return 2;
    }
    case 32: {
        return 4;
    }
    case 64: {
        return 8;
    }
    }

    UNREACHABLE();
    return 0;
}

enum CmpPredicate {
    EQ_OQ = 0x00,
    LT_OS = 0x01,
    LE_OS = 0x02,
    UNORD_Q = 0x03,
    NEQ_UQ = 0x04,
    NLT_US = 0x05,
    NLE_US = 0x06,
    ORD_Q = 0x07,
    EQ_UQ = 0x08,
    NGE_US = 0x09,
    NGT_US = 0x0A,
    FALSE_OQ = 0x0B,
    NEQ_OQ = 0x0C,
    GE_OS = 0x0D,
    GT_OS = 0x0E,
    TRUE_UQ = 0x0F,
    EQ_OS = 0x10,
    LT_OQ = 0x11,
    LE_OQ = 0x12,
    UNORD_S = 0x13,
    NEQ_US = 0x14,
    NLT_UQ = 0x15,
    NLE_UQ = 0x16,
    ORD_S = 0x17,
    EQ_US = 0x18,
    NGE_UQ = 0x19,
    NGT_UQ = 0x1A,
    FALSE_OS = 0x1B,
    NEQ_OS = 0x1C,
    GE_OQ = 0x1D,
    GT_OQ = 0x1E,
    TRUE_US = 0x1F,
};

static void OP_noflags_destmem_srcreg(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands,
                                      void (Assembler::*func)(biscuit::GPR, biscuit::GPR, biscuit::GPR)) {
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    if (rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH) {
        biscuit::GPR shifted = rec.scratch();
        as.SRLI(shifted, src, 8);
        (as.*func)(dst, dst, shifted);
        rec.popScratch();
    } else {
        (as.*func)(dst, dst, src);
    }
    rec.setGPR(&operands[0], dst);
}

static void OP_noflags_destreg(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands,
                               void (Assembler::*func64)(biscuit::GPR, biscuit::GPR, biscuit::GPR),
                               void (Assembler::*func32)(biscuit::GPR, biscuit::GPR, biscuit::GPR), bool preserves_zext = false) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src;
    x86_size_e result_size = X86_SIZE_QWORD;
    u8 width = 64;
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    } else {
        src = rec.getGPR(&operands[1]);
    }

    switch (instruction.operand_width) {
    case 8: {
        // https://news.ycombinator.com/item?id=41364904 :)
        bool dst_high = rec.zydisToSize(operands[0].reg.value) == X86_SIZE_BYTE_HIGH;
        bool src_high = rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH;
        biscuit::GPR temp = rec.scratch();
        if (!dst_high && !src_high) {
            as.SLLI(temp, src, 56);
            as.RORI(dst, dst, 8);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 56);
        } else if (!dst_high && src_high) {
            as.SRLI(temp, src, 8);
            as.SLLI(temp, temp, 56);
            as.RORI(dst, dst, 8);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 56);
        } else if (dst_high && !src_high) {
            as.SLLI(temp, src, 56);
            as.RORI(dst, dst, 16);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 48);
        } else if (dst_high && src_high) {
            as.SRLI(temp, src, 8);
            as.SLLI(temp, temp, 56);
            as.RORI(dst, dst, 16);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 48);
        }
        break;
    }
    case 16: {
        biscuit::GPR temp = rec.scratch();
        as.SLLI(temp, src, 48);
        as.RORI(dst, dst, 16);
        (as.*func64)(dst, dst, temp);
        as.RORI(dst, dst, 48);
        break;
    }
    case 32: {
        (as.*func32)(dst, dst, src);
        result_size = X86_SIZE_DWORD;
        width = preserves_zext ? std::max(rec.knownZextWidth(operands[0]), rec.knownZextWidth(operands[1])) : 64;
        break;
    }
    case 64: {
        (as.*func64)(dst, dst, src);
        break;
    }
    }

    if (instruction.operand_width < 32) {
        width = std::max<u8>(rec.knownZextWidth(operands[0]), rec.zydisToSize(operands[0].reg.value) == X86_SIZE_BYTE ? 8 : 16);
    }
    rec.setGPR(rec.zydisToRef(operands[0].reg.value), result_size, dst, width);
}

static void OP_noflags_destreg_srcimm(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands,
                                      void (Assembler::*func64_i)(biscuit::GPR, biscuit::GPR, int32_t),
                                      void (Assembler::*func32_i)(biscuit::GPR, biscuit::GPR, int32_t),
                                      void (Assembler::*func64)(biscuit::GPR, biscuit::GPR, biscuit::GPR), int32_t src_imm) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    ASSERT(IsValidSigned12BitImm(src_imm));
    x86_size_e result_size = X86_SIZE_QWORD;
    switch (instruction.operand_width) {
    case 8: {
        // https://news.ycombinator.com/item?id=41364904 :)
        bool dst_high = rec.zydisToSize(operands[0].reg.value) == X86_SIZE_BYTE_HIGH;
        biscuit::GPR temp = rec.scratch();
        if (!dst_high) {
            as.LI(temp, src_imm);
            as.SLLI(temp, temp, 56);
            as.RORI(dst, dst, 8);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 56);
        } else {
            as.LI(temp, src_imm);
            as.SLLI(temp, temp, 56);
            as.RORI(dst, dst, 16);
            (as.*func64)(dst, dst, temp);
            as.RORI(dst, dst, 48);
        }
        break;
    }
    case 16: {
        biscuit::GPR temp = rec.scratch();
        as.LI(temp, src_imm);
        as.SLLI(temp, temp, 48);
        as.RORI(dst, dst, 16);
        (as.*func64)(dst, dst, temp);
        as.RORI(dst, dst, 48);
        break;
    }
    case 32: {
        (as.*func32_i)(dst, dst, src_imm);
        result_size = X86_SIZE_DWORD;
        break;
    }
    case 64: {
        (as.*func64_i)(dst, dst, src_imm);
        break;
    }
    }

    u8 width = 64;
    if (instruction.operand_width < 32) {
        width = std::max<u8>(rec.knownZextWidth(operands[0]), rec.zydisToSize(operands[0].reg.value) == X86_SIZE_BYTE ? 8 : 16);
    }
    rec.setGPR(rec.zydisToRef(operands[0].reg.value), result_size, dst, width);
}

static void SHIFT_noflags(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands,
                          void (Assembler::*func64)(biscuit::GPR, biscuit::GPR, biscuit::GPR),
                          void (Assembler::*func32)(biscuit::GPR, biscuit::GPR, biscuit::GPR)) {
    biscuit::GPR result;
    biscuit::GPR dst;
    biscuit::GPR shift;
    x86_size_e size = rec.zydisToSize(operands[0].reg.value);
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        switch (operands[0].size) {
        case 8: {
            if (func64 == &Assembler::SLL) {
                if (size == X86_SIZE_BYTE_HIGH) {
                    dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
                    biscuit::GPR dst_adjusted = rec.scratch();
                    as.SRLI(dst_adjusted, dst, 8);
                    dst = dst_adjusted;
                } else {
                    dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
                }
                result = rec.scratch();
            } else {
                dst = rec.getGPR(&operands[0]);
                result = rec.scratch();
            }
            break;
        }
        case 16: {
            if (func64 == &Assembler::SLL) {
                dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
                result = rec.scratch();
            } else {
                dst = rec.getGPR(&operands[0]);
                result = rec.scratch();
            }
            break;
        }
        case 32: {
            // Will save a zext if we get it this way
            dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
            result = dst;
            break;
        }
        case 64: {
            // Perform directly on the whole register
            dst = rec.getGPR(&operands[0]);
            result = dst;
            break;
        }
        }
    } else {
        dst = rec.getGPR(&operands[0]);
        result = dst;
    }

    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        ASSERT(rec.zydisToRef(operands[1].reg.value) == X86_REF_RCX);
        shift = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
    } else {
        shift = rec.getGPR(&operands[1]);
    }

    // The 64-bit shifts use 6 bits, the 32-bit shifts use 5 bits. Doing it this way means we don't
    // have to mask the shift amount
    if (instruction.operand_width == 64) {
        (as.*func64)(result, dst, shift);
    } else {
        (as.*func32)(result, dst, shift);
    }

    rec.setGPR(&operands[0], result);
}

static bool is_control_or_debug(const ZydisDecodedOperand& operand) {
    if (operand.type != ZYDIS_OPERAND_TYPE_REGISTER) {
        return false;
    }
    const ZydisRegisterClass reg_class = ZydisRegisterGetClass(operand.reg.value);
    return reg_class == ZYDIS_REGCLASS_CONTROL || reg_class == ZYDIS_REGCLASS_DEBUG;
}

static bool AttemptMovFusing(Recompiler& rec, Assembler& as, u64 next_rip, const ZydisDecodedOperand* mov) {
    if (mov[0].size < 32 || g_config.paranoid || rec.isSingleStepping()) {
        return false;
    }

    auto next = rec.getNextInstruction();
    if (!next) {
        return false;
    }

    auto [instruction, operands] = *next;
    if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER || operands[0].reg.value != mov[0].reg.value) {
        return false;
    }

    const auto mnemonic = instruction->mnemonic;
    if (mnemonic != ZYDIS_MNEMONIC_NOT && rec.anyFlagNeededAfter(next_rip, flagsWritten(*instruction))) {
        return false;
    }

    const u8 bits = mov[0].size;
    const bool word = bits == 32;
    biscuit::GPR dst = rec.getGPR(&mov[0], X86_SIZE_QWORD);
    biscuit::GPR src = rec.getGPR(&mov[1], X86_SIZE_QWORD);
    const u8 src_width = rec.knownZextWidth(mov[1]);
    u8 width = 64;
    const ZydisDecodedOperand* rhs = &operands[1];

    switch (mnemonic) {
    case ZYDIS_MNEMONIC_ADD:
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_OR:
    case ZYDIS_MNEMONIC_XOR: {
        const bool immediate = rhs->type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
        biscuit::GPR other = x0;
        u64 imm = 0;
        u8 other_width;
        if (immediate) {
            if (word) {
                imm = (i64)(i32)rhs->imm.value.s;
            } else {
                imm = rhs->imm.value.s;
            }
            other_width = std::bit_width(imm);
        } else if (rhs->type == ZYDIS_OPERAND_TYPE_REGISTER) {
            if (rhs->reg.value == mov[0].reg.value) {
                rhs = &mov[1];
            }
            other = rec.getGPR(rhs, X86_SIZE_QWORD);
            other_width = rec.knownZextWidth(*rhs);
        } else {
            return false;
        }

        if (other == src && (mnemonic == ZYDIS_MNEMONIC_SUB || mnemonic == ZYDIS_MNEMONIC_XOR)) {
            dst = x0;
            width = 8;
            break;
        }

        switch (mnemonic) {
        case ZYDIS_MNEMONIC_ADD:
            if (immediate) {
                rec.addi(dst, src, imm);
            } else {
                as.ADD(dst, src, other);
            }
            width = std::max(src_width, other_width) + 1;
            break;
        case ZYDIS_MNEMONIC_SUB:
            if (immediate) {
                rec.addi(dst, src, -imm);
            } else {
                as.SUB(dst, src, other);
            }
            break;
        case ZYDIS_MNEMONIC_AND:
            if (immediate) {
                rec.andi(dst, src, imm);
            } else {
                as.AND(dst, src, other);
            }
            width = std::min(src_width, other_width);
            break;
        case ZYDIS_MNEMONIC_OR:
            if (immediate) {
                rec.ori(dst, src, imm);
            } else {
                as.OR(dst, src, other);
            }
            width = std::max(src_width, other_width);
            break;
        case ZYDIS_MNEMONIC_XOR:
            if (immediate) {
                rec.xori(dst, src, imm);
            } else {
                as.XOR(dst, src, other);
            }
            width = std::max(src_width, other_width);
            break;
        default:
            UNREACHABLE();
        }
        break;
    }
    case ZYDIS_MNEMONIC_SHL:
    case ZYDIS_MNEMONIC_SHR:
    case ZYDIS_MNEMONIC_SAR: {
        if (rhs->type != ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            return false;
        }
        const u8 count = rhs->imm.value.u & (bits - 1);
        if (count == 0) {
            dst = src;
            width = src_width;
        } else if (mnemonic == ZYDIS_MNEMONIC_SHL) {
            as.SLLI(dst, src, count);
            width = src_width + count;
        } else if (mnemonic == ZYDIS_MNEMONIC_SHR) {
            if (word) {
                as.SRLIW(dst, src, count);
            } else {
                as.SRLI(dst, src, count);
            }
            width = std::max(0, std::min(bits, src_width) - count);
        } else {
            if (word) {
                as.SRAIW(dst, src, count);
            } else {
                as.SRAI(dst, src, count);
            }
            if (src_width < bits) {
                width = std::max(0, src_width - count);
            }
        }
        break;
    }
    case ZYDIS_MNEMONIC_NEG:
        as.NEG(dst, src);
        break;
    case ZYDIS_MNEMONIC_NOT:
        as.NOT(dst, src);
        break;
    default:
        return false;
    }

    rec.skipNext();
    rec.setGPR(&mov[0], dst, width);
    return true;
}

FAST_HANDLE(MOV) {
    // Thankfully, Zydis decodes CR1, CR5–7, CR9–15, DR8–15 and LOCK forms as illegal
    // So the rest that pass through are just #GP
    if (is_control_or_debug(operands[0]) || is_control_or_debug(operands[1])) {
        EmitGP(as);
        return;
    }

    if (is_segment(operands[0])) {
        if (MODE32) {
            ASSERT(operands[0].reg.value != ZYDIS_REGISTER_CS);
            biscuit::GPR src = rec.getGPR(&operands[1]);
            rec.writebackState();
            as.MV(a1, src);
            as.LI(a2, operands[0].reg.value);
            as.MV(a0, Allocations::threadStatePointer());
            rec.callPointer(offsetof(ThreadState, felix86_set_segment));
            rec.restoreState();
        } else {
            switch (operands[0].reg.value) {
            case ZYDIS_REGISTER_FS:
            case ZYDIS_REGISTER_GS: {
                WARN("Setting segment register %d in 64-bit mode", operands[0].reg.value);
                biscuit::GPR src = rec.getGPR(&operands[1]);
                rec.writebackState();
                as.MV(a1, src);
                as.LI(a2, operands[0].reg.value);
                as.MV(a0, Allocations::threadStatePointer());
                rec.callPointer(offsetof(ThreadState, felix86_set_segment));
                rec.restoreState();
                break;
            }
            default: {
                WARN("Setting segment register %d in 64-bit mode, ignoring", operands[0].reg.value);
                break;
            }
            }
        }
    } else if (is_segment(operands[1])) {
        biscuit::GPR seg = rec.scratch();
        int offset = 0;
        switch (operands[1].reg.value) {
        case ZYDIS_REGISTER_CS: {
            offset = offsetof(ThreadState, ctx.cs);
            break;
        }
        case ZYDIS_REGISTER_DS: {
            offset = offsetof(ThreadState, ctx.ds);
            break;
        }
        case ZYDIS_REGISTER_SS: {
            offset = offsetof(ThreadState, ctx.ss);
            break;
        }
        case ZYDIS_REGISTER_ES: {
            offset = offsetof(ThreadState, ctx.es);
            break;
        }
        case ZYDIS_REGISTER_FS: {
            offset = offsetof(ThreadState, ctx.fs);
            break;
        }
        case ZYDIS_REGISTER_GS: {
            offset = offsetof(ThreadState, ctx.gs);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
        as.LHU(seg, offset, Allocations::threadStatePointer());
        rec.setGPR(&operands[0], seg, 16);
    } else {
        bool reg_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER;
        bool not_same = rec.zydisToRef(operands[0].reg.value) != rec.zydisToRef(operands[1].reg.value);
        bool mem_reg = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER;
        bool reg_mem = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY;
        if (!not_same && reg_reg && operands[0].reg.value == operands[1].reg.value) {
            if (operands[0].size == 32) {
                rec.setGPR(&operands[0], rec.getGPR(&operands[0], X86_SIZE_QWORD), rec.knownZextWidth(operands[0]));
            }
        } else if (not_same && reg_reg) {
            if (AttemptMovFusing(rec, as, rip + instruction.length, operands)) {
                return;
            }
            // Save a mask by doing it this way
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            u8 src_width = rec.knownZextWidth(operands[1]);
            if (rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH) {
                biscuit::GPR temp = rec.scratch();
                as.SRLI(temp, src, 8);
                src = temp;
                src_width = 64;
            }
            rec.setGPR(&operands[0], src, src_width);
        } else if (mem_reg) {
            // Save a mask by doing it this way
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            if (rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH) {
                biscuit::GPR temp = rec.scratch();
                as.SRLI(temp, src, 8);
                src = temp;
            }
            rec.setGPR(&operands[0], src);
        } else if (reg_mem) {
            switch (operands[0].size) {
            case 8:
            case 16: {
                biscuit::GPR src = rec.getGPR(&operands[1]);
                rec.setGPR(&operands[0], src, operands[0].size);
                break;
            }
            case 32:
            case 64: {
                biscuit::GPR dst = Allocations::allocatedGPR(rec.zydisToRef(operands[0].reg.value));
                i64 offset;
                biscuit::GPR address = rec.leaOffset(&operands[1], offset);
                rec.readMemory(dst, address, offset, rec.zydisToSize(operands[0].size));
                rec.setGPR(&operands[0], dst, operands[0].size);
                break;
            }
            default: {
                UNREACHABLE();
            }
            }
        } else if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
                   (operands[0].size == 32 || operands[0].size == 64)) {
            biscuit::GPR dst = Allocations::allocatedGPR(rec.zydisToRef(operands[0].reg.value));
            u64 value = operands[0].size == 32 ? (u64)(u32)operands[1].imm.value.u : (u64)operands[1].imm.value.s;
            as.LI(dst, value);
            rec.setGPR(&operands[0], dst, value < 0x100 ? 8 : value < 0x10000 ? 16 : value <= 0xFFFFFFFFull ? 32 : 64);
        } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
                   operands[1].imm.value.u == 0) {
            rec.setGPR(&operands[0], x0);
        } else {
            biscuit::GPR src = rec.getGPR(&operands[1]);
            rec.setGPR(&operands[0], src);
        }
    }
}

static void updatePSZ(Recompiler& rec, u64 rip, biscuit::GPR result, const ZydisDecodedOperand& dst) {
    ASSERT(dst.type == ZYDIS_OPERAND_TYPE_REGISTER);
    x86_size_e size = rec.getSize(&dst);
    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.isKnownZext(rec.zydisToRef(dst.reg.value), size) ? X86_SIZE_QWORD : size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, size);
    }
}

static bool OP_carry_destreg(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedOperand* operands, bool sub) {
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    if (operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER || (operands[0].size != 32 && operands[0].size != 64) ||
        rec.shouldEmitFlag(rip, X86_REF_OF) || rec.shouldEmitFlag(rip, X86_REF_AF)) {
        return false;
    }

    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    bool is_imm = operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
    bool is_zero = is_imm && operands[1].imm.value.s == 0;
    bool same = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].reg.value == operands[0].reg.value;
    auto op = sub ? &Assembler::SUB : &Assembler::ADD;
    if (size == X86_SIZE_QWORD && needs_cf) {
        biscuit::GPR carry = x0;
        if (same && !sub) {
            carry = rec.scratch();
            as.SRLI(carry, dst, 63);
            as.ADD(dst, dst, dst);
        } else if (!is_zero) {
            biscuit::GPR src = rec.getGPR(&operands[1]);
            carry = rec.scratch();
            if (sub) {
                as.SLTU(carry, dst, src);
                as.SUB(dst, dst, src);
            } else {
                as.ADD(dst, dst, src);
                as.SLTU(carry, dst, src);
            }
        }

        if (sub) {
            biscuit::GPR borrow = rec.scratch();
            as.SLTU(borrow, dst, cf);
            as.SUB(dst, dst, cf);
            as.OR(cf, carry, borrow);
        } else {
            as.ADD(dst, dst, cf);
            as.SLTU(cf, dst, cf);
            if (carry != x0) {
                as.OR(cf, cf, carry);
            }
        }
    } else if (needs_cf) {
        biscuit::GPR lhs = rec.getGPR(&operands[0]);
        if (!is_zero) {
            biscuit::GPR rhs;
            if (is_imm) {
                rhs = rec.scratch();
                as.LI(rhs, (u32)operands[1].imm.value.s);
            } else {
                rhs = rec.getGPR(&operands[1]);
            }
            (as.*op)(dst, lhs, rhs);
            lhs = dst;
        }
        (as.*op)(dst, lhs, cf);
        as.SRLI(cf, dst, sub ? 63 : 32);
    } else {
        if (!is_zero) {
            i64 imm = is_imm ? (i32)operands[1].imm.value.s : 0;
            i64 addend = sub ? -imm : imm;
            if (is_imm && IsValidSigned12BitImm(addend)) {
                as.ADDI(dst, dst, addend);
            } else if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                (as.*op)(dst, dst, rec.getGPR(&operands[1], X86_SIZE_QWORD));
            } else {
                (as.*op)(dst, dst, rec.getGPR(&operands[1]));
            }
        }
        (as.*op)(dst, dst, cf);
    }

    rec.setGPR(&operands[0], dst);
    updatePSZ(rec, rip, dst, operands[0]);
    return true;
}

static void updateLogicFlags(Recompiler& rec, Assembler& as, u64 rip, const ZydisDecodedOperand& dst, biscuit::GPR result) {
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.clearFlag(X86_REF_CF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.clearFlag(X86_REF_AF);
    }

    if (rec.getSize(&dst) == X86_SIZE_BYTE_HIGH) {
        if (!rec.shouldEmitFlag(rip, X86_REF_PF) && !rec.shouldEmitFlag(rip, X86_REF_ZF) && !rec.shouldEmitFlag(rip, X86_REF_SF)) {
            return;
        }
        biscuit::GPR high = rec.scratch();
        as.SRLI(high, result, 8);
        result = high;
    }
    updatePSZ(rec, rip, result, dst);
}

FAST_HANDLE(ADD) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf || needs_af;
    bool dst_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
        !(instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) && IsValidSigned12BitImm(operands[1].imm.value.s)) {
        biscuit::GPR value = rec.getGPR(&operands[0]);
        biscuit::GPR sum = rec.scratch();
        as.ADDI(sum, value, operands[1].imm.value.s);
        rec.setGPR(&operands[0], sum);
        return;
    }

    if (!needs_any_flag && dst_reg) {
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && instruction.operand_width >= 32) {
            i64 imm = instruction.operand_width == 32 ? (i64)(i32)operands[1].imm.value.s : operands[1].imm.value.s;
            if (IsValidSigned12BitImm(imm)) {
                return OP_noflags_destreg_srcimm(rec, rip, as, instruction, operands, &Assembler::ADDI, &Assembler::ADDIW, &Assembler::ADD, imm);
            }
        }
        // We can do it faster if we don't need to calculate flags
        return OP_noflags_destreg(rec, rip, as, instruction, operands, &Assembler::ADD, &Assembler::ADDW);
    }

    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
        !(instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK)) {
        return OP_noflags_destmem_srcreg(rec, as, operands, &Assembler::ADD);
    }

    if (dst_reg && !needs_of && !needs_af && (operands[0].size == 64 || (operands[0].size == 32 && needs_cf))) {
        x86_size_e size = rec.getSize(&operands[0]);
        biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        if (size == X86_SIZE_DWORD) {
            biscuit::GPR lhs = rec.getGPR(&operands[0]);
            biscuit::GPR rhs;
            if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                rhs = rec.scratch();
                as.LI(rhs, (u32)operands[1].imm.value.s);
            } else {
                rhs = rec.getGPR(&operands[1]);
            }
            as.ADD(dst, lhs, rhs);
            as.SRLI(cf, dst, 32);
        } else if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].reg.value == operands[0].reg.value) {
            if (needs_cf) {
                as.SRLI(cf, dst, 63);
            }
            as.ADD(dst, dst, dst);
        } else {
            biscuit::GPR src = rec.getGPR(&operands[1]);
            as.ADD(dst, dst, src);
            if (needs_cf) {
                as.SLTU(cf, dst, src);
            }
        }

        rec.setGPR(&operands[0], dst);
        updatePSZ(rec, rip, dst, operands[0]);
        return;
    }

    biscuit::GPR result = rec.scratch();
    bool src_raw = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].size == 32;
    bool dst_raw = dst_reg && operands[0].size == 32;
    biscuit::GPR src = src_raw ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
    biscuit::GPR dst;

    bool writeback = true;
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (needs_atomic) {
        biscuit::GPR address = rec.lea(&operands[0]);
        dst = rec.scratch();
        switch (operands[0].size) {
        case 8: {
            if (Extensions::Zabha) {
                WARN("Atomic 8-bit ADD with Zabha, untested");
                as.AMOADD_B(Ordering::AQRL, dst, src, address);
                rec.zext(dst, dst, X86_SIZE_BYTE);
            } else {
                /*
                    andi    a2, a0, -4
                    slli    a0, a0, 3
                    li      a3, 255
                    sllw    a3, a3, a0
                    sllw    a0, a1, a0
                .LBB0_1:
                    lr.w.aqrl       a1, (a2)
                    add     a4, a1, a0
                    xor     a4, a4, a1
                    and     a4, a4, a3
                    xor     a4, a4, a1
                    sc.w.rl a4, a4, (a2)
                    bnez    a4, .LBB0_1
                */
                biscuit::Label loop;
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR mask = rec.scratch();
                biscuit::GPR src_shifted = rec.scratch();
                as.ANDI(masked_address, address, -4);
                as.SLLI(address, address, 3);
                as.LI(mask, 0xFF);
                as.SLLW(mask, mask, address);
                as.SLLW(src_shifted, src, address);

                as.Bind(&loop);
                as.LR_W(Ordering::AQRL, dst, masked_address);
                as.ADD(result, dst, src_shifted);
                as.XOR(result, result, dst);
                as.AND(result, result, mask);
                as.XOR(result, result, dst);
                as.SC_W(Ordering::AQRL, result, result, masked_address);
                as.BNEZ(result, &loop);

                as.SRLW(dst, dst, address);
                as.ANDI(dst, dst, 0xFF);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();
            }
            rec.setLockHandled();
            break;
        }
        case 16: {
            if (Extensions::Zabha) {
                WARN("Atomic 16-bit ADD with Zabha, untested");
                as.AMOADD_H(Ordering::AQRL, dst, src, address);
                rec.zext(dst, dst, X86_SIZE_WORD);
            } else {
                /*
                aadd(unsigned short*, unsigned short)
                    andi    a6, a0, -4
                    slli    a0, a0, 3
                    lui     a3, 16
                    addi    a3, a3, -1
                    sllw    a4, a3, a0
                    sllw    a1, a1, a0
                .LBB0_3:
                    lr.w.aqrl       a5, (a6)
                    add     a2, a5, a1
                    xor     a2, a2, a5
                    and     a2, a2, a4
                    xor     a2, a2, a5
                    sc.w.rl a2, a2, (a6)
                    bnez    a2, .LBB0_3
                    srlw    a0, a5, a0
                    and     a0, a0, a3
                */
                biscuit::Label loop, good_alignment;
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR mask = rec.scratch();
                biscuit::GPR src_shifted = rec.scratch();
                as.LI(mask, 0b11);
                as.ANDI(masked_address, address, 0b11);
                as.BNE(masked_address, mask, &good_alignment);
                rec.callPointer(offsetof(ThreadState, felix86_crash_and_burn));
                as.C_UNDEF();
                as.C_UNDEF();

                as.Bind(&good_alignment);

                as.ANDI(masked_address, address, -4);
                as.SLLI(address, address, 3);
                as.LI(mask, 0xFFFF);
                as.SLLW(mask, mask, address);
                as.SLLW(src_shifted, src, address);
                as.Bind(&loop);
                as.LR_W(Ordering::AQRL, dst, masked_address);
                as.ADD(result, dst, src_shifted);
                as.XOR(result, result, dst);
                as.AND(result, result, mask);
                as.XOR(result, result, dst);
                as.SC_W(Ordering::AQRL, result, result, masked_address);
                as.BNEZ(result, &loop);
                as.SRLW(dst, dst, address);
                rec.zext(dst, dst, X86_SIZE_WORD);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();
            }
            rec.setLockHandled();
            break;
        }
        case 32: {
            as.AMOADD_W(Ordering::AQRL, dst, src, address);
            rec.zext(dst, dst, X86_SIZE_DWORD); // AMOADD_W sign extends
            rec.setLockHandled();
            break;
        }
        case 64: {
            as.AMOADD_D(Ordering::AQRL, dst, src, address);
            rec.setLockHandled();
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }

        if (needs_any_flag) {
            as.ADD(result, dst, src);
        }

        writeback = false;
    } else {
        if (needs_atomic) {
            WARN("Atomic ADD with 8-bit operands encountered");
        }

        dst = dst_raw ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
        as.ADD(result, dst, src);
    }

    x86_size_e size = rec.getSize(&operands[0]);

    const bool truncate_result = size == X86_SIZE_DWORD && (needs_cf || needs_zf);
    if (truncate_result) {
        as.ZEXTW(result, result);
    }

    if (needs_cf) {
        biscuit::GPR carry_lhs = dst;
        if (dst_raw && !rec.isKnownZext(rec.zydisToRef(operands[0].reg.value), X86_SIZE_DWORD)) {
            carry_lhs = rec.scratch();
            as.ZEXTW(carry_lhs, dst);
        }
        rec.updateCarryAdd(carry_lhs, result, truncate_result ? X86_SIZE_QWORD : size);
    }

    if (needs_pf) {
        rec.updateParity(result);
    }

    if (needs_af) {
        rec.updateAuxiliaryAdd(dst, result);
    }

    if (needs_zf) {
        rec.updateZero(result, truncate_result ? X86_SIZE_QWORD : size);
    }

    if (needs_sf) {
        rec.updateSign(result, size);
    }

    if (needs_of) {
        rec.updateOverflowAdd(dst, src, result, size);
    }

    if (writeback) {
        rec.setGPR(&operands[0], result, truncate_result ? 32 : 64);
    }
}

FAST_HANDLE(SUB) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf || needs_af;
    bool dst_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
    if (!needs_any_flag && dst_reg) {
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && instruction.operand_width >= 32) {
            i64 imm = instruction.operand_width == 32 ? (i64)(i32)operands[1].imm.value.s : operands[1].imm.value.s;
            if (IsValidSigned12BitImm(-imm)) {
                return OP_noflags_destreg_srcimm(rec, rip, as, instruction, operands, &Assembler::ADDI, &Assembler::ADDIW, &Assembler::ADD, -imm);
            }
        }
        // We can do it faster if we don't need to calculate flags
        return OP_noflags_destreg(rec, rip, as, instruction, operands, &Assembler::SUB, &Assembler::SUBW);
    }

    if (dst_reg && needs_cf && !needs_af && !needs_pf && !needs_zf && !needs_sf && !needs_of && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
        instruction.operand_width >= 32) {
        i64 imm = instruction.operand_width == 32 ? (i64)(i32)operands[1].imm.value.s : operands[1].imm.value.s;
        if (imm > 0 && IsValidSigned12BitImm(imm)) {
            biscuit::GPR lhs = rec.getGPR(&operands[0]);
            as.SLTIU(rec.flag(X86_REF_CF), lhs, imm);
            return OP_noflags_destreg_srcimm(rec, rip, as, instruction, operands, &Assembler::ADDI, &Assembler::ADDIW, &Assembler::ADD, -imm);
        }
    }

    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
        !(instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK)) {
        return OP_noflags_destmem_srcreg(rec, as, operands, &Assembler::SUB);
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst;

    bool writeback = true;
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (needs_atomic) {
        biscuit::GPR address = rec.lea(&operands[0]);
        dst = rec.scratch();
        switch (operands[0].size) {
        case 8: {
            /*
                andi    a2, a0, -4
                slli    a0, a0, 3
                li      a3, 255
                sllw    a3, a3, a0
                sllw    a0, a1, a0
            .LBB0_1:
                lr.w.aqrl       a1, (a2)
                sub     a4, a1, a0
                xor     a4, a4, a1
                and     a4, a4, a3
                xor     a4, a4, a1
                sc.w.rl a4, a4, (a2)
                bnez    a4, .LBB0_1
            */
            biscuit::Label loop;
            biscuit::GPR masked_address = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR src_shifted = rec.scratch();
            as.ANDI(masked_address, address, -4);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFF);
            as.SLLW(mask, mask, address);
            as.SLLW(src_shifted, src, address);

            as.Bind(&loop);
            as.LR_W(Ordering::AQRL, dst, masked_address);
            as.SUB(result, dst, src_shifted);
            as.XOR(result, result, dst);
            as.AND(result, result, mask);
            as.XOR(result, result, dst);
            as.SC_W(Ordering::AQRL, result, result, masked_address);
            as.BNEZ(result, &loop);

            as.SRLW(dst, dst, address);
            as.ANDI(dst, dst, 0xFF);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
            rec.setLockHandled();
            break;
        }
        case 16: {
            biscuit::Label loop, good_alignment;
            biscuit::GPR masked_address = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR src_shifted = rec.scratch();
            as.LI(mask, 0b111);
            as.ANDI(masked_address, address, 0b111);
            as.BNE(masked_address, mask, &good_alignment);
            rec.callPointer(offsetof(ThreadState, felix86_crash_and_burn));
            as.C_UNDEF();
            as.C_UNDEF();

            as.Bind(&good_alignment);

            as.ANDI(masked_address, address, -8);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFFFF);
            as.SLL(mask, mask, address);
            as.SLL(src_shifted, src, address);
            as.Bind(&loop);
            as.LR_D(Ordering::AQRL, dst, masked_address);
            as.SUB(result, dst, src_shifted);
            as.XOR(result, result, dst);
            as.AND(result, result, mask);
            as.XOR(result, result, dst);
            as.SC_D(Ordering::AQRL, result, result, masked_address);
            as.BNEZ(result, &loop);
            as.SRL(dst, dst, address);
            rec.zext(dst, dst, X86_SIZE_WORD);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
            rec.setLockHandled();
            break;
        }
        case 32: {
            biscuit::Label loop, good_alignment, best_alignment, end;
            rec.flushX87();
            as.LI(dst, 4);
            as.ANDI(result, address, 0b111);
            as.BEQZ(result, &best_alignment);
            as.BLE(result, dst, &good_alignment);
            as.ADDI(sp, sp, -16);
            as.SD(address, 0, sp);
            as.SD(src, 8, sp);
            rec.writebackState();
            as.MV(a0, Allocations::threadStatePointer());
            rec.callPointer(offsetof(ThreadState, felix86_warn_unaligned_atomic));
            rec.restoreState();
            as.LD(address, 0, sp);
            as.LD(src, 8, sp);
            as.ADDI(sp, sp, 16);

            biscuit::GPR masked_address = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR s_a1 = rec.scratch();
            biscuit::Label loop_unaligned;
            as.ANDI(masked_address, address, -8);
            as.Bind(&loop_unaligned);
            as.LR_D(Ordering::AQRL, mask, masked_address);
            as.LWU(dst, 0, address);
            as.SUBW(s_a1, dst, src);
            as.SC_D(Ordering::AQRL, mask, mask, masked_address);
            as.BNEZ(mask, &loop_unaligned);
            as.SW(s_a1, 0, address);
            as.J(&end);
            as.Bind(&good_alignment);

            as.ANDI(masked_address, address, -8);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFFFF'FFFF);
            as.SLL(mask, mask, address);
            as.SLL(s_a1, src, address);
            as.Bind(&loop);
            as.LR_D(Ordering::AQRL, dst, masked_address);
            as.SUB(result, dst, s_a1);
            as.XOR(result, result, dst);
            as.AND(result, result, mask);
            as.XOR(result, result, dst);
            as.SC_D(Ordering::AQRL, result, result, masked_address);
            as.BNEZ(result, &loop);
            as.SRL(dst, dst, address);
            rec.zext(dst, dst, X86_SIZE_DWORD);
            as.J(&end);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
            rec.setLockHandled();

            as.Bind(&best_alignment);
            biscuit::GPR src_neg = rec.scratch();
            as.NEG(src_neg, src);
            as.AMOADD_W(Ordering::AQRL, dst, src_neg, address);
            rec.popScratch();
            rec.zext(dst, dst, X86_SIZE_DWORD); // AMOADD_W sign extends
            rec.setLockHandled();
            as.Bind(&end);
            break;
        }
        case 64: {
            biscuit::GPR src_neg = rec.scratch();
            as.NEG(src_neg, src);
            as.AMOADD_D(Ordering::AQRL, dst, src_neg, address);
            rec.popScratch();
            rec.setLockHandled();
            break;
        }
        }

        // Still calculate result for flags
        as.SUB(result, dst, src);
        writeback = false;
    } else {
        if (needs_atomic) {
            WARN("Atomic SUB with 8 or 16 bit operands encountered");
        }

        dst = rec.getGPR(&operands[0]);
        as.SUB(result, dst, src);
    }

    x86_size_e size = rec.getSize(&operands[0]);

    SetCmpFlags(rip, rec, as, dst, src, result, size, operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && size != X86_SIZE_QWORD);

    if (writeback) {
        rec.setGPR(&operands[0], result);
    }
}

FAST_HANDLE(SBB) {
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);

    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
        operands[0].reg.value == operands[1].reg.value && (operands[0].size == 32 || operands[0].size == 64)) {
        biscuit::GPR result = rec.getGPR(&operands[0], X86_SIZE_QWORD);
        biscuit::GPR cf = rec.flag(X86_REF_CF);

        if (needs_pf) {
            rec.setFlag(X86_REF_PF);
        }

        if (needs_af) {
            as.SB(cf, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
        }

        if (needs_of) {
            rec.clearFlag(X86_REF_OF);
        }

        if (needs_zf) {
            as.XORI(rec.flag(X86_REF_ZF), cf, 1);
        }

        if (needs_sf) {
            as.MV(rec.flag(X86_REF_SF), cf);
        }

        as.NEG(result, cf);
        rec.setGPR(&operands[0], result);
        return;
    }

    if (OP_carry_destreg(rec, rip, as, operands, true)) {
        return;
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR result_2 = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    x86_size_e size = rec.getSize(&operands[0]);

    as.SUB(result, dst, src);
    as.SUB(result_2, result, cf);

    if (needs_pf) {
        rec.updateParity(result_2);
    }

    if (needs_af) {
        rec.updateAuxiliarySbb(dst, src, result_2);
    }

    if (needs_cf) {
        biscuit::GPR scratch = rec.scratch();
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        rec.zext(scratch, result, size);
        as.SLTU(scratch, scratch, cf);
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && size != X86_SIZE_QWORD) {
            rec.zext(cf, src, size);
            as.SLTU(cf, dst, cf);
        } else {
            as.SLTU(cf, dst, src);
        }
        as.OR(cf, cf, scratch);
        rec.popScratch();
    }

    if (needs_of) {
        rec.updateOverflowSbb(dst, src, result_2, size);
    }

    if (needs_zf) {
        rec.updateZero(result_2, size);
    }

    if (needs_sf) {
        rec.updateSign(result_2, size);
    }

    rec.setGPR(&operands[0], result_2);
}

FAST_HANDLE(ADC) {
    if (OP_carry_destreg(rec, rip, as, operands, false)) {
        return;
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR result_2 = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    x86_size_e size = rec.getSize(&operands[0]);

    as.ADD(result, dst, src);
    as.ADD(result_2, result, cf);

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result_2);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.updateAuxiliaryAdc(dst, src, result_2);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.updateCarryAdc(dst, result, result_2, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.updateOverflowAdc(dst, src, result_2, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result_2, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result_2, size);
    }

    rec.setGPR(&operands[0], result_2);
}

FAST_HANDLE(CMP) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf || needs_af;
    if (!needs_any_flag) {
        // Same as TEST, don't warn here
        return;
    }

    biscuit::GPR result = x0;
    bool calculate_result = needs_pf || needs_zf || needs_sf || needs_of;
    if (calculate_result) {
        result = rec.scratch();
    }
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);

    if (calculate_result) {
        as.SUB(result, dst, src);
    }

    x86_size_e size = rec.getSize(&operands[0]);

    SetCmpFlags(rip, rec, as, dst, src, result, size, operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && size != X86_SIZE_QWORD);
}

static void OrXor_reg(Recompiler& rec, Assembler& as, u64 rip, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, bool is_xor) {
    auto op = [&](biscuit::GPR rd, biscuit::GPR rs1, biscuit::GPR rs2) {
        if (is_xor) {
            as.XOR(rd, rs1, rs2);
        } else {
            as.OR(rd, rs1, rs2);
        }
    };
    auto opi = [&](biscuit::GPR rd, biscuit::GPR rs1, u64 imm) {
        if (is_xor) {
            rec.xori(rd, rs1, imm);
        } else {
            rec.ori(rd, rs1, imm);
        }
    };
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src;
    bool is_immediate = false;
    u64 immediate_zext = 0;
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        src = rec.getGPR(&operands[1]);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        is_immediate = true;
        immediate_zext = rec.zextImmediate(rec.getImmediate(&operands[1]), operands[0].size);
    } else {
        UNREACHABLE();
    }

    switch (operands[0].size) {
    case 8: {
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            src = rec.getGPR(&operands[1]);
        }
        if (rec.getSize(&operands[0]) == X86_SIZE_BYTE_HIGH) {
            if (!is_immediate) {
                as.SLLI(src, src, 8);
            } else {
                immediate_zext <<= 8;
            }
        }
        if (is_immediate) {
            opi(dst, dst, immediate_zext);
        } else {
            op(dst, dst, src);
        }
        rec.markGPR(&operands[0]);
        break;
    }
    case 16: {
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            src = rec.getGPR(&operands[1]);
        }
        if (is_immediate) {
            opi(dst, dst, immediate_zext);
        } else {
            op(dst, dst, src);
        }
        rec.markGPR(&operands[0]);
        break;
    }
    case 32: {
        if (is_immediate) {
            // We prefer sign extending here because eg. ori with 0xFFFF'FFFF, it's okay
            // for trash to be in upper bits since it gets zero extended right after.
            // This is not the case with 8/16 bits since we need to preserve the upper bits.
            immediate_zext = rec.sextImmediate(rec.getImmediate(&operands[1]), operands[0].size);
            opi(dst, dst, immediate_zext);
            u8 width = (i64)immediate_zext < 0 ? 64 : std::max<u8>(rec.knownZextWidth(operands[0]), std::bit_width(immediate_zext));
            rec.setGPR(&operands[0], dst, width);
        } else {
            op(dst, dst, src);
            rec.setGPR(&operands[0], dst, std::max(rec.knownZextWidth(operands[0]), rec.knownZextWidth(operands[1])));
        }
        break;
    }
    case 64: {
        if (is_immediate) {
            opi(dst, dst, immediate_zext);
            rec.markGPR(&operands[0]);
        } else {
            op(dst, dst, src);
            rec.markGPR(&operands[0], std::max(rec.knownZextWidth(operands[0]), rec.knownZextWidth(operands[1])));
        }
        break;
    }
    }

    updateLogicFlags(rec, as, rip, operands[0], dst);
}

static void OrXor_mem(Recompiler& rec, Assembler& as, u64 rip, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, bool is_xor) {
    auto op = [&](biscuit::GPR rd, biscuit::GPR rs1, biscuit::GPR rs2) {
        if (is_xor) {
            as.XOR(rd, rs1, rs2);
        } else {
            as.OR(rd, rs1, rs2);
        }
    };
    auto opi = [&](biscuit::GPR rd, biscuit::GPR rs1, u64 imm) {
        if (is_xor) {
            rec.xori(rd, rs1, imm);
        } else {
            rec.ori(rd, rs1, imm);
        }
    };
    auto amo_b = [&](biscuit::GPR rd, biscuit::GPR rs2, biscuit::GPR rs1) {
        if (is_xor) {
            as.AMOXOR_B(Ordering::AQRL, rd, rs2, rs1);
        } else {
            as.AMOOR_B(Ordering::AQRL, rd, rs2, rs1);
        }
    };
    auto amo_h = [&](biscuit::GPR rd, biscuit::GPR rs2, biscuit::GPR rs1) {
        if (is_xor) {
            as.AMOXOR_H(Ordering::AQRL, rd, rs2, rs1);
        } else {
            as.AMOOR_H(Ordering::AQRL, rd, rs2, rs1);
        }
    };
    auto amo_w = [&](biscuit::GPR rd, biscuit::GPR rs2, biscuit::GPR rs1) {
        if (is_xor) {
            as.AMOXOR_W(Ordering::AQRL, rd, rs2, rs1);
        } else {
            as.AMOOR_W(Ordering::AQRL, rd, rs2, rs1);
        }
    };
    auto amo_d = [&](biscuit::GPR rd, biscuit::GPR rs2, biscuit::GPR rs1) {
        if (is_xor) {
            as.AMOXOR_D(Ordering::AQRL, rd, rs2, rs1);
        } else {
            as.AMOOR_D(Ordering::AQRL, rd, rs2, rs1);
        }
    };
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf;
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (!needs_any_flag && !needs_atomic && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        return OP_noflags_destmem_srcreg(rec, as, operands, is_xor ? &Assembler::XOR : &Assembler::OR);
    }

    biscuit::GPR dst = rec.scratch();
    biscuit::GPR result = rec.scratch();
    if (needs_atomic) {
        bool src_raw = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && rec.getSize(&operands[1]) != X86_SIZE_BYTE_HIGH;
        biscuit::GPR src = src_raw ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
        biscuit::GPR address = rec.lea(&operands[0], false);
        switch (operands[0].size) {
        case 8: {
            if (Extensions::Zabha) {
                amo_b(dst, src, address);
                rec.zext(dst, dst, X86_SIZE_BYTE);
            } else {
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR shifted_address = rec.scratch();
                biscuit::GPR shifted_src = rec.scratch();

                as.ANDI(masked_address, address, -4);
                as.SLLI(shifted_address, address, 3);
                rec.zext(shifted_src, src, X86_SIZE_BYTE);
                as.SLLW(shifted_src, shifted_src, shifted_address);
                amo_w(dst, shifted_src, masked_address);
                as.SRLW(dst, dst, shifted_address);
                rec.zext(dst, dst, X86_SIZE_BYTE);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();
            }
            rec.setLockHandled();
            break;
        }
        case 16: {
            if (Extensions::Zabha) {
                amo_h(dst, src, address);
                rec.zext(dst, dst, X86_SIZE_WORD);
            } else {
                biscuit::Label good_alignment, end;
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR shifted_address = rec.scratch();
                biscuit::GPR shifted_src = rec.scratch();

                as.ANDI(masked_address, address, 0b11);
                as.LI(dst, 0b11);
                as.BNE(masked_address, dst, &good_alignment);

                as.ADDI(masked_address, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
                as.LI(dst, 1);
                as.AMOADD_D(Ordering::AQRL, x0, dst, masked_address);
                as.FENCETSO();
                as.LHU(dst, 0, address);
                op(shifted_src, dst, src);
                as.SH(shifted_src, 0, address);
                as.FENCETSO();
                as.J(&end);

                as.Bind(&good_alignment);
                as.ANDI(masked_address, address, -4);
                as.SLLI(shifted_address, address, 3);
                rec.zext(shifted_src, src, X86_SIZE_WORD);
                as.SLLW(shifted_src, shifted_src, shifted_address);
                amo_w(dst, shifted_src, masked_address);
                as.SRLW(dst, dst, shifted_address);
                rec.zext(dst, dst, X86_SIZE_WORD);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();

                as.Bind(&end);
            }
            rec.setLockHandled();
            break;
        }
        case 32: {
            amo_w(dst, src, address);
            // TODO: probably remove this and other zexts in OR, as dst value doesn't matter in flag calculation and result gets sign extended
            rec.setLockHandled();
            break;
        }
        case 64: {
            amo_d(dst, src, address);
            rec.setLockHandled();
            break;
        }
        }

        if (needs_any_flag) {
            op(result, dst, src);
        }
    } else {
        biscuit::GPR address = rec.lea(&operands[0], false);
        rec.readMemory(dst, address, 0, rec.getSize(&operands[0]));
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            opi(result, dst, rec.getImmediate(&operands[1]));
        } else if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            if (rec.getSize(&operands[1]) == X86_SIZE_BYTE_HIGH) {
                biscuit::GPR temp = rec.scratch();
                as.SRLI(temp, src, 8);
                src = temp;
            }
            op(result, src, dst);
        } else {
            UNREACHABLE();
        }
        rec.writeMemory(result, address, 0, rec.getSize(&operands[0]));
    }

    x86_size_e size = rec.getSize(&operands[0]);
    if (needs_cf) {
        rec.clearFlag(X86_REF_CF);
    }

    if (needs_pf) {
        rec.updateParity(result);
    }

    if (needs_zf) {
        rec.updateZero(result, size);
    }

    if (needs_sf) {
        rec.updateSign(result, size);
    }

    if (needs_of) {
        rec.clearFlag(X86_REF_OF);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.clearFlag(X86_REF_AF);
    }
}

FAST_HANDLE(OR) {
    bool dst_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
    bool dst_mem = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY;
    if (dst_reg) {
        return OrXor_reg(rec, as, rip, instruction, operands, false);
    } else if (dst_mem) {
        return OrXor_mem(rec, as, rip, instruction, operands, false);
    } else {
        UNREACHABLE();
    }
}

static bool sameRegister(const ZydisDecodedOperand* operands) {
    return operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
           operands[0].reg.value == operands[1].reg.value;
}

FAST_HANDLE(XOR) {
    if (sameRegister(operands)) {
        rec.setGPR(&operands[0], x0, 8);
        for (x86_ref_e flag : {X86_REF_ZF, X86_REF_PF}) {
            if (rec.shouldEmitFlag(rip, flag)) {
                rec.setFlag(flag);
            }
        }
        for (x86_ref_e flag : {X86_REF_CF, X86_REF_OF, X86_REF_SF, X86_REF_AF}) {
            if (rec.shouldEmitFlag(rip, flag)) {
                rec.clearFlag(flag);
            }
        }
        return;
    }

    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        return OrXor_reg(rec, as, rip, instruction, operands, true);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        return OrXor_mem(rec, as, rip, instruction, operands, true);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(AND) {
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf;
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    bool dst_is_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
    bool src_is_imm = operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
    bool src_is_reg = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER;
    bool is_reg_reg = dst_is_reg && src_is_reg;
    bool is_reg_mem = dst_is_reg && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY;
    bool is_mem_reg = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && src_is_reg;
    if (!needs_any_flag && !needs_atomic && is_mem_reg) {
        return OP_noflags_destmem_srcreg(rec, as, operands, &Assembler::AND);
    }

    const bool full_reg = dst_is_reg && operands[0].size >= 32;
    if (full_reg || (!needs_any_flag && !needs_atomic && (src_is_imm || is_reg_reg || is_reg_mem))) {
        biscuit::GPR dst = dst_is_reg ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
        if (src_is_imm) {
            u64 imm = operands[1].imm.value.s;
            if (dst_is_reg) {
                x86_size_e size = rec.zydisToSize(operands[0].reg.value);
                switch (size) {
                case X86_SIZE_BYTE: {
                    imm = (imm & 0xFF) | ~0xFFull;
                    break;
                }
                case X86_SIZE_BYTE_HIGH: {
                    imm = ((imm & 0xFF) << 8) | ~0xFF00ull;
                    break;
                }
                case X86_SIZE_WORD: {
                    imm = (imm & 0xFFFF) | ~0xFFFFull;
                    break;
                }
                case X86_SIZE_DWORD: {
                    imm = (i64)(i32)imm;
                    break;
                }
                case X86_SIZE_QWORD: {
                    break;
                }
                default: {
                    UNREACHABLE();
                    break;
                }
                }
                rec.andi(dst, dst, imm);
                u8 width = (i64)imm < 0 ? rec.knownZextWidth(operands[0]) : 32;
                rec.setGPR(operands[0].reg.value, size == X86_SIZE_DWORD ? X86_SIZE_DWORD : X86_SIZE_QWORD, dst, width);
            } else {
                if (operands[0].size < 64) {
                    u64 high = imm | (~0ull << operands[0].size);
                    if (std::has_single_bit(~high)) {
                        imm = high;
                    }
                }
                rec.andi(dst, dst, imm);
                rec.setGPR(&operands[0], dst);
            }
        } else {
            biscuit::GPR src = src_is_reg ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
            switch (rec.zydisToSize(operands[0].reg.value)) {
            case X86_SIZE_BYTE: {
                bool high = src_is_reg && rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH;
                biscuit::GPR mask = rec.scratch();
                if (high) {
                    // and al, bh
                    as.SRLI(mask, src, 8);
                    as.ORI(mask, mask, ~0xFF);
                } else {
                    // and al, bl
                    as.ORI(mask, src, ~0xFF);
                }
                as.AND(dst, dst, mask);
                rec.popScratch();
                break;
            }
            case X86_SIZE_BYTE_HIGH: {
                bool high = src_is_reg && rec.zydisToSize(operands[1].reg.value) == X86_SIZE_BYTE_HIGH;
                biscuit::GPR mask = rec.scratch();
                if (high) {
                    // and ah, bh
                    as.LI(mask, ~0xFF00ull);
                    as.OR(mask, mask, src);
                } else {
                    // and ah, bl
                    as.ORI(mask, src, ~0xFF);
                    as.RORI(mask, mask, 56);
                }
                as.AND(dst, dst, mask);
                rec.popScratch();
                break;
            }
            case X86_SIZE_WORD: {
                biscuit::GPR mask = rec.scratch();
                as.LI(mask, ~0xFFFFull);
                as.OR(mask, mask, src);
                as.AND(dst, dst, mask);
                rec.popScratch();
                break;
            }
            case X86_SIZE_DWORD: {
                as.AND(dst, dst, src);
                break;
            }
            case X86_SIZE_QWORD: {
                as.AND(dst, dst, src);
                break;
            }
            default: {
                UNREACHABLE();
                break;
            }
            }
            ASSERT(dst_is_reg);
            x86_size_e dst_size = rec.zydisToSize(operands[0].reg.value);
            bool full = dst_size == X86_SIZE_DWORD || dst_size == X86_SIZE_QWORD;
            u8 width = full ? std::min(rec.knownZextWidth(operands[0]), rec.knownZextWidth(operands[1])) : rec.knownZextWidth(operands[0]);
            rec.setGPR(operands[0].reg.value, dst_size == X86_SIZE_DWORD ? X86_SIZE_DWORD : X86_SIZE_QWORD, dst, width);
        }
        if (full_reg && (needs_any_flag || rec.shouldEmitFlag(rip, X86_REF_AF))) {
            updateLogicFlags(rec, as, rip, operands[0], dst);
        }
        return;
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst;

    bool writeback = true;
    if (needs_atomic) {
        biscuit::GPR address = rec.lea(&operands[0]);
        dst = rec.scratch();
        switch (operands[0].size) {
        case 8: {
            if (Extensions::Zabha) {
                as.AMOAND_B(Ordering::AQRL, dst, src, address);
                rec.zext(dst, dst, X86_SIZE_BYTE);
            } else {
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR shifted_address = rec.scratch();
                biscuit::GPR shifted_src = rec.scratch();
                as.ANDI(masked_address, address, -4);
                as.SLLI(shifted_address, address, 3);
                // Prepare a mask of 1's in dst to not modify other bytes
                as.LI(dst, 0xFF);
                as.SLLW(dst, dst, shifted_address);
                as.NOT(dst, dst);
                as.SLLW(shifted_src, src, shifted_address);
                as.OR(shifted_src, shifted_src, dst);
                as.AMOAND_W(Ordering::AQRL, dst, shifted_src, masked_address);
                as.SRLW(dst, dst, shifted_address);
                rec.zext(dst, dst, X86_SIZE_BYTE);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();
            }
            rec.setLockHandled();
            break;
        }
        case 16: {
            if (Extensions::Zabha) {
                as.AMOAND_H(Ordering::AQRL, dst, src, address);
                rec.zext(dst, dst, X86_SIZE_WORD);
            } else {
                biscuit::Label good_alignment, end;
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR shifted_address = rec.scratch();
                biscuit::GPR shifted_src = rec.scratch();

                as.ANDI(masked_address, address, 0b11);
                as.LI(dst, 0b11);
                as.BNE(masked_address, dst, &good_alignment);

                as.ADDI(masked_address, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
                as.LI(dst, 1);
                as.AMOADD_D(Ordering::AQRL, x0, dst, masked_address);
                as.FENCETSO();
                as.LHU(dst, 0, address);
                as.AND(shifted_src, dst, src);
                as.SH(shifted_src, 0, address);
                as.FENCETSO();
                as.J(&end);

                as.Bind(&good_alignment);
                as.ANDI(masked_address, address, -4);
                as.SLLI(shifted_address, address, 3);
                // Prepare a mask of 1's in dst to not modify other bytes
                as.LI(dst, 0xFFFF);
                as.SLLW(dst, dst, shifted_address);
                as.NOT(dst, dst);
                as.SLLW(shifted_src, src, shifted_address);
                as.OR(shifted_src, shifted_src, dst);
                as.AMOAND_W(Ordering::AQRL, dst, shifted_src, masked_address);
                as.SRLW(dst, dst, shifted_address);
                rec.zext(dst, dst, X86_SIZE_WORD);

                rec.popScratch();
                rec.popScratch();
                rec.popScratch();

                as.Bind(&end);
            }
            rec.setLockHandled();
            break;
        }
        case 32: {
            as.AMOAND_W(Ordering::AQRL, dst, src, address);
            // src is zexted so AND will remove upper bits for flag calc
            rec.setLockHandled();
            break;
        }
        case 64: {
            as.AMOAND_D(Ordering::AQRL, dst, src, address);
            rec.setLockHandled();
            break;
        }
        default: {
            UNREACHABLE();
        }
        }

        // TODO: noflags opt
        as.AND(result, dst, src);
        writeback = false;
    } else {
        dst = rec.getGPR(&operands[0]);
        as.AND(result, dst, src);
    }

    x86_size_e size = rec.getSize(&operands[0]);
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.clearFlag(X86_REF_CF);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }

    // Technically undefined, but some software relies on them being AF==0
    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.clearFlag(X86_REF_AF);
    }

    if (writeback) {
        rec.setGPR(&operands[0], result, operands[0].size);
    }
}

FAST_HANDLE(HLT) {
    if (g_testing) {
        rec.writebackState();
        as.MV(a0, sp);
        rec.callPointer(offsetof(ThreadState, felix86_exit_dispatcher));
    } else {
        as.SD(x0, 0, x0);
        // This hint will tell the handle_synchronous signal handler to change si_code from SEGV_MAPERR to SI_KERNEL
        // which is the behavior on x86
        as.SLTIU(x0, x0, FELIX86_HINT_GP);
        // Unreachable
        as.C_UNDEF();
        as.C_UNDEF();
    }
}

FAST_HANDLE(OUTSB) {
    WARN("Compiling OUTSB instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(OUTSW) {
    WARN("Compiling OUTSW instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(OUTSD) {
    WARN("Compiling OUTSD instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(INSB) {
    WARN("Compiling INSB instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(INSW) {
    WARN("Compiling INSW instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(INSD) {
    WARN("Compiling INSD instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(IN) {
    WARN("Compiling IN instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(OUT) {
    WARN("Compiling OUT instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(CLI) {
    WARN("Compiling CLI instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(STI) {
    WARN("Compiling STI instruction");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(ARPL) {
    biscuit::Label skip;
    biscuit::GPR lrpl = rec.scratch();
    biscuit::GPR lhs = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR rhs = rec.getGPR(&operands[1]);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    as.MV(zf, x0);
    as.ANDI(lrpl, lhs, 0b11);
    as.ANDI(rhs, rhs, 0b11);
    as.BGEU(lrpl, rhs, &skip);
    as.LI(zf, 1);
    as.ANDI(lhs, lhs, ~0b11);
    as.OR(lhs, lhs, rhs);
    as.Bind(&skip);
}

static void LoadFarPointer(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands,
                           ZydisRegister segment) {
    WARN("This program uses %s at %016lx", ZydisMnemonicGetString(instruction.mnemonic), rip);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY);
    x86_size_e offset_size = rec.zydisToSize(operands[0].reg.value);
    int offset_bytes = operands[0].size / 8;
    biscuit::GPR address = rec.lea(&operands[1]);
    biscuit::GPR offset = rec.scratch();
    biscuit::GPR selector = rec.scratch();
    biscuit::GPR loaded = rec.scratch();
    rec.readMemory(offset, address, 0, offset_size);
    rec.readMemory(selector, address, offset_bytes, X86_SIZE_WORD);

    rec.writebackState();
    as.MV(a1, offset);
    as.MV(a2, selector);
    as.LI(a3, segment);
    as.LI(a4, offset_bytes);
    as.LI(a5, rec.zydisToRef(operands[0].reg.value));
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_load_far_pointer));
    as.MV(loaded, a0);
    rec.restoreState();

    biscuit::Label done;
    as.BNEZ(loaded, &done);
    EmitGP(as);
    as.Bind(&done);
}

FAST_HANDLE(LSS) {
    LoadFarPointer(rec, rip, as, instruction, operands, ZYDIS_REGISTER_SS);
}

FAST_HANDLE(LFS) {
    LoadFarPointer(rec, rip, as, instruction, operands, ZYDIS_REGISTER_FS);
}

FAST_HANDLE(LGS) {
    LoadFarPointer(rec, rip, as, instruction, operands, ZYDIS_REGISTER_GS);
}

FAST_HANDLE(LSL) {
    WARN("This program uses %s at %016lx", ZydisMnemonicGetString(instruction.mnemonic), rip);
    biscuit::GPR selector = rec.getGPR(&operands[1]);
    rec.writebackState();
    as.MV(a1, selector);
    as.LI(a2, rec.zydisToRef(operands[0].reg.value));
    as.LI(a3, operands[0].size / 8);
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_lsl));
    rec.restoreState();
}

FAST_HANDLE(WBINVD) {
    EmitGP(as);
}

FAST_HANDLE(INVD) {
    EmitGP(as);
}

FAST_HANDLE(CLTS) {
    EmitGP(as);
}

FAST_HANDLE(LGDT) {
    EmitGP(as);
}

FAST_HANDLE(LIDT) {
    EmitGP(as);
}

FAST_HANDLE(LLDT) {
    EmitGP(as);
}

FAST_HANDLE(LMSW) {
    EmitGP(as);
}

FAST_HANDLE(LTR) {
    EmitGP(as);
}

FAST_HANDLE(RDMSR) {
    EmitGP(as);
}

FAST_HANDLE(WRMSR) {
    EmitGP(as);
}

FAST_HANDLE(RDPMC) {
    EmitGP(as);
}

FAST_HANDLE(SWAPGS) {
    EmitGP(as);
}

FAST_HANDLE(XSETBV) {
    EmitGP(as);
}

FAST_HANDLE(SYSRET) {
    if (MODE32) {
        EmitUD(rec, as);
    } else {
        EmitGP(as);
    }
}

FAST_HANDLE(FEMMS) {
    EmitUD(rec, as);
}

FAST_HANDLE(FDISI8087_NOP) {}

FAST_HANDLE(FENI8087_NOP) {}

FAST_HANDLE(FSETPM287_NOP) {}

FAST_HANDLE(UD2) {
    WARN_ONCE("UD2 instruction being compiled?");
    EmitUD(rec, as);
}

FAST_HANDLE(VMCALL) {
    WARN_ONCE("VMCALL instruction being compiled");
    EmitUD(rec, as);
}

FAST_HANDLE(VMMCALL) {
    WARN_ONCE("VMMCALL instruction being compiled");
    EmitUD(rec, as);
}

FAST_HANDLE(VMFUNC) {
    WARN_ONCE("VMFUNC instruction being compiled");
    EmitUD(rec, as);
}

FAST_HANDLE(CALL) {
    rec.pushCalltrace();

    if (operands[0].type == ZYDIS_OPERAND_TYPE_POINTER) {
        WARN("Far call detected at %lx", rip);
        const u16 new_cs = operands[0].ptr.segment;
        if (new_cs != 0x23 && new_cs != 0x33) {
            EmitGP(as);
            return;
        }

        const bool bit32 = operands[0].size == 32 + 16;
        const x86_size_e size = bit32 ? X86_SIZE_DWORD : X86_SIZE_WORD;
        const int slot = bit32 ? 4 : 2;
        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        biscuit::GPR ripreg = Allocations::RIP();
        biscuit::GPR old_cs = rec.scratch();
        biscuit::GPR return_address = rec.scratch();
        u64 return_address_offset = (rip - rec.getCurrentRipregValue()) + instruction.length;
        rec.addi(return_address, ripreg, return_address_offset);
        as.LHU(old_cs, offsetof(ThreadState, ctx.cs), Allocations::threadStatePointer());
        as.ADDI(rsp, rsp, -2 * slot);
        rec.writeMemory(return_address, rsp, 0, size);
        rec.writeMemory(old_cs, rsp, slot, size);
        rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);

        as.LI(ripreg, operands[0].ptr.offset);
        rec.writebackState();
        as.LI(a1, new_cs);
        as.LI(a2, ZYDIS_REGISTER_CS);
        as.MV(a0, Allocations::threadStatePointer());
        rec.callPointer(offsetof(ThreadState, felix86_set_segment));
        rec.restoreState();
        rec.backToDispatcher(MODE32, false, true);
        return;
    }

    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        if (operands[0].size == 64 + 16 || operands[0].size == 32 + 16) {
            WARN("Far call detected at %lx", rip);
            bool bit32 = operands[0].size == 32 + 16;
            biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
            biscuit::GPR ripreg = Allocations::RIP();
            biscuit::GPR old_cs = rec.scratch();
            biscuit::GPR new_cs = rec.scratch();
            biscuit::GPR scratch = rec.scratch();
            u64 return_address_offset = (rip - rec.getCurrentRipregValue()) + instruction.length;
            rec.addi(scratch, ripreg, return_address_offset);
            biscuit::GPR address = rec.lea(&operands[0]);
            rec.readMemory(ripreg, address, 0, bit32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
            rec.readMemory(new_cs, address, bit32 ? 4 : 8, X86_SIZE_WORD);
            biscuit::GPR tmp = rec.scratch();
            biscuit::Label cs_ok;
            as.XORI(tmp, new_cs, 0x23);
            as.BEQZ(tmp, &cs_ok);
            as.XORI(tmp, new_cs, 0x33);
            as.BEQZ(tmp, &cs_ok);
            as.SD(x0, 0, x0);
            as.SLTIU(x0, x0, FELIX86_HINT_GP);
            as.C_UNDEF();
            as.C_UNDEF();
            as.Bind(&cs_ok);
            rec.popScratch();
            as.LHU(old_cs, offsetof(ThreadState, ctx.cs), Allocations::threadStatePointer());
            as.ADDI(rsp, rsp, bit32 ? -8 : -16);
            rec.writeMemory(scratch, rsp, 0, bit32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
            rec.writeMemory(old_cs, rsp, bit32 ? 4 : 8, bit32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
            rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
            rec.popScratch();

            rec.writebackState();
            as.MV(a1, new_cs);
            as.LI(a2, ZYDIS_REGISTER_CS);
            as.MV(a0, Allocations::threadStatePointer());
            rec.callPointer(offsetof(ThreadState, felix86_set_segment));
            rec.restoreState();
            rec.backToDispatcher(MODE32, false, true);
            return;
        }
    }

    biscuit::GPR ripreg = Allocations::RIP();
    const u64 return_rip = rip + instruction.length;
    biscuit::Label return_target;

    switch (operands[0].type) {
    case ZYDIS_OPERAND_TYPE_REGISTER:
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::GPR src = rec.getGPR(&operands[0]);
        biscuit::GPR scratch = rec.scratch();
        u64 return_address_offset = (rip - rec.getCurrentRipregValue()) + instruction.length;
        rec.addi(scratch, ripreg, return_address_offset);
        as.MV(ripreg, src);
        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        as.ADDI(rsp, rsp, -rec.stackPointerSize());
        rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);

        rec.writeMemory(scratch, rsp, 0, rec.stackWidth());
        if (rec.canPredictReturns()) {
            rec.storeReturnTarget(scratch, return_rip, &return_target, MODE32);
            rec.alignLinkSite();
        }
        rec.backToDispatcher(MODE32, rec.canPredictReturns());
        break;
    }
    case ZYDIS_OPERAND_TYPE_IMMEDIATE: {
        u64 displacement = rec.sextImmediate(rec.getImmediate(&operands[0]), operands[0].imm.size);
        u64 return_address_offset = (rip - rec.getCurrentRipregValue()) + instruction.length;

        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        as.ADDI(rsp, rsp, -rec.stackPointerSize());
        rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);

        rec.addi(ripreg, ripreg, return_address_offset);
        rec.writeMemory(ripreg, rsp, 0, rec.stackWidth());
        if (rec.canPredictReturns()) {
            rec.storeReturnTarget(ripreg, return_rip, &return_target, MODE32);
        }
        rec.addi(ripreg, ripreg, displacement);
        u64 address = rip + instruction.length + displacement;
        if (MODE32) {
            rec.zext(ripreg, ripreg, X86_SIZE_DWORD);
            address = (u32)address;
        }
        if (rec.canPredictReturns()) {
            rec.alignLinkSite();
            as.AUIPC(t5, 0); // <- must be before link point, see invalidate_caller_thunk
        } else {
            // No need for AUIPC if not an RSB CALL, as the JAL will link t5
        }
        rec.jumpAndLink(address, MODE32, rec.canPredictReturns());
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    if (rec.canPredictReturns()) {
        if (MODE32) {
            ASSERT(return_rip <= UINT32_MAX);
        }
        as.Bind(&return_target);
        // Don't make the return target jump go to address cache, the CALL points the address cache entry here so it would jump to itself
        rec.jumpAndLink(return_rip, MODE32, false, true);
    }
}

FAST_HANDLE(RET) {
    rec.popCalltrace();

    if (instruction.opcode == 0xCB || instruction.opcode == 0xCA) {
        WARN("Far return detected at %lx", rip);
        const x86_size_e size = rec.zydisToSize(instruction.operand_width);
        const u64 bytes = instruction.operand_width / 8;
        biscuit::GPR ripreg = Allocations::RIP();
        biscuit::GPR new_cs = rec.scratch();
        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        rec.readMemory(ripreg, rsp, 0, size);
        rec.readMemory(new_cs, rsp, bytes, X86_SIZE_WORD);
        biscuit::GPR tmp = rec.scratch();
        biscuit::Label cs_ok;
        as.XORI(tmp, new_cs, 0x23);
        as.BEQZ(tmp, &cs_ok);
        as.XORI(tmp, new_cs, 0x33);
        as.BEQZ(tmp, &cs_ok);
        as.SD(x0, 0, x0);
        as.SLTIU(x0, x0, FELIX86_HINT_GP);
        as.C_UNDEF();
        as.C_UNDEF();
        as.Bind(&cs_ok);
        rec.popScratch();
        u64 imm = 2 * bytes;
        if (operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            imm += rec.getImmediate(&operands[0]);
        }
        rec.addi(rsp, rsp, imm);
        rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
        rec.writebackState();
        as.MV(a1, new_cs);
        as.LI(a2, ZYDIS_REGISTER_CS);
        as.MV(a0, Allocations::threadStatePointer());
        rec.callPointer(offsetof(ThreadState, felix86_set_segment));
        rec.restoreState();
        rec.backToDispatcher(MODE32, false, true);
        return;
    }

    // Hack to not use register x1 as scratch register later in address cache lookup.
    biscuit::GPR ra_tmp = rec.scratch();
    ASSERT(ra_tmp == x1);

    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
    biscuit::GPR ripreg = Allocations::RIP();
    // Don't need to zero extend here as it's loaded as a DWORD
    rec.readMemory(ripreg, rsp, 0, rec.stackWidth());

    u64 imm = rec.stackPointerSize();
    if (operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        imm += rec.getImmediate(&operands[0]);
    }

    rec.addi(rsp, rsp, imm);

    rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);

    bool inline_lookup = rec.canPredictReturns();
    if (inline_lookup) {
        // If the guest address exists inside of the guest address cache lookup table then we may assume a block is compiled for that address.
        rec.addressCacheLookup(ripreg, [](Assembler& as, biscuit::GPR ret) { as.JALR(x0, 0, ret); }, MODE32, true);
    }

    rec.backToDispatcher(MODE32, false, inline_lookup);
}

FAST_HANDLE(IRET) {
    biscuit::GPR new_cs = rec.scratch();
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);
    rec.readMemory(new_cs, rsp, 2, X86_SIZE_WORD);
    biscuit::GPR tmp = rec.scratch();
    biscuit::Label cs_ok;
    as.XORI(tmp, new_cs, 0x23);
    as.BEQZ(tmp, &cs_ok);
    as.XORI(tmp, new_cs, 0x33);
    as.BEQZ(tmp, &cs_ok);
    EmitGP(as);
    as.Bind(&cs_ok);
    rec.popScratch();
    rec.popScratch();

    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    as.LI(a1, 2);
    rec.callPointer(offsetof(ThreadState, felix86_iret));
    rec.restoreState();
    rec.backToDispatcher(MODE32, false, true);
}

FAST_HANDLE(IRETD) {
    biscuit::GPR new_cs = rec.scratch();
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);
    rec.readMemory(new_cs, rsp, 4, X86_SIZE_WORD);
    biscuit::GPR tmp = rec.scratch();
    biscuit::Label cs_ok;
    as.XORI(tmp, new_cs, 0x23);
    as.BEQZ(tmp, &cs_ok);
    as.XORI(tmp, new_cs, 0x33);
    as.BEQZ(tmp, &cs_ok);
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    as.C_UNDEF();
    as.C_UNDEF();
    as.Bind(&cs_ok);
    rec.popScratch();
    rec.popScratch();

    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    as.LI(a1, 4);
    rec.callPointer(offsetof(ThreadState, felix86_iret));
    rec.restoreState();
    rec.backToDispatcher(MODE32, false, true);
}

FAST_HANDLE(IRETQ) {
    biscuit::GPR new_cs = rec.scratch();
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);
    rec.readMemory(new_cs, rsp, 8, X86_SIZE_WORD);
    biscuit::GPR tmp = rec.scratch();
    biscuit::Label cs_ok;
    as.XORI(tmp, new_cs, 0x23);
    as.BEQZ(tmp, &cs_ok);
    as.XORI(tmp, new_cs, 0x33);
    as.BEQZ(tmp, &cs_ok);
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_GP);
    as.C_UNDEF();
    as.C_UNDEF();
    as.Bind(&cs_ok);
    rec.popScratch();
    rec.popScratch();

    ASSERT(!MODE32);
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    as.LI(a1, 8);
    rec.callPointer(offsetof(ThreadState, felix86_iret));
    rec.restoreState();
    rec.backToDispatcher(MODE32, false, true);
}

static bool pushpop_should_chain(Recompiler& rec) {
    auto next = rec.getNextInstruction();
    return next && (next->first->mnemonic == ZYDIS_MNEMONIC_PUSH || next->first->mnemonic == ZYDIS_MNEMONIC_POP);
}

static bool pushpop_fast_path(Recompiler& rec, ZydisDecodedOperand* operands) {
    return operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size >= 32 && !is_segment(operands[0]) &&
           rec.zydisToRef(operands[0].reg.value) != X86_REF_RSP;
}

FAST_HANDLE(PUSH) {
    if (g_config.no_tso_stack) {
        if (pushpop_fast_path(rec, operands)) {
            bool pushpop_chain = pushpop_should_chain(rec);
            int size = size_to_bytes(instruction.operand_width);
            if (!IsValidSigned12BitImm(rec.getCurrentPushpopOffset() - size)) {
                rec.flushPushpop();
            }
            int imm = rec.getCurrentPushpopOffset() - size;
            biscuit::GPR src = rec.getGPR(&operands[0], X86_SIZE_QWORD);
            biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
            rec.writeMemory(src, rsp, imm, rec.zydisToSize(instruction.operand_width));
            rec.setCurrentPushpopOffset(imm);
            if (!pushpop_chain) {
                rec.flushPushpop();
            }
            return;
        }
        rec.flushPushpop();
    }

    biscuit::GPR src;
    if (is_segment(operands[0])) {
        biscuit::GPR seg = rec.scratch();
        int offset = 0;
        switch (operands[0].reg.value) {
        case ZYDIS_REGISTER_CS: {
            offset = offsetof(ThreadState, ctx.cs);
            break;
        }
        case ZYDIS_REGISTER_DS: {
            offset = offsetof(ThreadState, ctx.ds);
            break;
        }
        case ZYDIS_REGISTER_SS: {
            offset = offsetof(ThreadState, ctx.ss);
            break;
        }
        case ZYDIS_REGISTER_ES: {
            offset = offsetof(ThreadState, ctx.es);
            break;
        }
        case ZYDIS_REGISTER_FS: {
            offset = offsetof(ThreadState, ctx.fs);
            break;
        }
        case ZYDIS_REGISTER_GS: {
            offset = offsetof(ThreadState, ctx.gs);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
        as.LHU(seg, offset, Allocations::threadStatePointer());
        src = seg;
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        src = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    } else {
        src = rec.getGPR(&operands[0]);
    }

    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
    int imm = -size_to_bytes(instruction.operand_width);
    rec.writeMemory(src, rsp, imm, rec.zydisToSize(instruction.operand_width));

    as.ADDI(rsp, rsp, imm);
    rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
}

FAST_HANDLE(POP) {
    if (g_config.no_tso_stack) {
        if (pushpop_fast_path(rec, operands)) {
            bool pushpop_chain = pushpop_should_chain(rec);
            int size = size_to_bytes(instruction.operand_width);
            if (!IsValidSigned12BitImm(rec.getCurrentPushpopOffset() + size)) {
                rec.flushPushpop();
            }
            int imm = rec.getCurrentPushpopOffset();
            biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
            biscuit::GPR reg = rec.getGPR(&operands[0], X86_SIZE_QWORD);
            rec.readMemory(reg, rsp, imm, rec.zydisToSize(instruction.operand_width));
            rec.setGPR(&operands[0], reg, instruction.operand_width);
            rec.setCurrentPushpopOffset(imm + size);
            if (!pushpop_chain) {
                rec.flushPushpop();
            }
            return;
        }
        rec.flushPushpop();
    }

    if (is_segment(operands[0])) {
        ASSERT(operands[0].reg.value != ZYDIS_REGISTER_CS);
        if (!MODE32) {
            IMPORTANT("Popping segment not in 32-bit mode?");
        }
        biscuit::GPR selector = rec.scratch();
        biscuit::GPR loaded = rec.scratch();
        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        int imm = size_to_bytes(instruction.operand_width);
        rec.readMemory(selector, rsp, 0, X86_SIZE_WORD);
        rec.writebackState();
        as.MV(a0, Allocations::threadStatePointer());
        as.MV(a1, selector);
        as.LI(a2, operands[0].reg.value);
        rec.callPointer(offsetof(ThreadState, felix86_load_segment));
        as.MV(loaded, a0);
        rec.restoreState();

        biscuit::Label done;
        as.BNEZ(loaded, &done);
        EmitGP(as);
        as.Bind(&done);
        as.ADDI(rsp, rsp, imm);
        rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
    } else {
        biscuit::GPR result = rec.scratch();
        biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
        int imm = size_to_bytes(instruction.operand_width);
        if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && rec.zydisToRef(operands[0].reg.value) == X86_REF_RSP) {
            // pop rsp special case
            rec.readMemory(result, rsp, 0, rec.zydisToSize(instruction.operand_width));
            rec.setGPR(&operands[0], result);
        } else {
            if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size >= 32) {
                // load without zero extending or moving
                biscuit::GPR reg = rec.getGPR(&operands[0], X86_SIZE_QWORD);
                rec.readMemory(reg, rsp, 0, rec.zydisToSize(instruction.operand_width));
                rec.setGPR(&operands[0], reg, instruction.operand_width);
                as.ADDI(rsp, rsp, imm);
                rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
            } else {
                rec.readMemory(result, rsp, 0, rec.zydisToSize(instruction.operand_width));
                as.ADDI(rsp, rsp, imm);
                rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
                rec.setGPR(&operands[0], result, instruction.operand_width);
            }
        }
    }
}

FAST_HANDLE(AAA) {
    biscuit::Label true_label, end;
    biscuit::GPR temp_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR af = rec.flag(X86_REF_AF);
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR cond = rec.scratch();
    as.ANDI(temp_al, temp_al, 0xF);
    as.LI(temp, 9);
    as.SGT(cond, temp_al, temp);
    as.OR(cond, cond, af);
    as.BNEZ(cond, &true_label);
    rec.popScratch();
    rec.popScratch();

    rec.clearFlag(X86_REF_CF);
    rec.clearFlag(X86_REF_AF);
    as.J(&end);

    as.Bind(&true_label);
    rec.setFlag(X86_REF_CF);
    rec.setFlag(X86_REF_AF);
    biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);
    as.ADDI(ax, ax, 0x106);
    rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, ax);

    as.Bind(&end);
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    as.ANDI(rax, rax, 0xFFFF'FF0F);
    rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax);
}

FAST_HANDLE(AAD) {
    ASSERT(MODE32);
    biscuit::GPR temp_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR temp_ah = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH);
    biscuit::GPR imm = rec.getGPR(&operands[0]);
    as.MUL(temp_ah, temp_ah, imm);
    as.ADD(temp_al, temp_al, temp_ah);
    as.ANDI(temp_al, temp_al, 0xFF);

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(temp_al);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(temp_al, X86_SIZE_BYTE);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(temp_al, X86_SIZE_BYTE);
    }

    rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, temp_al);
}

FAST_HANDLE(DAA) {
    ASSERT(MODE32);
    biscuit::GPR old_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR af = rec.flag(X86_REF_AF);
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();
    as.ANDI(temp1, old_al, 0xF);
    as.SLTIU(temp1, temp1, 10);
    as.XORI(temp1, temp1, 1);
    as.OR(af, temp1, af);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());

    as.SLTIU(temp2, old_al, 0x9a);
    as.XORI(temp2, temp2, 1);
    as.OR(cf, cf, temp2);

    biscuit::Label skip1, skip2;
    as.BEQZ(af, &skip1);
    as.ADDI(old_al, old_al, 6);
    as.Bind(&skip1);

    as.BEQZ(cf, &skip2);
    as.ADDI(old_al, old_al, 0x60);
    as.Bind(&skip2);

    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);

    if (needs_pf) {
        rec.updateParity(old_al);
    }

    if (needs_zf) {
        rec.updateZero(old_al, X86_SIZE_BYTE);
    }

    if (needs_sf) {
        rec.updateSign(old_al, X86_SIZE_BYTE);
    }

    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, old_al);
}

FAST_HANDLE(DAS) {
    ASSERT(MODE32);
    biscuit::Label skip, end, skip2;
    biscuit::GPR old_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR new_al = rec.scratch();
    biscuit::GPR temp_cf = rec.scratch();
    biscuit::GPR af = rec.flag(X86_REF_AF);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR cond = rec.scratch();
    as.MV(temp_cf, cf);
    as.MV(new_al, old_al);
    as.LI(cf, 0);
    as.ANDI(cond, old_al, 0xF);
    as.SLTIU(cond, cond, 10);
    as.XORI(cond, cond, 1);
    as.OR(cond, cond, af);
    as.BEQZ(cond, &skip);
    as.ADDI(new_al, new_al, -6);
    as.SLTIU(cf, old_al, 6);
    as.OR(cf, cf, temp_cf);
    rec.setFlag(X86_REF_AF);
    as.J(&end);
    as.Bind(&skip);
    rec.clearFlag(X86_REF_AF);
    as.Bind(&end);

    as.SLTIU(cond, old_al, 0x99 + 1);
    as.XORI(cond, cond, 1);
    as.OR(cond, cond, temp_cf);
    as.BEQZ(cond, &skip2);
    as.ADDI(new_al, new_al, -0x60);
    as.LI(cf, 1);
    as.Bind(&skip2);

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(new_al);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(new_al, X86_SIZE_BYTE);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(new_al, X86_SIZE_BYTE);
    }

    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, new_al);
}

FAST_HANDLE(AAM) {
    // TODO: optimize the div by constant to mul by recip+shift
    ASSERT(MODE32);
    biscuit::GPR al = rec.scratch();
    biscuit::GPR ah = rec.scratch();
    biscuit::GPR temp_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR imm = rec.getGPR(&operands[0]);
    as.DIVUW(ah, temp_al, imm);
    as.REMUW(al, temp_al, imm);

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(al);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(al, X86_SIZE_BYTE);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(al, X86_SIZE_BYTE);
    }

    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, al);
    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH, ah);
}

FAST_HANDLE(AAS) {
    ASSERT(MODE32);
    biscuit::Label true_label, end;
    biscuit::GPR temp_al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    biscuit::GPR af = rec.flag(X86_REF_AF);
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR cond = rec.scratch();
    as.ANDI(temp_al, temp_al, 0xF);
    as.LI(temp, 9);
    as.SGT(cond, temp_al, temp);
    as.OR(cond, cond, af);
    as.BNEZ(cond, &true_label);
    rec.popScratch();
    rec.popScratch();

    rec.clearFlag(X86_REF_CF);
    rec.clearFlag(X86_REF_AF);
    as.J(&end);

    as.Bind(&true_label);
    rec.setFlag(X86_REF_CF);
    rec.setFlag(X86_REF_AF);
    biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);
    as.ADDI(ax, ax, -6);
    rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, ax);
    biscuit::GPR ah = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH);
    as.ADDI(ah, ah, -1);
    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH, ah);

    as.Bind(&end);
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    as.ANDI(rax, rax, 0xFFFF'FF0F);
    rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax);
}

FAST_HANDLE(NOP) {}

FAST_HANDLE(FNOP) {}

FAST_HANDLE(ENDBR32) {}

FAST_HANDLE(ENDBR64) {}

FAST_HANDLE(RDSSPD) {}

FAST_HANDLE(RDSSPQ) {}

FAST_HANDLE(RSTORSSP) {}

FAST_HANDLE(SAVEPREVSSP) {}

FAST_HANDLE(PREFETCHT0) {}

FAST_HANDLE(PREFETCHT1) {}

FAST_HANDLE(PREFETCHT2) {}

FAST_HANDLE(PREFETCHNTA) {}

FAST_HANDLE(PREFETCHW) {}

FAST_HANDLE(PREFETCHWT1) {}

FAST_HANDLE(PREFETCH) {
    WARN_ONCE("PREFETCH instruction compiled as a NOP");
}

FAST_HANDLE(PREFETCHIT0) {
    WARN_ONCE("PREFETCHIT0 instruction compiled as a NOP");
}

FAST_HANDLE(PREFETCHIT1) {
    WARN_ONCE("PREFETCHIT1 instruction compiled as a NOP");
}

FAST_HANDLE(CLDEMOTE) {
    WARN_ONCE("CLDEMOTE instruction compiled as a NOP");
}

FAST_HANDLE(BNDCL) {
    WARN_ONCE("BNDCL instruction compiled as a NOP");
}

FAST_HANDLE(BNDCN) {
    WARN_ONCE("BNDCN instruction compiled as a NOP");
}

FAST_HANDLE(BNDCU) {
    WARN_ONCE("BNDCU instruction compiled as a NOP");
}

FAST_HANDLE(BNDLDX) {
    WARN_ONCE("BNDLDX instruction compiled as a NOP");
}

FAST_HANDLE(BNDMK) {
    WARN_ONCE("BNDMK instruction compiled as a NOP");
}

FAST_HANDLE(BNDMOV) {
    WARN_ONCE("BNDMOV instruction compiled as a NOP");
}

FAST_HANDLE(BNDSTX) {
    WARN_ONCE("BNDSTX instruction compiled as a NOP");
}

FAST_HANDLE(FNCLEX) {
    biscuit::GPR sw = rec.scratch();
    as.LHU(sw, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
    as.ANDI(sw, sw, ~0xFF);
    as.BCLRI(sw, sw, 15);
    as.SH(sw, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
}

static void updateShlOverflow(Recompiler& rec, Assembler& as, biscuit::GPR result, x86_size_e size, bool needs_sf) {
    biscuit::GPR of = rec.flag(X86_REF_OF);
    biscuit::GPR sign = needs_sf ? rec.flag(X86_REF_SF) : of;
    if (!needs_sf) {
        as.BEXTI(sign, result, rec.getBitSize(size) - 1);
    }
    as.XOR(of, sign, rec.flag(X86_REF_CF));
}

FAST_HANDLE(SHL_imm) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR result = rec.scratch();
    bool raw32 = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && size == X86_SIZE_DWORD;
    u8 old_width = rec.knownZextWidth(operands[0]);
    biscuit::GPR dst = raw32 ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
    u8 shift = rec.getImmediate(&operands[1]);
    shift &= instruction.operand_width == 64 ? 0x3F : 0x1F;

    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF) && shift == 1;
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF) || needs_of;
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf;
    if (raw32 || (operands[0].size == 64 && (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER || !needs_any_flag))) {
        result = dst; // shift the allocated register directly
    }

    if (shift != 0) {
        if (needs_cf) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            u8 shift_right = rec.getBitSize(size) - shift;
            shift_right &= 0x3F;
            as.BEXTI(cf, dst, shift_right);
        }

        as.SLLI(result, dst, shift);

        if (needs_pf) {
            rec.updateParity(result);
        }

        if (needs_zf) {
            rec.updateZero(result, size);
        }

        if (needs_sf) {
            rec.updateSign(result, size);
        }

        if (needs_of) {
            updateShlOverflow(rec, as, result, size, needs_sf);
        }

        rec.setGPR(&operands[0], result);
    } else if (operands[0].size == 32 && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        rec.setGPR(&operands[0], dst, old_width);
    } else {
        return; // don't do nothing
    }
}

FAST_HANDLE(SHR_imm) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR result = rec.scratch();
    u8 shift = rec.getImmediate(&operands[1]);
    shift &= instruction.operand_width == 64 ? 0x3F : 0x1F;
    bool z16_op = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && (size == X86_SIZE_BYTE || size == X86_SIZE_WORD) &&
                  rec.isKnownZext(rec.zydisToRef(operands[0].reg.value), size);
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF) && shift == 1;
    bool use_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && (size == X86_SIZE_DWORD || size == X86_SIZE_QWORD) && shift != 0;
    biscuit::GPR dst = z16_op || use_reg ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
    if (z16_op || use_reg) {
        result = dst;
    }

    if (shift != 0) {
        if (needs_cf) {
            as.BEXTI(rec.flag(X86_REF_CF), dst, shift - 1);
        }
        if (needs_of) {
            as.BEXTI(rec.flag(X86_REF_OF), dst, rec.getBitSize(size) - 1);
        }

        if (use_reg && size == X86_SIZE_DWORD) {
            as.SRLIW(result, dst, shift);
        } else {
            as.SRLI(result, dst, shift);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
            rec.updateParity(result);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
            rec.updateZero(result, X86_SIZE_QWORD);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
            rec.clearFlag(X86_REF_SF);
        }

        rec.setGPR(&operands[0], result, rec.getBitSize(size));
    } else if (operands[0].size == 32 && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        rec.setGPR(&operands[0], dst, 32);
    } else {
        return; // don't do nothing
    }
}

FAST_HANDLE(SAR_imm) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR result = rec.scratch();
    u8 shift = rec.getImmediate(&operands[1]);
    shift &= instruction.operand_width == 64 ? 0x3F : 0x1F;
    bool use_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && (size == X86_SIZE_QWORD || (size == X86_SIZE_DWORD && shift != 0));
    biscuit::GPR dst = use_reg ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);

    if (use_reg) {
        result = dst;
    }

    if (shift != 0) {
        if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
            as.BEXTI(rec.flag(X86_REF_CF), dst, std::min<int>(shift - 1, rec.getBitSize(size) - 1));
        }

        switch (size) {
        case X86_SIZE_BYTE:
        case X86_SIZE_BYTE_HIGH: {
            as.SLLI(result, dst, 56);
            if (shift + 56 < 64) {
                as.SRAI(result, result, 56 + shift);
            } else {
                as.SRAI(result, result, 63);
            }
            break;
        }
        case X86_SIZE_WORD: {
            as.SLLI(result, dst, 48);
            if (shift + 48 < 64) {
                as.SRAI(result, result, 48 + shift);
            } else {
                as.SRAI(result, result, 63);
            }
            break;
        }
        case X86_SIZE_DWORD: {
            as.SRAIW(result, dst, shift);
            break;
        }
        case X86_SIZE_QWORD: {
            as.SRAI(result, dst, shift);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }

        if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
            rec.updateParity(result);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
            rec.updateZero(result, X86_SIZE_QWORD);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
            rec.updateSign(result, size);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
            biscuit::GPR of = rec.flag(X86_REF_OF);
            as.MV(of, x0);
        }

        rec.setGPR(&operands[0], result);
    } else if (operands[0].size == 32 && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        rec.setGPR(&operands[0], dst, 32);
    } else {
        return; // don't do nothing
    }
}

FAST_HANDLE(SHL) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        return fast_SHL_imm(rec, as, state);
    }

    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF) || needs_of;
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf;

    if (!needs_any_flag) {
        return SHIFT_noflags(rec, rip, as, instruction, operands, &Assembler::SLL, &Assembler::SLLW);
    }

    biscuit::GPR result = rec.scratch();
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR count = rec.scratch();

    if (instruction.operand_width == 64) {
        as.ANDI(count, src, 0x3F);
    } else {
        as.ANDI(count, src, 0x1F);
    }

    Label zero_source;

    as.SLL(result, dst, count);

    as.BEQZ(count, &zero_source);

    if (needs_pf) {
        rec.updateParity(result);
    }

    if (needs_zf) {
        rec.updateZero(result, size);
    }

    if (needs_sf) {
        rec.updateSign(result, size);
    }

    if (needs_cf) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        if (size == X86_SIZE_QWORD) {
            as.NEG(cf, count);
        } else {
            as.LI(cf, rec.getBitSize(size));
            as.SUB(cf, cf, count);
        }
        as.BEXT(cf, dst, cf);
    }

    if (needs_of) {
        updateShlOverflow(rec, as, result, size, needs_sf);
    }

    as.Bind(&zero_source);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(SHR) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        return fast_SHR_imm(rec, as, state);
    }

    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_cf || needs_of || needs_pf || needs_sf || needs_zf;

    if (!needs_any_flag) {
        return SHIFT_noflags(rec, rip, as, instruction, operands, &Assembler::SRL, &Assembler::SRLW);
    }

    biscuit::GPR result = rec.scratch();
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR count = rec.scratch();

    if (instruction.operand_width == 64) {
        as.ANDI(count, src, 0x3F);
    } else {
        as.ANDI(count, src, 0x1F);
    }

    Label zero_source;

    as.SRL(result, dst, count);

    as.BEQZ(count, &zero_source);

    if (needs_pf) {
        rec.updateParity(result);
    }

    if (needs_zf) {
        rec.updateZero(result, X86_SIZE_QWORD);
    }

    if (needs_sf) {
        rec.clearFlag(X86_REF_SF);
    }

    if (needs_cf) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.ADDI(cf, count, -1);
        as.BEXT(cf, dst, cf);
    }

    if (needs_of) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.BEXTI(of, dst, rec.getBitSize(size) - 1);
    }

    as.Bind(&zero_source);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(SAR) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        return fast_SAR_imm(rec, as, state);
    }

    bool needs_any_flag = rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF) || rec.shouldEmitFlag(rip, X86_REF_PF) ||
                          rec.shouldEmitFlag(rip, X86_REF_ZF) || rec.shouldEmitFlag(rip, X86_REF_SF);
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size >= 32 && !needs_any_flag) {
        return SHIFT_noflags(rec, rip, as, instruction, operands, &Assembler::SRA, &Assembler::SRAW);
    }

    biscuit::GPR result = rec.scratch();
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR count = rec.scratch();

    if (instruction.operand_width == 64) {
        as.ANDI(count, src, 0x3F);
    } else {
        as.ANDI(count, src, 0x1F);
    }

    Label zero_source;

    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH: {
        ASSERT(ScratchAllocator::isScratch(dst));
        as.SLLI(dst, dst, 56);
        as.SRAI(dst, dst, 56);
        as.SRA(result, dst, count);
        break;
    }
    case X86_SIZE_WORD: {
        ASSERT(ScratchAllocator::isScratch(dst));
        as.SLLI(dst, dst, 48);
        as.SRAI(dst, dst, 48);
        as.SRA(result, dst, count);
        break;
    }
    case X86_SIZE_DWORD: {
        as.SRAW(result, dst, count);
        break;
    }
    case X86_SIZE_QWORD: {
        as.SRA(result, dst, count);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    as.BEQZ(count, &zero_source);

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, X86_SIZE_QWORD);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.ADDI(cf, count, -1);
        as.BEXT(cf, dst, cf);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.MV(of, x0);
    }

    as.Bind(&zero_source);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(MOVQ) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        ASSERT(operands[0].size == 64);
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (Extensions::Zicclsm) {
            rec.setVectorState(SEW::E64, 1);
        }
        rec.setVec(&operands[0], src);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY || rec.isGPR(operands[1].reg.value)) {
        biscuit::GPR src = rec.getGPR(&operands[1]);
        biscuit::Vec dst = rec.getVec(&operands[0]);

        rec.setVectorState(SEW::E64, 2);
        as.VMV(dst, 0);
        as.VMV_SX(dst, src);

        rec.setVec(&operands[0], dst);
    } else {
        ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER);

        if (rec.isGPR(operands[0].reg.value)) {
            biscuit::GPR dst = rec.getGPR(&operands[0]);
            biscuit::Vec src = rec.getVec(&operands[1]);

            rec.setVectorState(SEW::E64, 2);
            as.VMV_XS(dst, src);

            rec.setGPR(&operands[0], dst);
        } else {
            biscuit::Vec dst = rec.getVec(&operands[0]);
            biscuit::Vec src = rec.getVec(&operands[1]);

            rec.setVectorState(SEW::E64, 2);
            as.VMV(v0, 0b10);
            as.VMERGE(dst, src, 0);

            rec.setVec(&operands[0], dst);
            rec.v0Modified();
        }
    }
}

FAST_HANDLE(MOVD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        ASSERT(operands[0].size == 32);
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (Extensions::Zicclsm) {
            rec.setVectorState(SEW::E32, 1);
        }
        rec.setVec(&operands[0], src);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY || rec.isGPR(operands[1].reg.value)) {
        biscuit::GPR src = rec.getGPR(&operands[1]);
        biscuit::Vec dst = rec.getVec(&operands[0]);

        rec.setVectorState(SEW::E32, 4);
        as.VMV(dst, 0);
        as.VMV_SX(dst, src);

        rec.setVec(&operands[0], dst);
    } else {
        ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER);

        if (rec.isGPR(operands[0].reg.value)) {
            biscuit::GPR dst = rec.getGPR(&operands[0]);
            biscuit::Vec src = rec.getVec(&operands[1]);

            rec.setVectorState(SEW::E32, 4);
            as.VMV_XS(dst, src);

            rec.setGPR(&operands[0], dst);
        } else {
            biscuit::Vec dst = rec.getVec(&operands[0]);
            biscuit::Vec src = rec.getVec(&operands[1]);

            rec.setVectorState(SEW::E32, 4);
            as.VMV(v0, 0b1110);
            as.VMERGE(dst, src, 0);

            rec.setVec(&operands[0], dst);
            rec.v0Modified();
        }
    }
}

FAST_HANDLE(JMP) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_POINTER) {
        WARN("Far jump detected at %lx", rip);
        const u16 cs = operands[0].ptr.segment;
        if (cs != 0x23 && cs != 0x33) {
            EmitGP(as);
            return;
        }

        as.LI(Allocations::RIP(), operands[0].ptr.offset);
        rec.writebackState();
        as.LI(a1, cs);
        as.LI(a2, ZYDIS_REGISTER_CS);
        as.MV(a0, Allocations::threadStatePointer());
        rec.callPointer(offsetof(ThreadState, felix86_set_segment));
        rec.restoreState();
        rec.backToDispatcher(MODE32, false, true);
        return;
    }

    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        if (operands[0].size == 64 + 16 || operands[0].size == 32 + 16) {
            WARN("Far jump detected at %lx", rip);
            bool bit32 = operands[0].size == 32 + 16;
            biscuit::GPR ripreg = Allocations::RIP();
            biscuit::GPR address = rec.lea(&operands[0]);
            biscuit::GPR cs = rec.scratch();
            rec.readMemory(ripreg, address, 0, bit32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
            rec.readMemory(cs, address, bit32 ? 4 : 8, X86_SIZE_WORD);
            biscuit::GPR tmp = rec.scratch();
            biscuit::Label cs_ok;
            as.XORI(tmp, cs, 0x23);
            as.BEQZ(tmp, &cs_ok);
            as.XORI(tmp, cs, 0x33);
            as.BEQZ(tmp, &cs_ok);
            as.SD(x0, 0, x0);
            as.SLTIU(x0, x0, FELIX86_HINT_GP);
            as.C_UNDEF();
            as.C_UNDEF();
            as.Bind(&cs_ok);
            rec.popScratch();
            rec.writebackState();
            as.MV(a1, cs);
            as.LI(a2, ZYDIS_REGISTER_CS);
            as.MV(a0, Allocations::threadStatePointer());
            rec.callPointer(offsetof(ThreadState, felix86_set_segment));
            rec.restoreState();
            rec.backToDispatcher(MODE32, false, true);
            return;
        }
    }

    switch (operands[0].type) {
    case ZYDIS_OPERAND_TYPE_REGISTER:
    case ZYDIS_OPERAND_TYPE_MEMORY: {
        biscuit::GPR src = rec.getGPR(&operands[0]);
        biscuit::GPR ripreg = Allocations::RIP();
        as.MV(ripreg, src);
        rec.backToDispatcher(MODE32);
        break;
    }
    case ZYDIS_OPERAND_TYPE_IMMEDIATE: {
        u64 displacement = rec.sextImmediate(rec.getImmediate(&operands[0]), operands[0].imm.size);
        u64 address = rip + instruction.length + displacement;
        if (rec.jumpToJoin(address)) {
            break;
        }
        if (rec.isLaterInstruction(address)) {
            rec.emitSideExit(BranchCond::Always, x0, x0, address);
            break;
        }

        u64 offset = (rip - rec.getCurrentRipregValue()) + instruction.length + displacement;
        biscuit::GPR ripreg = Allocations::RIP();
        rec.addi(ripreg, ripreg, offset);
        if (MODE32) {
            rec.zext(ripreg, ripreg, X86_SIZE_DWORD);
            address = (u32)address;
        }
        rec.jumpAndLink(address, MODE32);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

FAST_HANDLE(LEA) {
    // The LEA instruction doesn't take into account segment override, but our lea function does
    // So hack the segment away
    ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY);
    operands[1].mem.segment = ZYDIS_REGISTER_NONE;
    operands[1].attributes &= ~ZYDIS_ATTRIB_HAS_SEGMENT;
    bool base_is_ip = operands[1].mem.base == ZYDIS_REGISTER_RIP || operands[1].mem.base == ZYDIS_REGISTER_EIP;
    bool dst_is_base =
        operands[1].mem.base != ZYDIS_REGISTER_NONE && !base_is_ip && rec.zydisToRef(operands[0].reg.value) == rec.zydisToRef(operands[1].mem.base);
    bool dst_is_index =
        operands[1].mem.index != ZYDIS_REGISTER_NONE && rec.zydisToRef(operands[0].reg.value) == rec.zydisToRef(operands[1].mem.index);
    bool can_use_dst_directly = operands[0].size != 16 && (!(dst_is_base || dst_is_index) || IsValidSigned12BitImm(operands[1].mem.disp.value));
    biscuit::GPR forced_dst = !can_use_dst_directly ? x0 : rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR address = rec.lea(&operands[1], true, forced_dst);
    rec.setGPR(&operands[0], address);
}

FAST_HANDLE(RDFSBASE) {
    biscuit::GPR fs = rec.scratch();
    as.LD(fs, offsetof(ThreadState, ctx.fsbase), Allocations::threadStatePointer());
    rec.setGPR(&operands[0], fs);
}

FAST_HANDLE(RDGSBASE) {
    biscuit::GPR gs = rec.scratch();
    as.LD(gs, offsetof(ThreadState, ctx.gsbase), Allocations::threadStatePointer());
    rec.setGPR(&operands[0], gs);
}

FAST_HANDLE(DIV) {
    x86_size_e size = rec.getSize(&operands[0]);
    // we don't need to move src to scratch because the rdx and rax in all these cases are in scratches
    biscuit::GPR src = rec.getGPR(&operands[0]);

    if (!g_config.unsafe_math) {
        biscuit::Label after;
        as.BNEZ(src, &after);
        as.SD(x0, 0, x0);
        // This hint will tell the handle_synchronous signal handler to raise a SIGFPE FPE_INTDIV
        // as this happens on x86 but division by zero on RISC-V doesn't raise a signal
        as.SLTIU(x0, x0, FELIX86_HINT_DIVZERO);
        // Unreachable
        as.C_UNDEF();
        as.C_UNDEF();
        as.Bind(&after);
    }

    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH: {
        biscuit::GPR mod = rec.scratch();
        biscuit::GPR quotient = rec.scratch();
        biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            as.SRLI(mod, ax, 8);
            as.BLTU(mod, src, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.DIVUW(quotient, ax, src);
        as.MULW(mod, quotient, src);
        as.SUBW(mod, ax, mod);

        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, quotient); // TODO: word write
        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH, mod);
        break;
    }
    case X86_SIZE_WORD: {
        biscuit::GPR product = rec.scratch();
        biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);
        biscuit::GPR dx = rec.getGPR(X86_REF_RDX, X86_SIZE_WORD);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            as.BLTU(dx, src, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.SLLIW(dx, dx, 16);
        as.OR(dx, dx, ax);

        as.DIVUW(ax, dx, src);
        as.MULW(product, ax, src);
        as.SUBW(dx, dx, product);

        rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, ax);
        rec.setGPR(X86_REF_RDX, X86_SIZE_WORD, dx);
        break;
    }
    case X86_SIZE_DWORD: {
        biscuit::GPR product = rec.scratch();
        biscuit::GPR quotient = rec.scratch();
        biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_DWORD);
        biscuit::GPR edx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            as.ZEXTW(product, edx);
            as.BLTU(product, src, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.SLLI(edx, edx, 32);
        as.OR(edx, edx, eax);

        // This order is okay as RDX is modified last
        as.DIVU(quotient, edx, src);
        as.MUL(product, quotient, src);
        as.SUB(edx, edx, product);

        rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, quotient, g_config.unsafe_math ? 64 : 32);
        rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, edx, g_config.unsafe_math ? 64 : 32);
        break;
    }
    case X86_SIZE_QWORD: {
        // Most of the time the program doesn't actually want a 128-bit divide
        // and instead wants a 64-bit divide. If RDX is zero  we can use our RISC-V
        // divide instruction rather than calling a function to emulate 128-bit div
        biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        biscuit::Label do_128bit, end;

        // We call flushX87 when the branch is taken but if it's not taken then
        // the local register state will differ from the runtime state so
        // let's flush them unconditionally here
        rec.flushX87();

        as.BNEZ(rdx, &do_128bit);

        biscuit::GPR mod = rec.scratch();
        biscuit::GPR div = rec.scratch();

        as.DIVU(div, rax, src);
        as.MUL(mod, div, src);
        as.SUB(mod, rax, mod);

        rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, div);
        rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, mod);

        rec.popScratch();
        rec.popScratch();

        as.J(&end);

        as.Bind(&do_128bit);
        biscuit::Label no_overflow;
        as.BLTU(rdx, src, &no_overflow);
        EmitDivideError(as);
        as.Bind(&no_overflow);
        rec.writebackState();
        as.MV(a1, src);
        as.MV(a0, Allocations::threadStatePointer());
        rec.callPointer(offsetof(ThreadState, felix86_divu128));
        rec.restoreState();

        as.Bind(&end);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

FAST_HANDLE(IDIV) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[0]);

    if (!g_config.unsafe_math) {
        biscuit::Label after;
        as.BNEZ(src, &after);
        as.SD(x0, 0, x0);
        // This hint will tell the handle_synchronous signal handler to raise a SIGFPE FPE_INTDIV
        // as this happens on x86 but division by zero on RISC-V doesn't raise a signal
        as.SLTIU(x0, x0, FELIX86_HINT_DIVZERO);
        // Unreachable
        as.C_UNDEF();
        as.C_UNDEF();
        as.Bind(&after);
    }

    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH: {
        biscuit::GPR mod = rec.scratch();
        biscuit::GPR divisor = rec.scratch();
        biscuit::GPR ax_sext = rec.scratch();
        biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);

        rec.sexth(ax_sext, ax);
        rec.sextb(divisor, src);

        as.DIVW(ax, ax_sext, divisor);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            rec.sextb(mod, ax);
            as.BEQ(mod, ax, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.MULW(mod, ax, divisor);
        as.SUBW(mod, ax_sext, mod);

        rec.popScratch();

        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, ax);
        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH, mod);
        break;
    }
    case X86_SIZE_WORD: {
        biscuit::GPR src_sext = rec.scratch();
        biscuit::GPR product = rec.scratch();
        biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);
        biscuit::GPR dx = rec.getGPR(X86_REF_RDX, X86_SIZE_WORD);
        as.SLLIW(dx, dx, 16);
        as.OR(dx, dx, ax);

        rec.sexth(src_sext, src);

        as.DIVW(ax, dx, src_sext);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            rec.sexth(product, ax);
            as.BEQ(product, ax, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.MULW(product, ax, src_sext);
        as.SUBW(dx, dx, product);

        rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, ax);
        rec.setGPR(X86_REF_RDX, X86_SIZE_WORD, dx);
        break;
    }
    case X86_SIZE_DWORD: {
        biscuit::GPR src_sext = rec.scratch();
        biscuit::GPR product = rec.scratch();
        biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_DWORD);
        biscuit::GPR edx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        biscuit::GPR dividend = g_config.unsafe_math ? edx : rec.scratch();
        biscuit::GPR quotient = g_config.unsafe_math ? eax : rec.scratch();
        as.ADDIW(src_sext, src, 0);
        as.SLLI(dividend, edx, 32);
        as.OR(dividend, dividend, eax);

        as.DIV(quotient, dividend, src_sext);

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            as.ADDIW(product, quotient, 0);
            as.BEQ(product, quotient, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.MUL(product, quotient, src_sext);
        as.SUB(dividend, dividend, product);

        rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, quotient);
        rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, dividend);
        break;
    }
    case X86_SIZE_QWORD: {
        // Most of the time the program doesn't actually want a 128-bit divide
        // and instead wants a 64-bit divide. If RDX is sign-extended from RAX then
        // we can use our RISC-V divide instruction rather than calling a function to emulate 128-bit div
        biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        biscuit::Label do_128bit, end;

        // We call flushX87 when the branch is taken but if it's not taken then
        // the local register state will differ from the runtime state so
        // let's flush them unconditionally here
        rec.flushX87();

        biscuit::GPR rax_sext = rec.scratch();
        as.SRAI(rax_sext, rax, 63);
        as.BNE(rax_sext, rdx, &do_128bit);
        rec.popScratch();

        biscuit::GPR mod = rec.scratch();
        biscuit::GPR div = rec.scratch();

        if (!g_config.unsafe_math) {
            biscuit::Label no_overflow;
            as.ADDI(mod, src, 1);
            as.BNEZ(mod, &no_overflow);
            as.LI(mod, 1);
            as.SLLI(mod, mod, 63);
            as.BNE(rax, mod, &no_overflow);
            EmitDivideError(as);
            as.Bind(&no_overflow);
        }

        as.DIV(div, rax, src);
        as.MUL(mod, div, src);
        as.SUB(mod, rax, mod);

        rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, div);
        rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, mod);

        rec.popScratch();
        rec.popScratch();

        as.J(&end);

        as.Bind(&do_128bit);
        rec.writebackState();
        as.MV(a1, src);
        as.MV(a0, Allocations::threadStatePointer());
        rec.callPointer(offsetof(ThreadState, felix86_div128));
        biscuit::Label no_overflow;
        biscuit::GPR overflow = rec.scratch();
        as.MV(overflow, a0);
        rec.restoreState();
        as.BEQZ(overflow, &no_overflow);
        EmitDivideError(as);
        as.Bind(&no_overflow);
        rec.popScratch();

        as.Bind(&end);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

FAST_HANDLE(TEST) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_pf || needs_sf || needs_zf || needs_cf || needs_of;
    if (!needs_any_flag) {
        // Weirdly enough some x86 programs run test al, al and use no flags and overwrite them right after
        // Unsure if this is some sort of special nop or something, but in any case we don't warn about this
        return;
    }

    x86_size_e size = rec.getSize(&operands[0]);
    bool dst_raw = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size == 32;
    biscuit::GPR dst = dst_raw ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
    biscuit::GPR result = dst;
    if (!sameRegister(operands)) {
        result = rec.scratch();
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            rec.andi(result, dst, operands[1].imm.value.u);
        } else {
            bool src_raw = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].size == 32;
            biscuit::GPR src = src_raw ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
            as.AND(result, dst, src);
        }
    }

    if (needs_cf) {
        rec.clearFlag(X86_REF_CF);
    }

    if (needs_pf) {
        rec.updateParity(result);
    }

    if (needs_zf) {
        rec.updateZero(result, size);
    }

    if (needs_sf) {
        rec.updateSign(result, size);
    }

    if (needs_of) {
        rec.clearFlag(X86_REF_OF);
    }
}

static void EmitLockIncDecSmall(Recompiler& rec, Assembler& as, biscuit::GPR address, biscuit::GPR dst, biscuit::GPR res, biscuit::GPR mask,
                                biscuit::GPR shift, biscuit::GPR masked_address, x86_size_e size, bool inc) {
    biscuit::Label loop, crossing, end;
    as.ANDI(shift, address, 0b111);
    as.ANDI(masked_address, address, ~0b111);
    if (size == X86_SIZE_WORD) {
        as.LI(mask, 0b111);
        as.BEQ(shift, mask, &crossing);
    }
    as.SLLI(shift, shift, 3);
    as.LI(mask, size == X86_SIZE_BYTE ? 0xFF : 0xFFFF);
    as.SLL(mask, mask, shift);
    as.Bind(&loop);
    as.LR_D(Ordering::AQRL, dst, masked_address);
    as.NEG(res, mask);
    as.AND(res, res, mask);
    if (inc) {
        as.ADD(res, dst, res);
    } else {
        as.SUB(res, dst, res);
    }
    as.XOR(res, res, dst);
    as.AND(res, res, mask);
    as.XOR(res, res, dst);
    as.SC_D(Ordering::AQRL, res, res, masked_address);
    as.BNEZ(res, &loop);
    as.SRL(dst, dst, shift);
    if (size == X86_SIZE_WORD) {
        as.J(&end);
        as.Bind(&crossing);
        as.LR_D(Ordering::AQRL, shift, masked_address);
        as.LHU(dst, 0, address);
        as.ADDI(res, dst, inc ? 1 : -1);
        as.SC_D(Ordering::AQRL, shift, shift, masked_address);
        as.BNEZ(shift, &crossing);
        as.SH(res, 0, address);
        as.ADDI(masked_address, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
        as.LI(shift, 1);
        as.AMOADD_D(Ordering::AQRL, x0, shift, masked_address);
        as.Bind(&end);
    }
    rec.zext(dst, dst, size);
}

FAST_HANDLE(INC) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    x86_size_e size = rec.getSize(&operands[0]);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_of || needs_pf || needs_sf || needs_zf || needs_af;
    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        if (size == X86_SIZE_BYTE) {
            // We can do 4 instructions rather than 5 that OP_noflags_destreg_srcimm does
            biscuit::GPR temp1 = rec.scratch();
            biscuit::GPR temp2 = rec.scratch();
            biscuit::GPR temp3 = rec.scratch();
            biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
            as.ADDI(temp1, dst, 1);
            as.ANDI(temp2, temp1, 0xFF);
            as.ANDI(temp3, dst, ~0xFF);
            as.OR(dst, temp3, temp2);
        } else {
            OP_noflags_destreg_srcimm(rec, rip, as, instruction, operands, &Assembler::ADDI, &Assembler::ADDIW, &Assembler::ADD, 1);
        }
        return;
    }

    biscuit::GPR dst;
    biscuit::GPR res = rec.scratch();

    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    bool writeback = true;
    if (needs_atomic) {
        dst = rec.scratch();
        biscuit::GPR address = rec.lea(&operands[0]);
        biscuit::GPR mask = rec.scratch();
        biscuit::GPR shift = rec.scratch();
        biscuit::GPR masked_address = rec.scratch();
        as.LI(mask, 1);
        if (operands[0].size == 32) {
            biscuit::Label unaligned, crosses_dword, loop, loop_crossing, end;
            as.ANDI(shift, address, 0b11);
            as.BNEZ(shift, &unaligned);
            as.AMOADD_W(Ordering::AQRL, dst, mask, address);
            as.J(&end);
            as.Bind(&unaligned);
            as.ANDI(shift, address, 0b111);
            as.ANDI(masked_address, address, ~0b111);
            as.LI(mask, 4);
            as.BGT(shift, mask, &crosses_dword);
            as.SLLI(shift, shift, 3);
            as.LI(mask, 0xFFFFFFFF);
            as.SLL(mask, mask, shift);
            as.Bind(&loop);
            as.LR_D(Ordering::AQRL, dst, masked_address);
            as.NEG(res, mask);
            as.AND(res, res, mask);
            as.ADD(res, dst, res);
            as.XOR(res, res, dst);
            as.AND(res, res, mask);
            as.XOR(res, res, dst);
            as.SC_D(Ordering::AQRL, res, res, masked_address);
            as.BNEZ(res, &loop);
            as.SRL(dst, dst, shift);
            as.J(&end);
            as.Bind(&crosses_dword);
            as.Bind(&loop_crossing);
            as.LR_D(Ordering::AQRL, shift, masked_address);
            as.LWU(dst, 0, address);
            as.ADDIW(res, dst, 1);
            as.SC_D(Ordering::AQRL, shift, shift, masked_address);
            as.BNEZ(shift, &loop_crossing);
            as.SW(res, 0, address);
            as.ADDI(masked_address, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
            as.LI(shift, 1);
            as.AMOADD_D(Ordering::AQRL, x0, shift, masked_address);
            as.Bind(&end);
            rec.zext(dst, dst, X86_SIZE_DWORD);
            rec.setLockHandled();
        } else if (operands[0].size == 64) {
            as.AMOADD_D(Ordering::AQRL, dst, mask, address);
            rec.setLockHandled();
        } else if (operands[0].size == 8 || operands[0].size == 16) {
            EmitLockIncDecSmall(rec, as, address, dst, res, mask, shift, masked_address, size, true);
            rec.setLockHandled();
        } else {
            UNREACHABLE();
        }
        as.ADDI(res, dst, 1); // Do the operation in the register as well to calculate the flags
        writeback = false;
        rec.popScratch();
        rec.popScratch();
        rec.popScratch();
    } else {
        dst = rec.getGPR(&operands[0]);
        as.ADDI(res, dst, 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.updateAuxiliaryAdd(dst, res);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR one = rec.scratch();
        as.LI(one, 1);
        rec.updateOverflowAdd(dst, one, res, size);
        rec.popScratch();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(res);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(res, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(res, size);
    }

    if (writeback) {
        rec.setGPR(&operands[0], res);
    }
}

FAST_HANDLE(DEC) {
    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptJccFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    if (!g_config.single_step && !g_config.paranoid) {
        if (AttemptSetccCmovFusing(rec, rip, as, instruction, operands)) {
            return;
        }
    }

    x86_size_e size = rec.getSize(&operands[0]);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_any_flag = needs_of || needs_pf || needs_sf || needs_zf || needs_af;
    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        if (size == X86_SIZE_BYTE) {
            // We can do 4 instructions rather than 5 that OP_noflags_destreg_srcimm does
            biscuit::GPR temp1 = rec.scratch();
            biscuit::GPR temp2 = rec.scratch();
            biscuit::GPR temp3 = rec.scratch();
            biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
            as.ADDI(temp1, dst, -1);
            as.ANDI(temp2, temp1, 0xFF);
            as.ANDI(temp3, dst, ~0xFF);
            as.OR(dst, temp3, temp2);
        } else {
            OP_noflags_destreg_srcimm(rec, rip, as, instruction, operands, &Assembler::ADDI, &Assembler::ADDIW, &Assembler::ADD, -1);
        }
        return;
    }

    biscuit::GPR dst;
    biscuit::GPR res = rec.scratch();

    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    bool writeback = true;
    if (needs_atomic) {
        dst = rec.scratch();
        biscuit::GPR address = rec.lea(&operands[0]);
        biscuit::GPR mask = rec.scratch();
        biscuit::GPR shift = rec.scratch();
        biscuit::GPR masked_address = rec.scratch();
        as.LI(mask, -1);
        if (operands[0].size == 32) {
            biscuit::Label unaligned, crosses_dword, loop, loop_crossing, end;
            as.ANDI(shift, address, 0b11);
            as.BNEZ(shift, &unaligned);
            as.AMOADD_W(Ordering::AQRL, dst, mask, address);
            as.J(&end);
            as.Bind(&unaligned);
            as.ANDI(shift, address, 0b111);
            as.ANDI(masked_address, address, ~0b111);
            as.LI(mask, 4);
            as.BGT(shift, mask, &crosses_dword);
            as.SLLI(shift, shift, 3);
            as.LI(mask, 0xFFFFFFFF);
            as.SLL(mask, mask, shift);
            as.Bind(&loop);
            as.LR_D(Ordering::AQRL, dst, masked_address);
            as.NEG(res, mask);
            as.AND(res, res, mask);
            as.SUB(res, dst, res);
            as.XOR(res, res, dst);
            as.AND(res, res, mask);
            as.XOR(res, res, dst);
            as.SC_D(Ordering::AQRL, res, res, masked_address);
            as.BNEZ(res, &loop);
            as.SRL(dst, dst, shift);
            as.J(&end);
            as.Bind(&crosses_dword);
            as.Bind(&loop_crossing);
            as.LR_D(Ordering::AQRL, shift, masked_address);
            as.LWU(dst, 0, address);
            as.ADDIW(res, dst, -1);
            as.SC_D(Ordering::AQRL, shift, shift, masked_address);
            as.BNEZ(shift, &loop_crossing);
            as.SW(res, 0, address);
            as.ADDI(masked_address, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
            as.LI(shift, 1);
            as.AMOADD_D(Ordering::AQRL, x0, shift, masked_address);
            as.Bind(&end);
            rec.zext(dst, dst, X86_SIZE_DWORD);
            rec.setLockHandled();
        } else if (operands[0].size == 64) {
            as.AMOADD_D(Ordering::AQRL, dst, mask, address);
            rec.setLockHandled();
        } else if (operands[0].size == 8 || operands[0].size == 16) {
            EmitLockIncDecSmall(rec, as, address, dst, res, mask, shift, masked_address, size, false);
            rec.setLockHandled();
        } else {
            UNREACHABLE();
        }
        as.ADDI(res, dst, -1); // Do the operation in the register as well to calculate the flags
        writeback = false;
        rec.popScratch();
        rec.popScratch();
        rec.popScratch();
    } else {
        dst = rec.getGPR(&operands[0]);
        as.ADDI(res, dst, -1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        biscuit::GPR one = rec.scratch();
        as.LI(one, 1);
        rec.updateAuxiliarySub(dst, one);
        rec.popScratch();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR one = rec.scratch();
        as.LI(one, 1);
        rec.updateOverflowSub(dst, one, res, size);
        rec.popScratch();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(res);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(res, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(res, size);
    }

    if (writeback) {
        rec.setGPR(&operands[0], res);
    }
}

FAST_HANDLE(LAHF) {
    biscuit::GPR result = rec.scratch();
    biscuit::GPR scratch = rec.scratch();

    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR pf = rec.flag(X86_REF_PF);
    as.SLLI(scratch, pf, 2);
    as.OR(result, cf, scratch);

    biscuit::GPR af = rec.flag(X86_REF_AF);
    as.SLLI(scratch, af, 4);
    as.OR(result, result, scratch);

    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    as.SLLI(scratch, zf, 6);
    as.OR(result, result, scratch);

    biscuit::GPR sf = rec.flag(X86_REF_SF);
    as.SLLI(scratch, sf, 7);
    as.OR(result, result, scratch);
    as.ORI(result, result, 0b10); // bit 1 is always set

    rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH, result, 8);
}

FAST_HANDLE(SAHF) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR af = rec.scratch();
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR sf = rec.flag(X86_REF_SF);
    biscuit::GPR ah = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE_HIGH);

    as.ANDI(cf, ah, 1);

    biscuit::GPR pf = rec.scratch();
    as.SRLI(pf, ah, 2);
    as.ANDI(pf, pf, 1);
    as.SB(pf, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());

    as.SRLI(af, ah, 4);
    as.ANDI(af, af, 1);
    as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());

    as.SRLI(zf, ah, 6);
    as.ANDI(zf, zf, 1);

    as.SRLI(sf, ah, 7);
    as.ANDI(sf, sf, 1);
}

FAST_HANDLE(XCHG_lock) {
    biscuit::GPR address = rec.lea(&operands[0]);
    x86_size_e size = rec.getSize(&operands[0]);

    if (g_config.paranoid && size == X86_SIZE_WORD) {
        biscuit::Label ok;
        biscuit::GPR temp = rec.scratch();
        biscuit::GPR temp2 = rec.scratch();

        as.ANDI(temp, address, 0b11);
        as.LI(temp2, 0b11);
        as.BNE(temp, temp2, &ok);
        as.C_UNDEF();
        as.Bind(&ok);

        rec.popScratch();
        rec.popScratch();
    }

    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR scratch = rec.scratch();
    biscuit::GPR dst = rec.scratch();

    switch (size) {
    case X86_SIZE_BYTE: {
        if (Extensions::Zabha) {
            WARN("Zabha is untested");
            as.AMOSWAP_B(Ordering::AQRL, dst, src, address);
            rec.zext(dst, dst, X86_SIZE_BYTE);
        } else {
            Label loop;
            biscuit::GPR address_masked = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR mask_shifted = rec.scratch();
            as.ANDI(address_masked, address, -4ll);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFF);
            as.SLLW(mask_shifted, mask, address);
            as.SLLW(src, src, address);

            as.Bind(&loop);
            as.LR_W(Ordering::AQRL, dst, address_masked);
            as.MV(scratch, src);
            as.XOR(scratch, scratch, dst);
            as.AND(scratch, scratch, mask_shifted);
            as.XOR(scratch, scratch, dst);
            as.SC_W(Ordering::AQRL, scratch, scratch, address_masked);
            as.BNEZ(scratch, &loop);
            as.SRLW(dst, dst, address);
            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
        }
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_WORD: {
        if (Extensions::Zabha) {
            WARN("Zabha is untested");
            as.AMOSWAP_H(Ordering::AQRL, dst, src, address);
            rec.zext(dst, dst, X86_SIZE_WORD);
        } else {
            Label loop, end, normal;
            biscuit::GPR address_masked = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR mask_shifted = rec.scratch();

            as.ANDI(mask, address, 0b11);
            as.ADDI(mask, mask, -0b11);
            as.BNEZ(mask, &normal);

            // (Address & 0b11) == 0b11
            // This won't be properly emulated with lr.w/sc.w
            // We could use lr.d/sc.d, but then it wouldn't work for
            // (Address & 0b111) == 0b111
            // So whatever, let's handle both cases here
            as.FENCETSO();
            as.LHU(scratch, 0, address);
            as.SH(src, 0, address);
            as.FENCETSO();
            as.MV(dst, scratch);
            as.J(&end);

            as.Bind(&normal);
            as.ANDI(address_masked, address, -4ll);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFFFF);
            as.SLLW(mask_shifted, mask, address);
            as.SLLW(src, src, address);

            as.Bind(&loop);
            as.LR_W(Ordering::AQRL, dst, address_masked);
            as.MV(scratch, src);
            as.XOR(scratch, scratch, dst);
            as.AND(scratch, scratch, mask_shifted);
            as.XOR(scratch, scratch, dst);
            as.SC_W(Ordering::AQRL, scratch, scratch, address_masked);
            as.BNEZ(scratch, &loop);
            as.SRLW(dst, dst, address);

            as.Bind(&end);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
        }
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_DWORD: {
        biscuit::Label unaligned, end;
        biscuit::GPR masked = rec.scratch();
        as.ANDI(masked, address, 0b11);
        as.BNEZ(masked, &unaligned);

        as.MV(scratch, src);
        as.AMOSWAP_W(Ordering::AQRL, dst, scratch, address);
        as.J(&end);

        as.Bind(&unaligned);
        as.FENCETSO();
        as.LWU(dst, 0, address);
        as.SW(src, 0, address);
        as.FENCETSO();

        as.ADDI(masked, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
        as.LI(scratch, 1);
        as.AMOADD_D(Ordering::AQRL, x0, scratch, masked);

        as.Bind(&end);
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_QWORD: {
        biscuit::Label unaligned, end;
        biscuit::GPR masked = rec.scratch();

        as.ANDI(masked, address, 0b111);
        as.BNEZ(masked, &unaligned);

        as.MV(scratch, src);
        as.AMOSWAP_D(Ordering::AQRL, dst, scratch, address);
        as.J(&end);

        as.Bind(&unaligned);

        as.FENCETSO();
        as.LD(dst, 0, address);
        as.SD(src, 0, address);
        as.FENCETSO();

        as.ADDI(masked, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
        as.LI(scratch, 1);
        as.AMOADD_D(Ordering::AQRL, x0, scratch, masked);

        as.Bind(&end);
        rec.setLockHandled();
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    rec.setGPR(&operands[1], dst);
}

FAST_HANDLE(XCHG) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        return fast_XCHG_lock(rec, as, state);
    }

    biscuit::GPR temp = rec.scratch();
    if (operands[0].size == 32) {
        u8 dst_width = rec.knownZextWidth(operands[0]);
        u8 src_width = rec.knownZextWidth(operands[1]);
        biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
        biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
        as.MV(temp, src);
        rec.setGPR(&operands[1], dst, dst_width);
        rec.setGPR(&operands[0], temp, src_width);
        return;
    }

    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);

    as.MV(temp, src);

    rec.setGPR(&operands[1], dst);
    rec.setGPR(&operands[0], temp);
}

FAST_HANDLE(CLD) {
    as.SB(x0, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());
}

FAST_HANDLE(STD) {
    biscuit::GPR df = rec.scratch();
    as.LI(df, 1);
    as.SB(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());
}

FAST_HANDLE(CLC) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    as.MV(cf, x0);
}

FAST_HANDLE(STC) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    as.LI(cf, 1);
}

FAST_HANDLE(CBW) {
    biscuit::GPR al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
    rec.sextb(al, al); // al is a scratch already
    rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, al);
}

FAST_HANDLE(CWDE) {
    biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    rec.sexth(ax, ax);
    rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, ax);
}

FAST_HANDLE(CDQE) {
    biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    as.ADDIW(eax, eax, 0);
    rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, eax);
}

FAST_HANDLE(CWD) {
    biscuit::GPR sext = rec.scratch();
    biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    rec.sexth(sext, ax);
    as.SRLI(sext, sext, 16);
    rec.setGPR(X86_REF_RDX, X86_SIZE_WORD, sext);
}

FAST_HANDLE(CDQ) {
    biscuit::GPR sext = Allocations::RDX();
    biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    as.SRAIW(sext, eax, 31);
    rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, sext);
}

FAST_HANDLE(CQO) {
    biscuit::GPR sext = Allocations::RDX();
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    as.SRAI(sext, rax, 63);
    rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, sext);
}

static void JCC(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, biscuit::GPR cond) {
    JCC(rec, rip, as, instruction, operands, BranchCond::NE, cond, x0);
}

static void JCC_flags(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands) {
    auto [reg, needs_invert] = rec.getCondNoInvert(instruction.opcode & 0xF);
    JCC(rec, rip, as, instruction, operands, needs_invert ? BranchCond::EQ : BranchCond::NE, reg, x0);
}

FAST_HANDLE(JO) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNO) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JB) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNB) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JZ) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNZ) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JBE) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNBE) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JP) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNP) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JS) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNS) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JL) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNL) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JLE) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JNLE) {
    JCC_flags(rec, rip, as, instruction, operands);
}

FAST_HANDLE(JRCXZ) {
    biscuit::GPR is_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
    as.SEQZ(is_zero, rcx);
    JCC(rec, rip, as, instruction, operands, is_zero);
}

FAST_HANDLE(JECXZ) {
    biscuit::GPR is_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, X86_SIZE_DWORD);
    as.SEQZ(is_zero, rcx);
    JCC(rec, rip, as, instruction, operands, is_zero);
}

FAST_HANDLE(JCXZ) {
    biscuit::GPR is_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, X86_SIZE_WORD);
    as.SEQZ(is_zero, rcx);
    JCC(rec, rip, as, instruction, operands, is_zero);
}

FAST_HANDLE(LOOP) {
    x86_size_e address_size = rec.zydisToSize(instruction.address_width);
    biscuit::GPR is_not_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, address_size);
    as.ADDI(rcx, rcx, -1);
    as.SNEZ(is_not_zero, rcx);
    rec.setGPR(X86_REF_RCX, address_size, rcx);
    JCC(rec, rip, as, instruction, operands, is_not_zero);
}

FAST_HANDLE(LOOPE) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    x86_size_e address_size = rec.zydisToSize(instruction.address_width);
    biscuit::GPR is_not_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, address_size);
    as.ADDI(rcx, rcx, -1);
    as.SNEZ(is_not_zero, rcx);
    as.AND(is_not_zero, is_not_zero, zf);
    rec.setGPR(X86_REF_RCX, address_size, rcx);
    JCC(rec, rip, as, instruction, operands, is_not_zero);
}

FAST_HANDLE(LOOPNE) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR not_zf = rec.scratch();
    x86_size_e address_size = rec.zydisToSize(instruction.address_width);
    biscuit::GPR is_not_zero = rec.scratch();
    biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, address_size);
    as.ADDI(rcx, rcx, -1);
    as.SNEZ(is_not_zero, rcx);
    as.XORI(not_zf, zf, 1);
    as.AND(is_not_zero, is_not_zero, not_zf);
    rec.setGPR(X86_REF_RCX, address_size, rcx);
    JCC(rec, rip, as, instruction, operands, is_not_zero);
}

FAST_HANDLE(CMOVO) {
    auto [reg, needs_invert] = rec.getCondNoInvert(instruction.opcode & 0xF);
    CMOV(rec, rip, as, instruction, operands, reg, needs_invert);
}

FAST_HANDLE(CMOVNO) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVB) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNB) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVZ) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNZ) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVBE) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNBE) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVP) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNP) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVS) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNS) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVL) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNL) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVLE) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(CMOVNLE) {
    fast_CMOVO(rec, as, state);
}

FAST_HANDLE(MOVSXD) {
    if (operands[0].size == 16) {
        biscuit::GPR src;
        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            src = rec.scratch();
            i64 imm;
            biscuit::GPR address = rec.leaOffset(&operands[1], imm);
            rec.readMemory(src, address, imm, X86_SIZE_WORD);
        } else if (rec.zydisToRef(operands[1].reg.value) == rec.zydisToRef(operands[0].reg.value)) {
            return;
        } else {
            src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
        }
        rec.setGPR(&operands[0], src);
        return;
    }

    biscuit::GPR dst = Allocations::allocatedGPR(rec.zydisToRef(operands[0].reg.value));
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        i64 imm;
        biscuit::GPR address = rec.leaOffset(&operands[1], imm);
        switch (operands[1].size) {
        case 32: {
            as.LW(dst, imm, address);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        if (rec.needsTsoFence()) {
            as.FENCE(FenceOrder::R, FenceOrder::RW);
        }
        rec.setGPR(&operands[0], dst);
    } else {
        ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER);
        x86_size_e size = rec.getSize(&operands[1]);
        biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
        if (size == X86_SIZE_DWORD) {
            as.ADDIW(dst, src, 0);
            rec.setGPR(&operands[0], dst);
        } else {
            UNREACHABLE(); // possible but why?
        }
    }
}

FAST_HANDLE(IMUL) {
    x86_size_e size = rec.getSize(&operands[0]);
    u8 opcount = instruction.operand_count_visible;
    if (opcount == 1) {
        biscuit::GPR src = rec.getGPRSigned(&operands[0]);
        switch (size) {
        case X86_SIZE_BYTE:
        case X86_SIZE_BYTE_HIGH: {
            biscuit::GPR result = rec.scratch();
            biscuit::GPR al = rec.getGPRSigned(X86_REF_RAX, X86_SIZE_BYTE);
            as.MULW(result, src, al);
            rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, result);

            if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);
                rec.sextb(cf, result);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }
            break;
        }
        case X86_SIZE_WORD: {
            biscuit::GPR result = rec.scratch();
            biscuit::GPR ax = rec.getGPRSigned(X86_REF_RAX, X86_SIZE_WORD);
            as.MULW(result, ax, src);
            rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, result);

            if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);

                rec.sexth(cf, result);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }

            as.SRAIW(result, result, 16);
            rec.setGPR(X86_REF_RDX, X86_SIZE_WORD, result);
            break;
        }
        case X86_SIZE_DWORD: {
            biscuit::GPR result = rec.scratch();
            biscuit::GPR eax = rec.getGPRSigned(X86_REF_RAX, X86_SIZE_DWORD);
            as.MUL(result, src, eax);
            rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, result);

            if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);

                as.ADDIW(cf, result, 0);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }

            biscuit::GPR rdx = Allocations::allocatedGPR(X86_REF_RDX);
            as.SRLI(rdx, result, 32);
            rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, rdx, 32);
            break;
        }
        case X86_SIZE_QWORD: {
            biscuit::GPR rdx = Allocations::allocatedGPR(X86_REF_RDX);
            biscuit::GPR result = src == rdx ? rec.scratch() : rdx;
            biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
            as.MULH(result, rax, src);
            as.MUL(rax, rax, src);
            rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax);
            rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, result);

            if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);

                as.SRAI(cf, rax, 63);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
    } else if (opcount == 2 || opcount == 3) {
        bool emit_flags = rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF);
        bool dont_sext32 = !emit_flags;
        biscuit::GPR src1, src2;
        if (opcount == 2) {
            src1 = rec.getGPRSigned(&operands[0], dont_sext32);
            src2 = rec.getGPRSigned(&operands[1], dont_sext32);
        } else {
            src1 = rec.getGPRSigned(&operands[1], dont_sext32);
            src2 = rec.getGPRSigned(&operands[2], dont_sext32);
        }
        switch (size) {
        case X86_SIZE_WORD: {
            biscuit::GPR result = rec.scratch();
            as.MULW(result, src1, src2);
            rec.setGPR(&operands[0], result);

            if (emit_flags) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);
                rec.sexth(cf, result);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }
            break;
        }
        case X86_SIZE_DWORD: {
            bool use_reg = !emit_flags && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
            biscuit::GPR result = use_reg ? Allocations::allocatedGPR(Recompiler::zydisToRef(operands[0].reg.value)) : rec.scratch();
            if (emit_flags) {
                as.MUL(result, src1, src2);
            } else {
                as.MULW(result, src1, src2);
            }
            rec.setGPR(&operands[0], result);

            if (emit_flags) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);
                as.ADDIW(cf, result, 0);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }
            break;
        }
        case X86_SIZE_QWORD: {
            biscuit::GPR result = rec.scratch();
            biscuit::GPR result_low = rec.getGPR(&operands[0]);
            if (emit_flags) {
                as.MULH(result, src1, src2);
            }

            as.MUL(result_low, src1, src2);

            if (emit_flags) {
                biscuit::GPR cf = rec.flag(X86_REF_CF);
                biscuit::GPR of = rec.flag(X86_REF_OF);
                as.SRAI(cf, result_low, 63);
                as.XOR(of, cf, result);
                as.SNEZ(of, of);
                as.MV(cf, of);
            }

            rec.setGPR(&operands[0], result_low);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(MUL) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[0]);
    switch (size) {
    case X86_SIZE_BYTE:
    case X86_SIZE_BYTE_HIGH: {
        biscuit::GPR result = rec.scratch();
        biscuit::GPR al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
        as.MULW(result, al, src);
        rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, result);

        if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            biscuit::GPR of = rec.flag(X86_REF_OF);
            // 8 * 8 bit can only be 16 bit so we don't need to zero extend
            as.SRLI(cf, result, 8);
            as.SNEZ(cf, cf);
            as.MV(of, cf);
        }
        break;
    }
    case X86_SIZE_WORD: {
        biscuit::GPR result = rec.scratch();
        biscuit::GPR ax = rec.getGPR(X86_REF_RAX, X86_SIZE_WORD);
        as.MULW(result, ax, src);
        rec.setGPR(X86_REF_RAX, X86_SIZE_WORD, result);

        as.SRLIW(result, result, 16);

        if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            biscuit::GPR of = rec.flag(X86_REF_OF);
            // Should be already zexted due to srliw
            as.SNEZ(cf, result);
            as.MV(of, cf);
        }

        rec.setGPR(X86_REF_RDX, X86_SIZE_WORD, result);
        break;
    }
    case X86_SIZE_DWORD: {
        biscuit::GPR result = rec.scratch();
        biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_DWORD);
        as.MUL(result, eax, src);
        rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, result);
        biscuit::GPR rdx = Allocations::allocatedGPR(X86_REF_RDX);
        as.SRLI(rdx, result, 32);
        rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, rdx, 32);

        if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            biscuit::GPR of = rec.flag(X86_REF_OF);

            as.SNEZ(cf, rdx);
            as.MV(of, cf);
        }
        break;
    }
    case X86_SIZE_QWORD: {
        biscuit::GPR rdx = Allocations::allocatedGPR(X86_REF_RDX);
        biscuit::GPR result = src == rdx ? rec.scratch() : rdx;
        biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
        as.MULHU(result, rax, src);
        as.MUL(rax, rax, src);
        rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax);
        rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, result);

        if (rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            biscuit::GPR of = rec.flag(X86_REF_OF);

            as.SNEZ(cf, result);
            as.MV(of, cf);
        }
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
}

static void PUNPCKH(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    // Like PUNPCKL but we add a number to iota to pick the high elements
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    int num = 0;
    int size = 0;
    biscuit::GPR shift = rec.scratch();
    switch (sew) {
    case SEW::E8: {
        num = 8;
        size = 8;
        break;
    }
    case SEW::E16: {
        num = 4;
        size = 16;
        break;
    }
    case SEW::E32: {
        as.LI(shift, 32);
        num = 2;
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    if (is_mmx) {
        num /= 2;
    }

    // Pick even scratch registers for the widening add (can't use MF2, ruins 128 VLEN)
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec dst_down = rec.scratchVec();
    biscuit::Vec src_down = rec.scratchVec();

    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(sew, vlen);
    as.VSLIDEDOWN(dst_down, dst, num);
    as.VSLIDEDOWN(src_down, src, num);
    as.VWADDU(temp1, dst_down, x0);
    as.VWADDU(temp2, src_down, x0);

    rec.setVectorState(SEW::E64, 2);
    if (sew == SEW::E32) {
        as.VSLL(temp2, temp2, shift);
    } else {
        as.VSLL(temp2, temp2, size);
    }
    as.VOR(dst, temp1, temp2);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PUNPCKLBW) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E8, 16);
    as.VWADDU(temp1, dst, x0);
    if (Extensions::Zvbb) {
        as.VWSLL(temp3, src, 8);
    } else {
        as.VWADDU(temp2, src, x0);
        as.VSLIDE1UP(temp3, temp2, x0);
    }
    as.VOR(dst, temp1, temp3);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PUNPCKLWD) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, 8);
    as.VWADDU(temp1, dst, x0);
    if (Extensions::Zvbb) {
        as.VWSLL(temp3, src, 16);
    } else {
        as.VWADDU(temp2, src, x0);
        as.VSLIDE1UP(temp3, temp2, x0);
    }
    as.VOR(dst, temp1, temp3);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PUNPCKLDQ) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    as.LI(shift, 32);
    rec.setVectorState(SEW::E32, 4);
    as.VWADDU(temp1, dst, x0);
    as.VWADDU(temp2, src, x0);
    as.VSLIDE1UP(temp3, temp2, x0);
    as.VOR(dst, temp1, temp3);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PUNPCKLQDQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst == src) { // VSLIDEUP dst/src overlap limitations
        src = rec.scratchVec();
        as.VMV(src, dst);
    }

    as.VSLIDEUP(dst, src, 1);

    rec.setVec(operands, dst);
}

FAST_HANDLE(PUNPCKHBW) {
    PUNPCKH(rec, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PUNPCKHWD) {
    PUNPCKH(rec, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PUNPCKHDQ) {
    PUNPCKH(rec, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PUNPCKHQDQ) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(v0, 0b10);
    as.VSLIDE1DOWN(temp, dst, x0);
    as.VMERGE(dst, temp, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(UNPCKLPS) {
    biscuit::Vec wide1 = rec.scratchVecM2();
    biscuit::Vec wide2 = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    if (Extensions::Zicclsm) {
        rec.setVectorState(SEW::E32, 4);
    }
    biscuit::Vec src1 = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);

    as.VWADDU(wide1, src1, x0);
    if (Extensions::Zvbb) {
        biscuit::GPR shift = rec.scratch();
        as.LI(shift, 32);
        as.VWSLL(wide2, src2, shift);
        as.VOR(src1, wide1, wide2);
        rec.setVec(&operands[0], src1);
    } else {
        if (src1 != src2) {
            as.VWADDU(wide2, src2, x0);
            as.VSLIDE1UP(result, wide2, x0);
        } else {
            as.VSLIDE1UP(result, wide1, x0);
        }
        as.VOR(src1, result, wide1);
        rec.setVec(&operands[0], src1);
    }
}

FAST_HANDLE(UNPCKHPS) {
    biscuit::Vec wide1 = rec.scratchVecM2();
    biscuit::Vec wide2 = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    if (Extensions::Zicclsm) {
        rec.setVectorState(SEW::E32, 4);
    }
    biscuit::Vec src1 = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);

    if (Extensions::Zvbb) {
        biscuit::GPR shift = rec.scratch();
        as.LI(shift, 32);
        as.VWSLL(wide1, src2, shift);
        as.VWADDUW(wide1, wide1, src1);
        if (Extensions::VLEN > 128) {
            as.VSLIDEDOWN(src1, wide1, 4);
        } else {
            as.VMV(src1, biscuit::Vec(wide1.Index() + 1));
        }
        rec.setVec(&operands[0], src1);
    } else {
        // TODO: optimize for src1 == src2
        as.VWADDU(wide1, src1, x0);
        as.VWADDU(wide2, src2, x0);
        if (Extensions::VLEN > 128) {
            as.VSLIDEDOWN(wide1, wide1, 4);
            as.VSLIDEDOWN(wide2, wide2, 3);
            as.VOR(src1, wide1, wide2);
        } else {
            biscuit::Vec down1 = biscuit::Vec(wide1.Index() + 1);
            biscuit::Vec down2 = biscuit::Vec(wide2.Index() + 1);
            as.VSLIDE1UP(result, down2, x0);
            as.VOR(src1, result, down1);
        }

        rec.setVec(&operands[0], src1);
    }
}

FAST_HANDLE(UNPCKLPD) {
    if (Extensions::Zicclsm) {
        rec.setVectorState(SEW::E64, 2);
    }
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    if (dst == src) {
        src = rec.scratchVec();
        as.VMV(src, dst);
    }
    as.VSLIDEUP(dst, src, 1);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(UNPCKHPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        biscuit::Vec scratch = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (dst == src) {
            rec.setVectorState(SEW::E64, 1);
            as.VSLIDEDOWN(dst, dst, 1);
        } else {
            rec.setVectorState(SEW::E64, 2);
            as.VMV1R(scratch, dst);
            as.VMV(dst, src);
            rec.setVectorState(SEW::E64, 1);
            as.VSLIDEDOWN(dst, scratch, 1);
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR temp = rec.scratch();
        biscuit::GPR address = rec.lea(&operands[1], false);
        as.LD(temp, 8, address);
        rec.setVectorState(SEW::E64, 2);
        as.VSLIDE1DOWN(dst, dst, temp);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VECTOR_MOV) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].reg.value == operands[1].reg.value) {
            WARN("vmov from and to same reg?");
        }

        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else {
        // Operand 1 is memory, so operand 0 must be register
        ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER);
        // Load directly to register to avoid a vmv1r
        biscuit::Vec dst = rec.allocatedVec(rec.zydisToRef(operands[0].reg.value));
        int size = operands[0].size;
        ASSERT(operands[0].size == operands[1].size);
        ASSERT(operands[0].size > 64);
        biscuit::GPR address = rec.lea(&operands[1], false);
        rec.readMemory(dst, address, size);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(MOVAPD) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVAPS) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVUPD) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVUPS) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVDQA) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVDQU) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(RDTSC) {
    biscuit::GPR tsc = rec.scratch();
    as.RDTIME(tsc);
    if (g_config.rdtsc_scaling) {
        int shift = rdtime_frequency_shift();
        if (shift > 0) {
            biscuit::GPR tmp = rec.scratch();
            ASSERT(shift < 63);
            u64 mask = (1ull << shift) - 1;
            // Make the lower bits appear plausible by duplicating them
            if (IsValidSigned12BitImm(mask)) {
                as.ANDI(tmp, tsc, mask);
            } else {
                as.LI(tmp, mask);
                as.AND(tmp, tsc, tmp);
            }
            as.SLLI(tsc, tsc, shift);
            as.OR(tsc, tsc, tmp);
        }
    }
    rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, tsc);
    as.SRLI(tsc, tsc, 32);
    rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, tsc, 32);
}

FAST_HANDLE(RDTSCP) {
    fast_RDTSC(rec, as, state);
    rec.setGPR(X86_REF_RCX, X86_SIZE_DWORD, x0, 8);
}

FAST_HANDLE(CPUID) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_cpuid));
    rec.restoreState();
    for (x86_ref_e ref : {X86_REF_RAX, X86_REF_RBX, X86_REF_RCX, X86_REF_RDX}) {
        rec.markGPR(ref, X86_SIZE_DWORD, 32);
    }
}

FAST_HANDLE(SYSCALL) {
    // Flush any potential x87 and MMX state so we can insert a safepoint
    rec.flushX87();

    if (MODE32) {
        WARN("Syscall instruction compiled during 32-bit mode");
        EmitUD(rec, as);
        return;
    }

    if (Seccomp::hasFilters() && !g_config.seccomp_always_allow) {
        // Copy the filters over at the start of the syscall
        Seccomp::emitFilters(as);
    }

    u64 offset = rip - rec.getCurrentRipregValue();
    biscuit::GPR ripreg = Allocations::RIP();
    biscuit::GPR rcx = Allocations::RCX();
    // Point the RIP to the syscall instruction, in case we need to service a signal
    if (offset != 0) {
        rec.setCurrentRipregValue(rec.getCurrentRipregValue() + offset);
        rec.addi(ripreg, ripreg, offset);
    }
    rec.insertSafepoint();
    rec.addi(rcx, ripreg, instruction.length);
    rec.setGPR(X86_REF_RCX, X86_SIZE_QWORD, rcx);

    // Normally the syscall instruction also writes the flags to R11 but we don't need them in our syscall handler
    rec.writebackState();
    as.MV(a0, sp);
    as.ADDI(a1, ripreg, instruction.length);
    as.MV(a3, x0);
    rec.callSyscallThunk();
    rec.restoreState();

    biscuit::Label after;
    // TODO: we can get this faster by returning
    biscuit::GPR temp = rec.scratch();
    biscuit::Label changed;
    as.LBU(temp, offsetof(ThreadState, sigreturned), Allocations::threadStatePointer());
    as.BNEZ(temp, &changed);
    as.LI(temp, rip);
    as.BNE(ripreg, temp, &changed);
    as.LHU(temp, offsetof(ThreadState, ctx.cs), Allocations::threadStatePointer());
    as.ADDI(temp, temp, MODE32 ? -0x23 : -0x33);
    as.BEQZ(temp, &after);
    as.Bind(&changed);
    // RIP or CS changed during syscall. This happens on sigreturn. Go back to dispatcher
    rec.backToDispatcher(MODE32, false, true);
    as.Bind(&after);

    // After restoring the state, insert a safepoint
    // When a signal happens during a syscall like sigsuspend or read, the signal handler points to the instruction
    // after the syscall. The syscall itself returns with EINTR, meaning RAX is set to -EINTR, which is done in the function
    // So we need to update the RIP register to point to the correct RIP, in case a signal happens so as to set the correct
    // RIP in the guest ucontext_t
    rec.addi(ripreg, ripreg, instruction.length);
    rec.setCurrentRipregValue(rec.getCurrentRipregValue() + instruction.length);
    rec.insertSafepoint(Safepoint::AfterSyscall);
    rec.exitIfPendingCacheClear();

    if (MODE32) {
        ASSERT(rec.getCurrentRipregValue() <= UINT32_MAX);
    }
}

FAST_HANDLE(SYSENTER) {
    WARN("SYSENTER being compiled?");
    EmitUD(rec, as);
}

FAST_HANDLE(SYSEXIT) {
    WARN("SYSEXIT being compiled?");
    EmitUD(rec, as);
}

FAST_HANDLE(MOVZX) {
    x86_size_e size_dst = rec.getSize(&operands[0]);
    x86_size_e size_src = rec.getSize(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
        if (size_dst == X86_SIZE_WORD) {
            // Need to preserve top bits
            biscuit::GPR result = rec.scratch();
            if (size_src == X86_SIZE_BYTE_HIGH) {
                as.SRLI(result, src, 8);
                as.ANDI(result, result, 0xFF);
            } else if (size_src == X86_SIZE_BYTE) {
                as.ANDI(result, src, 0xFF);
            } else {
                // Weird, but seen in Monster Hunter Rise
                ASSERT(size_src == X86_SIZE_WORD);
                as.ZEXTH(result, src);
            }
            rec.insertLow16(dst, result);
            rec.markGPR(&operands[0], 16);
        } else {
            if (size_src == X86_SIZE_BYTE_HIGH) {
                as.SRLI(dst, src, 8);
                as.ANDI(dst, dst, 0xFF);
            } else {
                rec.zext(dst, src, size_src);
            }
            rec.setGPR(&operands[0], dst, rec.getBitSize(size_src));
        }
    } else {
        i64 imm;
        biscuit::GPR address = rec.leaOffset(&operands[1], imm);
        if (size_dst == X86_SIZE_WORD) {
            biscuit::GPR result = rec.scratch();
            rec.readMemory(result, address, imm, size_src);
            rec.insertLow16(dst, result);
            rec.markGPR(&operands[0], 16);
        } else {
            rec.readMemory(dst, address, imm, size_src);
            rec.setGPR(&operands[0], dst, rec.getBitSize(size_src));
        }
    }
}

FAST_HANDLE(PXOR) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (!rec.isCurrentLength128()) {
        rec.setVectorState(SEW::E64, 2);
    }
    as.VXOR(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MOVNTDQ) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVNTQ) {
    biscuit::Vec mm = rec.getVec(&operands[1]);
    rec.setVec(&operands[0], mm);
}

FAST_HANDLE(MOVNTDQA) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVNTI) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    rec.setGPR(&operands[0], src);
}

FAST_HANDLE(MOVNTPD) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(MOVNTPS) {
    fast_VECTOR_MOV(rec, as, state);
}

FAST_HANDLE(PAND) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (!rec.isCurrentLength128()) {
        rec.setVectorState(SEW::E64, 2);
    }
    as.VAND(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(POR) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (!rec.isCurrentLength128()) {
        rec.setVectorState(SEW::E64, 2);
    }
    as.VOR(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PANDN) {
    biscuit::Vec dst_not = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (!rec.isCurrentLength128()) {
        rec.setVectorState(SEW::E64, 2);
    }
    if (Extensions::Zvbb) {
        as.VANDN(dst, src, dst);
    } else {
        as.VXOR(dst_not, dst, -1);
        as.VAND(dst, dst_not, src);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(ANDPS) {
    fast_PAND(rec, as, state);
}

FAST_HANDLE(ANDPD) {
    fast_PAND(rec, as, state);
}

FAST_HANDLE(ORPS) {
    fast_POR(rec, as, state);
}

FAST_HANDLE(ORPD) {
    fast_POR(rec, as, state);
}

FAST_HANDLE(XORPS) {
    fast_PXOR(rec, as, state);
}

FAST_HANDLE(XORPD) {
    fast_PXOR(rec, as, state);
}

FAST_HANDLE(ANDNPS) {
    fast_PANDN(rec, as, state);
}

FAST_HANDLE(ANDNPD) {
    fast_PANDN(rec, as, state);
}

static void PADD(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VADD(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

static void PADDS(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VSADD(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

static void PADDSU(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VSADDU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

static void PSUBS(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VSSUB(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

static void PSUBSU(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VSSUBU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

static void PSUB(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VSUB(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PADDB) {
    PADD(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PADDW) {
    PADD(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PADDD) {
    PADD(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PADDQ) {
    PADD(rec, rip, as, instruction, operands, SEW::E64, 2);
}

FAST_HANDLE(PADDSB) {
    PADDS(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PADDSW) {
    PADDS(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PSUBSB) {
    PSUBS(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PSUBSW) {
    PSUBS(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PADDUSB) {
    PADDSU(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PADDUSW) {
    PADDSU(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PSUBUSB) {
    PSUBSU(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PSUBUSW) {
    PSUBSU(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PSUBB) {
    PSUB(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PSUBW) {
    PSUB(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PSUBD) {
    PSUB(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PSUBQ) {
    PSUB(rec, rip, as, instruction, operands, SEW::E64, 2);
}

FAST_HANDLE(ADDPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VFADD(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(ADDPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VFADD(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SUBPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VFSUB(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SUBPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VFSUB(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MINPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMFLT(v0, dst, src);
    as.VMERGE(dst, src, dst);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(MINPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VMFLT(v0, dst, src);
    as.VMERGE(dst, src, dst);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(PMINUB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VMINU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMINUW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMINU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMINUD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMINU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXUB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VMAXU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXUW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMAXU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXUD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMAXU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMINSB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VMIN(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMINSW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMIN(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMINSD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMIN(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXSB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VMAX(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXSW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMAX(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMAXSD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMAX(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULHW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMULH(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULHUW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMULHU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULLW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VMUL(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULLD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMUL(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULUDQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec dst_masked = rec.scratchVec();
    biscuit::Vec src_masked = rec.scratchVec();
    biscuit::GPR mask = rec.scratch();

    rec.setVectorState(SEW::E64, 2);
    as.LI(mask, 0xFFFF'FFFFull);
    as.VAND(dst_masked, dst, mask);
    as.VAND(src_masked, src, mask);
    as.VMUL(dst, dst_masked, src_masked);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMULDQ) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec dst_masked = rec.scratchVec();
    biscuit::Vec src_masked = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();

    rec.setVectorState(SEW::E64, 2);
    as.LI(shift, 32);
    as.VSLL(dst_masked, dst, shift);
    as.VSRA(dst_masked, dst_masked, shift);
    as.VSLL(src_masked, src, shift);
    as.VSRA(src_masked, src_masked, shift);
    as.VMUL(result, dst_masked, src_masked);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(PMADDWD) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    as.LI(shift, 32);
    rec.setVectorState(SEW::E16, 16);
    as.VWMUL(product, dst, src);
    rec.setVectorState(SEW::E32, 4);
    as.VNSRL(left, product, 0);
    as.VNSRL(right, product, shift);
    as.VADD(dst, left, right);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MAXPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMFLT(v0, src, dst);
    as.VMERGE(dst, src, dst);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(MAXPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VMFLT(v0, src, dst);
    as.VMERGE(dst, src, dst);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(MULPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VFMUL(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MULPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VFMUL(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SQRTPS) {
    biscuit::Vec dst = rec.allocatedVec(rec.zydisToRef(operands[0].reg.value));
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VFSQRT(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SQRTPD) {
    biscuit::Vec dst = rec.allocatedVec(rec.zydisToRef(operands[0].reg.value));
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VFSQRT(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(DIVPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VFDIV(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(DIVPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VFDIV(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(RCPPS) {
    biscuit::Vec dst = rec.allocatedVec(rec.zydisToRef(operands[0].reg.value));
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec ones = rec.scratchVec();
    rec.setVectorState(SEW::E32, 4);
    biscuit::GPR scratch = rec.scratch();
    as.LI(scratch, 0x3f800000);
    as.VMV(ones, scratch);
    as.VFDIV(dst, ones, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(RSQRTPS) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec ones = rec.scratchVec();
    biscuit::Vec dst = rec.allocatedVec(rec.zydisToRef(operands[0].reg.value));
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    biscuit::GPR scratch = rec.scratch();
    as.LI(scratch, 0x3f800000);
    as.VMV(ones, scratch);
    as.VFSQRT(temp, src);
    as.VFDIV(dst, ones, temp);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MOVSB) {
    ASSERT(instruction.address_width > 16);
    u8 width = instruction.operand_width;
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR rdi = rec.getGPR(X86_REF_RDI, MODE32 ? X86_SIZE_QWORD : address_width);
    biscuit::GPR rsi = rec.getGPR(X86_REF_RSI, MODE32 ? X86_SIZE_QWORD : address_width);
    biscuit::GPR rcx = x0;
    if (HAS_REP && MODE32) {
        rcx = Allocations::allocatedGPR(X86_REF_RCX);
        if (!rec.isKnownZext(X86_REF_RCX, X86_SIZE_DWORD)) {
            as.ZEXTW(rcx, rcx);
        }
    } else {
        rcx = HAS_REP ? rec.getGPR(X86_REF_RCX, address_width) : x0; // TODO: technically wrong, should use ecx/cx sometimes
    }
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR data = rec.scratch();
    biscuit::GPR df = rec.scratch();
    as.LBU(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    Label end;
    as.LI(temp, -width / 8);
    as.BNEZ(df, &end);
    as.LI(temp, width / 8);
    as.Bind(&end);

    if (MODE32) {
        as.LD(data, offsetof(ThreadState, ctx.esbase), Allocations::threadStatePointer());
        as.ADD(rdi, rdi, data);
        as.ZEXTW(rdi, rdi);

        as.LD(data, offsetof(ThreadState, ctx.dsbase), Allocations::threadStatePointer());
        as.ADD(rsi, rsi, data);
        as.ZEXTW(rsi, rsi);
    }

    Label loop_end, loop_body;
    if (HAS_REP) {
        rec.repPrologue(&loop_end, rcx);
        as.Bind(&loop_body);
    }

    rec.readMemory(data, rsi, 0, rec.zydisToSize(width));
    rec.writeMemory(data, rdi, 0, rec.zydisToSize(width));

    as.ADD(rdi, rdi, temp);
    as.ADD(rsi, rsi, temp);

    if (HAS_REP) {
        rec.repEpilogue(&loop_body, rcx);
        as.Bind(&loop_end);
    }

    rec.setGPR(X86_REF_RDI, address_width, rdi);
    rec.setGPR(X86_REF_RSI, address_width, rsi);
    if (HAS_REP) {
        rec.setGPR(X86_REF_RCX, address_width, rcx);
    }
}

FAST_HANDLE(MOVSW) {
    fast_MOVSB(rec, as, state);
}

// The rep movsd and sse movsd have the same mnemonic, so we differentiate it like this
FAST_HANDLE(MOVSD_sse) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else {
        biscuit::Vec dst = rec.getVec(&operands[0]);
        if (Extensions::Zicclsm && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            biscuit::GPR address = rec.lea(&operands[1], false);
            rec.setVectorState(SEW::E64, 2);
            as.VMV(dst, 0);
            as.VLE32(dst, address);
            rec.setVec(&operands[0], dst);
            return;
        }

        biscuit::Vec src = rec.getVec(&operands[1]);
        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            rec.setVectorState(SEW::E64, 2);
            as.VMV(dst, 0);
        }
        rec.setVectorState(SEW::E64, 1);
        as.VMV(dst, src);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(MOVSD) {
    if (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE2) {
        fast_MOVSD_sse(rec, as, state);
    } else if (instruction.meta.isa_set == ZYDIS_ISA_SET_I386) {
        fast_MOVSB(rec, as, state);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(MOVSQ) {
    fast_MOVSB(rec, as, state);
}

static biscuit::GPR getStringRegister(Recompiler& rec, Assembler& as, x86_ref_e ref, x86_size_e address_width) {
    if (address_width != X86_SIZE_DWORD) {
        return rec.getGPR(ref, address_width);
    }

    biscuit::GPR reg = Allocations::allocatedGPR(ref);
    if (!MODE32 || ref == X86_REF_RCX) {
        as.ZEXTW(reg, reg);
    }
    return reg;
}

static void advanceStringRegister(Recompiler& rec, Assembler& as, biscuit::GPR reg, biscuit::GPR step, x86_size_e address_width) {
    as.ADD(reg, reg, step);
    if (!MODE32 && address_width == X86_SIZE_DWORD) {
        as.ZEXTW(reg, reg);
    }
}

FAST_HANDLE(CMPSB) {
    ASSERT(instruction.address_width > 16);
    u8 old_rdi_width = rec.knownZextWidth(X86_REF_RDI);
    u8 old_rsi_width = rec.knownZextWidth(X86_REF_RSI);
    u8 width = instruction.operand_width;
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR rdi = getStringRegister(rec, as, X86_REF_RDI, address_width);
    biscuit::GPR rsi = getStringRegister(rec, as, X86_REF_RSI, address_width);
    biscuit::GPR rcx = HAS_REP ? getStringRegister(rec, as, X86_REF_RCX, address_width) : x0;
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR src1 = rec.scratch();
    biscuit::GPR src2 = rec.scratch();
    biscuit::GPR result = rec.scratch();

    x86_size_e size = rec.zydisToSize(width);
    biscuit::GPR df = rec.scratch();
    as.LBU(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    Label end;
    as.LI(temp, -width / 8);
    as.BNEZ(df, &end);
    as.LI(temp, width / 8);
    as.Bind(&end);
    rec.popScratch(); // pop df

    Label loop_end, loop_body, zero_count;
    if (HAS_REP) {
        rec.repPrologue(MODE32 ? &zero_count : &loop_end, rcx);
    }

    if (MODE32) {
        as.LD(src1, offsetof(ThreadState, ctx.esbase), Allocations::threadStatePointer());
        as.ADD(rdi, rdi, src1);
        as.ZEXTW(rdi, rdi);

        as.LD(src1, offsetof(ThreadState, ctx.dsbase), Allocations::threadStatePointer());
        as.ADD(rsi, rsi, src1);
        as.ZEXTW(rsi, rsi);
    }

    if (HAS_REP) {
        as.Bind(&loop_body);
    }

    rec.readMemory(src1, rsi, 0, size);
    rec.readMemory(src2, rdi, 0, size);

    as.SUB(result, src1, src2);

    SetCmpFlags(rip, rec, as, src1, src2, result, size, false, HAS_REP /* always emit flags for rep */);

    advanceStringRegister(rec, as, rdi, temp, address_width);
    advanceStringRegister(rec, as, rsi, temp, address_width);

    if (HAS_REP) {
        rec.repzEpilogue(&loop_body, &loop_end, rcx, instruction.attributes & ZYDIS_ATTRIB_HAS_REPZ);
        as.Bind(&loop_end);
    }

    rec.setGPR(X86_REF_RDI, address_width, rdi);
    rec.setGPR(X86_REF_RSI, address_width, rsi);
    if (HAS_REP) {
        if (MODE32) {
            as.Bind(&zero_count);
            rec.markGPRJoin(X86_REF_RDI, old_rdi_width);
            rec.markGPRJoin(X86_REF_RSI, old_rsi_width);
        }
        rec.setGPR(X86_REF_RCX, address_width, rcx);
    }
}

FAST_HANDLE(CMPSW) {
    fast_CMPSB(rec, as, state);
}

FAST_HANDLE(CMPSD_string) {
    fast_CMPSB(rec, as, state);
}

FAST_HANDLE(CMPSQ) {
    fast_CMPSB(rec, as, state);
}

FAST_HANDLE(SCASB) {
    ASSERT(instruction.address_width > 16);
    u8 old_rdi_width = rec.knownZextWidth(X86_REF_RDI);
    u8 width = instruction.operand_width;
    x86_size_e size = rec.zydisToSize(width);
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, size);
    biscuit::GPR rdi = getStringRegister(rec, as, X86_REF_RDI, address_width);
    biscuit::GPR rcx = HAS_REP ? getStringRegister(rec, as, X86_REF_RCX, address_width) : x0;
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR src2 = rec.scratch();
    biscuit::GPR result = rec.scratch();
    biscuit::GPR df = rec.scratch();
    as.LBU(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    Label end;
    as.LI(temp, -width / 8);
    as.BNEZ(df, &end);
    as.LI(temp, width / 8);
    as.Bind(&end);

    rec.popScratch();

    Label loop_end, loop_body, zero_count;
    if (HAS_REP) {
        rec.repPrologue(MODE32 ? &zero_count : &loop_end, rcx);
    }

    if (MODE32) {
        as.LD(src2, offsetof(ThreadState, ctx.esbase), Allocations::threadStatePointer());
        as.ADD(rdi, rdi, src2);
        as.ZEXTW(rdi, rdi);
    }

    if (HAS_REP) {
        as.Bind(&loop_body);
    }

    rec.readMemory(src2, rdi, 0, size);

    as.SUB(result, rax, src2);

    SetCmpFlags(rip, rec, as, rax, src2, result, size, false, HAS_REP /* always emit flags for rep */);

    advanceStringRegister(rec, as, rdi, temp, address_width);

    if (HAS_REP) {
        rec.repzEpilogue(&loop_body, &loop_end, rcx, instruction.attributes & ZYDIS_ATTRIB_HAS_REPZ);
        as.Bind(&loop_end);
    }

    rec.setGPR(X86_REF_RDI, address_width, rdi);
    if (HAS_REP) {
        if (MODE32) {
            as.Bind(&zero_count);
            rec.markGPRJoin(X86_REF_RDI, old_rdi_width);
        }
        rec.setGPR(X86_REF_RCX, address_width, rcx);
    }
}

FAST_HANDLE(SCASW) {
    fast_SCASB(rec, as, state);
}

FAST_HANDLE(SCASD) {
    fast_SCASB(rec, as, state);
}

FAST_HANDLE(SCASQ) {
    fast_SCASB(rec, as, state);
}

FAST_HANDLE(LODSB) {
    ASSERT(instruction.address_width > 16);
    u8 old_rax_width = rec.knownZextWidth(X86_REF_RAX);
    u8 old_rcx_width = rec.knownZextWidth(X86_REF_RCX);
    u8 old_rsi_width = rec.knownZextWidth(X86_REF_RSI);
    Label loop_end, loop_body;
    int width = instruction.operand_width;
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    x86_size_e size = rec.zydisToSize(width);
    biscuit::GPR rsi = rec.getGPR(X86_REF_RSI, address_width);
    biscuit::GPR rcx = HAS_REP ? rec.getGPR(X86_REF_RCX, address_width) : x0;
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR loaded = rec.scratch();
    biscuit::GPR df = rec.scratch();
    as.LBU(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    Label end;
    as.LI(temp, -width / 8);
    as.BNEZ(df, &end);
    as.LI(temp, width / 8);
    as.Bind(&end);
    rec.popScratch();

    Label zero_count;
    if (HAS_REP) {
        rec.repPrologue(MODE32 ? &zero_count : &loop_end, rcx);
    }

    if (MODE32) {
        as.LD(loaded, offsetof(ThreadState, ctx.dsbase), Allocations::threadStatePointer());
        as.ADD(rsi, rsi, loaded);
        as.ZEXTW(rsi, rsi);
    }

    if (HAS_REP) {
        as.Bind(&loop_body);
    }

    rec.readMemory(loaded, rsi, 0, size);

    as.ADD(rsi, rsi, temp);

    rec.setGPR(X86_REF_RAX, size, loaded, rec.getBitSize(size));

    if (HAS_REP) {
        rec.repEpilogue(&loop_body, rcx);
        as.Bind(&loop_end);
    }

    rec.setGPR(X86_REF_RSI, address_width, rsi);
    if (HAS_REP) {
        rec.setGPR(X86_REF_RCX, address_width, rcx);
    }

    if (HAS_REP && MODE32) {
        as.Bind(&zero_count);
        rec.markGPRJoin(X86_REF_RSI, old_rsi_width);
        rec.markGPRJoin(X86_REF_RCX, old_rcx_width);
    }

    if (HAS_REP) {
        rec.markGPRJoin(X86_REF_RAX, old_rax_width);
    }
}

FAST_HANDLE(LODSW) {
    fast_LODSB(rec, as, state);
}

FAST_HANDLE(LODSD) {
    fast_LODSB(rec, as, state);
}

FAST_HANDLE(LODSQ) {
    fast_LODSB(rec, as, state);
}

FAST_HANDLE(STOSB) {
    ASSERT(instruction.address_width > 16);
    Label loop_end, loop_body;
    u8 width = instruction.operand_width;
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR rdi = rec.getGPR(X86_REF_RDI, address_width);
    biscuit::GPR rcx = HAS_REP ? rec.getGPR(X86_REF_RCX, address_width) : x0;
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, rec.zydisToSize(width));
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();
    biscuit::GPR df = rec.scratch();
    as.LBU(df, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    Label end;
    as.LI(temp, -width / 8);
    as.BNEZ(df, &end);
    as.LI(temp, width / 8);
    as.Bind(&end);
    rec.popScratch();

    if (MODE32) {
        as.LD(temp2, offsetof(ThreadState, ctx.esbase), Allocations::threadStatePointer());
        as.ADD(rdi, rdi, temp2);
        as.ZEXTW(rdi, rdi);
    }

    if (HAS_REP) {
        rec.repPrologue(&loop_end, rcx);
        as.Bind(&loop_body);
    }

    rec.writeMemory(rax, rdi, 0, rec.zydisToSize(width));
    as.ADD(rdi, rdi, temp);

    if (HAS_REP) {
        rec.repEpilogue(&loop_body, rcx);
        as.Bind(&loop_end);
    }

    rec.setGPR(X86_REF_RDI, address_width, rdi);
    if (HAS_REP) {
        rec.setGPR(X86_REF_RCX, address_width, rcx);
    }
}

FAST_HANDLE(STOSW) {
    fast_STOSB(rec, as, state);
}

FAST_HANDLE(STOSD) {
    fast_STOSB(rec, as, state);
}

FAST_HANDLE(STOSQ) {
    fast_STOSB(rec, as, state);
}

FAST_HANDLE(MOVHPS) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec temp = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VSLIDEDOWN(temp, src, 1);
        rec.setVec(&operands[0], temp);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec dst = rec.getVec(&operands[0]);
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        if (dst == src) {
            biscuit::Vec temp = rec.scratchVec();
            as.VMV1R(temp, src);
            src = temp;
        }
        as.VSLIDEUP(dst, src, 1);
        rec.setVec(&operands[0], dst);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(MOVHPD) {
    fast_MOVHPS(rec, as, state);
}

FAST_HANDLE(SHUFPD) {
    u8 imm = rec.getImmediate(&operands[2]);
    if (Extensions::Zicclsm && (imm & 0b11) != 0b01) {
        rec.setVectorState(SEW::E64, 2);
    }
    biscuit::Vec vtemp = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    switch (imm & 0b11) {
    case 0b00: {
        rec.setVectorState(SEW::E64, 2);
        if (dst == src) {
            as.VMV1R(vtemp, dst);
            src = vtemp;
        }
        as.VSLIDEUP(dst, src, 1);
        break;
    }
    case 0b01: {
        if (dst == src) {
            as.VMV1R(vtemp, dst);
            src = vtemp;
        }
        rec.setVectorState(SEW::E64, 1);
        as.VSLIDEDOWN(dst, dst, 1);
        rec.setVectorState(SEW::E64, 2);
        as.VSLIDEUP(dst, src, 1);
        break;
    }
    case 0b10: {
        rec.setVectorState(SEW::E64, 2);
        as.VSLIDEDOWN(vtemp, src, 1);
        as.VSLIDEUP(dst, vtemp, 1);
        break;
    }
    case 0b11: {
        rec.setVectorState(SEW::E64, 2);
        as.VMV1R(vtemp, dst);
        as.VMV(dst, src);
        rec.setVectorState(SEW::E64, 1);
        as.VSLIDEDOWN(dst, vtemp, 1);
        break;
    }
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SIDT) {
    WARN("This program uses SIDT");
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();
    as.LI(temp1, 0xFFF);
    as.LI(temp2, MODE32 ? 0 : 0xFFFFFE0000000000ull);
    as.SH(temp1, 0, address);
    rec.writeMemory(temp2, address, 2, MODE32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
}

FAST_HANDLE(SGDT) {
    WARN("This program uses SGDT");
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();
    as.LI(temp1, 0xFFF);
    as.LI(temp2, MODE32 ? 0xFFFE0000ull : 0xFFFFFFFFFFFE0000ull);
    as.SH(temp1, 0, address);
    rec.writeMemory(temp2, address, 2, MODE32 ? X86_SIZE_DWORD : X86_SIZE_QWORD);
}

FAST_HANDLE(SLDT) {
    WARN("This program uses SLDT, handling as nop");
}

FAST_HANDLE(LEAVE) {
    x86_size_e size = rec.zydisToSize(instruction.operand_width);
    biscuit::GPR rbp = rec.getGPR(X86_REF_RBP, size);
    as.ADDI(rbp, rbp, rec.stackPointerSize());
    rec.setGPR(X86_REF_RSP, size, rbp);
    rec.readMemory(rbp, rbp, -rec.stackPointerSize(), size);
    rec.setGPR(X86_REF_RBP, size, rbp, rec.getBitSize(size));
}

FAST_HANDLE(ENTER) {
    WARN("ENTER instruction encountered");
    x86_size_e size = rec.zydisToSize(instruction.operand_width);
    u16 alloc_size = rec.getImmediate(&operands[0]);
    u8 nesting_level = rec.getImmediate(&operands[1]) & 0x1F;
    biscuit::GPR frame_temp = rec.scratch();
    biscuit::GPR rbp = rec.getGPR(X86_REF_RBP, X86_SIZE_QWORD);
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);

    int bytes = instruction.operand_width / 8;
    biscuit::GPR rsp_temp = rec.scratch();
    rec.writeMemory(rbp, rsp, -bytes, size);
    as.ADDI(rsp_temp, rsp, -bytes);
    rec.setGPR(X86_REF_RSP, size, rsp_temp);
    as.MV(frame_temp, rsp);

    if (nesting_level != 0) {
        biscuit::GPR temp = rec.scratch();
        biscuit::GPR rbp_temp = rec.scratch();
        for (u16 i = 1; i < nesting_level; i++) {
            as.ADDI(rbp_temp, rbp, -bytes);
            rec.setGPR(X86_REF_RBP, size, rbp_temp);
            rec.readMemory(temp, rbp, 0, size);
            rec.writeMemory(temp, rsp, -bytes, size);
            as.ADDI(rsp_temp, rsp, -bytes);
            rec.setGPR(X86_REF_RSP, size, rsp_temp);
        }
        rec.writeMemory(frame_temp, rsp, -bytes, size);
        as.ADDI(rsp_temp, rsp, -bytes);
        rec.setGPR(X86_REF_RSP, size, rsp_temp);
    }

    rec.setGPR(X86_REF_RBP, size, frame_temp);
    rec.addi(rsp_temp, rsp, -alloc_size);
    rec.setGPR(X86_REF_RSP, size, rsp_temp);
}

static void SETCC(Recompiler& rec, u64 rip, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, biscuit::GPR cond) {
    rec.setGPR(&operands[0], cond, 8);
}

FAST_HANDLE(SETO) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNO) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETB) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNB) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETZ) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNZ) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETBE) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNBE) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETP) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNP) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETS) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNS) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETL) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNL) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETLE) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(SETNLE) {
    SETCC(rec, rip, instruction, operands, rec.getCond(instruction.opcode & 0xF));
}

FAST_HANDLE(NOT) {
    biscuit::GPR result = rec.scratch();
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (needs_atomic) {
        biscuit::GPR address = rec.lea(&operands[0]);
        switch (operands[0].size) {
        case 8: {
            if (Extensions::Zabha) {
                biscuit::GPR minus_one = rec.scratch();
                as.LI(minus_one, -1);
                as.AMOXOR_B(Ordering::AQRL, x0, minus_one, address);
            } else {
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR mask = rec.scratch();
                as.ANDI(masked_address, address, -4);
                as.SLLI(address, address, 3);
                as.LI(mask, 0xFF);
                as.SLLW(mask, mask, address);
                as.AMOXOR_W(Ordering::AQRL, x0, mask, masked_address);
            }
            rec.setLockHandled();
            break;
        }
        case 16: {
            if (Extensions::Zabha) {
                biscuit::GPR minus_one = rec.scratch();
                as.LI(minus_one, -1);
                as.AMOXOR_H(Ordering::AQRL, x0, minus_one, address);
            } else {
                biscuit::Label good_alignment, end;
                biscuit::GPR masked_address = rec.scratch();
                biscuit::GPR mask = rec.scratch();
                as.LI(mask, 0b11);
                as.ANDI(masked_address, address, 0b11);
                as.BNE(masked_address, mask, &good_alignment);

                biscuit::GPR temp = masked_address;
                biscuit::GPR data = mask;
                as.ADDI(temp, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
                as.LI(data, 1);
                as.AMOADD_D(Ordering::AQRL, x0, data, temp);
                as.FENCETSO();
                as.LHU(data, 0, address);
                as.NOT(data, data);
                as.SH(data, 0, address);
                as.FENCETSO();
                as.J(&end);

                as.Bind(&good_alignment);

                /*
                    andi    a1, a0, -4
                    slli    a0, a0, 3
                    lui     a2, 16
                    addi    a2, a2, -1
                    sllw    a0, a2, a0
                    amoxor.w.aqrl   zero, a0, (a1)
                */
                as.ANDI(masked_address, address, -4);
                as.SLLI(address, address, 3);
                as.LI(mask, 0xFFFF);
                as.SLLW(mask, mask, address);
                as.AMOXOR_W(Ordering::AQRL, x0, mask, masked_address);

                as.Bind(&end);
            }
            rec.setLockHandled();
            break;
        }
        case 32: {
            biscuit::GPR minus_one = rec.scratch();
            as.LI(minus_one, -1);
            as.AMOXOR_W(Ordering::AQRL, x0, minus_one, address);
            rec.setLockHandled();
            break;
        }
        case 64: {
            biscuit::GPR minus_one = rec.scratch();
            as.LI(minus_one, -1);
            as.AMOXOR_D(Ordering::AQRL, x0, minus_one, address);
            rec.setLockHandled();
            break;
        }
        }
    } else {
        biscuit::GPR dst = rec.getGPR(&operands[0]);
        as.NOT(result, dst);
        rec.setGPR(&operands[0], result);
    }
}

FAST_HANDLE(NEG) {
    x86_size_e size = rec.getSize(&operands[0]);
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (needs_atomic) {
        WARN_ONCE("Atomic NEG encountered");
    }

    bool needs_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool needs_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool needs_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool needs_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool needs_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool needs_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool needs_any_flag = needs_zf || needs_cf || needs_of || needs_af || needs_pf || needs_sf;
    if (!needs_any_flag && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && !needs_atomic) {
        biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
        biscuit::GPR temp = rec.scratch();
        switch (size) {
        case X86_SIZE_BYTE:
        case X86_SIZE_WORD: {
            as.NEGW(temp, dst);
            rec.setGPR(&operands[0], temp);
            break;
        }
        case X86_SIZE_DWORD: {
            as.NEGW(dst, dst);
            rec.setGPR(&operands[0], dst);
            break;
        }
        case X86_SIZE_BYTE_HIGH: {
            as.SRLI(temp, dst, 8);
            as.NEGW(temp, temp);
            rec.setGPR(&operands[0], temp);
            break;
        }
        case X86_SIZE_QWORD: {
            as.NEG(dst, dst);
            rec.setGPR(&operands[0], dst);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
        return;
    }

    biscuit::GPR result = rec.scratch();
    bool dst_raw = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && size == X86_SIZE_DWORD;
    biscuit::GPR dst = dst_raw ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);

    if (size == X86_SIZE_BYTE || size == X86_SIZE_BYTE_HIGH) {
        as.NEGW(result, dst);
    } else if (size == X86_SIZE_WORD) {
        as.NEGW(result, dst);
    } else if (size == X86_SIZE_DWORD) {
        as.NEGW(result, dst);
    } else if (size == X86_SIZE_QWORD) {
        as.NEG(result, dst);
    } else {
        UNREACHABLE();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        if (dst_raw && !rec.isKnownZext(rec.zydisToRef(operands[0].reg.value), X86_SIZE_DWORD)) {
            as.ZEXTW(cf, dst);
            as.SNEZ(cf, cf);
        } else {
            as.SNEZ(cf, dst);
        }
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.updateOverflowSub(x0, dst, result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, size);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        biscuit::GPR af = rec.scratch();
        as.ANDI(af, dst, 0xF);
        as.SNEZ(af, af);
        as.SB(af, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
        rec.popScratch();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    rec.setGPR(&operands[0], result);
}

// There is no single instruction that can saturate a signed value into an unsigned destination. A sequence of two vector instructions that
// rst removes negative numbers by performing a max against 0 using vmax then clips the resulting unsigned value into the destination
// using vnclipu can be used if setting vxsat value for negative numbers is not required. A vsetvli is required inbetween these two
// instructions to change SEW.
FAST_HANDLE(PACKUSWB) {
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, is_mmx ? 8 : 16, Extensions::VLEN >= 256 ? LMUL::M1 : LMUL::M2);
    as.VMV1R(temp, dst); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 256 || is_mmx) {
        as.VSLIDEUP(temp, src, is_mmx ? 4 : 8);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src);
    }
    as.VMAX(temp2, temp, x0);
    rec.setVectorState(SEW::E8, is_mmx ? 8 : 16);
    as.VNCLIPU(dst, temp2, 0);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PACKUSDW) {
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, is_mmx ? 4 : 8, Extensions::VLEN >= 256 ? LMUL::M1 : LMUL::M2);
    as.VMV1R(temp, dst); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 256 || is_mmx) {
        as.VSLIDEUP(temp, src, is_mmx ? 2 : 4);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src);
    }
    as.VMAX(temp2, temp, x0);
    rec.setVectorState(SEW::E16, is_mmx ? 4 : 8);
    as.VNCLIPU(dst, temp2, 0);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PACKSSWB) {
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, is_mmx ? 16 : 32, Extensions::VLEN >= 256 ? LMUL::M1 : LMUL::M2);
    as.VMV1R(temp, dst); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 256 || is_mmx) {
        as.VSLIDEUP(temp, src, is_mmx ? 8 : 16);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src);
    }
    rec.setVectorState(SEW::E8, is_mmx ? 8 : 16);
    as.VNCLIP(dst, temp, 0);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PACKSSDW) {
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, is_mmx ? 8 : 16, Extensions::VLEN >= 256 ? LMUL::M1 : LMUL::M2);
    as.VMV1R(temp, dst); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 256 || is_mmx) {
        as.VSLIDEUP(temp, src, is_mmx ? 4 : 8);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src);
    }
    rec.setVectorState(SEW::E16, is_mmx ? 4 : 8);
    as.VNCLIP(dst, temp, 0);
    rec.setVec(&operands[0], dst);
}

static void ROUND(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::GPR old_rounding = rec.scratch();
    biscuit::GPR new_rounding = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp_mask = rec.scratchVec();
    biscuit::FPR max_f = rec.scratchFPR();
    biscuit::FPR min_f = rec.scratchFPR();
    bool dyn_round = imm & 0b100;
    if (!(imm & 0b1000)) {
        WARN("Ignore precision bit not set for roundsd/roundss");
    }

    biscuit::GPR max = rec.scratch();
    bool inaccurate = g_config.unsafe_math && !g_config.paranoid;
    if (!inaccurate) {
        if (sew == SEW::E32) {
            as.LI(max, 0x4B000000);
            as.FMV_W_X(max_f, max);
            as.FNEG_S(min_f, max_f);
        } else {
            as.LI(max, 0x4330'0000'0000'0000);
            as.FMV_D_X(max_f, max);
            as.FNEG_D(min_f, max_f);
        }
    }
    rec.popScratch();

    rec.setVectorState(sew, vlen);
    RMode rmode = rounding_mode(x86RoundingMode(imm & 0b11));
    if (!dyn_round) {
        as.LI(new_rounding, (int)rmode);
        as.FSRM(old_rounding, new_rounding);
    }

    biscuit::Vec result = rec.scratchVec();
    if (inaccurate) {
        as.VFCVT_X_F(result, src);
        as.VFCVT_F_X(result, result);
    } else {
        // If the values are bigger than the maximum integer or smaller than the minimum, the VFCVT_X_F would overflow
        // Since at this point floats can't have a fractional part, they are already integers and thus should preserve the original value
        // We don't have a VFROUND.VV in RISC-V so we gotta do this instead
        as.VMFLT(v0, src, max_f);
        as.VMFGT(temp_mask, src, min_f);
        as.VMAND(v0, v0, temp_mask);
        rec.v0Modified();
        as.VMV1R(result, src);
        as.VFCVT_X_F(result, result, VecMask::Yes);
        as.VFCVT_F_X(result, result, VecMask::Yes);
    }
    // There's sign differences when rounding towards zero. For example, round(-0.5) becomes -0.0 in x86, 0.0 in RISC-V
    // So we restore the sign bit after rounding
    as.VFSGNJ(dst, result, src);

    rec.setVec(&operands[0], dst);
    if (!dyn_round) {
        as.FSRM(old_rounding);
    }
}

FAST_HANDLE(ROUNDSS) {
    ROUND(rec, rip, as, instruction, operands, SEW::E32, 1);
}

FAST_HANDLE(ROUNDSD) {
    ROUND(rec, rip, as, instruction, operands, SEW::E64, 1);
}

FAST_HANDLE(ROUNDPS) {
    ROUND(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(ROUNDPD) {
    ROUND(rec, rip, as, instruction, operands, SEW::E64, 2);
}

FAST_HANDLE(PMOVMSKB) {
    bool is_mmx = operands[1].reg.value >= ZYDIS_REGISTER_MM0 && operands[1].reg.value <= ZYDIS_REGISTER_MM7;
    biscuit::GPR scratch = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();

    rec.setVectorState(SEW::E8, 16);
    as.VMSLT(temp, src, x0);

    rec.setVectorState(SEW::E64, 2);
    as.VMV_XS(scratch, temp);

    rec.zext(scratch, scratch, is_mmx ? X86_SIZE_BYTE : X86_SIZE_WORD);

    rec.setGPR(&operands[0], scratch, is_mmx ? 8 : 16);
}

FAST_HANDLE(MOVSHDUP) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();

    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 2);
    as.VSRL(right, src, shift);
    as.VSLL(left, right, shift);
    as.VOR(dst, left, right);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MOVSLDUP) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();

    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 2);
    as.VSLL(left, src, shift);
    as.VSRL(right, left, shift);
    as.VOR(dst, left, right);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MONITOR) {
    WARN_ONCE("This program uses MONITOR which is a NOP for us");
}

FAST_HANDLE(MWAIT) {
    WARN_ONCE("This program uses MWAIT which is a NOP for us");
}

FAST_HANDLE(PTEST) {
    biscuit::Vec zmask = rec.scratchVec();
    biscuit::Vec cmask = rec.scratchVec();
    biscuit::Vec resultz = rec.scratchVec();
    biscuit::Vec resultc = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    // PTEST with the same register is common to check if all the elements
    // of a single register are zero. In which case, CF is always 1 because (a & ~a) = 0,
    // and we don't need to perform a VAND
    bool same = dst == src;

    rec.setVectorState(SEW::E64, 2);
    if (!same) {
        as.VAND(resultz, dst, src);
        if (Extensions::Zvbb) {
            as.VANDN(resultc, src, dst);
        } else {
            biscuit::Vec dst_not = rec.scratchVec();
            as.VXOR(dst_not, dst, -1);
            as.VAND(resultc, src, dst_not);
        }
    } else {
        resultz = dst;
    }

    // Set mask if not equal zero. Then we can check if that GPR is zero, to set the zero flag
    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.VMSNE(zmask, resultz, 0);
        as.VMV_XS(zf, zmask);
        // No need to do a full zext, just shift left
        as.SLLI(zf, zf, 62); // only care about lower 2 bits for the 2 64-bit elements
        as.SEQZ(zf, zf);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        if (!same) {
            as.VMSNE(cmask, resultc, 0);
            as.VMV_XS(cf, cmask);
            as.SLLI(cf, cf, 62);
            as.SEQZ(cf, cf);
        } else {
            as.LI(cf, 1);
        }
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        as.SB(x0, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.MV(of, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        biscuit::GPR sf = rec.flag(X86_REF_SF);
        as.MV(sf, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        as.SB(x0, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    }
}

FAST_HANDLE(MOVMSKPS) {
    biscuit::Vec mask = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR dst = rec.scratch();

    rec.setVectorState(SEW::E32, 4);
    as.VMSLT(mask, src, x0);
    as.VMV_XS(dst, mask);
    as.ANDI(dst, dst, 0b1111);
    rec.setGPR(&operands[0], dst, 8);
}

FAST_HANDLE(MOVMSKPD) {
    biscuit::Vec mask = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR dst = rec.scratch();

    rec.setVectorState(SEW::E64, 2);
    as.VMSLT(mask, src, x0);
    as.VMV_XS(dst, mask);
    as.ANDI(dst, dst, 0b11);
    rec.setGPR(&operands[0], dst, 8);
}

FAST_HANDLE(PMOVZXBQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VZEXTVF8(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF8(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVZXBD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    if (dst != src) {
        as.VZEXTVF4(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF4(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVZXBW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, 8);
    if (dst != src) {
        as.VZEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVZXWD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    if (dst != src) {
        as.VZEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVZXWQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VZEXTVF4(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF4(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVZXDQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VZEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VZEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXBQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VSEXTVF8(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF8(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXBD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    if (dst != src) {
        as.VSEXTVF4(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF4(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXBW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, 8);
    if (dst != src) {
        as.VSEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXWD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    if (dst != src) {
        as.VSEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXWQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VSEXTVF4(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF4(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMOVSXDQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    if (dst != src) {
        as.VSEXTVF2(dst, src);
    } else {
        biscuit::Vec result = rec.scratchVec();
        as.VSEXTVF2(result, src);
        dst = result;
    }

    rec.setVec(&operands[0], dst);
}

static void PCMPEQ(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec zero = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    if (dst == src) {
        as.VMV(dst, -1);
    } else {
        as.VMV(zero, 0);
        as.VMSEQ(v0, dst, src);
        as.VMERGE(dst, zero, -1ll);
        rec.v0Modified();
    }
    rec.setVec(&operands[0], dst);
}

static void PCMPGT(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec zero = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    as.VMV(zero, 0);
    as.VMSLT(v0, src, dst);
    as.VMERGE(dst, zero, -1ll);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PCMPEQB) {
    PCMPEQ(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PCMPEQW) {
    PCMPEQ(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PCMPEQD) {
    PCMPEQ(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PCMPEQQ) {
    PCMPEQ(rec, rip, as, instruction, operands, SEW::E64, 2);
}

FAST_HANDLE(PCMPGTB) {
    PCMPGT(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PCMPGTW) {
    PCMPGT(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PCMPGTD) {
    PCMPGT(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PCMPGTQ) {
    PCMPGT(rec, rip, as, instruction, operands, SEW::E64, 2);
}

static void CMPP(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b111;
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec temp1 = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    // TODO: technically wrong to use this enum I think but the operations are the same generally
    switch (imm) {
    case EQ_OQ: {
        as.VMFEQ(v0, dst, src);
        break;
    }
    case LT_OS: {
        as.VMFLT(v0, dst, src);
        break;
    }
    case LE_OS: {
        as.VMFLE(v0, dst, src);
        break;
    }
    case UNORD_Q: {
        // Set if either are NaN
        as.VMFNE(temp1, dst, dst);
        as.VMFNE(temp2, src, src);
        as.VMOR(v0, temp1, temp2);
        break;
    }
    case NEQ_UQ: {
        as.VMFNE(temp1, dst, dst);
        as.VMFNE(temp2, src, src);
        as.VMFNE(v0, dst, src);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NLT_US: {
        as.VMFNE(temp1, dst, dst);
        as.VMFNE(temp2, src, src);
        as.VMFLE(v0, src, dst);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NLE_US: {
        as.VMFNE(temp1, dst, dst);
        as.VMFNE(temp2, src, src);
        as.VMFLT(v0, src, dst);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case ORD_Q: {
        // Set if neither are NaN
        as.VMFEQ(temp1, dst, dst);
        as.VMFEQ(temp2, src, src);
        as.VMAND(v0, temp1, temp2);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    // Set to 1s where the mask is set
    as.VMV(result, 0);
    as.VOR(result, result, -1, VecMask::Yes);

    rec.v0Modified();
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(CMPPS) {
    CMPP(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(CMPPD) {
    CMPP(rec, rip, as, instruction, operands, SEW::E64, 2);
}

// This instruction is MMX only
FAST_HANDLE(PSHUFW) {
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 imm = rec.getImmediate(&operands[2]);
    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;

    biscuit::GPR temp = rec.scratch();
    biscuit::Vec iota = rec.scratchVec();
    u64 mask = (el3 << 48) | (el2 << 32) | (el1 << 16) | el0;
    rec.setVectorState(SEW::E64, 1);
    as.LI(temp, mask);
    as.VMV_SX(iota, temp);

    rec.setVectorState(SEW::E16, 4);
    as.VRGATHER(dst, src, iota);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PSHUFD) {
    u8 imm = rec.getImmediate(&operands[2]);
    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;
    bool all_same = (el0 == el1) && (el0 == el2) && (el0 == el3);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);

    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].reg.value != operands[1].reg.value) {
        result = rec.getVec(&operands[0]); // write directly to dst since we know they are different
    }

    if (all_same) {
        rec.setVectorState(SEW::E32, 4);
        as.VRGATHER(result, src, el0);
    } else {
        biscuit::GPR temp = rec.scratch();
        biscuit::Vec iota = rec.scratchVec();
        rec.setVectorState(SEW::E64, 2);
        u64 mask = (el3 << 48) | (el2 << 32) | (el1 << 16) | el0;
        as.LI(temp, mask);
        as.VMV_SX(iota, temp);
        rec.setVectorState(SEW::E32, 4);
        as.VRGATHEREI16(result, src, iota);
    }

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(SHUFPS) {
    u8 imm = rec.getImmediate(&operands[2]);
    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;
    bool all_same = (el0 == el1) && (el0 == el2) && (el0 == el3);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].reg.value == operands[1].reg.value) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec dst = rec.getVec(&operands[0]);
        if (all_same) {
            // We can simplify iota construction by splatting a vector register
            rec.setVectorState(SEW::E32, 4);
            as.VRGATHER(result, dst, el0);
        } else {
            biscuit::Vec iota = rec.scratchVec();
            rec.setVectorState(SEW::E64, 2);
            biscuit::GPR iota_gpr = rec.scratch();
            u64 full = (el3 << 48) | (el2 << 32) | (el1 << 16) | el0;
            as.LI(iota_gpr, full);
            as.VMV_SX(iota, iota_gpr);
            rec.setVectorState(SEW::E32, 4);
            as.VRGATHEREI16(result, dst, iota);
        }
        rec.setVec(&operands[0], result);
    } else {
        biscuit::Vec iota = rec.scratchVec();
        biscuit::Vec dst = rec.getVec(&operands[0]);
        biscuit::Vec result1 = rec.scratchVec();
        biscuit::Vec result2 = rec.scratchVec();

        u32 imm1 = el1 << 16 | el0;
        rec.setVectorState(SEW::E32, 4);
        rec.vsplat(iota, imm1);
        as.VRGATHEREI16(result1, dst, iota);

        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            // Do an indexed load for this one which will do the gather for us
            u32 imm2 = (el3 * 4) << 8 | (el2 * 4); // use indexed load with 8-bit index
            biscuit::GPR address = rec.lea(&operands[1], false);
            biscuit::Vec index = rec.scratchVec();
            rec.vsplat(index, imm2);
            as.VLUXEI8(result2, address, index);
        } else {
            biscuit::Vec src = rec.getVec(&operands[1]);
            u32 imm2 = el3 << 16 | el2;
            if (imm1 != imm2) {
                rec.vsplat(iota, imm2);
            }
            as.VRGATHEREI16(result2, src, iota);
        }
        as.VSLIDEUP(result1, result2, 2);

        rec.setVec(&operands[0], result1);
    }
}

FAST_HANDLE(PSHUFB) {
    biscuit::GPR bitmask = rec.scratch();
    biscuit::Vec tmp = rec.scratchVec();
    biscuit::Vec mask_masked = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec mask = rec.getVec(&operands[1]);

    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    if (is_mmx) {
        as.LI(bitmask, 0b10000111);
        rec.setVectorState(SEW::E8, 8);
    } else {
        // Keep 0...3 for regular shifting and bit 7 which indicates resulting element goes to 0, maps well with vrgather this way
        as.LI(bitmask, 0b10001111);
        rec.setVectorState(SEW::E8, 16);
    }

    as.VAND(mask_masked, mask, bitmask);
    as.VRGATHER(tmp, dst, mask_masked);

    rec.setVec(&operands[0], tmp);

    ASSERT_MSG(Extensions::VLEN < 2048, "Woah... How did you get a 2048-bit VLEN device? Our PSHUFB implementation would break");
}

FAST_HANDLE(PBLENDVB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec mask = rec.getVec(X86_REF_XMM0);

    rec.setVectorState(SEW::E8, 16);
    as.VMSLT(v0, mask, x0);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(PBLENDW) {
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::GPR mask = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, 8);
    as.LI(mask, imm);
    as.VMV(v0, mask);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(BLENDPS) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b1111;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    as.VMV(v0, imm);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(BLENDVPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec mask = rec.getVec(X86_REF_XMM0); // I see where VMERGE took inspiration from /j

    rec.setVectorState(SEW::E32, 4);
    as.VMSLT(v0, mask, x0);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(BLENDPD) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b11;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(v0, imm);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(BLENDVPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec mask = rec.getVec(X86_REF_XMM0);

    rec.setVectorState(SEW::E64, 2);
    as.VMSLT(v0, mask, x0);
    as.VMERGE(dst, dst, src);

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

static void dotProductFixNaNs(Assembler& as, biscuit::Vec result, biscuit::Vec first, biscuit::Vec second, biscuit::Vec quieted,
                              biscuit::GPR quiet_bit, biscuit::GPR default_nan) {
    // NaN fixup per operation, because RISC-V changes these to the canonical NaN
    // If result is NaN, change it to 0xFFC00000
    as.VMFNE(v0, result, result);
    as.VMERGE(result, result, default_nan);
    // If second or first operand is NaN, turn the NaN quiet and pass it through to the result
    as.VMFNE(v0, second, second);
    as.VOR(quieted, second, quiet_bit);
    as.VMERGE(result, result, quieted);
    as.VMFNE(v0, first, first);
    as.VOR(quieted, first, quiet_bit);
    as.VMERGE(result, result, quieted);
}

static void DPPS_impl(Recompiler& rec, Assembler& as, biscuit::Vec dst, biscuit::Vec a, biscuit::Vec b, u8 imm, int elements) {
    u8 mul_bits = imm >> 4;
    u8 result_bits = imm & 0xF;

    if (mul_bits == 0 || result_bits == 0) {
        rec.setVectorState(SEW::E32, elements);
        as.VMV(dst, 0);
        return;
    }

    biscuit::GPR constants = rec.scratch();
    biscuit::GPR address = rec.scratch();
    biscuit::Vec sum = rec.scratchVec();
    biscuit::Vec swapped = rec.scratchVec();
    biscuit::Vec temp = rec.scratchVec();

    as.LD(constants, offsetof(felix86_frame, vector_constants), sp);

    auto load_dpps_mask = [&](biscuit::Vec out, u8 bits) {
        as.ADDI(address, constants, offsetof(VectorConstants, dpps_masks) + bits * sizeof(VectorConstants::dpps_masks[0]));
        as.VLE32(out, address);
    };

    auto swap_pairs = [&](biscuit::Vec out, biscuit::Vec in) {
        rec.setVectorState(SEW::E64, elements / 2);
        if (Extensions::Zvbb) {
            as.VROR(out, in, 32);
        } else {
            as.LI(address, 32);
            as.VSRL(temp, in, address);
            as.VSLL(out, in, address);
            as.VOR(out, out, temp);
        }
        rec.setVectorState(SEW::E32, elements);
    };

    auto swap_halves = [&](biscuit::Vec out, biscuit::Vec in) {
        rec.setVectorState(SEW::E64, elements / 2);
        as.ADDI(address, constants, offsetof(VectorConstants, dpps_swap_halves));
        as.VLE64(temp, address);
        as.VRGATHER(out, in, temp);
        rec.setVectorState(SEW::E32, elements);
    };

    rec.setVectorState(SEW::E32, elements);
    as.VFMUL(sum, a, b);
    if (mul_bits != 0xF) {
        load_dpps_mask(temp, mul_bits);
        as.VAND(sum, sum, temp);
    }
    swap_pairs(swapped, sum);
    as.VFADD(sum, swapped, sum);
    swap_halves(swapped, sum);
    as.VFADD(sum, sum, swapped);

    if (!g_config.unsafe_math) {
        biscuit::GPR first_nan = rec.scratch();
        biscuit::GPR quiet_bit = rec.scratch();
        biscuit::GPR default_nan = rec.scratch();
        biscuit::Vec quieted = rec.scratchVec();

        auto fix_nans = [&](biscuit::Vec result, biscuit::Vec first, biscuit::Vec second) {
            dotProductFixNaNs(as, result, first, second, quieted, quiet_bit, default_nan);
        };

        // If any of the results are NaN, rerun the calculation with NaN checks on each operation
        Label done;
        as.VMFNE(temp, sum, sum);
        as.VFIRST(first_nan, temp);
        as.BLTZ(first_nan, &done);

        as.LI(quiet_bit, 0x00400000);
        as.LI(default_nan, 0xFFC00000);
        as.VFMUL(sum, a, b);
        fix_nans(sum, a, b);
        if (mul_bits != 0xF) {
            load_dpps_mask(temp, mul_bits);
            as.VAND(sum, sum, temp);
        }
        swap_pairs(swapped, sum);
        as.VFADD(temp, swapped, sum);
        fix_nans(temp, swapped, sum);
        as.VMV1R(sum, temp);
        swap_halves(swapped, sum);
        as.VFADD(temp, sum, swapped);
        fix_nans(temp, sum, swapped);
        as.VMV1R(sum, temp);

        as.Bind(&done);
        rec.v0Modified();
    }

    if (result_bits != 0xF) {
        load_dpps_mask(temp, result_bits);
        as.VAND(dst, sum, temp);
    } else {
        as.VMV(dst, sum);
    }
}

FAST_HANDLE(DPPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 immediate = rec.getImmediate(&operands[2]);
    DPPS_impl(rec, as, dst, dst, src, immediate, 4);
    rec.setVec(&operands[0], dst);
}

static void DPPD_impl(Recompiler& rec, Assembler& as, biscuit::Vec dst, biscuit::Vec a, biscuit::Vec b, u8 imm) {
    u8 mul_bits = (imm >> 4) & 0b11;
    u8 result_bits = imm & 0b11;

    if (mul_bits == 0 || result_bits == 0) {
        rec.setVectorState(SEW::E64, 2);
        as.VMV(dst, 0);
        return;
    }

    biscuit::GPR constants = rec.scratch();
    biscuit::GPR address = rec.scratch();
    biscuit::Vec sum = rec.scratchVec();
    biscuit::Vec swapped = rec.scratchVec();
    biscuit::Vec temp = rec.scratchVec();

    if (mul_bits != 0b11 || result_bits != 0b11) {
        as.LD(constants, offsetof(felix86_frame, vector_constants), sp);
    }

    auto load_dppd_mask = [&](biscuit::Vec out, u8 bits) {
        as.ADDI(address, constants, offsetof(VectorConstants, dppd_masks) + bits * sizeof(VectorConstants::dppd_masks[0]));
        as.VLE64(out, address);
    };

    auto swap = [&](biscuit::Vec out, biscuit::Vec in) {
        as.VSLIDEDOWN(out, in, 1);
        as.VSLIDEUP(out, in, 1);
    };

    rec.setVectorState(SEW::E64, 2);
    as.VFMUL(sum, a, b);
    if (mul_bits != 0b11) {
        load_dppd_mask(temp, mul_bits);
        as.VAND(sum, sum, temp);
    }
    swap(swapped, sum);
    as.VFADD(sum, sum, swapped);

    if (!g_config.unsafe_math) {
        biscuit::GPR first_nan = rec.scratch();
        biscuit::GPR quiet_bit = rec.scratch();
        biscuit::GPR default_nan = rec.scratch();
        biscuit::Vec quieted = rec.scratchVec();

        Label done;
        as.VMFNE(temp, sum, sum);
        as.VFIRST(first_nan, temp);
        as.BLTZ(first_nan, &done);

        as.LI(quiet_bit, 0x0008000000000000);
        as.LI(default_nan, 0xFFF8000000000000);
        as.VFMUL(sum, a, b);
        dotProductFixNaNs(as, sum, a, b, quieted, quiet_bit, default_nan);
        if (mul_bits != 0b11) {
            load_dppd_mask(temp, mul_bits);
            as.VAND(sum, sum, temp);
        }
        swap(swapped, sum);
        as.VFADD(temp, sum, swapped);
        dotProductFixNaNs(as, temp, sum, swapped, quieted, quiet_bit, default_nan);
        as.VMV1R(sum, temp);

        as.Bind(&done);
        rec.v0Modified();
    }

    if (result_bits != 0b11) {
        load_dppd_mask(temp, result_bits);
        as.VAND(dst, sum, temp);
    } else {
        as.VMV(dst, sum);
    }
}

FAST_HANDLE(DPPD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 immediate = rec.getImmediate(&operands[2]);
    DPPD_impl(rec, as, dst, dst, src, immediate);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PSHUFLW) {
    u8 imm = rec.getImmediate(&operands[2]);
    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;
    u64 low = el0 | el1 << 16 | el2 << 32 | el3 << 48;

    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec iota = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();

    rec.setVectorState(SEW::E64, 2);
    rec.vsplat(iota, low);
    rec.setVectorState(SEW::E16, 4);
    as.VMV1R(result, src);
    as.VRGATHER(result, src, iota);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(PSHUFHW) {
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR high_gpr = rec.scratch();
    biscuit::GPR tmp = rec.scratch();
    biscuit::Vec iota = rec.scratchVec();
    biscuit::Vec iota2 = rec.scratchVec();

    u64 el0 = 4 + (imm & 0b11);
    u64 el1 = 4 + ((imm >> 2) & 0b11);
    u64 el2 = 4 + ((imm >> 4) & 0b11);
    u64 el3 = 4 + ((imm >> 6) & 0b11);
    u64 high = el0 | el1 << 16 | el2 << 32 | el3 << 48;

    rec.setVectorState(SEW::E64, 2);
    as.LI(high_gpr, high);
    as.VMV_SX(iota, high_gpr);
    as.VSLIDE1UP(iota2, iota, x0);

    rec.setVectorState(SEW::E16, 8);
    as.VMV(result, src); // to move the low words

    as.LI(tmp, 0b11110000); // operate on top words only
    as.VMV(v0, tmp);

    as.VRGATHER(result, src, iota2, VecMask::Yes);

    rec.setVec(&operands[0], result);
    rec.v0Modified();
}

FAST_HANDLE(PALIGNR) {
    int elements = operands[0].size / 8;
    u8 imm = rec.getImmediate(&operands[2]);

    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    if (imm >= elements * 2) {
        rec.setVectorState(SEW::E8, elements);
        as.VXOR(dst, dst, dst);
        rec.setVec(&operands[0], dst);
        return;
    }

    biscuit::Vec result = rec.scratchVec();
    rec.setVectorState(SEW::E8, 16);

    if (imm > elements) {
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E8, 2 * elements - imm);
        as.VSLIDEDOWN(result, dst, imm - elements);
    } else {
        as.VSLIDEDOWN(result, src, imm);
        as.VSLIDEUP(result, dst, elements - imm);
    }
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(BSF) {
    x86_ref_e dst_ref = rec.zydisToRef(operands[0].reg.value);
    u8 old_dst_width = rec.knownZextWidth(dst_ref);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    (void)dst; // must be loaded since conditional code follows
    biscuit::GPR zf = rec.flag(X86_REF_ZF);

    Label end;
    as.SEQZ(zf, src);
    as.BEQZ(src, &end);

    as.CTZ(result, src);

    rec.setGPR(&operands[0], result, 8);

    as.Bind(&end);
    rec.markGPRJoin(dst_ref, old_dst_width);
}

FAST_HANDLE(TZCNT) {
    if (instruction.operand_width == 16) {
        // Unlike 32/64-bit operands, there's no CTZH
        // To avoid having to do a branch, we can insert the 16th bit to the src
        // If the src operand is 0, the CTZW will return 16 because it found that bit
        biscuit::GPR src;
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // don't zext this either, we will insert a bit anyway
        } else {
            src = rec.getGPR(&operands[1]);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                rec.zext(cf, src, X86_SIZE_WORD);
                as.SEQZ(cf, cf);
            } else {
                as.SEQZ(cf, src);
            }
        }

        biscuit::GPR result = rec.scratch();
        biscuit::GPR modified_src = rec.scratch();
        as.BSETI(modified_src, src, 16);
        as.CTZW(result, modified_src);
        rec.setGPR(&operands[0], result, 8);

        if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
            biscuit::GPR zf = rec.flag(X86_REF_ZF);
            as.SEQZ(zf, result);
        }
    } else if (instruction.operand_width == 32 || instruction.operand_width == 64) {
        x86_ref_e dst_ref = rec.zydisToRef(operands[0].reg.value);
        biscuit::GPR dst = Allocations::allocatedGPR(dst_ref); // don't zext
        biscuit::GPR src;
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // don't zext this either, CTZW will deal with 32 bits only anyway
        } else {
            src = rec.getGPR(&operands[1]);
        }

        if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
            biscuit::GPR cf = rec.flag(X86_REF_CF);
            if (instruction.operand_width == 32 && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                rec.zext(cf, src, X86_SIZE_DWORD);
                as.SEQZ(cf, cf);
            } else {
                as.SEQZ(cf, src);
            }
        }

        // behavior if src == 0 matches nicely here
        if (instruction.operand_width == 32) {
            as.CTZW(dst, src);
        } else {
            as.CTZ(dst, src);
        }
        rec.setGPR(&operands[0], dst, 8);

        if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
            biscuit::GPR zf = rec.flag(X86_REF_ZF);
            as.SEQZ(zf, dst);
        }
    } else {
        UNREACHABLE();
    }
}

static void BITSTRING_func(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, u64 offset) {
    // Special case where the memory may index past the effective address, only when offset is a register
    biscuit::GPR base = rec.lea(&operands[0]);
    biscuit::GPR bit = rec.getGPR(&operands[1]);
    biscuit::GPR retval = rec.scratch();
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        u8 bit_size = operands[0].size;
        as.ANDI(bit, bit, bit_size - 1);
    }
    rec.writebackState();
    rec.sext(a1, bit, rec.zydisToSize(operands[1].size));
    as.MV(a0, base);
    rec.callPointer(offset);
    as.MV(retval, a0); // so restoreState doesn't ovewrite
    rec.restoreState();

    // Write result to CF
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    as.MV(cf, retval);
}

FAST_HANDLE(BTC) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        BITSTRING_func(rec, rip, as, instruction, operands, offsetof(ThreadState, felix86_btc));
        rec.setLockHandled();
        return;
    }

    biscuit::GPR bit = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);

    biscuit::GPR shift = rec.scratch();
    biscuit::GPR mask = rec.scratch();
    biscuit::GPR result = rec.scratch();

    u8 bit_size = operands[0].size;
    as.ANDI(shift, bit, bit_size - 1);
    as.SRL(cf, dst, shift);
    as.ANDI(cf, cf, 1);
    as.LI(mask, 1);
    as.SLL(mask, mask, shift);
    as.XOR(result, dst, mask);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BT) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR temp = rec.scratch();
        biscuit::GPR address = rec.lea(&operands[0]);
        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            u64 imm = operands[1].imm.value.u & (operands[0].size - 1);
            u64 offset = imm >> 3;
            if (IsValidSigned12BitImm(offset)) {
                as.LBU(temp, offset, address);
            } else {
                rec.addi(address, address, offset);
                as.LBU(temp, 0, address);
            }

            if (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) {
                as.FENCE(FenceOrder::R, FenceOrder::RW);
            }

            biscuit::GPR cf = rec.flag(X86_REF_CF);
            as.BEXTI(cf, temp, imm & 7);
        } else {
            ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER);
            biscuit::GPR offset = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            biscuit::GPR shifted = rec.scratch();
            biscuit::GPR masked = rec.scratch();
            rec.sext(shifted, offset, rec.zydisToSize(operands[1].size));
            as.SRAI(shifted, shifted, 3);
            as.ANDI(masked, offset, 7);
            as.ADD(address, address, shifted);

            as.LBU(temp, 0, address);

            if (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) {
                as.FENCE(FenceOrder::R, FenceOrder::RW);
            }

            biscuit::GPR cf = rec.flag(X86_REF_CF);
            as.BEXT(cf, temp, masked);
        }
        rec.setLockHandled();
        return;
    }

    biscuit::GPR shift = rec.scratch();
    biscuit::GPR bit = rec.getGPR(&operands[1]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR dst = rec.getGPR(&operands[0]);

    u8 bit_size = operands[0].size;
    as.ANDI(shift, bit, bit_size - 1);
    as.BEXT(cf, dst, shift);
}

FAST_HANDLE(BTS) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        BITSTRING_func(rec, rip, as, instruction, operands, offsetof(ThreadState, felix86_bts));
        rec.setLockHandled();
        return;
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR bit = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR shift = rec.scratch();

    u8 bit_size = operands[0].size;
    as.ANDI(shift, bit, bit_size - 1);
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SRL(cf, dst, shift);
        as.ANDI(cf, cf, 1);
    }

    biscuit::GPR one = rec.scratch();
    as.LI(one, 1);
    as.SLL(one, one, shift);
    as.OR(result, dst, one);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BTR) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        BITSTRING_func(rec, rip, as, instruction, operands, offsetof(ThreadState, felix86_btr));
        rec.setLockHandled();
        return;
    }

    biscuit::GPR result = rec.scratch();
    biscuit::GPR bit = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR shift = rec.scratch();

    u8 bit_size = operands[0].size;
    as.ANDI(shift, bit, bit_size - 1);
    as.SRL(cf, dst, shift);
    as.ANDI(cf, cf, 1);
    biscuit::GPR one = rec.scratch();
    as.LI(one, 1);
    as.SLL(one, one, shift);
    as.NOT(one, one);
    as.AND(result, dst, one);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BLSR) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR result = rec.scratch();

    as.ADDI(result, src, -1);
    as.AND(result, result, src);

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SEQZ(cf, src);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operands[0].size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operands[0].size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BLSI) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR result = rec.scratch();

    as.NEG(result, src);
    as.AND(result, result, src);

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SNEZ(cf, src);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operands[0].size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operands[0].size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BLSMSK) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR result = rec.scratch();

    as.ADDI(result, src, -1);
    as.XOR(result, result, src);

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SEQZ(cf, src);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.clearFlag(X86_REF_ZF);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operands[0].size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(BEXTR) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR control = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR start = rec.scratch();
    biscuit::GPR len = rec.scratch();
    biscuit::GPR mask = rec.scratch();
    biscuit::GPR condition = rec.scratch();

    as.SRLI(len, control, 8);
    as.ANDI(len, len, 0xFF);
    as.ANDI(start, control, 0xFF);
    as.LI(mask, 1);
    as.SLL(mask, mask, len);
    as.ADDI(mask, mask, -1);

    // If len > size, set mask to all ones
    as.SLTIU(condition, len, operands[0].size);
    as.LI(result, -1);
    as.CZERO_NEZ(result, result, condition);
    as.OR(mask, mask, result);

    as.SRL(result, src, start);
    as.AND(result, result, mask);

    // If start > size, zero the result
    as.SLTIU(condition, start, operands[0].size);
    as.CZERO_EQZ(result, result, condition);

    rec.popScratch();
    rec.popScratch();

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.clearFlag(X86_REF_CF);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operands[0].size));
    }

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(SHLX) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR shift = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    if (operands[0].size == 64) {
        as.SLL(dst, src, shift);
    } else if (operands[0].size == 32) {
        as.SLLW(dst, src, shift);
    } else {
        UNREACHABLE();
    }
    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(SHRX) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR shift = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    if (operands[0].size == 64) {
        as.SRL(dst, src, shift);
    } else if (operands[0].size == 32) {
        as.SRLW(dst, src, shift);
    } else {
        UNREACHABLE();
    }
    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(SARX) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR shift = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    if (operands[0].size == 64) {
        as.SRA(dst, src, shift);
    } else if (operands[0].size == 32) {
        as.SRAW(dst, src, shift);
    } else {
        UNREACHABLE();
    }
    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(RORX) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
    u8 shift = rec.getImmediate(&operands[2]);
    if (operands[0].size == 64) {
        shift &= 0x3F;
        as.RORI(dst, src, shift);
    } else if (operands[0].size == 32) {
        shift &= 0x1F;
        as.RORIW(dst, src, shift);
    } else {
        UNREACHABLE();
    }
    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(MULX) {
    biscuit::GPR hi_dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR lo_dst = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    bool same_dst = lo_dst == hi_dst;
    if (operands[0].size == 64) {
        biscuit::GPR src = rec.getGPR(&operands[2]);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        if (lo_dst == src || lo_dst == rdx) {
            lo_dst = rec.scratch();
        }
        if (same_dst) {
            hi_dst = rec.scratch();
        }
        as.MUL(lo_dst, src, rdx);
        as.MULHU(hi_dst, src, rdx);
        rec.setGPR(&operands[1], lo_dst);
        rec.setGPR(&operands[0], hi_dst);
    } else if (operands[0].size == 32) {
        biscuit::GPR src = rec.getGPR(&operands[2]);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_DWORD);
        as.MUL(lo_dst, src, rdx);
        as.SRLI(hi_dst, lo_dst, 32);
        rec.setGPR(&operands[1], lo_dst);
        rec.setGPR(&operands[0], hi_dst, 32);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(ADCX) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR result_2 = rec.scratch();
    as.ADD(result, dst, src);
    as.ADD(result_2, result, cf);

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.updateCarryAdc(dst, result, result_2, size);
    }

    rec.setGPR(&operands[0], result_2);
}

FAST_HANDLE(ADOX) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR of = rec.flag(X86_REF_OF);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR result_2 = rec.scratch();
    as.ADD(result, dst, src);
    as.ADD(result_2, result, of);

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        // ADOX sets the OF flag based on unsigned addition, unlike ADD/ADC
        biscuit::GPR temp = rec.scratch();
        biscuit::GPR temp2 = rec.scratch();
        rec.zext(temp, result, size);
        rec.zext(temp2, result_2, size);
        as.SLTU(temp, temp, dst);
        as.SLTU(temp2, temp2, of);
        as.OR(of, temp, temp2);
        rec.popScratch();
        rec.popScratch();
    }

    rec.setGPR(&operands[0], result_2);
}

// The implementations of PEXT and PDEP are adapted from ZP7
// ZP7 (Zach's Peppy Parallel-Prefix-Popcountin' PEXT/PDEP Polyfill)
//
// Copyright (c) 2020 Zach Wegner
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
FAST_HANDLE(PEXT) {
    WARN_ONCE("This program uses PEXT");
    biscuit::GPR data = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    biscuit::GPR mask = rec.getGPR(&operands[2]);
    biscuit::GPR mask_temp = rec.scratch();
    biscuit::GPR neg2 = rec.scratch();
    biscuit::GPR bit = rec.scratch();
    biscuit::GPR data_temp = rec.scratch();
    biscuit::GPR andn_temp = rec.scratch();
    as.LI(neg2, -2);
    as.AND(data_temp, data, mask);
    as.NOT(mask_temp, mask);
    for (int i = 0; i < 6; i++) {
        int shift = 1 << i;
        if (i != 5) {
            as.CLMUL(bit, mask_temp, neg2);
            as.AND(mask_temp, mask_temp, bit);
        } else if (i == 5) {
            as.NEG(bit, mask_temp);
            as.SLLI(bit, bit, 1);
        } else {
            UNREACHABLE();
        }
        as.ANDN(andn_temp, data_temp, bit);
        as.AND(bit, data_temp, bit);
        as.SRLI(bit, bit, shift);
        as.OR(data_temp, bit, andn_temp);
    }
    rec.setGPR(&operands[0], data_temp);
}

FAST_HANDLE(PDEP) {
    WARN_ONCE("This program uses PDEP");
    biscuit::GPR data = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    biscuit::GPR mask = rec.getGPR(&operands[2]);
    biscuit::GPR mask_temp = rec.scratch();
    biscuit::GPR neg2 = rec.scratch();
    biscuit::GPR bit = rec.scratch();
    biscuit::GPR data_temp = data; // for the first iteration, avoid a mv
    biscuit::GPR andn_temp = rec.scratch();
    as.ADDI(sp, sp, -6 * (int)sizeof(u64));
    as.LI(neg2, -2);
    as.NOT(mask_temp, mask);
    for (int i = 0; i < 6; i++) {
        if (i != 5) {
            as.CLMUL(bit, mask_temp, neg2);
            as.AND(mask_temp, mask_temp, bit);
        } else if (i == 5) {
            as.NEG(bit, mask_temp);
            as.SLLI(bit, bit, 1);
        } else {
            UNREACHABLE();
        }
        as.SD(bit, i * sizeof(u64), sp);
    }
    for (int i = 5; i >= 0; i--) {
        int shift = 1 << i;
        as.LD(bit, i * sizeof(u64), sp);
        as.ANDN(andn_temp, data_temp, bit);
        as.SLLI(neg2, data_temp, shift);
        as.AND(neg2, neg2, bit);
        if (data_temp == data) {
            data_temp = rec.scratch();
        }
        as.OR(data_temp, neg2, andn_temp);
    }
    as.AND(data_temp, data_temp, mask);
    as.ADDI(sp, sp, 6 * (int)sizeof(u64));
    rec.setGPR(&operands[0], data_temp);
}

FAST_HANDLE(BZHI) {
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR index = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR max = rec.scratch();
    biscuit::GPR result = rec.scratch();
    biscuit::GPR neg_shift = rec.scratch();
    biscuit::Label no_zero;
    as.MV(result, src);
    as.ANDI(temp, index, 0xFF);
    as.LI(max, 63);
    as.BGT(temp, max, &no_zero);
    as.ANDI(temp, temp, 0x3F); // TODO: is this necessary?
    as.NEG(neg_shift, temp);
    as.SLL(result, result, neg_shift);
    as.SRL(result, result, neg_shift);
    as.CZERO_EQZ(result, result, temp); // if it's 0 we just clear the register
    as.Bind(&no_zero);
    rec.popScratch();
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.ANDI(temp, index, 0xFF);
        as.LI(max, operands[0].size - 1);
        as.SGTU(cf, temp, max);
    }
    rec.setGPR(&operands[0], result);
    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.SEQZ(zf, dst);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(dst, rec.zydisToSize(operands[0].size));
    }
    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }
}

static void BSR(Recompiler& rec, Assembler& as, biscuit::GPR result, biscuit::GPR src, int size) {
    if (size == 64) {
        as.CLZ(result, src);
        as.XORI(result, result, 63);
    } else if (size == 32) {
        as.CLZW(result, src);
        as.XORI(result, result, 31);
    } else if (size == 16) {
        as.SLLI(result, src, 16);
        as.CLZW(result, result);
        as.XORI(result, result, 15);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(BSR) {
    x86_ref_e dst_ref = rec.zydisToRef(operands[0].reg.value);
    u8 old_dst_width = rec.knownZextWidth(dst_ref);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    (void)dst; // must be loaded since conditional code follows
    biscuit::GPR zf = rec.flag(X86_REF_ZF);

    Label end;
    as.SEQZ(zf, src);
    as.BEQZ(src, &end);
    BSR(rec, as, result, src, instruction.operand_width);
    rec.setGPR(&operands[0], result, 8);

    as.Bind(&end);
    rec.markGPRJoin(dst_ref, old_dst_width);
}

FAST_HANDLE(LZCNT) {
    x86_ref_e dst_ref = rec.zydisToRef(operands[0].reg.value);
    biscuit::GPR dst = Allocations::allocatedGPR(dst_ref); // don't zext
    biscuit::GPR src;
    bool zexted = false;
    biscuit::GPR zexted_src = rec.scratch();
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // don't zext here
    } else {
        src = rec.getGPR(&operands[1]);
        zexted_src = src;
        zexted = true;
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        if (instruction.operand_width == 64) {
            as.SEQZ(cf, src);
        } else {
            if (!zexted) {
                rec.zext(zexted_src, src, rec.zydisToSize(instruction.operand_width));
                zexted = true;
            }
            as.SEQZ(cf, zexted_src);
        }
    }

    biscuit::GPR result;
    if (instruction.operand_width == 16) {
        result = rec.scratch();
        if (!zexted) {
            as.ZEXTH(zexted_src, src);
        }
        as.CLZW(result, zexted_src);
        as.ADDI(result, result, -16); // top 16 bits are zero in clzw
        rec.setGPR(&operands[0], result, 8);
    } else if (instruction.operand_width == 32 || instruction.operand_width == 64) {
        if (instruction.operand_width == 32) {
            as.CLZW(dst, src);
        } else {
            as.CLZ(dst, src);
        }
        result = dst;
        rec.setGPR(&operands[0], dst, 8);
    } else {
        UNREACHABLE();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.SEQZ(zf, result);
    }
}

static void POPCNT(Recompiler& rec, Assembler& as, biscuit::GPR result, biscuit::GPR src, int size) {
    // hardware CPOP (population count)
    if (size == 64) {
        as.CPOP(result, src);
    } else if (size == 32) {
        as.CPOPW(result, src);
    } else if (size == 16) {
        as.CPOPW(result, src);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(POPCNT) {
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR result = rec.scratch();

    POPCNT(rec, as, result, src, instruction.operand_width);

    rec.setGPR(&operands[0], result, 8);

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.SEQZ(zf, result);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.clearFlag(X86_REF_SF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        rec.clearFlag(X86_REF_AF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.clearFlag(X86_REF_CF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.clearFlag(X86_REF_PF);
    }
}

FAST_HANDLE(BSWAP) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR temp = rec.scratch();

    if (size == X86_SIZE_DWORD) {
        as.REV8(temp, dst);
        as.SRLI(dst, temp, 32);
    } else if (size == X86_SIZE_QWORD) {
        as.REV8(dst, dst);
    } else if (size == X86_SIZE_WORD) {
        // This is undefined as per the manual, but exists in GenshinImpact.exe
        WARN("BSWAP with word: %lx", rip);
        as.REV8(temp, dst);
        as.SRLI(temp, temp, 48);
        rec.setGPR(&operands[0], temp, 16);
        return;
    }

    rec.setGPR(&operands[0], dst, instruction.operand_width == 32 ? 32 : 64);
}

FAST_HANDLE(MOVBE) {
    x86_size_e size = rec.getSize(&operands[0]);
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR data;
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        data = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    } else {
        ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY);
        data = rec.getGPR(&operands[1]);
    }

    if (size == X86_SIZE_DWORD) {
        as.REV8(temp, data);
        as.SRLI(temp, temp, 32);
    } else if (size == X86_SIZE_QWORD) {
        as.REV8(temp, data);
    } else if (size == X86_SIZE_WORD) {
        as.REV8(temp, data);
        as.SRLI(temp, temp, 48);
    }

    rec.setGPR(&operands[0], temp, rec.getBitSize(size));
}

FAST_HANDLE(MOVLPS) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY);
        biscuit::Vec dst = rec.getVec(&operands[0]);
        biscuit::Vec src = rec.getVec(&operands[1]);

        rec.setVectorState(SEW::E64, 1);
        as.VMV(dst, src);

        rec.setVec(&operands[0], dst);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(MOVLPD) {
    fast_MOVLPS(rec, as, state);
}

FAST_HANDLE(MOVHLPS) {
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 1);
    as.VSLIDEDOWN(dst, src, 1);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(ROL) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && operands[1].imm.value.u == 0) {
        if (operands[0].size == 32 && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            rec.setGPR(&operands[0], rec.getGPR(&operands[0]));
        }
        return;
    }

    bool needs_flags = rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF);
    if ((operands[0].size == 32 || operands[0].size == 64) && !needs_flags) {
        biscuit::GPR dst;
        if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            dst = rec.getGPR(&operands[0], X86_SIZE_QWORD); // don't zext
        } else {
            dst = rec.getGPR(&operands[0]);
        }

        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            if (operands[0].size == 32) {
                biscuit::GPR result = rec.scratch();
                as.RORIW(result, dst, (32 - operands[1].imm.value.u) & 0x1F);
                rec.setGPR(&operands[0], result);
            } else {
                as.RORI(dst, dst, (64 - operands[1].imm.value.u) & 0x3F);
                rec.setGPR(&operands[0], dst);
            }
        } else if (operands[0].size == 32) {
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // we will mask it ourselves
            biscuit::GPR masked_src = rec.scratch();
            as.ANDI(masked_src, src, operands[0].size - 1);
            biscuit::GPR rotated = rec.scratch();
            as.ROLW(rotated, dst, masked_src);
            rec.setGPR(&operands[0], rotated);
        } else if (operands[0].size == 64) {
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // ROL will mask for us
            as.ROL(dst, dst, src);
            rec.setGPR(&operands[0], dst);
        } else {
            UNREACHABLE();
        }
    } else {
        x86_size_e size = rec.getSize(&operands[0]);
        biscuit::GPR dst = rec.getGPR(&operands[0]);
        biscuit::GPR src = rec.getGPR(&operands[1]);
        biscuit::GPR count = rec.scratch();

        Label zero_count;

        // TODO: optimize rotate with immediate to skip this check
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.ANDI(count, src, rec.getBitSize(size) == 64 ? 63 : 31);
        as.BEQZ(count, &zero_count);
        as.ANDI(count, count, rec.getBitSize(size) - 1);

        biscuit::GPR temp = rec.scratch();
        biscuit::GPR neg_count = rec.scratch();
        as.NEG(neg_count, count);
        as.ANDI(neg_count, neg_count, rec.getBitSize(size) - 1);
        as.SLL(temp, dst, count);
        as.SRL(neg_count, dst, neg_count);
        as.OR(dst, temp, neg_count);
        as.ANDI(cf, dst, 1);
        as.SRLI(of, dst, rec.getBitSize(size) - 1);
        as.ANDI(of, of, 1);
        as.XOR(of, of, cf);

        as.Bind(&zero_count);
        rec.setGPR(&operands[0], dst);
    }
}

FAST_HANDLE(ROR) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && operands[1].imm.value.u == 0) {
        if (operands[0].size == 32 && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            rec.setGPR(&operands[0], rec.getGPR(&operands[0]));
        }
        return;
    }

    bool needs_flags = rec.shouldEmitFlag(rip, X86_REF_CF) || rec.shouldEmitFlag(rip, X86_REF_OF);
    if ((operands[0].size == 32 || operands[0].size == 64) && !needs_flags) {
        biscuit::GPR dst;
        if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            dst = rec.getGPR(&operands[0], X86_SIZE_QWORD); // don't zext
        } else {
            dst = rec.getGPR(&operands[0]);
        }

        if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            if (operands[0].size == 32) {
                biscuit::GPR result = rec.scratch();
                as.RORIW(result, dst, operands[1].imm.value.u & 0x1F);
                rec.setGPR(&operands[0], result);
            } else {
                as.RORI(dst, dst, operands[1].imm.value.u & 0x3F);
                rec.setGPR(&operands[0], dst);
            }
        } else if (operands[0].size == 32) {
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // we will mask it ourselves
            biscuit::GPR masked_src = rec.scratch();
            as.ANDI(masked_src, src, operands[0].size - 1);
            biscuit::GPR rotated = rec.scratch();
            as.RORW(rotated, dst, masked_src);
            rec.setGPR(&operands[0], rotated);
        } else if (operands[0].size == 64) {
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD); // ROR will mask for us
            as.ROR(dst, dst, src);
            rec.setGPR(&operands[0], dst);
        } else {
            UNREACHABLE();
        }
    } else {
        x86_size_e size = rec.getSize(&operands[0]);
        biscuit::GPR dst = rec.getGPR(&operands[0]);
        biscuit::GPR src = rec.getGPR(&operands[1]);
        biscuit::GPR count = rec.scratch();

        Label zero_count;

        biscuit::GPR cf = rec.flag(X86_REF_CF);
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.ANDI(count, src, rec.getBitSize(size) == 64 ? 63 : 31);
        as.BEQZ(count, &zero_count);
        as.ANDI(count, count, rec.getBitSize(size) - 1);

        biscuit::GPR temp = rec.scratch();
        biscuit::GPR neg_count = rec.scratch();
        as.NEG(neg_count, count);
        as.ANDI(neg_count, neg_count, rec.getBitSize(size) - 1);
        as.SRL(temp, dst, count);
        as.SLL(neg_count, dst, neg_count);
        as.OR(dst, temp, neg_count);
        as.SRLI(cf, dst, rec.getBitSize(size) - 1);
        as.ANDI(cf, cf, 1);
        as.SRLI(of, dst, rec.getBitSize(size) - 2);
        as.ANDI(of, of, 1);
        as.XOR(of, of, cf);

        as.Bind(&zero_count);
        rec.setGPR(&operands[0], dst);
    }
}

FAST_HANDLE(PSLLDQ) {
    u8 imm = rec.getImmediate(&operands[1]);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec temp = rec.scratchVec();
    rec.setVectorState(SEW::E8, 16);
    if (imm > 15) {
        as.VXOR(temp, temp, temp);
    } else {
        as.VXOR(temp, temp, temp);
        as.VSLIDEUP(temp, dst, imm);
    }
    rec.setVec(&operands[0], temp);
}

FAST_HANDLE(PSRLDQ) {
    u8 imm = rec.getImmediate(&operands[1]);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec temp = rec.scratchVec();
    if (imm > 15) {
        rec.setVectorState(SEW::E8, 16);
        as.VXOR(temp, temp, temp);
    } else {
        if (Extensions::VLEN >= 256) {
            biscuit::Vec scratch = rec.scratchVec();
            rec.setVectorState(SEW::E64, 4);
            as.VXOR(scratch, scratch, scratch);
            rec.setVectorState(SEW::E8, 16);
            as.VMV(scratch, dst);
            dst = scratch;
        }
        rec.setVectorState(SEW::E8, 16);
        as.VSLIDEDOWN(temp, dst, imm);
    }
    rec.setVec(&operands[0], temp);
}

FAST_HANDLE(PSLLW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E16, 8);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 16) {
            as.VXOR(dst, dst, dst);
        } else {
            as.VSLL(dst, dst, val);
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec shifted = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(count, src); // for some reason, bits 0-63 need to be considered for the shift
        rec.setVectorState(SEW::E16, 8);
        // Make a mask to zero elements if shift is >= 16
        as.SLTIU(mask, count, 16);
        as.NEG(mask, mask);
        as.VSLL(shifted, dst, count);
        as.VAND(dst, shifted, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSLLQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E64, 2);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 64) {
            as.VXOR(dst, dst, dst);
        } else {
            if (val >= 32) {
                biscuit::GPR shift = rec.scratch();
                as.LI(shift, val);
                as.VSLL(dst, dst, shift);
            } else {
                as.VSLL(dst, dst, val);
            }
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        // Make a mask to zero elements if shift is >= 64
        as.VMV_XS(count, src);
        as.SLTIU(mask, count, 64);
        as.NEG(mask, mask);
        as.VSLL(dst, dst, count);
        as.VAND(dst, dst, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSLLD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E32, 4);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 32) {
            as.VXOR(dst, dst, dst);
        } else {
            as.VSLL(dst, dst, val);
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec shifted = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(count, src); // for some reason, bits 0-63 need to be considered for the shift
        rec.setVectorState(SEW::E32, 4);
        // Make a mask to zero elements if shift is >= 32
        as.SLTIU(mask, count, 32);
        as.NEG(mask, mask);
        as.VSLL(shifted, dst, count);
        as.VAND(dst, shifted, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSRLD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E32, 4);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 32) {
            as.VXOR(dst, dst, dst);
        } else {
            as.VSRL(dst, dst, val);
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec shifted = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(count, src); // for some reason, bits 0-63 need to be considered for the shift
        rec.setVectorState(SEW::E32, 4);
        // Make a mask to zero elements if shift is >= 32
        as.SLTIU(mask, count, 32);
        as.NEG(mask, mask);
        as.VSRL(shifted, dst, count);
        as.VAND(dst, shifted, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSRLW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E16, 8);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 16) {
            as.VXOR(dst, dst, dst);
        } else {
            as.VSRL(dst, dst, val);
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec shifted = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(count, src); // for some reason, bits 0-63 need to be considered for the shift
        rec.setVectorState(SEW::E16, 8);
        // Make a mask to zero elements if shift is >= 16
        as.SLTIU(mask, count, 16);
        as.NEG(mask, mask);
        as.VSRL(shifted, dst, count);
        as.VAND(dst, shifted, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSRLQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        rec.setVectorState(SEW::E64, 2);
        u8 val = rec.getImmediate(&operands[1]);
        if (val >= 64) {
            as.VXOR(dst, dst, dst);
        } else {
            if (val >= 32) {
                biscuit::GPR shift = rec.scratch();
                as.LI(shift, val);
                as.VSRL(dst, dst, shift);
            } else {
                as.VSRL(dst, dst, val);
            }
        }
        rec.setVec(&operands[0], dst);
    } else {
        biscuit::GPR count = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        // Make a mask to zero elements if shift is >= 64
        as.VMV_XS(count, src);
        as.SLTIU(mask, count, 64);
        as.NEG(mask, mask);
        as.VSRL(dst, dst, count);
        as.VAND(dst, dst, mask);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PSRAW) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        u8 val = rec.getImmediate(&operands[1]);
        if (val > 15)
            val = 15;
        as.LI(shift, val);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(shift, src);

        Label ok;
        biscuit::GPR max = rec.scratch();
        as.LI(max, 15);
        as.BLEU(shift, max, &ok);
        as.LI(shift, 15); // bigger than 15, set to 15
        as.Bind(&ok);
    }
    rec.setVectorState(SEW::E16, 8);
    as.VSRA(dst, dst, shift);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PSRAD) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        u8 val = rec.getImmediate(&operands[1]);
        if (val > 31)
            val = 31;
        as.LI(shift, val);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 2);
        as.VMV_XS(shift, src);

        Label ok;
        biscuit::GPR max = rec.scratch();
        as.LI(max, 31);
        as.BLTU(shift, max, &ok);
        as.LI(shift, 31); // bigger than 31, set to 31
        as.Bind(&ok);
    }
    rec.setVectorState(SEW::E32, 4);
    as.VSRA(dst, dst, shift);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MASKMOVDQU) {
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR address = rec.getGPR(X86_REF_RDI, address_width);
    biscuit::Vec data = rec.getVec(&operands[0]);
    biscuit::Vec mask = rec.getVec(&operands[1]);
    biscuit::GPR imm = rec.scratch();
    as.LI(imm, 0x7F);
    rec.setVectorState(SEW::E8, 16);
    as.VMSGTU(v0, mask, imm); // >= 0x80 -> bit 7 set in element
    as.VSE8(data, address, VecMask::Yes);
    rec.v0Modified();
}

FAST_HANDLE(MASKMOVQ) {
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR address = rec.getGPR(X86_REF_RDI, address_width);
    biscuit::Vec data = rec.getVec(&operands[0]);
    biscuit::Vec mask = rec.getVec(&operands[1]);
    biscuit::GPR imm = rec.scratch();
    as.LI(imm, 0x7F);
    rec.setVectorState(SEW::E8, 8);
    as.VMSGTU(v0, mask, imm); // >= 0x80 -> bit 7 set in element
    as.VSE8(data, address, VecMask::Yes);
    rec.v0Modified();
}

FAST_HANDLE(SFENCE) {
    as.FENCE(FenceOrder::RW, FenceOrder::RW); // just make a full fence for now, TODO: we can optimize this some day
}

FAST_HANDLE(LFENCE) {
    as.FENCE(FenceOrder::RW, FenceOrder::RW); // just make a full fence for now, TODO: we can optimize this some day
}

FAST_HANDLE(MFENCE) {
    as.FENCE(FenceOrder::RW, FenceOrder::RW); // just make a full fence for now, TODO: we can optimize this some day
}

FAST_HANDLE(MOVSX) {
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        i64 imm;
        biscuit::GPR dst = operands[0].size == 16 ? rec.scratch() : Allocations::allocatedGPR(rec.zydisToRef(operands[0].reg.value));
        biscuit::GPR address = rec.leaOffset(&operands[1], imm);
        switch (operands[1].size) {
        case 8: {
            as.LB(dst, imm, address);
            break;
        }
        case 16: {
            as.LH(dst, imm, address);
            break;
        }
        case 32: {
            as.LW(dst, imm, address);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        if (rec.needsTsoFence()) {
            as.FENCE(FenceOrder::R, FenceOrder::RW);
        }
        rec.setGPR(&operands[0], dst);
    } else {
        biscuit::GPR result = rec.scratch();
        biscuit::GPR src = rec.getGPR(&operands[1]);
        x86_size_e size = rec.getSize(&operands[1]);

        switch (size) {
        case X86_SIZE_BYTE:
        case X86_SIZE_BYTE_HIGH: {
            rec.sextb(result, src);
            break;
        }
        case X86_SIZE_WORD: {
            rec.sexth(result, src);
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }

        rec.setGPR(&operands[0], result);
    }
}

static void COMIS(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew) {
    // If it's lhs < rhs, ZF remains 0 and CF gets set to 1
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR sf = rec.flag(X86_REF_SF);
    biscuit::GPR of = rec.flag(X86_REF_OF);
    bool emit_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool emit_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool emit_pf = rec.shouldEmitFlag(rip, X86_REF_PF);

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        as.SB(x0, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        as.LI(of, 0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        as.LI(sf, 0);
    }

    // Branch-less way to compute this
    // Explanation:
    // We calculate if either is NaN and OR cf and zf. If either is NaN they are all set to 1's so that makes sense
    // If it's lhs > rhs, cf pf zf are zero. So they retain their default value because
    // - FLT operates on CF, it will be false if it's greater than
    // - FEQ operates on ZF, it will be false if it's greater than
    // If it's lhs == rhs, ZF gets set to 1 and CF remains 0
    biscuit::Vec vlhs = rec.getVec(&operands[0]);
    biscuit::FPR lhs = rec.scratchFPR();
    biscuit::FPR rhs;

    rec.setVectorState(sew, 1);
    as.VFMV_FS(lhs, vlhs);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        rhs = rec.getElementFPR(&operands[1], sew == SEW::E32 ? X86_SIZE_DWORD : X86_SIZE_QWORD, 0);
    } else {
        biscuit::Vec vrhs = rec.getVec(&operands[1]);
        rhs = rec.scratchFPR();
        as.VFMV_FS(rhs, vrhs);
    }

    biscuit::GPR nan_bit = rec.scratch();
    biscuit::GPR temp = rec.scratch();

    if (sew == SEW::E32) {
        if (emit_zf)
            as.FEQ_S(zf, lhs, rhs);
        as.FEQ_S(temp, lhs, lhs);
        as.FEQ_S(nan_bit, rhs, rhs);
    } else {
        if (emit_zf)
            as.FEQ_D(zf, lhs, rhs);
        as.FEQ_D(temp, lhs, lhs);
        as.FEQ_D(nan_bit, rhs, rhs);
    }

    if (emit_cf) {
        if (sew == SEW::E32) {
            as.FLT_S(cf, lhs, rhs);
        } else {
            as.FLT_D(cf, lhs, rhs);
        }
    }

    // Combine the NaN-ness of both operands into the NaN bit
    as.AND(nan_bit, nan_bit, temp);
    as.XORI(nan_bit, nan_bit, 1);

    if (emit_pf) {
        as.SB(nan_bit, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    }

    // If the NaN bit is set we also overwrite the value of cf and zf with 1
    if (emit_cf)
        as.OR(cf, cf, nan_bit);
    if (emit_zf)
        as.OR(zf, zf, nan_bit);
}

FAST_HANDLE(COMISD) {
    COMIS(rec, rip, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(UCOMISD) {
    COMIS(rec, rip, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(COMISS) {
    COMIS(rec, rip, as, instruction, operands, SEW::E32);
}

FAST_HANDLE(UCOMISS) {
    COMIS(rec, rip, as, instruction, operands, SEW::E32);
}

static void PINSR(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, SEW sew, u8 imm) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src_vec;

    if (imm == 0) {
        // If inserting to element 0 we can save some instructions
        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            biscuit::GPR address = rec.lea(&operands[1], false);
            rec.readMemory(dst, address, operands[1].size);
        } else {
            biscuit::GPR reg = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            rec.setVectorState(sew, 1);
            as.VMV_SX(dst, reg);
        }
        rec.setVec(&operands[0], dst);
    } else {
        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            src_vec = rec.getVec(&operands[1]);
        } else {
            rec.setVectorState(sew, imm + 1);
            src_vec = rec.scratchVec();
            biscuit::GPR src = rec.getGPR(&operands[1], X86_SIZE_QWORD);
            as.VMV_SX(src_vec, src);
        }
        rec.setVectorState(sew, imm + 1);
        as.VSLIDEUP(dst, src_vec, imm);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(PINSRB) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b1111;
    PINSR(rec, as, operands, SEW::E8, imm);
}

FAST_HANDLE(PINSRW) {
    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    u8 imm = rec.getImmediate(&operands[2]) & (is_mmx ? 0b11 : 0b111);
    PINSR(rec, as, operands, SEW::E16, imm);
}

FAST_HANDLE(PINSRD) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b11;
    PINSR(rec, as, operands, SEW::E32, imm);
}

FAST_HANDLE(PINSRQ) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b1;
    PINSR(rec, as, operands, SEW::E64, imm);
}

FAST_HANDLE(PEXTRB) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b1111;
    biscuit::Vec temp = rec.scratchVec();
    biscuit::GPR result = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E8, 16);
    as.VSLIDEDOWN(temp, src, imm);
    as.VMV_XS(result, temp);
    rec.zext(result, result, X86_SIZE_BYTE);

    rec.setGPR(&operands[0], result, 8);
}

FAST_HANDLE(PEXTRW) {
    bool is_mmx = operands[1].reg.value >= ZYDIS_REGISTER_MM0 && operands[1].reg.value <= ZYDIS_REGISTER_MM7;
    u8 imm = rec.getImmediate(&operands[2]) & (is_mmx ? 0b11 : 0b111);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::GPR result = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E16, 8);
    as.VSLIDEDOWN(temp, src, imm);
    as.VMV_XS(result, temp);
    rec.zext(result, result, X86_SIZE_WORD);

    rec.setGPR(&operands[0], result, 16);
}

FAST_HANDLE(PEXTRD) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR result = rec.scratch();
    u8 imm = rec.getImmediate(&operands[2]) & 0b11;

    rec.setVectorState(SEW::E32, 4);
    as.VSLIDEDOWN(temp, src, imm);
    as.VMV_XS(result, temp);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(PEXTRQ) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR result = rec.scratch();
    u8 imm = rec.getImmediate(&operands[2]) & 0b1;

    rec.setVectorState(SEW::E64, 2);
    as.VSLIDEDOWN(temp, src, imm);
    as.VMV_XS(result, temp);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(CMPXCHG_lock) {
    u8 old_rax_width = rec.knownZextWidth(X86_REF_RAX);
    x86_size_e size = rec.zydisToSize(instruction.operand_width);
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, size);
    biscuit::GPR dst = rec.scratch();

    switch (size) {
    case X86_SIZE_BYTE: {
        if (Extensions::Zacas && Extensions::Zabha) {
            // TODO: use AMOCAS here when we get to that point
            UNREACHABLE();
        } else {
            /*
                andi    a6, a0, -4
                slli    a0, a0, 3
                li      a4, 255
                sllw    a4, a4, a0
                sllw    a1, a1, a0
                sllw    a2, a2, a0
        .LBB0_1:
                lr.w.aqrl       a5, (a6)
                and     a3, a5, a4
                bne     a3, a1, .LBB0_3
                xor     a3, a5, a2
                and     a3, a3, a4
                xor     a3, a3, a5
                sc.w.rl a3, a3, (a6)
                bnez    a3, .LBB0_1
        .LBB0_3:
                srlw    a0, a5, a0
                zext.b  a0, a0
            */

            biscuit::GPR masked = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            biscuit::GPR temp = rec.scratch();

            biscuit::GPR rax_shifted = rec.flag(X86_REF_CF);
            biscuit::GPR src_shifted = rec.flag(X86_REF_ZF);

            as.ANDI(masked, address, -4);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFF);
            as.SLLW(mask, mask, address);
            as.SLLW(src_shifted, src, address);
            as.SLLW(rax_shifted, rax, address);

            biscuit::Label loop, not_equal;
            as.Bind(&loop);
            as.LR_W(Ordering::AQRL, dst, masked);
            as.AND(temp, dst, mask);
            as.BNE(temp, rax_shifted, &not_equal);
            as.XOR(temp, dst, src_shifted);
            as.AND(temp, temp, mask);
            as.XOR(temp, temp, dst);
            as.SC_W(Ordering::AQRL, temp, temp, masked);
            as.BNEZ(temp, &loop);
            as.Bind(&not_equal);
            as.SRLW(dst, dst, address);
            as.ANDI(dst, dst, 0xFF);

            as.MV(rax_shifted, x0);
            as.MV(src_shifted, x0);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
        }
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_WORD: {
        if (Extensions::Zacas && Extensions::Zabha && false) {
            // TODO: use AMOCAS here when we get to that point
            UNREACHABLE();
        } else {
            biscuit::Label aligned, end, not_equal;
            biscuit::GPR masked = rec.scratch();
            biscuit::GPR temp = rec.scratch();
            biscuit::GPR mask = rec.scratch();
            // If it's at end of qword we can't handle it
            as.ANDI(masked, address, 0b111);
            as.LI(temp, 0b111);
            as.BNE(masked, temp, &aligned);

            rec.callPointer(offsetof(ThreadState, felix86_crash_and_burn));
            as.C_UNDEF();
            as.C_UNDEF();

            as.Bind(&aligned);
            biscuit::Label loop;

            biscuit::GPR mask_shifted = rec.flag(X86_REF_SF);
            biscuit::GPR rax_shifted = rec.flag(X86_REF_CF);
            biscuit::GPR src_shifted = rec.flag(X86_REF_ZF);

            as.ANDI(masked, address, -8);
            as.SLLI(address, address, 3);
            as.LI(mask, 0xFFFF);
            as.SLL(rax_shifted, rax, address);
            as.SLL(mask_shifted, mask, address);
            as.SLL(src_shifted, src, address);

            as.Bind(&loop);
            as.LR_D(Ordering::AQRL, dst, masked);
            as.AND(temp, dst, mask_shifted);
            as.BNE(temp, rax_shifted, &not_equal);
            as.XOR(temp, dst, src_shifted);
            as.AND(temp, temp, mask_shifted);
            as.XOR(temp, temp, dst);
            as.SC_D(Ordering::AQRL, temp, temp, masked);
            as.BNEZ(temp, &loop);
            as.Bind(&not_equal);
            as.SRL(dst, dst, address);
            as.AND(dst, dst, mask);

            as.MV(mask_shifted, x0);
            as.MV(rax_shifted, x0);
            as.MV(src_shifted, x0);

            rec.popScratch();
            rec.popScratch();
            rec.popScratch();
        }
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_DWORD: {
        if (Extensions::Zacas) {
            as.MV(dst, rax);
            as.AMOCAS_W(Ordering::AQRL, dst, src, address);
            rec.zext(dst, dst, X86_SIZE_DWORD);
            WARN_ONCE("Zacas & CMPXCHG, untested");
        } else {
            biscuit::Label not_equal;
            biscuit::Label start;
            biscuit::Label end;
            biscuit::GPR masked = rec.scratch();
            biscuit::GPR scratch = rec.scratch();
            as.ANDI(masked, address, 0b11);
            as.BEQZ(masked, &start);

            // If the address is not aligned, we can't use LR.D
            // Which means we also can't be technically correct atomically
            // Use LR.D/SC.D on the aligned address anyway to at least have a little bit of guarantee
            biscuit::Label loop_unaligned;
            as.ANDI(masked, address, ~0b11);
            as.Bind(&loop_unaligned);
            as.FENCETSO();
            as.LWU(dst, 0, address);
            as.LR_W(Ordering::AQRL, scratch, masked);
            // We do the comparison on the load from the unaligned address, obviously
            as.BNE(dst, rax, &end);
            // If any of the bytes we can see with the aligned address are changed we retry
            // Of course this isn't actually atomic (we'd need hardware unaligned atomics support for that)
            // but it's better than nothing
            as.SC_W(Ordering::AQRL, scratch, scratch, masked); // Write the same thing we just loaded in scratch
            as.BNEZ(scratch, &loop_unaligned);
            as.SW(src, 0, address);
            as.FENCETSO();

            as.J(&end);

            as.Bind(&start);
            as.LR_W(Ordering::AQRL, dst, address);
            as.SLLI(dst, dst, 32); // LR sign extends
            as.SRLI(dst, dst, 32); // using ZEXT.W inside LR/SC sequence is not permitted
            as.BNE(dst, rax, &not_equal);
            as.SC_W(Ordering::AQRL, scratch, src, address);
            as.BNEZ(scratch, &start);
            as.Bind(&not_equal);
            rec.popScratch();
            rec.popScratch();

            as.Bind(&end);
        }
        rec.setLockHandled();
        break;
    }
    case X86_SIZE_QWORD: {
        if (Extensions::Zacas) {
            as.MV(dst, rax);
            as.AMOCAS_D(Ordering::AQRL, dst, src, address); // TODO: unaligned support
            WARN_ONCE("Zacas & CMPXCHG, untested");
        } else {
            biscuit::Label unaligned, end;
            biscuit::GPR masked = rec.scratch();
            biscuit::GPR scratch = rec.scratch();
            as.ANDI(masked, address, 0b111);
            as.BNEZ(masked, &unaligned);

            // TODO: reverse these so the common case is aligned and uncommon has to jump to end
            biscuit::Label not_equal;
            biscuit::Label start;
            as.Bind(&start);
            as.LR_D(Ordering::AQRL, dst, address);
            as.BNE(dst, rax, &not_equal);
            as.SC_D(Ordering::AQRL, scratch, src, address);
            as.BNEZ(scratch, &start);
            as.Bind(&not_equal);
            as.J(&end);

            as.Bind(&unaligned);
            // If the address is not aligned, we can't use LR.D
            // Which means we also can't be technically correct atomically
            // Use LR.D/SC.D on the aligned address anyway to at least have a little bit of guarantee
            biscuit::Label not_equal_unaligned;
            biscuit::Label loop_unaligned;
            as.ANDI(masked, address, ~0b111);
            as.Bind(&loop_unaligned);
            as.LD(dst, 0, address);
            as.LR_D(Ordering::AQRL, scratch, masked);
            // We do the comparison on the load from the unaligned address, obviously
            as.BNE(dst, rax, &not_equal_unaligned);
            // If any of the bytes we can see with the aligned address are changed we retry
            // Of course this isn't actually atomic (we'd need hardware unaligned atomics support for that)
            // but it's better than nothing
            as.SC_D(Ordering::AQRL, scratch, scratch, masked); // Write the same thing we just loaded in scratch
            as.BNEZ(scratch, &loop_unaligned);
            as.SD(src, 0, address);

            as.Bind(&not_equal_unaligned);
            as.Bind(&end);

            rec.popScratch();
            rec.popScratch();
        }
        rec.setLockHandled();
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    biscuit::GPR result = rec.scratch();
    as.SUB(result, rax, dst);

    SetCmpFlags(rip, rec, as, rax, dst, result, size);

    Label dont_set;
    as.BEQZ(result, &dont_set);

    rec.setGPR(X86_REF_RAX, size, dst);

    as.Bind(&dont_set);
    rec.markGPRJoin(X86_REF_RAX, old_rax_width);
}

FAST_HANDLE(CMPXCHG) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        return fast_CMPXCHG_lock(rec, as, state);
    }

    x86_ref_e dst_ref = rec.zydisToRef(operands[0].reg.value);
    u8 old_rax_width = rec.knownZextWidth(X86_REF_RAX);
    u8 old_dst_width = rec.knownZextWidth(dst_ref);
    x86_size_e size = rec.zydisToSize(instruction.operand_width);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR rax = rec.getGPR(X86_REF_RAX, size);

    Label end, equal;

    biscuit::GPR result = rec.scratch();

    as.SUB(result, rax, dst);

    SetCmpFlags(rip, rec, as, rax, dst, result, size);

    as.BEQ(dst, rax, &equal);

    // Not equal
    rec.setGPR(X86_REF_RAX, size, dst);
    as.J(&end);

    as.Bind(&equal);
    rec.setGPR(&operands[0], src);

    as.Bind(&end);
    rec.markGPRJoin(X86_REF_RAX, old_rax_width);
    rec.markGPRJoin(dst_ref, old_dst_width);
}

static void SCALAR(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen,
                   void (Assembler::*func)(Vec, Vec, Vec, VecMask)) {
    if (Extensions::Zicclsm) {
        // Perform loads as the vector state of the operation
        rec.setVectorState(sew, vlen);
    }
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    (as.*func)(dst, dst, src, VecMask::No);
    rec.setVec(&operands[0], dst);
}

static void SCALAR(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen,
                   void (Assembler::*func)(Vec, Vec, VecMask)) {
    if (Extensions::Zicclsm) {
        // Perform loads as the vector state of the operation
        rec.setVectorState(sew, vlen);
    }
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vlen);
    (as.*func)(dst, src, VecMask::No);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(EMMS) {
    rec.flushX87();
    // Set FPU tag word to empty
    // Since our internal tag word is abridged, we use zeroes for empty
    as.SB(x0, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
    rec.setTOP(x0);
    rec.switchToX87();
}

FAST_HANDLE(DIVSS) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E32, 1, &Assembler::VFDIV);
}

FAST_HANDLE(DIVSD) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E64, 1, &Assembler::VFDIV);
}

FAST_HANDLE(ADDSS) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E32, 1, &Assembler::VFADD);
}

FAST_HANDLE(ADDSD) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E64, 1, &Assembler::VFADD);
}

FAST_HANDLE(SUBSS) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E32, 1, &Assembler::VFSUB);
}

FAST_HANDLE(SUBSD) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E64, 1, &Assembler::VFSUB);
}

FAST_HANDLE(MULSS) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E32, 1, &Assembler::VFMUL);
}

FAST_HANDLE(MULSD) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E64, 1, &Assembler::VFMUL);
}

FAST_HANDLE(MINSS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 1);
    as.VMFLT(v0, dst, src);
    as.VMERGE(dst, src, dst);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MINSD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 1);
    as.VMFLT(v0, dst, src);
    as.VMERGE(dst, src, dst);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MAXSS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 1);
    as.VMFLT(v0, src, dst);
    as.VMERGE(dst, src, dst);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MAXSD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 1);
    as.VMFLT(v0, src, dst);
    as.VMERGE(dst, src, dst);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTSI2SD) {
    x86_size_e gpr_size = rec.getSize(&operands[1]);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::FPR temp = rec.scratchFPR();

    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_D_W(temp, src);
        rec.setVectorState(SEW::E64, 1);
        as.VFMV_SF(dst, temp);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_D_L(temp, src);
        rec.setVectorState(SEW::E64, 1);
        as.VFMV_SF(dst, temp);
    } else {
        UNREACHABLE();
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTSI2SS) {
    x86_size_e gpr_size = rec.getSize(&operands[1]);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::FPR temp = rec.scratchFPR();

    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_S_W(temp, src);
        rec.setVectorState(SEW::E32, 1);
        as.VFMV_SF(dst, temp);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_S_L(temp, src);
        rec.setVectorState(SEW::E32, 1);
        as.VFMV_SF(dst, temp);
    } else {
        UNREACHABLE();
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTTSS2SI) {
    x86_size_e gpr_size = rec.getSize(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::FPR src_f = rec.scratchFPR();
    biscuit::GPR dst = rec.getGPR(&operands[0]);

    rec.setVectorState(SEW::E32, 1);
    as.VFMV_FS(src_f, src);
    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_W_S(dst, src_f, RMode::RTZ);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_L_S(dst, src_f, RMode::RTZ);
    } else {
        UNREACHABLE();
    }

    if (!g_config.unsafe_math) {
        CVT_indefiniteCheck(rec, as, gpr_size, dst, X86_SIZE_DWORD, src_f, RMode::RTZ);
    }

    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(CVTTSD2SI) {
    x86_size_e gpr_size = rec.getSize(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::FPR src_d = rec.scratchFPR();

    rec.setVectorState(SEW::E64, 1);
    as.VFMV_FS(src_d, src);
    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_W_D(dst, src_d, RMode::RTZ);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_L_D(dst, src_d, RMode::RTZ);
    } else {
        UNREACHABLE();
    }

    if (!g_config.unsafe_math) {
        CVT_indefiniteCheck(rec, as, gpr_size, dst, X86_SIZE_QWORD, src_d, RMode::RTZ);
    }

    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(CVTPD2PS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 2, LMUL::MF2);
    as.VFNCVT_F_F(dst, src);
    rec.setVectorState(SEW::E32, 4);
    as.VMV(v0, 0b1100);
    as.VMERGE(dst, dst, 0);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(CVTPS2PD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec result = dst != src ? dst : rec.scratchVec();
    rec.setVectorState(SEW::E32, 2, LMUL::MF2);
    as.VFWCVT_F_F(result, src);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(CVTTPS2DQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 4);
    as.VFCVT_RTZ_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, 4, RMode::RTZ);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPS2DQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 4);
    as.VFCVT_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, 4);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTTPD2DQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFNCVT_RTZ_X_F(dst, src);
    rec.v0Modified();
    rec.setVectorState(SEW::E32, 4);
    as.VMV(v0, 0b1100);
    as.VAND(dst, dst, 0, VecMask::Yes);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_QWORD, src, 2, RMode::RTZ);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPD2DQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFNCVT_X_F(dst, src);
    rec.v0Modified();
    rec.setVectorState(SEW::E32, 4);
    as.VMV(v0, 0b1100);
    as.VAND(dst, dst, 0, VecMask::Yes);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_QWORD, src, 2);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPI2PD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 2, LMUL::MF2);
    as.VFWCVT_F_X(dst, src);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPD2PI) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 2, LMUL::MF2);
    as.VFNCVT_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_QWORD, src, 2);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTTPD2PI) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 2, LMUL::MF2);
    as.VFNCVT_RTZ_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_QWORD, src, 2, RMode::RTZ);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPI2PS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 2);
    as.VFCVT_F_X(dst, src);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTPS2PI) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 2);
    as.VFCVT_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, 2);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTTPS2PI) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;

    rec.setVectorState(SEW::E32, 2);
    as.VFCVT_RTZ_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, 2, RMode::RTZ);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(XLAT) {
    if (!MODE32) {
        biscuit::GPR rbx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
        biscuit::GPR al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
        biscuit::GPR address = rec.scratch();
        biscuit::GPR dest = rec.scratch();
        ZydisRegister seg = operands[0].mem.segment;
        biscuit::GPR segment = rec.scratch();
        WARN("XLAT in 64-bit mode?");
        as.ADD(address, rbx, al);
        switch (seg) {
        case ZYDIS_REGISTER_FS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.fsbase), X86_SIZE_QWORD);
            as.ADD(address, address, segment);
            break;
        }
        case ZYDIS_REGISTER_GS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.gsbase), X86_SIZE_QWORD);
            as.ADD(address, address, segment);
            break;
        }
        case ZYDIS_REGISTER_DS: {
            // Do nothing
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        rec.readMemory(dest, address, 0, X86_SIZE_BYTE);
        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, dest, 8);
    } else {
        ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
        ZydisRegister seg = operands[0].mem.segment;
        biscuit::GPR segment = rec.scratch();
        switch (seg) {
        case ZYDIS_REGISTER_FS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.fsbase), X86_SIZE_QWORD);
            break;
        }
        case ZYDIS_REGISTER_GS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.gsbase), X86_SIZE_QWORD);
            break;
        }
        case ZYDIS_REGISTER_DS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.dsbase), X86_SIZE_QWORD);
            break;
        }
        case ZYDIS_REGISTER_ES: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.esbase), X86_SIZE_QWORD);
            break;
        }
        case ZYDIS_REGISTER_SS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.ssbase), X86_SIZE_QWORD);
            break;
        }
        case ZYDIS_REGISTER_CS: {
            rec.readMemory(segment, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.csbase), X86_SIZE_QWORD);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }

        biscuit::GPR ebx = rec.getGPR(operands[0].mem.base);
        biscuit::GPR al = rec.getGPR(X86_REF_RAX, X86_SIZE_BYTE);
        biscuit::GPR address = rec.scratch();
        biscuit::GPR dest = rec.scratch();
        as.ADD(address, ebx, al);
        as.ADD(address, address, segment);
        as.ZEXTW(address, address);
        rec.readMemory(dest, address, 0, X86_SIZE_BYTE);
        rec.setGPR(X86_REF_RAX, X86_SIZE_BYTE, dest, 8);
    }
}

FAST_HANDLE(SMSW) {
    u32 immediate = (1 << 31) | (1 << 18) | (1 << 16) | (1 << 5) | (1 << 4) | (1 << 1) | (1 << 0);
    biscuit::GPR data = rec.scratch();
    as.LI(data, immediate);
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size == 32) {
        // Don't extend top bits
        biscuit::GPR reg = rec.getGPR(&operands[0], X86_SIZE_QWORD);
        as.SRLI(reg, reg, 32);
        as.SLLI(reg, reg, 32);
        as.OR(reg, reg, data);
        rec.setGPR(rec.zydisToRef(operands[0].reg.value), X86_SIZE_QWORD, reg);
    } else {
        rec.setGPR(&operands[0], data, 32);
    }
}

FAST_HANDLE(MOVQ2DQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(dst, 0);
    rec.setVectorState(SEW::E64, 1);
    as.VMV(dst, src);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MOVDQ2Q) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 1);
    as.VMV(dst, src);

    rec.setVec(&operands[0], dst);
}

static void bad_getbv(u64 xcr) {
    ERROR("Bad XCR: %lu", xcr);
}

FAST_HANDLE(XGETBV) {
    biscuit::Label is_zero;
    biscuit::GPR scratch = rec.scratch();
    biscuit::GPR ecx = rec.getGPR(X86_REF_RCX, X86_SIZE_DWORD);
    as.BEQZ(ecx, &is_zero);
    as.MV(a0, ecx);
    as.LI(scratch, (u64)bad_getbv);
    as.JALR(scratch);
    as.C_UNDEF();
    as.C_UNDEF();
    as.Bind(&is_zero);
    as.LI(scratch, get_xfeature_enabled_mask());
    rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, scratch, 32);
    rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, x0, 8);
}

FAST_HANDLE(MOVSS) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        biscuit::Vec dst = rec.getVec(&operands[0]);
        if (Extensions::Zicclsm && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            biscuit::GPR address = rec.lea(&operands[1], false);
            rec.setVectorState(SEW::E64, 2);
            as.VMV(dst, 0);
            as.VLE16(dst, address);
            rec.setVec(&operands[0], dst);
            return;
        }

        biscuit::Vec src = rec.getVec(&operands[1]);
        if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            rec.setVectorState(SEW::E64, 2);
            as.VMV(dst, 0);
        }
        rec.setVectorState(SEW::E32, 1);
        as.VMV(dst, src);
        rec.setVec(&operands[0], dst);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(CVTSS2SI) {
    x86_size_e gpr_size = rec.getSize(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::FPR src_f = rec.scratchFPR();
    biscuit::GPR dst = rec.getGPR(&operands[0]);

    rec.setVectorState(SEW::E32, 1);
    as.VFMV_FS(src_f, src);
    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_W_S(dst, src_f);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_L_S(dst, src_f);
    } else {
        UNREACHABLE();
    }

    if (!g_config.unsafe_math) {
        CVT_indefiniteCheck(rec, as, gpr_size, dst, X86_SIZE_DWORD, src_f);
    }

    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(CVTSD2SI) {
    x86_size_e gpr_size = rec.getSize(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::FPR src_f = rec.scratchFPR();

    rec.setVectorState(SEW::E64, 1);
    if (gpr_size == X86_SIZE_DWORD) {
        as.VFMV_FS(src_f, src);
        as.FCVT_W_D(dst, src_f);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.VFMV_FS(src_f, src);
        as.FCVT_L_D(dst, src_f);
    } else {
        UNREACHABLE();
    }

    if (!g_config.unsafe_math) {
        CVT_indefiniteCheck(rec, as, gpr_size, dst, X86_SIZE_QWORD, src_f);
    }

    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(CVTSS2SD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 1, LMUL::MF2);

    if (dst == src) {
        biscuit::Vec temp = rec.scratchVec();
        as.VMV1R(temp, dst);
        src = temp;
    }

    as.VFWCVT_F_F(dst, src);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CVTSD2SS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 1, LMUL::MF2);

    if (dst == src) {
        biscuit::Vec temp = rec.scratchVec();
        as.VMV1R(temp, dst);
        src = temp;
    }

    as.VFNCVT_F_F(dst, src);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SQRTSS) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E32, 1, &Assembler::VFSQRT);
}

FAST_HANDLE(SQRTSD) {
    SCALAR(rec, rip, as, instruction, operands, SEW::E64, 1, &Assembler::VFSQRT);
}

FAST_HANDLE(RCPSS) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 1);
    if (Extensions::Zfa) {
        biscuit::FPR one = rec.scratchFPR();
        as.FLI_S(one, 1.0);
        as.VFMV_SF(temp, one);
    } else {
        biscuit::GPR ones = rec.scratch();
        as.LI(ones, 0x3F800000);
        as.VMV(temp, ones);
    }
    as.VFDIV(dst, temp, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(RSQRTSS) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 1);
    biscuit::GPR ones = rec.scratch();
    as.LI(ones, 0x3F800000);
    as.VMV(temp, ones);
    as.VFSQRT(temp2, src);
    as.VFDIV(dst, temp, temp2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(MOVLHPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    if (dst == src) { // VSLIDEUP dst/src overlap limitations
        src = rec.scratchVec();
        as.VMV(src, dst);
    }

    as.VSLIDEUP(dst, src, 1);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(ADDSUBPS) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VMV(v0, 0b1010);
    as.VFSUB(result, dst, src);
    as.VFADD(result, dst, src, VecMask::Yes);
    rec.setVec(&operands[0], result);
    rec.v0Modified();
}

FAST_HANDLE(ADDSUBPD) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 2);
    as.VMV(v0, 0b10);
    as.VFSUB(result, dst, src);
    as.VFADD(result, dst, src, VecMask::Yes);
    rec.setVec(&operands[0], result);
    rec.v0Modified();
}

FAST_HANDLE(HADDPD) {
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(result1, 0);
    as.VMV(result2, 0);
    as.VFREDUSUM(result1, src, result1);
    as.VFREDUSUM(result2, dst, result2);
    as.VSLIDEUP(result2, result1, 1);

    rec.setVec(&operands[0], result2);
}

FAST_HANDLE(HSUBPD) {
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec src_neg = rec.scratchVec();
    biscuit::Vec dst_neg = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(src_neg, src);
    as.VMV(dst_neg, dst);
    as.VMV(v0, 0b10);
    as.VFNEG(src_neg, src_neg, VecMask::Yes);
    as.VFNEG(dst_neg, dst_neg, VecMask::Yes);
    as.VMV(result1, 0);
    as.VMV(result2, 0);
    as.VFREDUSUM(result1, src_neg, result1);
    as.VFREDUSUM(result2, dst_neg, result2);
    as.VSLIDEUP(result2, result1, 1);

    rec.setVec(&operands[0], result2);
    rec.v0Modified();
}

FAST_HANDLE(HADDPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    biscuit::Vec dst_down = rec.scratchVec();
    biscuit::Vec src_down = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec compress1 = rec.scratchVec();
    biscuit::Vec compress2 = rec.scratchVec();

    rec.setVectorState(SEW::E32, 4);
    as.VSLIDEDOWN(dst_down, dst, 1);
    as.VSLIDEDOWN(src_down, src, 1);
    as.VFADD(result1, dst, dst_down);
    as.VFADD(result2, src, src_down);
    // result1 and result2 have the elements we need in the 0th and 2nd position
    as.VMV(v0, 0b0101);
    as.VCOMPRESS(compress1, result1, v0);
    as.VCOMPRESS(compress2, result2, v0);
    as.VSLIDEUP(compress1, compress2, 2);

    rec.setVec(&operands[0], compress1);
    rec.v0Modified();
}

FAST_HANDLE(HSUBPS) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    biscuit::Vec dst_down = rec.scratchVec();
    biscuit::Vec src_down = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec compress1 = rec.scratchVec();
    biscuit::Vec compress2 = rec.scratchVec();

    rec.setVectorState(SEW::E32, 4);
    as.VSLIDEDOWN(dst_down, dst, 1);
    as.VSLIDEDOWN(src_down, src, 1);
    as.VFSUB(result1, dst, dst_down);
    as.VFSUB(result2, src, src_down);
    // result1 and result2 have the elements we need in the 0th and 2nd position
    as.VMV(v0, 0b0101);
    as.VCOMPRESS(compress1, result1, v0);
    as.VCOMPRESS(compress2, result2, v0);
    as.VSLIDEUP(compress1, compress2, 2);

    rec.setVec(&operands[0], compress1);
    rec.v0Modified();
}

FAST_HANDLE(LDDQU) {
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVec(&operands[0], src);
}

static void PSIGN(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vl) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, vl);

    as.VMSLT(v0, src, x0);
    as.VMV(result, dst);
    as.VRSUB(result, dst, x0, VecMask::Yes);
    as.VMSEQ(v0, src, x0);
    as.VXOR(result, result, result, VecMask::Yes);

    rec.setVec(&operands[0], result);
    rec.v0Modified();
}

FAST_HANDLE(PSIGND) {
    PSIGN(rec, rip, as, instruction, operands, SEW::E32, 4);
}

FAST_HANDLE(PSIGNW) {
    PSIGN(rec, rip, as, instruction, operands, SEW::E16, 8);
}

FAST_HANDLE(PSIGNB) {
    PSIGN(rec, rip, as, instruction, operands, SEW::E8, 16);
}

FAST_HANDLE(PMULHRSW) {
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VWMUL(product, dst, src);
    rec.setVectorState(SEW::E32, 8, LMUL::M2);
    as.VSRL(product, product, 14);
    as.VADD(product, product, 1);
    rec.setVectorState(SEW::E16, 8);
    as.VNSRL(dst, product, 1);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PMADDUBSW) {
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVecM2();
    biscuit::Vec narrow2 = rec.scratchVecM2();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VWMULSU(product, src, dst);
    rec.setVectorState(SEW::E16, 16);
    as.VNSRL(narrow1, product, 0);
    as.VNSRL(narrow2, product, 16);
    rec.setVectorState(SEW::E16, 8);
    as.VSADD(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHADDW) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 16, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 16);
    rec.setVectorState(SEW::E16, 8);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, 16);
    as.VADD(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHADDD) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 8, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 32);
    rec.setVectorState(SEW::E32, 4);
    as.LI(shift, 32);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, shift);
    as.VADD(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHADDSW) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 16, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 16);
    rec.setVectorState(SEW::E16, 8);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, 16);
    as.VSADD(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHSUBW) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 16, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 16);
    rec.setVectorState(SEW::E16, 8);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, 16);
    as.VSUB(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHSUBD) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 8, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 32);
    rec.setVectorState(SEW::E32, 4);
    as.LI(shift, 32);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, shift);
    as.VSUB(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHSUBSW) {
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 16, LMUL::M2);
    as.VMV1R(group, dst);
    if (src.Index() % 2 != 0) {
        as.VMV1R(temp, src);
    } else {
        temp = src;
    }
    as.VSLIDEUP(group, temp, operands[0].size / 16);
    rec.setVectorState(SEW::E16, 8);
    as.VNSRL(narrow1, group, 0);
    as.VNSRL(narrow2, group, 16);
    as.VSSUB(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PCLMULQDQ) {
    ASSERT(Extensions::Zvbc);

    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec X;
    biscuit::Vec Y;
    biscuit::Vec dst_low = rec.scratchVec();
    biscuit::Vec dst_high = rec.scratchVec();
    u8 imm = rec.getImmediate(&operands[2]);
    rec.setVectorState(SEW::E64, 2);
    if (imm & 1) {
        as.VSLIDEDOWN(temp, dst, 1);
        X = temp;
    } else {
        X = dst;
    }
    if (imm & 0b10000) {
        as.VSLIDEDOWN(temp2, src, 1);
        Y = temp2;
    } else {
        Y = src;
    }
    as.VCLMUL(dst_low, X, Y);
    as.VCLMULH(dst_high, X, Y);
    as.VSLIDEUP(dst_low, dst_high, 1);
    rec.setVec(&operands[0], dst_low);
}

FAST_HANDLE(CRC32) {
    ASSERT(Extensions::Zbc);

    // Read: https://mails.dpdk.org/archives/dev/2024-August/299978.html
    constexpr u64 p = 0x105EC76F1;
    constexpr u64 mu = 0x4869EC38DEA713F1ul;
    biscuit::GPR initial = rec.getGPR(&operands[0], X86_SIZE_DWORD);
    biscuit::GPR data = rec.getGPR(&operands[1]);
    biscuit::GPR crc = rec.scratch();
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR rmu = rec.scratch();
    biscuit::GPR rp = rec.scratch();
    u8 bits = operands[1].size;
    as.LI(rmu, mu);
    as.LI(rp, p);
    as.XOR(temp, data, initial);
    as.SLLI(crc, temp, 64 - bits);
    as.CLMUL(crc, crc, rmu);
    as.CLMULH(crc, crc, rp);
    if (bits == 16 || bits == 8) {
        as.SRLI(temp, initial, bits);
        as.XOR(crc, crc, temp);
    }
    rec.setGPR(&operands[0], crc);
}

FAST_HANDLE(FXSAVE) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 1);
    as.LI(a3, 1);
    as.LI(a4, 1);
    as.LI(a5, 0);
    rec.callPointer(offsetof(ThreadState, felix86_fxsave));
    rec.restoreState();
}

FAST_HANDLE(FXSAVE64) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 1);
    as.LI(a3, 1);
    as.LI(a4, 1);
    as.LI(a5, 1);
    rec.callPointer(offsetof(ThreadState, felix86_fxsave));
    rec.restoreState();
}

FAST_HANDLE(FXRSTOR) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 1);
    as.LI(a3, 1);
    as.LI(a4, 1);
    as.LI(a5, 0);
    rec.callPointer(offsetof(ThreadState, felix86_fxrstor));
    rec.restoreState();
}

FAST_HANDLE(FXRSTOR64) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 1);
    as.LI(a3, 1);
    as.LI(a4, 1);
    as.LI(a5, 1);
    rec.callPointer(offsetof(ThreadState, felix86_fxrstor));
    rec.restoreState();
}

FAST_HANDLE(XSAVE) {
    WARN("XSAVE instruction");
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 0); // don't save all, use rfbm
    as.LI(a3, 0);
    rec.callPointer(offsetof(ThreadState, felix86_xsave));
    rec.restoreState();
}

FAST_HANDLE(XSAVE64) {
    WARN("XSAVE64 instruction");
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 0); // don't save all, use rfbm
    as.LI(a3, 1);
    rec.callPointer(offsetof(ThreadState, felix86_xsave));
    rec.restoreState();
}

FAST_HANDLE(XRSTOR) {
    WARN("XRSTOR instruction");
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 0); // don't restore all, use rfbm
    as.LI(a3, 0);
    rec.callPointer(offsetof(ThreadState, felix86_xrstor));
    rec.restoreState();
}

FAST_HANDLE(XRSTOR64) {
    WARN("XRSTOR64 instruction");
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    as.LI(a2, 0); // don't restore all, use rfbm
    as.LI(a3, 1);
    rec.callPointer(offsetof(ThreadState, felix86_xrstor));
    rec.restoreState();
}

FAST_HANDLE(WRFSBASE) {
    biscuit::GPR reg = rec.getGPR(&operands[0]);
    as.SD(reg, offsetof(ThreadState, ctx.fsbase), Allocations::threadStatePointer());
}

FAST_HANDLE(WRGSBASE) {
    biscuit::GPR reg = rec.getGPR(&operands[0]);
    as.SD(reg, offsetof(ThreadState, ctx.gsbase), Allocations::threadStatePointer());
}

FAST_HANDLE(XADD_lock_8) {
    bool update_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool update_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool update_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool update_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool update_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool update_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool update_any = update_af | update_cf | update_zf | update_pf | update_of | update_sf;

    biscuit::GPR dst = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::Label loop;
    biscuit::GPR result = rec.scratch();
    biscuit::GPR masked_address = rec.scratch();
    biscuit::GPR temp = rec.scratch();

    as.ANDI(masked_address, address, -4);
    as.SLLI(address, address, 3);
    as.LI(temp, 0xFF);
    as.SLLW(temp, temp, address);
    as.SLLW(src, src, address);

    as.Bind(&loop);
    as.LR_W(Ordering::AQRL, dst, masked_address);
    as.ADD(result, dst, src);
    as.XOR(result, result, dst);
    as.AND(result, result, temp);
    as.XOR(result, result, dst);
    as.SC_W(Ordering::AQRL, result, result, masked_address);
    as.BNEZ(result, &loop);

    as.SRLW(dst, dst, address);
    as.ANDI(dst, dst, 0xFF);
    as.SRLW(src, src, address);
    as.ANDI(src, src, 0xFF);

    rec.popScratch();
    rec.popScratch();

    if (update_any) {
        biscuit::GPR result = rec.scratch();
        as.ADD(result, dst, src);

        x86_size_e size = rec.getSize(&operands[0]);

        if (update_cf) {
            rec.updateCarryAdd(dst, result, size);
        }

        if (update_pf) {
            rec.updateParity(result);
        }

        if (update_af) {
            rec.updateAuxiliaryAdd(dst, result);
        }

        if (update_zf) {
            rec.updateZero(result, size);
        }

        if (update_sf) {
            rec.updateSign(result, size);
        }

        if (update_of) {
            rec.updateOverflowAdd(dst, src, result, size);
        }
    }

    rec.setGPR(&operands[1], dst);
    rec.setLockHandled();
}

FAST_HANDLE(XADD_lock_16) {
    bool update_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool update_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool update_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool update_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool update_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool update_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool update_any = update_af | update_cf | update_zf | update_pf | update_of | update_sf;

    biscuit::GPR dst = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::Label dword_ok;
    biscuit::Label after;
    biscuit::Label loop;
    biscuit::GPR result = rec.scratch();
    biscuit::GPR masked_address = rec.scratch();
    biscuit::GPR temp = rec.scratch();

    as.ANDI(temp, address, 0b111);
    as.ADDI(temp, temp, -0b111);
    as.BNEZ(temp, &dword_ok);

    as.ADDI(temp, Allocations::threadStatePointer(), offsetof(ThreadState, unaligned_atomics_counter));
    as.LI(result, 1);
    as.AMOADD_D(Ordering::AQRL, x0, result, temp);
    as.FENCETSO();
    as.LHU(dst, 0, address);
    as.ADD(result, dst, src);
    as.SH(result, 0, address);
    as.FENCETSO();
    as.J(&after);

    as.Bind(&dword_ok);
    as.ANDI(masked_address, address, -8);
    as.SLLI(address, address, 3);
    as.LI(temp, 0xFFFF);
    as.SLL(temp, temp, address);
    as.SLL(src, src, address);

    as.Bind(&loop);
    as.LR_D(Ordering::AQRL, dst, masked_address);
    as.ADD(result, dst, src);
    as.XOR(result, result, dst);
    as.AND(result, result, temp);
    as.XOR(result, result, dst);
    as.SC_D(Ordering::AQRL, result, result, masked_address);
    as.BNEZ(result, &loop);

    as.SRL(dst, dst, address);
    rec.zext(dst, dst, X86_SIZE_WORD);
    as.SRL(src, src, address);
    rec.zext(src, src, X86_SIZE_WORD);

    rec.popScratch();
    rec.popScratch();

    as.Bind(&after);
    if (update_any) {
        biscuit::GPR result = rec.scratch();
        as.ADD(result, dst, src);

        x86_size_e size = rec.getSize(&operands[0]);

        if (update_cf) {
            rec.updateCarryAdd(dst, result, size);
        }

        if (update_pf) {
            rec.updateParity(result);
        }

        if (update_af) {
            rec.updateAuxiliaryAdd(dst, result);
        }

        if (update_zf) {
            rec.updateZero(result, size);
        }

        if (update_sf) {
            rec.updateSign(result, size);
        }

        if (update_of) {
            rec.updateOverflowAdd(dst, src, result, size);
        }
    }

    rec.setGPR(&operands[1], dst);
    rec.setLockHandled();
}

FAST_HANDLE(XADD_lock_32) {
    bool update_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool update_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool update_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool update_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool update_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool update_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool update_any = update_af | update_cf | update_zf | update_pf | update_of | update_sf;

    biscuit::GPR dst = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::Label ok;
    biscuit::Label after;
    biscuit::Label loop;
    biscuit::GPR result = rec.scratch();
    biscuit::GPR masked_address = rec.scratch();
    biscuit::GPR temp = rec.scratch();
    as.ANDI(masked_address, address, 0b11);
    as.BEQZ(masked_address, &ok);

    as.ANDI(masked_address, address, ~0b11);
    as.Bind(&loop);
    as.FENCETSO();
    as.LW(dst, 0, address);
    as.LR_W(Ordering::AQRL, temp, masked_address);
    as.ADDW(result, dst, src);
    as.SC_W(Ordering::AQRL, temp, temp, masked_address);
    as.BNEZ(temp, &loop);
    as.SW(result, 0, address);
    as.FENCETSO();
    as.J(&after);

    rec.popScratch();
    rec.popScratch();

    as.Bind(&ok);
    as.AMOADD_W(Ordering::AQRL, dst, src, address);
    rec.setLockHandled();

    as.Bind(&after);
    rec.zext(dst, dst, X86_SIZE_DWORD); // amoadd sign extends
    if (update_any) {
        biscuit::GPR result = rec.scratch();
        as.ADD(result, dst, src);

        x86_size_e size = rec.getSize(&operands[0]);

        if (update_cf) {
            rec.updateCarryAdd(dst, result, size);
        }

        if (update_pf) {
            rec.updateParity(result);
        }

        if (update_af) {
            rec.updateAuxiliaryAdd(dst, result);
        }

        if (update_zf) {
            rec.updateZero(result, size);
        }

        if (update_sf) {
            rec.updateSign(result, size);
        }

        if (update_of) {
            rec.updateOverflowAdd(dst, src, result, size);
        }
    }

    rec.setGPR(&operands[1], dst, 32);
}

FAST_HANDLE(XADD_lock_64) {
    bool update_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool update_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool update_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool update_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool update_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool update_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    bool update_any = update_af | update_cf | update_zf | update_pf | update_of | update_sf;

    biscuit::Label ok;
    biscuit::Label after;
    biscuit::Label loop;
    biscuit::GPR masked_address = rec.scratch();
    biscuit::GPR result = rec.scratch();
    biscuit::GPR dst = rec.scratch();
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR address = rec.lea(&operands[0]);
    as.ANDI(masked_address, address, 0b111);
    as.BEQZ(masked_address, &ok);

    as.ANDI(masked_address, address, ~0b111);
    as.Bind(&loop);
    as.FENCETSO();
    as.LD(dst, 0, address);
    as.LR_D(Ordering::AQRL, temp, masked_address);
    as.ADD(result, dst, src);
    as.SC_D(Ordering::AQRL, temp, temp, masked_address);
    as.BNEZ(temp, &loop);
    as.SD(result, 0, address);
    as.FENCETSO();
    as.J(&after);

    as.Bind(&ok);
    as.AMOADD_D(Ordering::AQRL, dst, src, address);
    rec.setLockHandled();

    as.Bind(&after);
    if (update_any) {
        as.ADD(result, dst, src);

        x86_size_e size = rec.getSize(&operands[0]);

        if (update_cf) {
            rec.updateCarryAdd(dst, result, size);
        }

        if (update_pf) {
            rec.updateParity(result);
        }

        if (update_af) {
            rec.updateAuxiliaryAdd(dst, result);
        }

        if (update_zf) {
            rec.updateZero(result, size);
        }

        if (update_sf) {
            rec.updateSign(result, size);
        }

        if (update_of) {
            rec.updateOverflowAdd(dst, src, result, size);
        }
    }

    rec.setGPR(operands[1].reg.value, X86_SIZE_QWORD, dst);
}

FAST_HANDLE(XADD) {
    bool needs_atomic = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && (instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK);
    if (needs_atomic) {
        switch (instruction.operand_width) {
        case 8: {
            return fast_XADD_lock_8(rec, as, state);
        }
        case 16: {
            return fast_XADD_lock_16(rec, as, state);
        }
        case 32: {
            return fast_XADD_lock_32(rec, as, state);
        }
        case 64: {
            return fast_XADD_lock_64(rec, as, state);
        }
        default: {
            WARN("Unhandled atomic width: %d for XADD", instruction.operand_width);
        }
        }
    }

    bool update_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    bool update_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    bool update_af = rec.shouldEmitFlag(rip, X86_REF_AF);
    bool update_pf = rec.shouldEmitFlag(rip, X86_REF_PF);
    bool update_of = rec.shouldEmitFlag(rip, X86_REF_OF);
    bool update_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    // bool update_any = update_af | update_cf | update_zf | update_pf | update_of | update_sf;

    biscuit::GPR result = rec.scratch();
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);

    as.ADD(result, dst, src);

    x86_size_e size = rec.getSize(&operands[0]);

    if (update_cf) {
        rec.updateCarryAdd(dst, result, size);
    }

    if (update_pf) {
        rec.updateParity(result);
    }

    if (update_af) {
        rec.updateAuxiliaryAdd(dst, result);
    }

    if (update_zf) {
        rec.updateZero(result, size);
    }

    if (update_sf) {
        rec.updateSign(result, size);
    }

    if (update_of) {
        rec.updateOverflowAdd(dst, src, result, size);
    }

    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        rec.setGPR(&operands[0], result);
        rec.setGPR(&operands[1], dst);
    } else {
        rec.setGPR(&operands[1], dst);
        rec.setGPR(&operands[0], result);
    }
}

FAST_HANDLE(CMPSD_sse) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b111;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::FPR temp = rec.scratchFPR();
    biscuit::FPR temp2 = rec.scratchFPR();

    rec.setVectorState(SEW::E64, 1);
    as.VFMV_FS(temp, dst);
    as.VFMV_FS(temp2, src);

    biscuit::GPR result = rec.scratch();
    switch ((CmpPredicate)imm) {
    case EQ_OQ: {
        as.FEQ_D(result, temp, temp2);
        break;
    }
    case LT_OS: {
        as.FLT_D(result, temp, temp2);
        break;
    }
    case LE_OS: {
        as.FLE_D(result, temp, temp2);
        break;
    }
    case UNORD_Q: {
        // Check if it's a qNan or sNan, check bit 8 and 9
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_D(result, temp);
        as.FCLASS_D(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();
        break;
    }
    case NEQ_UQ: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_D(result, temp);
        as.FCLASS_D(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        // After checking if either are nan, also check if they are equal
        as.FEQ_D(nan, temp, temp2);
        as.XORI(nan, nan, 1);
        as.OR(result, result, nan);
        break;
    }
    case NLT_US: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_D(result, temp);
        as.FCLASS_D(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        // After checking if either are nan, also check if they are equal
        as.FLT_D(nan, temp, temp2);
        as.XORI(nan, nan, 1);
        as.OR(result, result, nan);
        break;
    }
    case NLE_US: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_D(result, temp);
        as.FCLASS_D(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        // After checking if either are nan, also check if they are equal
        as.FLE_D(nan, temp, temp2);
        as.XORI(nan, nan, 1);
        as.OR(result, result, nan);
        break;
    }
    case ORD_Q: {
        // Check if neither are NaN
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_D(result, temp);
        as.FCLASS_D(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SEQZ(result, result);
        rec.popScratch();
        rec.popScratch();
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    // Transform 0 or 1 to 0 or -1ull
    as.SUB(result, x0, result);
    as.VMV_SX(dst, result);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CMPSS) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b111;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::FPR temp = rec.scratchFPR();
    biscuit::FPR temp2 = rec.scratchFPR();

    rec.setVectorState(SEW::E32, 1);
    as.VFMV_FS(temp, dst);
    as.VFMV_FS(temp2, src);

    biscuit::GPR result = rec.scratch();
    switch ((CmpPredicate)imm) {
    case EQ_OQ: {
        as.FEQ_S(result, temp, temp2);
        break;
    }
    case LT_OS: {
        as.FLT_S(result, temp, temp2);
        break;
    }
    case LE_OS: {
        as.FLE_S(result, temp, temp2);
        break;
    }
    case UNORD_Q: {
        // Check if it's a qNan or sNan, check bit 8 and 9
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_S(result, temp);
        as.FCLASS_S(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();
        break;
    }
    case NEQ_UQ: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_S(result, temp);
        as.FCLASS_S(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        // After checking if either are nan, also check if they are equal
        as.FEQ_S(nan, temp, temp2);
        as.XORI(nan, nan, 1);
        as.OR(result, result, nan);
        break;
    }
    case NLT_US: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_S(result, temp);
        as.FCLASS_S(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        as.FLE_S(nan, temp2, temp);
        as.OR(result, result, nan);
        break;
    }
    case NLE_US: {
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_S(result, temp);
        as.FCLASS_S(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SNEZ(result, result);
        rec.popScratch();
        rec.popScratch();

        // After checking if either are nan, also check if they are equal
        as.FLT_S(nan, temp2, temp);
        as.OR(result, result, nan);
        break;
    }
    case ORD_Q: {
        // Check if neither are NaN
        biscuit::GPR nan = rec.scratch();
        biscuit::GPR mask = rec.scratch();
        as.FCLASS_S(result, temp);
        as.FCLASS_S(nan, temp2);
        as.OR(result, result, nan);
        as.LI(mask, 0b11 << 8);
        as.AND(result, result, mask);
        as.SEQZ(result, result);
        rec.popScratch();
        rec.popScratch();
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    // Transform 0 or 1 to 0 or -1ull
    as.SUB(result, x0, result);
    as.VMV_SX(dst, result);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CMPSD) {
    if (instruction.meta.isa_set == ZYDIS_ISA_SET_SSE2) {
        fast_CMPSD_sse(rec, as, state);
    } else if (instruction.meta.isa_set == ZYDIS_ISA_SET_I386) {
        fast_CMPSD_string(rec, as, state);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(CMC) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    as.XORI(cf, cf, 1);
}

FAST_HANDLE(RCL) {
    biscuit::GPR temp_count = rec.scratch();
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR dst_temp = rec.scratch();
    biscuit::GPR shift = rec.getGPR(&operands[1]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR cf_temp = rec.scratch();

    as.ANDI(temp_count, shift, instruction.operand_width == 64 ? 63 : 31);
    if (instruction.operand_width == 8) {
        as.LI(cf_temp, 9);
        as.REMUW(temp_count, temp_count, cf_temp);
    } else if (instruction.operand_width == 16) {
        as.LI(cf_temp, 17);
        as.REMUW(temp_count, temp_count, cf_temp);
    }

    as.MV(dst_temp, dst);

    Label loop, zero_count;
    as.BEQZ(temp_count, &zero_count);

    as.Bind(&loop);
    as.SRLI(cf_temp, dst_temp, instruction.operand_width - 1);
    as.ANDI(cf_temp, cf_temp, 1);
    as.SLLI(dst_temp, dst_temp, 1);
    as.OR(dst_temp, dst_temp, cf);
    as.MV(cf, cf_temp);
    as.ADDI(temp_count, temp_count, -1);
    as.BNEZ(temp_count, &loop);

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.SRLI(of, dst_temp, instruction.operand_width - 1);
        as.ANDI(of, of, 1);
        as.XOR(of, of, cf);
    }

    as.Bind(&zero_count);

    rec.setGPR(&operands[0], dst_temp);
}

FAST_HANDLE(RCR) {
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR dst_temp = rec.scratch();
    biscuit::GPR shift = rec.getGPR(&operands[1]);
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR cf_temp = rec.scratch();
    biscuit::GPR cf_shifted = rec.scratch();

    as.ANDI(shift, shift, instruction.operand_width == 64 ? 63 : 31); // shift is always a temporary reg
    if (instruction.operand_width == 8) {
        as.LI(cf_temp, 9);
        as.REMUW(shift, shift, cf_temp);
    } else if (instruction.operand_width == 16) {
        as.LI(cf_temp, 17);
        as.REMUW(shift, shift, cf_temp);
    }

    as.MV(dst_temp, dst);

    Label loop, end;
    as.Bind(&loop);
    as.BEQZ(shift, &end);

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.SRLI(of, dst_temp, instruction.operand_width - 1);
        as.ANDI(of, of, 1);
        as.XOR(of, of, cf);
    }

    as.ANDI(cf_temp, dst_temp, 1);
    as.SRLI(dst_temp, dst_temp, 1);
    as.SLLI(cf_shifted, cf, instruction.operand_width - 1);
    as.OR(dst_temp, dst_temp, cf_shifted);
    as.MV(cf, cf_temp);
    as.ADDI(shift, shift, -1);
    as.J(&loop);

    as.Bind(&end);

    rec.setGPR(&operands[0], dst_temp);
}

FAST_HANDLE(PUSHA) {
    ASSERT(MODE32);
    x86_size_e reg_size;
    int stack_offset;
    switch (instruction.operand_width) {
    case 16: {
        reg_size = X86_SIZE_WORD;
        stack_offset = 2;
        break;
    }
    case 32: {
        reg_size = X86_SIZE_DWORD;
        stack_offset = 4;
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    biscuit::GPR ecx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
    biscuit::GPR edx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
    biscuit::GPR ebx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
    biscuit::GPR esp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);
    biscuit::GPR ebp = rec.getGPR(X86_REF_RBP, X86_SIZE_QWORD);
    biscuit::GPR esi = rec.getGPR(X86_REF_RSI, X86_SIZE_QWORD);
    biscuit::GPR edi = rec.getGPR(X86_REF_RDI, X86_SIZE_QWORD);

    int i = 1;
    rec.writeMemory(eax, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(ecx, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(edx, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(ebx, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(esp, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(ebp, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(esi, esp, -stack_offset * i++, reg_size);
    rec.writeMemory(edi, esp, -stack_offset * i++, reg_size);

    as.ADDI(esp, esp, -stack_offset * 8);
    rec.setGPR(X86_REF_RSP, X86_SIZE_DWORD, esp);
}

FAST_HANDLE(POPA) {
    ASSERT(MODE32);
    x86_size_e reg_size;
    int stack_offset;
    switch (instruction.operand_width) {
    case 16: {
        reg_size = X86_SIZE_WORD;
        stack_offset = 2;
        break;
    }
    case 32: {
        reg_size = X86_SIZE_DWORD;
        stack_offset = 4;
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    biscuit::GPR ecx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
    biscuit::GPR edx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
    biscuit::GPR ebx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
    biscuit::GPR esp = rec.getGPR(X86_REF_RSP, X86_SIZE_QWORD);
    biscuit::GPR ebp = rec.getGPR(X86_REF_RBP, X86_SIZE_QWORD);
    biscuit::GPR esi = rec.getGPR(X86_REF_RSI, X86_SIZE_QWORD);
    biscuit::GPR edi = rec.getGPR(X86_REF_RDI, X86_SIZE_QWORD);

    int i = 0;
    if (reg_size == X86_SIZE_WORD) {
        // Gotta read into temporary and maintain top bits
        biscuit::GPR mask = rec.scratch();
        as.LI(mask, ~0xFFFFull);
        as.AND(edi, edi, mask);
        as.AND(esi, esi, mask);
        as.AND(ebp, ebp, mask);
        as.AND(edx, edx, mask);
        as.AND(ecx, ecx, mask);
        as.AND(ebx, ebx, mask);
        as.AND(eax, eax, mask);

        biscuit::GPR temp1 = rec.scratch();
        biscuit::GPR temp2 = rec.scratch();
        biscuit::GPR temp3 = rec.scratch();
        rec.readMemory(temp1, esp, stack_offset * i++, reg_size);
        rec.readMemory(temp2, esp, stack_offset * i++, reg_size);
        as.OR(edi, edi, temp1);
        as.OR(esi, esi, temp2);

        rec.readMemory(temp1, esp, stack_offset * i++, reg_size);
        // Skip RSP
        i++;
        rec.readMemory(temp2, esp, stack_offset * i++, reg_size);
        as.OR(ebp, ebp, temp1);
        as.OR(ebx, ebx, temp2);

        rec.readMemory(temp1, esp, stack_offset * i++, reg_size);
        rec.readMemory(temp2, esp, stack_offset * i++, reg_size);
        rec.readMemory(temp3, esp, stack_offset * i++, reg_size);
        as.OR(edx, edx, temp1);
        as.OR(ecx, ecx, temp2);
        as.OR(eax, eax, temp3);

        rec.popScratch();
        rec.popScratch();
        rec.popScratch();
        rec.popScratch();
    } else {
        rec.readMemory(edi, esp, stack_offset * i++, reg_size);
        rec.readMemory(esi, esp, stack_offset * i++, reg_size);
        rec.readMemory(ebp, esp, stack_offset * i++, reg_size);
        // Skip RSP
        i++;
        rec.readMemory(ebx, esp, stack_offset * i++, reg_size);
        rec.readMemory(edx, esp, stack_offset * i++, reg_size);
        rec.readMemory(ecx, esp, stack_offset * i++, reg_size);
        rec.readMemory(eax, esp, stack_offset * i++, reg_size);
    }

    for (x86_ref_e ref : {X86_REF_RAX, X86_REF_RCX, X86_REF_RDX, X86_REF_RBX, X86_REF_RBP, X86_REF_RSI, X86_REF_RDI}) {
        rec.markGPR(ref, reg_size, rec.getBitSize(reg_size));
    }

    as.ADDI(esp, esp, stack_offset * 8);
    rec.setGPR(X86_REF_RSP, X86_SIZE_DWORD, esp);
}

FAST_HANDLE(PUSHAD) {
    fast_PUSHA(rec, as, state);
}

FAST_HANDLE(POPAD) {
    fast_POPA(rec, as, state);
}

FAST_HANDLE(PABSB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec neg = rec.scratchVec();

    rec.setVectorState(SEW::E8, 16);
    as.VNEG(neg, src);
    as.VMAX(dst, src, neg);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PABSW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec neg = rec.scratchVec();

    rec.setVectorState(SEW::E16, 8);
    as.VNEG(neg, src);
    as.VMAX(dst, src, neg);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PABSD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec neg = rec.scratchVec();

    rec.setVectorState(SEW::E32, 4);
    as.VNEG(neg, src);
    as.VMAX(dst, src, neg);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(CLFLUSH) {
    WARN("clflush encountered");
    as.FENCETSO();
    if (Extensions::Zicbom) {
        biscuit::GPR address = rec.lea(&operands[0]);
        as.CBO_FLUSH(address);
    }
}

static void SHXD(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, bool left) {
    u8 operand_size = instruction.operand_width;
    u8 mask = operand_size == 64 ? 63 : 31;
    u8 count = operands[2].imm.value.u & mask;
    if (count == 0) {
        rec.setGPR(&operands[0], rec.getGPR(&operands[0]));
        return;
    }

    bool raw_dst = operand_size == 32 || (operand_size == 16 && left && count <= 16);
    bool raw_src = operand_size == 32 || (operand_size == 16 && !left && count <= 16);
    bool dst_is_reg = operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER;
    biscuit::GPR dst = raw_dst && dst_is_reg ? rec.getGPR(&operands[0], X86_SIZE_QWORD) : rec.getGPR(&operands[0]);
    biscuit::GPR src = raw_src ? rec.getGPR(&operands[1], X86_SIZE_QWORD) : rec.getGPR(&operands[1]);
    biscuit::GPR result = rec.scratch();
    biscuit::GPR temp = rec.scratch();
    u8 inverse = (operand_size - count) & mask;

    if (operand_size == 64) {
        if (left) {
            as.SLLI(result, dst, count);
            as.SRLI(temp, src, inverse);
        } else {
            as.SRLI(result, dst, count);
            as.SLLI(temp, src, inverse);
        }
    } else if (operand_size == 32 || operand_size == 16) {
        if (left) {
            as.SLLIW(result, dst, count);
            as.SRLIW(temp, src, inverse);
        } else {
            as.SRLIW(result, dst, count);
            as.SLLIW(temp, src, inverse);
        }
    } else {
        UNREACHABLE();
    }
    as.OR(result, result, temp);
    rec.popScratch();

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.BEXTI(cf, dst, left ? ((operand_size - count) & 63) : count - 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.XOR(of, result, dst);
        as.BEXTI(of, of, operand_size - 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        if (operand_size == 32) {
            as.SEQZ(rec.flag(X86_REF_ZF), result);
        } else {
            rec.updateZero(result, rec.zydisToSize(operand_size));
        }
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operand_size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(SHLD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        SHXD(rec, rip, as, instruction, operands, true);
        return;
    }

    u8 operand_size = instruction.operand_width;
    u8 mask = operand_size == 64 ? 63 : 31;
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR shift = rec.getGPR(&operands[2]); // it's ok to modify if reg, since it can only be cl and that comes as scratch
    biscuit::GPR result = rec.scratch();
    biscuit::GPR shift_sub = rec.scratch();

    Label end;
    as.ANDI(shift, shift, mask);
    as.MV(result, dst);
    as.BEQZ(shift, &end);
    as.LI(shift_sub, operand_size);
    as.SUB(shift_sub, shift_sub, shift);

    if (operand_size == 64) {
        biscuit::GPR temp = rec.scratch();
        as.SLL(result, dst, shift);
        as.SRL(temp, src, shift_sub);
        as.OR(result, result, temp);
        rec.popScratch();
    } else if (operand_size == 32 || operand_size == 16) {
        biscuit::GPR temp = rec.scratch();
        as.SLLW(result, dst, shift);
        as.SRLW(temp, src, shift_sub);
        as.OR(result, result, temp);
        rec.popScratch();
    } else {
        UNREACHABLE();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SRL(cf, dst, shift_sub);
        as.ANDI(cf, cf, 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.XOR(of, result, dst);
        as.SRLI(of, of, operand_size - 1);
        as.ANDI(of, of, 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operand_size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operand_size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    as.Bind(&end);
    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(SHRD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        SHXD(rec, rip, as, instruction, operands, false);
        return;
    }

    u8 operand_size = instruction.operand_width;
    u8 mask = operand_size == 64 ? 63 : 31;
    biscuit::GPR dst = rec.getGPR(&operands[0]);
    biscuit::GPR src = rec.getGPR(&operands[1]);
    biscuit::GPR shift = rec.getGPR(&operands[2]); // it's ok to modify if reg, since it can only be cl and that comes as scratch
    biscuit::GPR result = rec.scratch();
    biscuit::GPR shift_sub = rec.scratch();

    Label end;
    as.ANDI(shift, shift, mask);
    as.MV(result, dst);
    as.BEQZ(shift, &end);
    as.LI(shift_sub, operand_size);
    as.SUB(shift_sub, shift_sub, shift);

    if (operand_size == 64) {
        biscuit::GPR temp = rec.scratch();
        as.SRL(result, dst, shift);
        as.SLL(temp, src, shift_sub);
        as.OR(result, result, temp);
        rec.popScratch();
    } else if (operand_size == 32 || operand_size == 16) {
        biscuit::GPR temp = rec.scratch();
        as.SRLW(result, dst, shift);
        as.SLLW(temp, src, shift_sub);
        as.OR(result, result, temp);
        rec.popScratch();
    } else {
        UNREACHABLE();
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.ADDI(shift, shift, -1);
        as.SRL(cf, dst, shift);
        as.ANDI(cf, cf, 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.XOR(of, result, dst);
        as.SRLI(of, of, operand_size - 1);
        as.ANDI(of, of, 1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operand_size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operand_size));
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        rec.updateParity(result);
    }

    as.Bind(&end);
    rec.setGPR(&operands[0], result);
}

static void PCMPISTRI_RVV(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedOperand* operands, u8 control) {
    enum { EqualAny = 0, Ranges = 1, EqualEach = 2, EqualOrdered = 3 };
    const bool words = control & 1;
    const bool is_signed = control & 2;
    const int mode = (control >> 2) & 3;
    const int polarity = (control >> 4) & 3;
    const bool msb = control & 0x40;
    const int lanes = words ? 8 : 16;
    const SEW sew = words ? SEW::E16 : SEW::E8;
    const SEW mask_sew = words ? SEW::E8 : SEW::E16;
    const LMUL grouping = Extensions::VLEN >= 256 ? LMUL::MF2 : LMUL::M1;

    const bool need_cf = rec.shouldEmitFlag(rip, X86_REF_CF);
    const bool need_zf = rec.shouldEmitFlag(rip, X86_REF_ZF);
    const bool need_sf = rec.shouldEmitFlag(rip, X86_REF_SF);
    const bool need_of = rec.shouldEmitFlag(rip, X86_REF_OF);

    biscuit::Vec needle = rec.getVec(&operands[0]);
    biscuit::Vec haystack = rec.getVec(&operands[1]);
    const bool same = operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].reg.value == operands[0].reg.value;

    biscuit::GPR g0 = rec.scratch();
    biscuit::GPR g1 = rec.scratch();
    biscuit::GPR g2 = rec.scratch();
    biscuit::GPR g3 = rec.scratch();
    biscuit::GPR g4 = rec.scratch();
    biscuit::GPR g5 = rec.scratch();
    biscuit::GPR ecx = rec.scratch();
    biscuit::Vec hay_null = rec.scratchVec();
    biscuit::Vec valid_b = rec.scratchVec();
    biscuit::Vec r = rec.scratchVec();
    biscuit::Vec t1v = rec.scratchVec();
    biscuit::Vec t2v = rec.scratchVec();
    biscuit::Vec t3v = rec.scratchVec();
    biscuit::Label nomatch, end;
    bool use_nomatch = false;

    rec.setVectorState(sew, lanes, grouping);
    as.VMSEQ(hay_null, haystack, 0);

    auto emit_zf = [&]() {
        if (need_zf) {
            biscuit::GPR zf = rec.flag(X86_REF_ZF);
            as.VPOPC(zf, hay_null);
            as.SNEZ(zf, zf);
        }
    };

    auto emit_sf_from = [&](biscuit::Vec needle_null) {
        if (need_sf) {
            biscuit::GPR sf = rec.flag(X86_REF_SF);
            as.VPOPC(sf, needle_null);
            as.SNEZ(sf, sf);
        }
    };

    auto clear_af_pf = [&]() {
        if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
            rec.clearFlag(X86_REF_AF);
        }
        if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
            rec.clearFlag(X86_REF_PF);
        }
    };

    auto finish_from_mask = [&](biscuit::Vec result) {
        rec.setVectorState(mask_sew, 1, grouping);
        as.VMV_XS(g0, result);
        if (!msb) {
            as.BSETI(g0, g0, lanes);
            as.CTZ(ecx, g0);
            if (need_cf) {
                as.SLTIU(rec.flag(X86_REF_CF), ecx, lanes);
            }
            if (need_of) {
                as.SEQZ(rec.flag(X86_REF_OF), ecx);
            }
        } else {
            if (words) {
                as.ANDI(g0, g0, 0xFF);
            } else {
                as.ZEXTH(g0, g0);
            }
            if (need_cf) {
                as.SNEZ(rec.flag(X86_REF_CF), g0);
            }
            if (need_of) {
                as.ANDI(rec.flag(X86_REF_OF), g0, 1);
            }
            as.CLZ(ecx, g0);
            as.XORI(ecx, ecx, 63);
            as.LI(g1, lanes);
            as.MINU(ecx, ecx, g1);
        }
    };

    auto apply_polarity = [&](biscuit::Vec intres1) -> biscuit::Vec {
        if (polarity == 1) {
            as.VMNAND(t1v, intres1, intres1);
            return t1v;
        } else if (polarity == 3) {
            as.VMXOR(t1v, intres1, valid_b);
            return t1v;
        }
        return intres1;
    };

    auto emit_needle_count = [&]() {
        as.VMSEQ(t3v, needle, 0);
        emit_sf_from(t3v);
        as.VFIRST(g2, t3v);
    };

    auto emit_equal_any_mask = [&]() {
        biscuit::Label none, loop, cont;
        emit_needle_count();
        as.VRGATHER(t1v, needle, 0);
        as.VRGATHER(t2v, needle, 1);
        as.VMSEQ(r, haystack, t1v);
        as.VMSEQ(t1v, haystack, t2v);
        as.VMOR(r, r, t1v);
        as.LI(g3, lanes);
        as.MINU(g2, g2, g3);
        as.BEQZ(g2, &none);
        as.LI(g3, 2);
        as.BLEU(g2, g3, &cont);
        as.Bind(&loop);
        as.ADDI(g2, g2, -1);
        as.VRGATHER(t1v, needle, g2);
        as.VMSEQ(t1v, haystack, t1v);
        as.VMOR(r, r, t1v);
        as.BNE(g2, g3, &loop);
        as.J(&cont);
        as.Bind(&none);
        as.VMCLR(r);
        as.Bind(&cont);
    };

    auto emit_range_pair = [&](biscuit::Vec dst) {
        if (is_signed) {
            as.VMSLT(dst, haystack, t1v);
            as.VMSLE(t1v, haystack, t2v);
        } else {
            as.VMSLTU(dst, haystack, t1v);
            as.VMSLEU(t1v, haystack, t2v);
        }
        as.VMANDNOT(dst, t1v, dst);
    };

    auto emit_ranges_mask = [&]() {
        biscuit::Label none, loop, cont;
        emit_needle_count();
        as.VRGATHER(t1v, needle, 0);
        as.VRGATHER(t2v, needle, 1);
        emit_range_pair(r);
        as.LI(g3, lanes);
        as.MINU(g2, g2, g3);
        as.LI(g3, 2);
        as.BLTU(g2, g3, &none);
        as.ANDI(g4, g2, -2);
        as.BEQ(g4, g3, &cont);
        as.Bind(&loop);
        as.ADDI(g4, g4, -2);
        as.ADDI(g5, g4, 1);
        as.VRGATHER(t1v, needle, g4);
        as.VRGATHER(t2v, needle, g5);
        emit_range_pair(t3v);
        as.VMOR(r, r, t3v);
        as.BNE(g4, g3, &loop);
        as.J(&cont);
        as.Bind(&none);
        as.VMCLR(r);
        as.Bind(&cont);
    };

    if (mode == EqualEach && same) {
        if (polarity == 3) {
            rec.setVectorState(mask_sew, 1, grouping);
            as.VMV_XS(g0, hay_null);
            if (words) {
                as.ANDI(g0, g0, 0xFF);
            } else {
                as.ZEXTH(g0, g0);
            }
            as.SNEZ(g1, g0);
            if (!msb) {
                as.BSETI(g2, g0, lanes);
                as.CTZ(ecx, g2);
                if (need_of) {
                    as.SEQZ(rec.flag(X86_REF_OF), ecx);
                }
            } else {
                as.LI(ecx, lanes);
                as.SUB(ecx, ecx, g1);
                if (need_of) {
                    as.ANDI(rec.flag(X86_REF_OF), g0, 1);
                }
            }
            if (need_cf) {
                as.MV(rec.flag(X86_REF_CF), g1);
            }
            if (need_zf) {
                as.MV(rec.flag(X86_REF_ZF), g1);
            }
            if (need_sf) {
                as.MV(rec.flag(X86_REF_SF), g1);
            }
        } else {
            bool all_ones = polarity != 1;
            emit_zf();
            if (need_sf) {
                biscuit::GPR sf = rec.flag(X86_REF_SF);
                as.VPOPC(sf, hay_null);
                as.SNEZ(sf, sf);
            }
            as.LI(ecx, all_ones ? (msb ? lanes - 1 : 0) : lanes);
            if (need_cf) {
                as.LI(rec.flag(X86_REF_CF), all_ones ? 1 : 0);
            }
            if (need_of) {
                as.LI(rec.flag(X86_REF_OF), all_ones ? 1 : 0);
            }
        }
    } else if (mode == EqualEach && polarity == 1 && !msb) {
        emit_zf();
        as.VMSEQ(t2v, needle, 0);
        emit_sf_from(t2v);
        as.VMOR(t2v, t2v, hay_null);
        as.VMSIF(t3v, t2v);
        as.VMSNE(t1v, needle, haystack);
        as.VMAND(t1v, t1v, t3v);
        rec.setVectorState(mask_sew, 1, grouping);
        as.VMV_XS(g0, t1v);
        as.BSETI(g0, g0, lanes);
        as.CTZ(ecx, g0);
        if (need_cf) {
            as.SLTIU(rec.flag(X86_REF_CF), ecx, lanes);
        }
        if (need_of) {
            as.SEQZ(rec.flag(X86_REF_OF), ecx);
        }
    } else {
        as.VMSBF(valid_b, hay_null);
        biscuit::Vec intres1 = r;
        if (mode == EqualAny) {
            emit_equal_any_mask();
            as.VMAND(r, r, valid_b);
        } else if (mode == Ranges) {
            emit_ranges_mask();
            as.VMAND(r, r, valid_b);
        } else if (mode == EqualEach) {
            as.VMSEQ(t2v, needle, 0);
            emit_sf_from(t2v);
            as.VMSBF(t3v, t2v);
            as.VMSEQ(r, needle, haystack);
            as.VMAND(t2v, t3v, valid_b);
            as.VMAND(r, r, t2v);
            as.VMOR(t2v, t3v, valid_b);
            if (polarity == 1) {
                as.VMANDNOT(t1v, t2v, r);
            } else {
                as.VMORNOT(t1v, r, t2v);
                if (polarity == 3) {
                    as.VMXOR(t1v, t1v, valid_b);
                }
            }
            emit_zf();
            clear_af_pf();
            finish_from_mask(t1v);
            rec.setGPR(X86_REF_RCX, X86_SIZE_DWORD, ecx, 8);
            return;
        } else {
            biscuit::Label empty, loop, done;
            as.VMSEQ(t1v, needle, 0);
            emit_sf_from(t1v);
            as.VFIRST(g2, t1v);
            as.LI(g3, lanes);
            as.MINU(g2, g2, g3);
            as.BEQZ(g2, &empty);
            as.VRGATHER(t2v, needle, 0);
            as.VMSEQ(r, haystack, t2v);
            as.VMAND(r, r, valid_b);
            as.VFIRST(g4, r);
            if (polarity != 1 && polarity != 3) {
                use_nomatch = true;
                as.BLTZ(g4, &nomatch);
            } else {
                as.BLTZ(g4, &done);
            }
            as.ADDI(g2, g2, -1);
            as.BEQZ(g2, &done);
            as.VMSET(v0);
            as.Bind(&loop);
            as.SUB(g5, g3, g2);
            as.VSETVLI(x0, g5, sew, grouping);
            as.VSLIDEDOWN(t1v, haystack, g2);
            as.VRGATHER(t2v, needle, g2);
            as.VMSEQ(v0, t1v, t2v, VecMask::Yes);
            as.ADDI(g2, g2, -1);
            as.BNEZ(g2, &loop);
            rec.resetVectorState();
            rec.setVectorState(sew, lanes, grouping);
            as.VMAND(r, r, v0);
            rec.v0Modified();
            as.J(&done);
            as.Bind(&empty);
            as.VMSET(r);
            as.Bind(&done);
        }

        biscuit::Vec intres2 = apply_polarity(intres1);
        emit_zf();
        finish_from_mask(intres2);
        if (use_nomatch) {
            as.J(&end);
            as.Bind(&nomatch);
            emit_zf();
            as.LI(ecx, lanes);
            if (need_cf) {
                rec.clearFlag(X86_REF_CF);
            }
            if (need_of) {
                rec.clearFlag(X86_REF_OF);
            }
            as.Bind(&end);
            rec.resetVectorState();
        }
    }

    clear_af_pf();
    rec.setGPR(X86_REF_RCX, X86_SIZE_DWORD, ecx, 8);
}

static void PCMPXSTRX(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, pcmpxstrx type) {
    u8 control = operands[2].imm.value.u;
    if (type == pcmpxstrx::ImplicitIndex) {
        return PCMPISTRI_RVV(rec, rip, as, operands, control);
    } else {
        rec.writebackState();
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            as.ADDI(a3, Allocations::threadStatePointer(),
                    offsetof(ThreadState, ctx.xmm) + (sizeof(XmmReg) * (operands[1].reg.value - ZYDIS_REGISTER_XMM0)));
        } else {
            biscuit::GPR scratch = rec.lea(&operands[1]);
            ASSERT(scratch != a0 && scratch != a1 && scratch != a2);
            as.MV(a3, scratch);
        }
        as.MV(a0, Allocations::threadStatePointer());
        as.LI(a1, (int)type);
        ASSERT(operands[0].reg.value >= ZYDIS_REGISTER_XMM0 && operands[0].reg.value <= ZYDIS_REGISTER_XMM15);
        as.ADDI(a2, Allocations::threadStatePointer(),
                offsetof(ThreadState, ctx.xmm) + (sizeof(XmmReg) * (operands[0].reg.value - ZYDIS_REGISTER_XMM0)));
        as.LI(a4, control);
        as.LI(a5, instruction.operand_width == 64);

        rec.callPointer(offsetof(ThreadState, felix86_pcmpxstrx));

        if (((u8)type & 1) && instruction.encoding == ZYDIS_INSTRUCTION_ENCODING_VEX) {
            as.SD(x0, offsetof(ThreadState, ctx.xmm) + 16, Allocations::threadStatePointer());
            as.SD(x0, offsetof(ThreadState, ctx.xmm) + 24, Allocations::threadStatePointer());
        }

        rec.restoreState();
    }
}

FAST_HANDLE(PCMPISTRI) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ImplicitIndex);
}

FAST_HANDLE(PCMPESTRI) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ExplicitIndex);
}

FAST_HANDLE(PCMPISTRM) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ImplicitMask);
}

FAST_HANDLE(PCMPESTRM) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ExplicitMask);
}

FAST_HANDLE(STMXCSR) {
    biscuit::GPR mxcsr = rec.scratch();
    // TODO: are overflow/inexact/underflow etc flags set in fcsr? if then we need to copy them over
    as.LWU(mxcsr, offsetof(ThreadState, ctx.mxcsr), Allocations::threadStatePointer());
    rec.setGPR(&operands[0], mxcsr);
}

FAST_HANDLE(LDMXCSR) {
    biscuit::GPR src = rec.getGPR(&operands[0]);
    biscuit::GPR rc = rec.scratch(); // rounding control
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR masked = rec.scratch();

    // Extract rounding mode from MXCSR
    as.SRLI(rc, src, 13);
    as.ANDI(rc, rc, 0b11);

    // Here's how the rounding modes match up
    // 00 - Round to nearest (even) x86 -> 00 RISC-V
    // 01 - Round down (towards -inf) x86 -> 10 RISC-V
    // 10 - Round up (towards +inf) x86 -> 11 RISC-V
    // 11 - Round towards zero x86 -> 01 RISC-V
    // So we can shift the following bit sequence to the right and mask it
    // 01111000, shift by the rc * 2 and we get the RISC-V rounding mode
    as.SLLI(rc, rc, 1);
    as.LI(temp, 0b01111000);
    as.SRL(temp, temp, rc);
    as.ANDI(temp, temp, 0b11);
    as.FSRM(x0, temp); // load the equivalent RISC-V rounding mode

    // Also save the converted rounding mode for quick access
    as.ANDI(masked, src, 0xFFC0); // ignore low bits
    as.SW(masked, offsetof(ThreadState, ctx.mxcsr), Allocations::threadStatePointer());
    as.SB(temp, offsetof(ThreadState, ctx.rmode_sse), Allocations::threadStatePointer());

    rec.setFsrmSSE(true);
}

FAST_HANDLE(CVTDQ2PD) {
    biscuit::Vec scratch = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFWCVT_F_X(scratch, src);

    rec.setVec(&operands[0], scratch);
}

FAST_HANDLE(CVTDQ2PS) {
    biscuit::Vec scratch = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4);
    as.VFCVT_F_X(scratch, src);

    rec.setVec(&operands[0], scratch);
}

FAST_HANDLE(EXTRACTPS) {
    u8 imm = rec.getImmediate(&operands[2]) & 0b11;
    biscuit::GPR dst = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec tmp = rec.scratchVec();

    rec.setVectorState(SEW::E32, 4);
    as.VSLIDEDOWN(tmp, src, imm);
    as.VMV_XS(dst, tmp);

    rec.setGPR(&operands[0], dst);
}

FAST_HANDLE(INSERTPS) {
    u8 immediate = rec.getImmediate(&operands[2]);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec src_shifted = rec.scratchVec();

    u8 count_s = 0;
    u8 count_d = (immediate >> 4) & 0b11;
    u8 zmask = immediate & 0b1111;
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        count_s = (immediate >> 6) & 0b11;
    }

    u8 mask = (1 << count_d) & 0b1111;

    // Need to shift src down by count_s, then shift it up by count_d to insert it there
    int count = count_s - count_d;

    rec.setVectorState(SEW::E32, 4);
    if (count < 0) {
        as.VSLIDEUP(src_shifted, src, -count);
    } else if (count > 0) {
        as.VSLIDEDOWN(src_shifted, src, count);
    } else {
        src_shifted = src;
    }

    as.VMV(v0, mask);
    as.VMERGE(dst, dst, src_shifted);

    if (zmask) {
        as.VMV(v0, zmask);
        as.VXOR(dst, dst, dst, VecMask::Yes);
    }

    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

FAST_HANDLE(PUSHFQ) {
    int size = instruction.operand_width;
    biscuit::GPR src = rec.getFlags();
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
    as.ADDI(rsp, rsp, -size / 8);
    rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);
    rec.writeMemory(src, rsp, 0, rec.zydisToSize(size));
}

FAST_HANDLE(POPFQ) {
    rec.flushX87(); // It's possible we have to run C++ code if trap flag is set, so flush here
    int size = instruction.operand_width;
    biscuit::GPR flags = rec.scratch();
    biscuit::GPR rsp = rec.getGPR(X86_REF_RSP, rec.stackWidth());
    rec.readMemory(flags, rsp, 0, rec.zydisToSize(size));
    as.ORI(flags, flags, 0x202);
    as.ADDI(rsp, rsp, size / 8);
    rec.setGPR(X86_REF_RSP, rec.stackWidth(), rsp);

    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR sf = rec.flag(X86_REF_SF);
    biscuit::GPR of = rec.flag(X86_REF_OF);
    biscuit::GPR temp = rec.scratch();

    as.ANDI(cf, flags, 1);

    as.SRLI(temp, flags, 2);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());

    as.SRLI(zf, flags, 6);
    as.ANDI(zf, zf, 1);

    as.SRLI(temp, flags, 4);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());

    as.SRLI(sf, flags, 7);
    as.ANDI(sf, sf, 1);

    as.SRLI(temp, flags, 10);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, ctx.df), Allocations::threadStatePointer());

    as.SRLI(of, flags, 11);
    as.ANDI(of, of, 1);

    // CPUID bit may have been modified, which we need to emulate because this is how some programs detect CPUID support
    as.SRLI(temp, flags, 21);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, cpuid_bit), Allocations::threadStatePointer());

    as.SRLI(temp, flags, 18);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, ac_bit), Allocations::threadStatePointer());

    as.SRLI(temp, flags, 16);
    as.ANDI(temp, temp, 1);
    as.SB(temp, offsetof(ThreadState, ctx.rf), Allocations::threadStatePointer());

    biscuit::GPR ripreg = Allocations::RIP();
    u64 offset = (rip + instruction.length) - rec.getCurrentRipregValue();
    ASSERT(offset != 0);
    rec.setCurrentRipregValue(rec.getCurrentRipregValue() + offset);
    rec.addi(ripreg, ripreg, offset);

    biscuit::GPR tf = rec.scratch();
    as.LB(tf, offsetof(ThreadState, ctx.tf), Allocations::threadStatePointer());
    Label tf_not_changed;
    as.SRLI(temp, flags, 8);
    as.ANDI(temp, temp, 1);
    as.BEQ(tf, temp, &tf_not_changed);
    rec.popScratch();

    rec.writebackState();
    as.MV(a1, temp);
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_tf_changed));
    rec.restoreState();
    rec.backToDispatcher(MODE32);
    as.Bind(&tf_not_changed);
}

FAST_HANDLE(PUSHF) {
    fast_PUSHFQ(rec, as, state);
}

FAST_HANDLE(PUSHFD) {
    fast_PUSHFQ(rec, as, state);
}

FAST_HANDLE(POPF) {
    fast_POPFQ(rec, as, state);
}

FAST_HANDLE(POPFD) {
    fast_POPFQ(rec, as, state);
}

FAST_HANDLE(MOVDDUP) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec iota = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 2);
    as.VMV(iota, 0);
    as.VRGATHER(result, src, iota);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(PSADBW) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec result_high = rec.scratchVec();
    ASSERT(result.Index() % 2 == 0); // even register for widening ops
    ASSERT(result_high.Index() == result.Index() + 1);
    biscuit::Vec mask = rec.scratchVec();
    biscuit::Vec mask_high = rec.scratchVec();
    ASSERT(mask.Index() % 2 == 0);
    biscuit::Vec scratch = rec.scratchVec();
    ASSERT(scratch.Index() % 2 == 0);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);

    bool is_mmx = operands[0].reg.value >= ZYDIS_REGISTER_MM0 && operands[0].reg.value <= ZYDIS_REGISTER_MM7;
    if (is_mmx) {
        rec.setVectorState(SEW::E8, 8);
    } else {
        rec.setVectorState(SEW::E8, 16);
    }

    as.VWSUBU(result, dst, src);
    rec.setVectorState(SEW::E16, 16, LMUL::M2);
    as.VSRA(mask, result, 15);
    as.VXOR(result, result, mask);
    as.VSUB(result, result, mask);

    if (!is_mmx) {
        as.VSLIDEDOWN(scratch, result, 8);
    }

    rec.setVectorState(SEW::E16, 8);

    biscuit::Vec reduction = mask;
    as.VMV(reduction, 0);

    if (is_mmx) {
        as.VREDSUM(reduction, result, reduction);
        rec.setVec(&operands[0], reduction);
    } else {
        biscuit::Vec reduction2 = mask_high;
        as.VMV(reduction2, 0);
        as.VREDSUM(reduction, result, reduction);
        as.VREDSUM(reduction2, scratch, reduction2);
        rec.setVectorState(SEW::E64, 2);
        as.VSLIDE1UP(result, reduction2, x0);
        as.VOR(dst, result, reduction);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(MPSADBW) {
    if (Extensions::VLEN == 128) {
        rec.writebackState();
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            as.ADDI(a1, Allocations::threadStatePointer(),
                    offsetof(ThreadState, ctx.xmm) + sizeof(XmmReg) * (rec.zydisToRef(operands[1].reg.value) - X86_REF_XMM0));
        } else {
            biscuit::GPR address = rec.lea(&operands[1]);
            as.MV(a1, address);
        }
        as.ADDI(a0, Allocations::threadStatePointer(),
                offsetof(ThreadState, ctx.xmm) + sizeof(XmmReg) * (rec.zydisToRef(operands[0].reg.value) - X86_REF_XMM0));
        as.LI(a2, rec.getImmediate(&operands[2]));
        rec.callPointer(offsetof(ThreadState, felix86_mpsadbw));
        rec.restoreState();
    } else {
        ASSERT(Extensions::VLEN >= 256);
        u8 imm = rec.getImmediate(&operands[2]);
        // TODO: move to literal pool eventually
        struct Iota {
            u8 data[32] = {0, 1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, 8, 2, 3, 4, 5, 6, 7, 8, 9, 3, 4, 5, 6, 7, 8, 9, 10};
        } iota_data;
        for (int i = 0; i < 32; i++) {
            iota_data.data[i] += !!(imm & 0b100) * 4;
        }
        Literal<Iota> iota_literal(iota_data);
        biscuit::Vec src1 = rec.getVec(&operands[0]);
        biscuit::Vec src2 = rec.getVec(&operands[1]);
        biscuit::Vec iota1 = rec.scratchVec();
        biscuit::Vec iota2 = rec.scratchVec();
        biscuit::Vec temp1 = rec.scratchVec();
        biscuit::Vec temp2 = rec.scratchVec();
        biscuit::Vec result = rec.scratchVec();
        biscuit::GPR scratch = rec.scratch();
        biscuit::GPR address = rec.scratch();
        as.LI(scratch, 0x80);
        as.LILiteral(address, &iota_literal);
        rec.setVectorState(SEW::E8, 32);
        as.VMV(temp2, scratch);
        as.VIOTA(iota2, temp2);
        u8 offset = (imm & 0b11) * 4;
        if (offset != 0) {
            as.VADD(iota2, iota2, offset);
        }
        as.VLE8(iota1, address);
        rec.setVectorState(SEW::E8, 32);
        as.VRGATHER(temp1, src1, iota1);
        as.VRGATHER(temp2, src2, iota2);
        as.VMAXU(iota1, temp1, temp2);
        as.VMINU(iota2, temp1, temp2);
        as.VSUB(iota1, iota1, iota2);
        as.VSLIDEDOWN(iota2, iota1, 16);
        rec.setVectorState(SEW::E8, 16, LMUL::MF2);
        as.VWADDU(temp1, iota1, iota2);
        rec.setVectorState(SEW::E16, 8);
        as.VSLIDEDOWN(temp2, temp1, 8);
        as.VADD(result, temp1, temp2);
        rec.setVec(&operands[0], result);

        Label after;
        as.J(&after);
        as.Place(&iota_literal);
        as.Bind(&after);
    }
}

FAST_HANDLE(PAVGB) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E8, 16);
    as.VAADDU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PAVGW) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VAADDU(dst, dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(PHMINPOSUW) {
    biscuit::GPR reg = rec.scratch();
    biscuit::GPR index = rec.scratch();
    biscuit::Vec cmp = rec.scratchVec();
    biscuit::Vec min = rec.scratchVec();
    biscuit::Vec vs1 = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8);
    as.VXOR(min, min, min);
    as.VMV(vs1, -1); // vd[0] = minu( vs1[0] , vs2[*] ), set vs1 to max so we get min element of vs2
    as.VREDMINU(min, src, vs1);
    as.VMV_XS(reg, min);
    as.VMSEQ(cmp, src, reg);
    as.VFIRST(index, cmp);
    as.VMV1R(result, min);
    as.VMV_SX(min, index);
    as.VSLIDEUP(result, min, 1);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(AESENC) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses AESENC");
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VAESEM_VV(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(AESENCLAST) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses AESENCLAST");
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VAESEF_VV(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(AESDEC) {
    // AESDEC and VAESDM.VV differ slightly, with AESDEC applying InvMixColumns before AddRoundKey
    // We use VAESDM.VV with a constant that produces all zeroes in `sb`, such that `sb^rkey == rkey`
    // This way, VAESDM.VV becomes an isolated InvMixColumns. We can then apply the first part of the AES round with
    // VAESDF.VV, apply the InvMixColumns with the VAESDM.VV, then AddRoundKey manually.
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses AESDEC");
    u64 constant = 0x63636363;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec vtemp = rec.scratchVec();
    biscuit::Vec zeroes = rec.scratchVec();
    biscuit::GPR temp = rec.scratch();
    rec.setVectorState(SEW::E32, 4);
    if (src == dst) {
        biscuit::Vec temp = rec.scratchVec();
        as.VMV1R(temp, src);
        src = temp;
    }
    as.VXOR(zeroes, zeroes, zeroes);
    as.VAESDF_VV(dst, zeroes);
    as.LI(temp, constant);
    as.VMV(vtemp, temp);
    as.VAESDM_VV(vtemp, dst);
    as.VXOR(dst, vtemp, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(AESDECLAST) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses AESDECLAST");
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    as.VAESDF_VV(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(AESIMC) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses AESIMC");
    biscuit::GPR temp = rec.scratch();
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    u64 constant = 0x63636363; // see AESDEC
    as.LI(temp, constant);
    as.VMV(dst, temp);
    as.VAESDM_VV(dst, src);
    rec.setVec(&operands[0], dst);
}

static std::pair<bool, u8> aes_encode_rcon(u8 x86_imm) {
    // Takes an RCON and returns whether it's encodeable and the RISC-V encoded value that AES64KS1I will decode
    // For more info, see aes_decode_rcon in the unprivileged spec
    switch (x86_imm) {
    case 0x01: {
        return {true, 0x00};
    }
    case 0x02: {
        return {true, 0x01};
    }
    case 0x04: {
        return {true, 0x02};
    }
    case 0x08: {
        return {true, 0x03};
    }
    case 0x10: {
        return {true, 0x04};
    }
    case 0x20: {
        return {true, 0x05};
    }
    case 0x40: {
        return {true, 0x06};
    }
    case 0x80: {
        return {true, 0x07};
    }
    case 0x1b: {
        return {true, 0x08};
    }
    case 0x36: {
        return {true, 0x09};
    }
    default: {
        return {false, 0};
    }
    }
}

FAST_HANDLE(AESKEYGENASSIST) {
    // AESKEYGENASSIST performs the following:
    // RotWord(SubWord(X1)) ^ RCON for high bits, SubWord(X1) for low bits, repeat for top 64 bits
    // The closest we get in RISC-V seems to be AES64KS1I which does
    // SubWord(RotWord(X1)) ^ decode(imm) and the result is set on both low and high bits
    // The issue is, decode(imm) can only produce some, but not all, RCON values, while RCON in x86 is provided in u8
    // So in some cases, we aren't able to do this in assembly. Also we'd still need to do SubWord in software.
    // Since AES usage is rare, let's just warn for now and optimize it some day (TODO)
    u8 imm = rec.getImmediate(&operands[2]);
    auto [can_use_assembly, encoded] = aes_encode_rcon(imm);

    if (can_use_assembly) {
        WARN("Acceleratable AESKEYGENASSIST instruction with RCON=%d", imm);
    } else {
        WARN("AESKEYGENASSIST instruction with RCON=%d", imm);
    }

    x86_ref_e reg = rec.zydisToRef(operands[0].reg.value);
    rec.writebackState();
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        x86_ref_e src = rec.zydisToRef(operands[1].reg.value);
        as.ADDI(a1, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.xmm) + (src - X86_REF_XMM0) * sizeof(XmmReg));
    } else {
        biscuit::GPR address = rec.lea(&operands[1]);
        as.MV(a1, address);
    }
    as.ADDI(a0, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.xmm) + (reg - X86_REF_XMM0) * sizeof(XmmReg));
    as.LI(a2, imm);
    rec.callPointer(offsetof(ThreadState, felix86_aeskeygenassist));
    rec.restoreState();
}

FAST_HANDLE(SHA1MSG1) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    rec.setVectorState(SEW::E32, 4, Extensions::VLEN >= 256 ? LMUL::MF2 : LMUL::M1);
    as.VSLIDEDOWN(temp, src, 2);
    as.VSLIDEUP(temp, dst, 2);
    as.VXOR(dst, dst, temp);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SHA1MSG2) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp1 = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    if (Extensions::VLEN < 512) {
        rec.setVectorState(SEW::E32, 4, Extensions::VLEN == 256 ? LMUL::MF2 : LMUL::M1);
        as.VSLIDE1UP(temp1, src, x0);
        as.VXOR(temp1, dst, temp1);
        // Will insert zeroes for > VLMAX
        as.VSLIDEDOWN(temp2, temp1, 3);
        as.VROR(temp2, temp2, 31);
        as.VXOR(dst, temp1, temp2);
        as.VROR(dst, dst, 31);
    } else {
        rec.setVectorState(SEW::E32, 4, LMUL::MF2);
        as.VSLIDEDOWN(temp1, dst, 3);
        as.VSLIDEDOWN(temp2, src, 2);
        as.VXOR(temp1, temp1, temp2);
        as.VROR(temp1, temp1, 31);
        as.VSLIDEUP(temp1, src, 1);
        as.VXOR(dst, temp1, dst);
        as.VROR(dst, dst, 31);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SHA1NEXTE) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    rec.setVectorState(SEW::E32, 4, Extensions::VLEN >= 256 ? LMUL::MF2 : LMUL::M1);
    as.VMV(v0, 0b1000);
    as.VROR(temp, dst, 2);
    as.VMV(dst, src);
    as.VADD(dst, temp, src, VecMask::Yes);
    rec.setVec(&operands[0], dst);
    rec.v0Modified();
}

// Horrible instruction to have no hardware support for
FAST_HANDLE(SHA1RNDS4) {
    u8 imm = rec.getImmediate(&operands[2]);
    x86_ref_e reg = rec.zydisToRef(operands[0].reg.value);
    rec.writebackState();
    if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        x86_ref_e src = rec.zydisToRef(operands[1].reg.value);
        as.ADDI(a1, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.xmm) + (src - X86_REF_XMM0) * sizeof(XmmReg));
    } else {
        biscuit::GPR address = rec.lea(&operands[1]);
        as.MV(a1, address);
    }
    as.ADDI(a0, Allocations::threadStatePointer(), offsetof(ThreadState, ctx.xmm) + (reg - X86_REF_XMM0) * sizeof(XmmReg));
    as.LI(a2, imm);
    rec.callPointer(offsetof(ThreadState, felix86_sha1rnds4));
    rec.restoreState();
}

FAST_HANDLE(SHA256RNDS2) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec xmm0 = rec.getVec(X86_REF_XMM0);
    rec.setVectorState(SEW::E32, 4);
    if (dst == src || dst == xmm0) {
        biscuit::Vec tmp = rec.scratchVec();
        as.VMV1R(tmp, dst);
        dst = tmp;
    }
    as.VSHA2CL(dst, src, xmm0);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SHA256MSG1) {
    // Squeeze some yummy cycles out of VSHA2MS
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec vzero = rec.scratchVec();
    rec.setVectorState(SEW::E32, 4, Extensions::VLEN >= 256 ? LMUL::MF2 : LMUL::M1);
    as.VMV(vzero, 0);
    as.VSLIDEDOWN(temp, dst, 2);
    as.VSLIDEUP(temp, src, 2);
    as.VSHA2MS(dst, vzero, vzero);
    as.VSHA2MS(temp, vzero, vzero);
    as.VSLIDEUP(dst, temp, 2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(SHA256MSG2) {
    // VSHA2MS performs the operations of both SHA256MSG1 and SHA256MSG2, but we only want the second part here
    // so we zero the elements that aren't necessary
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec src_modified = rec.scratchVec();
    biscuit::Vec dst_slide = rec.scratchVec();
    biscuit::Vec vzero = rec.scratchVec();
    biscuit::Vec w = rec.scratchVec();
    rec.setVectorState(SEW::E32, 4, Extensions::VLEN >= 256 ? LMUL::MF2 : LMUL::M1);
    as.VMV(v0, 0b0001);
    as.VSLIDEDOWN(dst_slide, dst, 3);
    as.VMV(vzero, 0);
    as.VSLIDE1UP(w, dst, x0);
    as.VMERGE(src_modified, src, dst_slide);
    as.VSHA2MS(vzero, w, src_modified);
    rec.setVec(&operands[0], vzero);
    rec.v0Modified();
}

FAST_HANDLE(CMPXCHG16B) {
    biscuit::GPR address = rec.lea(&operands[0]);
    {
        biscuit::GPR masked = rec.scratch();
        biscuit::Label ahead;
        as.ANDI(masked, address, 0b1111);
        as.BEQZ(masked, &ahead);
        as.SD(x0, 0, x0);
        as.SLTIU(x0, x0, FELIX86_HINT_GP);
        as.C_UNDEF();
        as.C_UNDEF();
        as.Bind(&ahead);
        rec.popScratch();
    }
    if (Extensions::Zacas) {
        WARN_ONCE("cmpxchg16b with zacas, untested, please report results");
        // We are the luckiest emulator alive!
        // AMOCAS.Q needs a register group (meaning, 2 registers side by side like t0, t1) to work
        biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        biscuit::GPR rbx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
        biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
        biscuit::GPR rax_t = rec.scratch();
        biscuit::GPR rdx_t = rec.scratch();
        biscuit::GPR rbx_t = rec.scratch();
        biscuit::GPR rcx_t = rec.scratch();
        ASSERT(rax_t.Index() % 2 == 0 && rdx_t.Index() == rax_t.Index() + 1);
        ASSERT(rbx_t.Index() % 2 == 0 && rcx_t.Index() == rbx_t.Index() + 1);
        as.MV(rax_t, rax);
        as.MV(rdx_t, rdx);
        as.MV(rbx_t, rbx);
        as.MV(rcx_t, rcx);
        as.AMOCAS_Q(Ordering::AQRL, rax_t, rbx_t, address);

        // Real value is now loaded into rdx_t:rax_t. Compare with rdx:rax to set the zero flag
        // We can overwrite the rbx_t/rcx_t scratches now
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.XOR(rbx_t, rax_t, rax);
        as.XOR(rcx_t, rdx_t, rdx);
        as.OR(rbx_t, rbx_t, rcx_t);
        as.SEQZ(zf, rbx_t);

        rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax_t);
        rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, rdx_t);
    } else {
        WARN_ONCE("This program uses CMPXCHG16B and your chip doesn't have the Zacas extension, execution may be unstable");
        biscuit::GPR rax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
        biscuit::GPR rdx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
        biscuit::GPR rbx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
        biscuit::GPR rcx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
        biscuit::GPR mem0 = rec.scratch();
        biscuit::GPR mem1 = rec.scratch();

        // Definitely not actually atomic, but better than nothing ...
        biscuit::Label spinloop, writeloop;
        biscuit::GPR lock_address = rec.scratch();
        biscuit::GPR lock = rec.scratch();
        as.LI(lock_address, (u64)&g_process_globals.cas128_locks);
        // We will pick one of 256 different spinlocks based on a hash created by our address
        // This means that if two cmpxchg16b target the same address they will spin on the same lock
        // but if they target a different address they will likely get a different lock, which should decrease
        // lock contention
        constexpr u32 knuth_hash = 2654435761u;
        as.LI(mem1, knuth_hash);
        as.SRLI(mem0, address, 4); // shift out low bits since they are 0 to get a better hash
        as.MULW(mem0, mem0, mem1);
        as.ANDI(mem0, mem0, 0xFF);
        static_assert(sizeof(g_process_globals.cas128_locks) == 256 * sizeof(u32));
        as.SH2ADD(lock_address, mem0, lock_address);

        as.LI(lock, 1);
        as.Bind(&spinloop);
        as.AMOSWAP_W(Ordering::AQRL, lock, lock, lock_address);
        as.BNEZ(lock, &spinloop);

        // Again, not atomic, but at least checking if one of the two qwords checking is better than nothing
        as.Bind(&writeloop);
        as.LR_D(Ordering::AQRL, mem0, address);
        rec.readMemory(mem1, address, 8, X86_SIZE_QWORD);

        Label not_equal;
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.MV(zf, x0); // assume not equal
        as.BNE(mem0, rax, &not_equal);
        as.BNE(mem1, rdx, &not_equal);

        as.LI(zf, 1);
        as.SC_D(Ordering::AQRL, lock, rbx, address);
        as.BNEZ(lock, &writeloop);
        rec.writeMemory(rcx, address, 8, X86_SIZE_QWORD);

        as.Bind(&not_equal);

        as.MV(rax, mem0);
        as.MV(rdx, mem1);

        rec.setGPR(X86_REF_RAX, X86_SIZE_QWORD, rax);
        rec.setGPR(X86_REF_RDX, X86_SIZE_QWORD, rdx);

        as.AMOSWAP_W(Ordering::AQRL, x0, x0, lock_address);
    }
    rec.setLockHandled();
}

FAST_HANDLE(CMPXCHG8B) {
    u8 old_rax_width = rec.knownZextWidth(X86_REF_RAX);
    u8 old_rdx_width = rec.knownZextWidth(X86_REF_RDX);
    // TODO: also implement using Zacas if available
    biscuit::Label unaligned;
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR eax = rec.getGPR(X86_REF_RAX, X86_SIZE_QWORD);
    biscuit::GPR edx = rec.getGPR(X86_REF_RDX, X86_SIZE_QWORD);
    biscuit::GPR ebx = rec.getGPR(X86_REF_RBX, X86_SIZE_QWORD);
    biscuit::GPR ecx = rec.getGPR(X86_REF_RCX, X86_SIZE_QWORD);
    biscuit::GPR masked = rec.scratch();
    biscuit::GPR dst = rec.scratch();
    biscuit::GPR edx_eax = rec.scratch();
    biscuit::GPR ecx_ebx = rec.scratch();
    biscuit::GPR bit = rec.scratch();

    as.SLLI(edx_eax, edx, 32);
    rec.zext(dst, eax, X86_SIZE_DWORD);
    as.OR(edx_eax, edx_eax, dst);

    as.SLLI(ecx_ebx, ecx, 32);
    rec.zext(dst, ebx, X86_SIZE_DWORD);
    as.OR(ecx_ebx, ecx_ebx, dst);

    as.ANDI(masked, address, 0b111);
    as.BNEZ(masked, &unaligned);

    biscuit::Label not_equal, loop, end;
    as.Bind(&loop);
    as.LR_D(Ordering::AQRL, dst, address);
    as.BNE(dst, edx_eax, &not_equal);
    as.SC_D(Ordering::AQRL, bit, ecx_ebx, address);
    as.BNEZ(bit, &loop);

    // If here EDX:EAX == m64, and ECX:EBX was loaded to m64, need to set ZF
    rec.setFlag(X86_REF_ZF);
    as.J(&end);

    as.Bind(&not_equal);
    rec.clearFlag(X86_REF_ZF);
    as.SRLI(edx, dst, 32);
    rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, dst);     // will be zexted
    rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, edx, 32); // don't zext

    as.J(&end);

    as.Bind(&unaligned);
    // If the address is not aligned, we can't use LR.D
    // Which means we also can't be technically correct atomically
    // Use LR.D/SC.D on the aligned address anyway to at least have a little bit of guarantee
    biscuit::Label not_equal_unaligned, loop_unaligned;
    as.ANDI(masked, address, ~0b111);
    as.Bind(&loop_unaligned);
    as.LD(dst, 0, address);
    as.LR_D(Ordering::AQRL, bit, masked);
    // We do the comparison on the load from the unaligned address, obviously
    as.BNE(dst, edx_eax, &not_equal_unaligned);
    // If any of the bytes we can see with the aligned address are changed we retry
    // Of course this isn't actually atomic (we'd need hardware unaligned atomics support for that)
    // but it's better than nothing
    as.SC_D(Ordering::AQRL, bit, bit, masked); // Write the same thing we just loaded in scratch
    as.BNEZ(bit, &loop_unaligned);
    as.SD(ecx_ebx, 0, address);

    // If here EDX:EAX == m64, and ECX:EBX was loaded to m64, need to set ZF
    rec.setFlag(X86_REF_ZF);
    as.J(&end);

    as.Bind(&not_equal_unaligned);
    rec.clearFlag(X86_REF_ZF);
    as.SRLI(edx, dst, 32);
    rec.setGPR(X86_REF_RAX, X86_SIZE_DWORD, dst); // will be zexted
    rec.setGPR(X86_REF_RDX, X86_SIZE_DWORD, edx, 32);

    as.Bind(&end);
    rec.markGPRJoin(X86_REF_RAX, old_rax_width);
    rec.markGPRJoin(X86_REF_RDX, old_rdx_width);
    rec.setLockHandled();
}

FAST_HANDLE(PAUSE) {
    if (Extensions::Zihintpause) {
        WARN("Emitting PAUSE instruction");
        as.PAUSE();
    }
}

FAST_HANDLE(FLD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        switch (operands[0].size) {
        case 80: {
            biscuit::GPR address = rec.lea(&operands[0]);
            rec.writebackState();
            as.MV(a0, address);
            rec.callPointer(offsetof(ThreadState, f80_to_64));
            rec.restoreState();
            biscuit::FPR new_reg = rec.pushX87();
            as.FMV_D(new_reg, fa0);
            break;
        }
        case 32:
        case 64: {
            bool single = operands[0].size == 32;
            Precision prec = single ? Precision::S : Precision::D;
            biscuit::FPR st = rec.pushX87();
            biscuit::GPR address;
            i64 offset;
            address = rec.leaOffset(&operands[0], offset);
            as.FL(st, offset, address, prec);

            if (g_config.reduced_precision < 2) {
                if (single) {
                    as.FCVT_D_S(st, st);
                }
            } else if (single) {
                // Defer conversion to when and if it's actually used in a 64-bit operation
                rec.markX87RegAs32Bit(st);
            }
            break;
        }
        default: {
            UNREACHABLE();
            break;
        }
        }
    } else {
        biscuit::FPR st = rec.getST(&operands[0], true, false);
        bool is32bit = g_config.reduced_precision >= 2 && rec.isX87Reg32Bit(st);
        biscuit::FPR new_reg = rec.pushX87();
        as.FMV_D(new_reg, st); // move to temp because getST could return allocated FPR
        if (is32bit) {
            rec.markX87RegAs32Bit(new_reg);
        }
    }
}

FAST_HANDLE(FILD) {
    biscuit::FPR ftemp = rec.pushX87();
    biscuit::GPR value = rec.getGPR(&operands[0]);
    switch (operands[0].size) {
    case 16: {
        rec.sext(value, value, X86_SIZE_WORD);
        as.FCVT_D_W(ftemp, value);
        break;
    }
    case 32: {
        as.FCVT_D_W(ftemp, value);
        break;
    }
    case 64: {
        as.FCVT_D_L(ftemp, value);
        break;
    }
    default: {
        UNREACHABLE();
    }
    }
}

static void OP(void (Assembler::*func)(FPR, FPR, FPR, Precision, RMode), Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction,
               ZydisDecodedOperand* operands, bool pop, bool reverse = false) {
    bool bit32opts = g_config.reduced_precision >= 2;
    biscuit::FPR lhs = rec.getST(&operands[0], true, !bit32opts /* convert_to_64_bit */);
    biscuit::FPR rhs = rec.getST(&operands[1], true, !bit32opts /* convert_to_64_bit */);
    Precision prec = Precision::D;
    if (bit32opts) {
        bool lhs32 = false;
        bool rhs32 = false;
        if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            lhs32 = rec.isX87Reg32Bit(lhs);
        } else {
            ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
            lhs32 = operands[0].size == 32;
        }
        if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            rhs32 = rec.isX87Reg32Bit(rhs);
        } else {
            ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY);
            rhs32 = operands[1].size == 32;
        }
        if (lhs32 && rhs32) {
            prec = Precision::S;
        } else if (lhs32) {
            if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                rec.markX87RegAs64Bit(lhs);
            } else {
                as.FCVT_D_S(lhs, lhs);
            }
        } else if (rhs32) {
            if (operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
                rec.markX87RegAs64Bit(rhs);
            } else {
                as.FCVT_D_S(rhs, rhs);
            }
        }
    }

    ZydisDecodedOperand* result_operand = &operands[0];

    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        // Funnily, when the operand is memory the operation happens rhs op lhs
        std::swap(lhs, rhs);
        result_operand = &operands[1];
    }

    // TODO: don't use a separate FPR here
    biscuit::FPR result;
    if (!reverse) {
        (as.*func)(lhs, lhs, rhs, prec, RMode::DYN);
        result = lhs;
    } else {
        (as.*func)(lhs, rhs, lhs, prec, RMode::DYN);
        result = lhs;
    }
    rec.setST(result_operand, result, prec == Precision::S);

    if (pop) {
        rec.popX87();
    }
}

FAST_HANDLE(FDIV) {
    OP(&Assembler::FDIV, rec, as, instruction, operands, false);
}

FAST_HANDLE(FDIVP) {
    OP(&Assembler::FDIV, rec, as, instruction, operands, true);
}

FAST_HANDLE(FIDIV) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FDIV_D(result, st0, scratch);

    rec.setST(0, result);
}

FAST_HANDLE(FDIVR) {
    OP(&Assembler::FDIV, rec, as, instruction, operands, false, true);
}

FAST_HANDLE(FDIVRP) {
    OP(&Assembler::FDIV, rec, as, instruction, operands, true, true);
}

FAST_HANDLE(FIDIVR) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FDIV_D(result, scratch, st0);

    rec.setST(0, result);
}

FAST_HANDLE(FMUL) {
    OP(&Assembler::FMUL, rec, as, instruction, operands, false);
}

FAST_HANDLE(FMULP) {
    OP(&Assembler::FMUL, rec, as, instruction, operands, true);
}

FAST_HANDLE(FIMUL) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FMUL_D(result, st0, scratch);

    rec.setST(0, result);
}

static void FST_impl(Recompiler& rec, ZydisDecodedOperand* operands) {
    bool dst32 = g_config.reduced_precision >= 2 && (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER || operands[0].size == 32);
    biscuit::FPR st0 = rec.getST(0, true, !dst32);
    rec.setST(&operands[0], st0, dst32 && rec.isX87Reg32Bit(st0));
}

FAST_HANDLE(FST) {
    FST_impl(rec, operands);
}

FAST_HANDLE(FXCH) {
    u8 index = operands[0].reg.value - ZYDIS_REGISTER_ST0;
    ASSERT(index >= 1 && index <= 7);
    biscuit::FPR st0 = rec.getST(0, true, false);
    biscuit::FPR sti = rec.getST(index, true, false);
    bool st0_32bit = g_config.reduced_precision >= 2 && rec.isX87Reg32Bit(st0);
    bool sti_32bit = g_config.reduced_precision >= 2 && rec.isX87Reg32Bit(sti);
    biscuit::FPR temp = rec.scratchFPR();
    as.FMV_D(temp, st0);
    rec.setST(0, sti, sti_32bit);
    rec.setST(index, temp, st0_32bit);
}

FAST_HANDLE(FSTP) {
    FST_impl(rec, operands);
    rec.popX87();
}

FAST_HANDLE(FBLD) {
    ERROR("FBLD is unimplemented for reduced precision");
}

FAST_HANDLE(FBSTP) {
    ERROR("FBSTP is unimplemented for reduced precision");
}

FAST_HANDLE(FADD) {
    OP(&Assembler::FADD, rec, as, instruction, operands, false);
}

FAST_HANDLE(FADDP) {
    OP(&Assembler::FADD, rec, as, instruction, operands, true);
}

FAST_HANDLE(FIADD) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FADD_D(result, st0, scratch);

    rec.setST(0, result);
}

FAST_HANDLE(FSUB) {
    OP(&Assembler::FSUB, rec, as, instruction, operands, false);
}

FAST_HANDLE(FSUBP) {
    OP(&Assembler::FSUB, rec, as, instruction, operands, true);
}

FAST_HANDLE(FISUB) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FSUB_D(result, st0, scratch);

    rec.setST(0, result);
}

FAST_HANDLE(FSUBR) {
    OP(&Assembler::FSUB, rec, as, instruction, operands, false, true);
}

FAST_HANDLE(FSUBRP) {
    OP(&Assembler::FSUB, rec, as, instruction, operands, true, true);
}

FAST_HANDLE(FISUBR) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR integer = rec.getGPR(&operands[0]);
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);
    biscuit::FPR scratch = rec.scratchFPR();
    biscuit::FPR result = rec.scratchFPR();

    if (operands[0].size == 16) {
        rec.sext(integer, integer, X86_SIZE_WORD);
    }

    as.FCVT_D_W(scratch, integer);
    as.FSUB_D(result, scratch, st0);

    rec.setST(0, result);
}

FAST_HANDLE(FSQRT) {
    biscuit::FPR st0 = rec.getST(0);
    as.FSQRT_D(st0, st0);
    rec.setST(0, st0);
}

FAST_HANDLE(FSIN) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fsin));
    rec.restoreState();
}

FAST_HANDLE(FCOS) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fcos));
    rec.restoreState();
}

FAST_HANDLE(FSINCOS) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fsincos));
    rec.restoreState();
}

FAST_HANDLE(FTST) {
    // TODO: most likely not a perfect implementation, for example when it comes to handling subnormals
    u64 mask = ~(C0_BIT | C2_BIT | C3_BIT);
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR class_bits = rec.scratch();
    biscuit::GPR rmask = rec.scratch();
    biscuit::GPR negative_bit = rec.scratch();
    biscuit::GPR equal_bit = rec.scratch();
    biscuit::GPR nan_bit = rec.scratch();
    as.LI(rmask, mask);
    biscuit::GPR fsw = rec.scratch();
    as.LHU(fsw, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
    as.FCLASS_D(class_bits, st0);
    as.AND(fsw, fsw, rmask);

    as.ANDI(negative_bit, class_bits, 0b111);
    as.SNEZ(negative_bit, negative_bit);
    as.SLLI(negative_bit, negative_bit, 8);

    as.SRLI(equal_bit, class_bits, 3);
    as.ANDI(equal_bit, equal_bit, 0b11);
    as.SNEZ(equal_bit, equal_bit);
    as.SLLI(equal_bit, equal_bit, 14);

    as.SRLI(nan_bit, class_bits, 8);
    as.ANDI(nan_bit, nan_bit, 0b11);
    as.SNEZ(nan_bit, nan_bit);
    as.SLLI(rmask, nan_bit, 8);
    as.SLLI(nan_bit, nan_bit, 10);
    as.OR(rmask, rmask, nan_bit);
    as.SLLI(nan_bit, nan_bit, 4);
    as.OR(rmask, rmask, nan_bit);

    as.OR(fsw, fsw, rmask);
    as.OR(fsw, fsw, negative_bit);
    as.OR(fsw, fsw, equal_bit);

    as.SH(fsw, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
}

FAST_HANDLE(FPATAN) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fpatan));
    rec.restoreState();

    // FPATAN also pops the stack
    rec.popX87();
}

FAST_HANDLE(FPTAN) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fptan));
    rec.restoreState();

    // FPTAN also pushes 1.0 for compatibility reasons
    biscuit::GPR temp = rec.scratch();
    biscuit::FPR one = rec.pushX87();
    as.LI(temp, 0x3FF0000000000000ull);
    as.FMV_D_X(one, temp);
}

FAST_HANDLE(FWAIT) {
    WARN("FWAIT encountered, treating as NOP");
}

FAST_HANDLE(FFREE) {
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].reg.value >= ZYDIS_REGISTER_ST0 &&
           operands[0].reg.value <= ZYDIS_REGISTER_ST7);
    biscuit::GPR tag = rec.scratch();
    biscuit::GPR top = rec.getTOP();
    as.ADDI(top, top, operands[0].reg.value - ZYDIS_REGISTER_ST0);
    as.ANDI(top, top, 0b111);
    as.LBU(tag, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
    as.BCLR(tag, tag, top);
    as.SB(tag, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
}

FAST_HANDLE(FFREEP) {
    ERROR("FFREEP is unimplemented for reduced precision");
}

FAST_HANDLE(FPREM) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fprem));
    rec.restoreState();
}

FAST_HANDLE(FPREM1) {
    ERROR("FPREM1 is unimplemented for reduced precision");
}

FAST_HANDLE(FXTRACT) {
    ERROR("FXTRACT is unimplemented for reduced precision");
}

FAST_HANDLE(FINCSTP) {
    ERROR("FINCSTP is unimplemented for reduced precision");
}

FAST_HANDLE(FDECSTP) {
    ERROR("FDECSTP is unimplemented for reduced precision");
}

FAST_HANDLE(F2XM1) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_f2xm1));
    rec.restoreState();
}

FAST_HANDLE(FSCALE) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fscale));
    rec.restoreState();
}

FAST_HANDLE(FYL2X) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fyl2x));
    rec.restoreState();

    // FYL2X also pops the stack
    rec.popX87();
}

FAST_HANDLE(FYL2XP1) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fyl2xp1));
    rec.restoreState();

    // FYL2XP1 also pops the stack
    rec.popX87();
}

FAST_HANDLE(FXAM) {
    rec.writebackState();
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offsetof(ThreadState, felix86_fxam));
    rec.restoreState();
}

FAST_HANDLE(FNSTENV) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    if (instruction.attributes & ZYDIS_ATTRIB_HAS_OPERANDSIZE) {
        rec.callPointer(offsetof(ThreadState, felix86_fstenv_16));
    } else {
        rec.callPointer(offsetof(ThreadState, felix86_fstenv_32));
    }
    rec.restoreState();
}

FAST_HANDLE(FNSTSW) {
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR top = rec.getTOP();
    as.LHU(temp, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
    as.SLLI(top, top, 11);
    as.OR(temp, temp, top);
    rec.setGPR(&operands[0], temp, 16);
}

FAST_HANDLE(FLDENV) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    if (instruction.attributes & ZYDIS_ATTRIB_HAS_OPERANDSIZE) {
        rec.callPointer(offsetof(ThreadState, felix86_fldenv_16));
    } else {
        rec.callPointer(offsetof(ThreadState, felix86_fldenv_32));
    }
    rec.restoreState();
}

static void FIST(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedOperand* operands, bool pop, RMode mode = RMode::DYN) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR integer = rec.scratch();
    biscuit::GPR max = rec.scratch();
    biscuit::FPR max_f = rec.scratchFPR();
    biscuit::GPR class_bits = rec.scratch();
    biscuit::GPR cond = rec.scratch();

    if (operands[0].size == 16) {
        as.LI(max, 0x8000 - 1);
        as.FCVT_D_W(max_f, max);
        as.ADDI(max, max, 1);
        as.FCVT_W_D(integer, st0, mode);
    } else if (operands[0].size == 32) {
        as.LI(max, 0x8000'0000 - 1);
        as.FCVT_D_W(max_f, max);
        as.ADDI(max, max, 1);
        as.FCVT_W_D(integer, st0, mode);
    } else if (operands[0].size == 64) {
        as.LI(max, 0x8000'0000'0000'0000 - 1);
        as.FCVT_D_L(max_f, max);
        as.ADDI(max, max, 1);
        as.FCVT_L_D(integer, st0, mode);
    } else {
        UNREACHABLE();
    }

    as.FLT_D(cond, max_f, st0);
    as.FCLASS_D(class_bits, st0);
    as.ANDI(class_bits, class_bits, 0b1110000001);
    as.SNEZ(class_bits, class_bits);
    as.OR(cond, cond, class_bits);
    rec.cmov(integer, max, integer, cond);

    rec.popScratch();
    rec.popScratch();

    if (operands[0].size == 16) {
        rec.writeMemory(integer, address, 0, X86_SIZE_WORD);
    } else if (operands[0].size == 32) {
        rec.writeMemory(integer, address, 0, X86_SIZE_DWORD);
    } else if (operands[0].size == 64) {
        rec.writeMemory(integer, address, 0, X86_SIZE_QWORD);
    }

    if (pop) {
        rec.popX87();
    }
}

FAST_HANDLE(FIST) {
    FIST(rec, rip, as, operands, false);
}

FAST_HANDLE(FISTP) {
    FIST(rec, rip, as, operands, true);
}

FAST_HANDLE(FISTTP) {
    FIST(rec, rip, as, operands, true, RMode::RTZ);
}

static void FCOMI(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, bool pop) {
    biscuit::GPR cond = rec.scratch();
    biscuit::GPR cond2 = rec.scratch();
    biscuit::FPR st0 = rec.getST(&operands[0]);
    biscuit::FPR sti = rec.getST(&operands[1]);

    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cf = rec.flag(X86_REF_CF);

    Label less_than, equal, greater_than, unordered, end;

    // Most likely result - not unordered
    as.SB(x0, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());

    as.FEQ_D(cond, st0, st0);
    as.FEQ_D(cond2, sti, sti);
    as.AND(cond, cond, cond2);
    as.BEQZ(cond, &unordered);

    as.FLT_D(cond, st0, sti);
    as.BNEZ(cond, &less_than);

    as.FLT_D(cond, sti, st0);
    as.BNEZ(cond, &greater_than);

    // Implicit fallthrough for when comparison is equal (not less than, not greater than, not unordered)
    as.LI(zf, 1);
    as.LI(cf, 0);
    as.J(&end);

    as.Bind(&greater_than);
    as.LI(zf, 0);
    as.LI(cf, 0);
    as.J(&end);

    as.Bind(&unordered);
    as.LI(zf, 1);
    as.LI(cf, 1);
    as.SB(cf, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    as.J(&end);

    as.Bind(&less_than);
    as.LI(zf, 0);
    as.LI(cf, 1);

    as.Bind(&end);

    rec.resetScratch();
    if (pop) {
        rec.popX87();
    }
}

// We don't support exceptions ATM, same as FUCOMI
FAST_HANDLE(FCOMI) {
    FCOMI(rec, as, operands, false);
}

FAST_HANDLE(FUCOMI) {
    FCOMI(rec, as, operands, false);
}

FAST_HANDLE(FCOMIP) {
    FCOMI(rec, as, operands, true);
}

FAST_HANDLE(FUCOMIP) {
    FCOMI(rec, as, operands, true);
}

FAST_HANDLE(FICOM) {
    ERROR("FICOM is unimplemented in reduced precision mode");
}

FAST_HANDLE(FICOMP) {
    ERROR("FICOMP is unimplemented in reduced precision mode");
}

static void FCOM(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, int pop_count) {
    biscuit::FPR st0, src;
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].reg.value == ZYDIS_REGISTER_ST0) {
        st0 = rec.getST(&operands[0]);
        src = rec.getST(&operands[1]);
    } else {
        st0 = rec.getST(&operands[1]);
        src = rec.getST(&operands[0]);
    }

    biscuit::GPR c0 = rec.scratch();
    biscuit::GPR c2 = rec.scratch();
    biscuit::GPR c3 = rec.scratch();
    biscuit::GPR nan1 = rec.scratch();
    biscuit::GPR nan2 = rec.scratch();

    // Branchless way of doing this
    as.LI(c0, 0);
    as.LI(c2, 0);
    as.LI(c3, 0);
    as.FEQ_D(nan1, st0, st0);
    as.XORI(nan1, nan1, 1);
    as.FEQ_D(nan2, src, src);
    as.XORI(nan2, nan2, 1);
    as.OR(nan1, nan1, nan2);

    as.FLT_D(c0, st0, src);
    as.FEQ_D(c3, st0, src);
    // If either is NaN set all to 1s
    as.OR(c0, c0, nan1);
    as.OR(c3, c3, nan1);
    as.OR(c2, c2, nan1);
    as.SLLI(c2, c2, 10);
    as.SLLI(c0, c0, 8);
    as.SLLI(c3, c3, 14);
    as.OR(c0, c0, c2);
    as.OR(c0, c0, c3);

    as.SH(c0, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());

    rec.resetScratch();
    if (pop_count == 1) {
        rec.popX87();
    } else if (pop_count == 2) {
        // TODO: optimize me please
        rec.popX87();
        rec.popX87();
    }
}

FAST_HANDLE(FCOM) {
    FCOM(rec, as, operands, 0);
}

FAST_HANDLE(FCOMP) {
    FCOM(rec, as, operands, 1);
}

FAST_HANDLE(FCOMPP) {
    FCOM(rec, as, operands, 2);
}

FAST_HANDLE(FUCOM) {
    FCOM(rec, as, operands, 0);
}

FAST_HANDLE(FUCOMP) {
    FCOM(rec, as, operands, 1);
}

FAST_HANDLE(FUCOMPP) {
    FCOM(rec, as, operands, 2);
}

FAST_HANDLE(FRNDINT) {
    biscuit::FPR st0 = rec.getST(0);
    biscuit::GPR temp = rec.scratch();
    if (Extensions::Zfa) {
        as.FROUND_D(st0, st0);
    } else {
        // TODO: this is less accurate, check if double > INT32_MAX
        as.FCVT_L_D(temp, st0);
        as.FCVT_D_L(st0, temp);
    }
    rec.setST(0, st0);
}

FAST_HANDLE(FCHS) {
    biscuit::FPR st0 = rec.getST(0);
    as.FNEG_D(st0, st0);
    rec.setST(0, st0);
}

FAST_HANDLE(FLD1) {
    biscuit::FPR st = rec.pushX87();

    if (Extensions::Zfa) {
        as.FLI_D(st, 1.0);
    } else {
        biscuit::GPR temp = rec.scratch();
        as.LI(temp, 0x3FF0000000000000ull);
        as.FMV_D_X(st, temp);
    }
}

FAST_HANDLE(FLDL2T) {
    constexpr u64 value = 0x400A'934F'0979'A371ull;
    biscuit::FPR st = rec.pushX87();
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, value);
    as.FMV_D_X(st, temp);
}

FAST_HANDLE(FLDL2E) {
    constexpr u64 value = 0x3FF7'1547'652B'82FEull;
    biscuit::FPR st = rec.pushX87();
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, value);
    as.FMV_D_X(st, temp);
}

FAST_HANDLE(FLDPI) {
    constexpr u64 value = 0x4009'21FB'5444'2D18ull;
    biscuit::FPR st = rec.pushX87();
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, value);
    as.FMV_D_X(st, temp);
}

FAST_HANDLE(FLDLG2) {
    constexpr u64 value = 0x3FD3'4413'509F'79FFull;
    biscuit::FPR st = rec.pushX87();
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, value);
    as.FMV_D_X(st, temp);
}

FAST_HANDLE(FLDLN2) {
    constexpr u64 value = 0x3FE6'2E42'FEFA'39EFull;
    biscuit::FPR st = rec.pushX87();
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, value);
    as.FMV_D_X(st, temp);
}

FAST_HANDLE(FLDZ) {
    biscuit::FPR st = rec.pushX87();
    as.FMV_D_X(st, x0);
}

FAST_HANDLE(FABS) {
    biscuit::FPR st0 = rec.getST(0);
    as.FABS_D(st0, st0);
    rec.setST(0, st0);
}

FAST_HANDLE(FNSTCW) {
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR temp = rec.scratch();
    as.LHU(temp, offsetof(ThreadState, ctx.fpu_cw), Allocations::threadStatePointer());
    as.SH(temp, 0, address);
}

FAST_HANDLE(FLDCW) {
    biscuit::GPR address = rec.lea(&operands[0]);
    biscuit::GPR temp = rec.scratch();
    as.LHU(temp, 0, address);
    as.SH(temp, offsetof(ThreadState, ctx.fpu_cw), Allocations::threadStatePointer());

    biscuit::GPR rc = rec.scratch();
    // Extract rounding mode from FPU control word
    as.SRLI(rc, temp, 10);
    as.ANDI(rc, rc, 0b11);

    // Here's how the rounding modes match up
    // 00 - Round to nearest (even) x86 -> 00 RISC-V
    // 01 - Round down (towards -inf) x86 -> 10 RISC-V
    // 10 - Round up (towards +inf) x86 -> 11 RISC-V
    // 11 - Round towards zero x86 -> 01 RISC-V
    // So we can shift the following bit sequence to the right and mask it
    // 01111000, shift by the rc * 2 and we get the RISC-V rounding mode
    as.SLLI(rc, rc, 1);
    as.LI(temp, 0b01111000);
    as.SRL(temp, temp, rc);
    as.ANDI(temp, temp, 0b11);
    as.SB(temp, offsetof(ThreadState, ctx.rmode_x87), Allocations::threadStatePointer());

    if (g_config.reduced_precision) {
        as.FSRM(x0, temp);
        rec.setFsrmSSE(false);
    }
}

FAST_HANDLE(FNINIT) {
    biscuit::GPR temp = rec.scratch();
    as.LI(temp, 0x037F);
    as.SH(temp, offsetof(ThreadState, ctx.fpu_cw), Allocations::threadStatePointer());

    // Since our tag word is abridged we use zeroes for empty
    as.SB(x0, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());

    as.SB(x0, offsetof(ThreadState, ctx.fpu_top), Allocations::threadStatePointer());
    as.SH(x0, offsetof(ThreadState, ctx.fpu_sw), Allocations::threadStatePointer());
    as.SD(x0, offsetof(ThreadState, ctx.fpu_ip), Allocations::threadStatePointer());

    // FINIT sets it to nearest neighbor which happens to be 0 in both x86 and RISC-V
    as.SB(x0, offsetof(ThreadState, ctx.rmode_x87), Allocations::threadStatePointer());
    if (g_config.reduced_precision) {
        as.FSRM(x0);
        rec.setFsrmSSE(false);
    }
    rec.resetX87();
}

static void FCMOV(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, biscuit::GPR cond) {
    biscuit::Label not_true;
    as.BEQZ(cond, &not_true);
    biscuit::FPR sti = rec.getST(&operands[1]);
    rec.setST(0, sti);
    as.Bind(&not_true);
}

FAST_HANDLE(FCMOVB) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    FCMOV(rec, as, operands, cf);
}

FAST_HANDLE(FCMOVE) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    FCMOV(rec, as, operands, zf);
}

FAST_HANDLE(FCMOVBE) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.OR(cond, cf, zf);
    FCMOV(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVU) {
    biscuit::GPR pf = rec.flag(X86_REF_PF);
    FCMOV(rec, as, operands, pf);
}

FAST_HANDLE(FCMOVNB) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, cf, 1);
    FCMOV(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNE) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, zf, 1);
    FCMOV(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNBE) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.OR(cond, cf, zf);
    as.XORI(cond, cond, 1);
    FCMOV(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNU) {
    biscuit::GPR pf = rec.flag(X86_REF_PF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, pf, 1);
    FCMOV(rec, as, operands, cond);
}

FAST_HANDLE(FNSAVE) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    if (instruction.attributes & ZYDIS_ATTRIB_HAS_OPERANDSIZE) {
        rec.callPointer(offsetof(ThreadState, felix86_fsave_16));
    } else {
        rec.callPointer(offsetof(ThreadState, felix86_fsave_32));
    }
    rec.restoreState();
    fast_FNINIT(rec, as, state);
}

FAST_HANDLE(FRSTOR) {
    biscuit::GPR address = rec.lea(&operands[0]);
    rec.writebackState();
    as.MV(a1, address);
    as.MV(a0, Allocations::threadStatePointer());
    static_assert(offsetof(ThreadState, ctx) == 0);
    if (instruction.attributes & ZYDIS_ATTRIB_HAS_OPERANDSIZE) {
        rec.callPointer(offsetof(ThreadState, felix86_frstor_16));
    } else {
        rec.callPointer(offsetof(ThreadState, felix86_frstor_32));
    }
    rec.restoreState();
}

using x87_zero_operand_t = void (*)(ThreadState*);
using x87_one_operand_t = void (*)(ThreadState*, extFloat80_t*, int);
using x87_two_operand_t = void (*)(ThreadState*, extFloat80_t*, extFloat80_t*, int);

template <class Func>
inline static void x87_Operation(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands,
                                 Func operation, int offset) {
    if (true) {
        // TODO: only writeback if we didn't already in the previous instr
        rec.writebackState();
    }

#define GET_OP(num)                                                                                                                                  \
    if (operands[num].type == ZYDIS_OPERAND_TYPE_REGISTER) {                                                                                         \
        biscuit::GPR top = rec.getTOP();                                                                                                             \
        as.ADDI(top, top, operands[num].reg.value - ZYDIS_REGISTER_ST0);                                                                             \
        as.ANDI(top, top, 0b111);                                                                                                                    \
        as.SH2ADD(top, top, top);                                                                                                                    \
        as.SLLI(top, top, 1);                                                                                                                        \
        ASSERT(operands[num].reg.value >= ZYDIS_REGISTER_ST0 && operands[num].reg.value <= ZYDIS_REGISTER_ST7);                                      \
        as.ADD(top, top, Allocations::threadStatePointer());                                                                                         \
        as.ADDI(biscuit::GPR(a##num.Index() + 1), top, offsetof(ThreadState, ctx.st));                                                               \
        rec.popScratch();                                                                                                                            \
    } else if (operands[num].type == ZYDIS_OPERAND_TYPE_MEMORY) {                                                                                    \
        biscuit::GPR addr = rec.lea(&operands[num]);                                                                                                 \
        as.MV(biscuit::GPR(a##num.Index() + 1), addr);                                                                                               \
    } else {                                                                                                                                         \
        UNREACHABLE();                                                                                                                               \
    }
    if constexpr (std::is_same_v<Func, x87_zero_operand_t>) {
        // No operands to load
    } else if constexpr (std::is_same_v<Func, x87_two_operand_t>) {
        GET_OP(0);
        GET_OP(1);
        if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            as.LI(a3, operands[0].size);
        } else {
            ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER);
            as.LI(a3, 0);
        }
        ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER);
    } else if constexpr (std::is_same_v<Func, x87_one_operand_t>) {
        GET_OP(0);
        if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            as.LI(a2, operands[0].size);
        } else {
            ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER);
            as.LI(a2, 0);
        }
    } else {
        static_assert(false);
    }
#undef GET_OP
    as.MV(a0, Allocations::threadStatePointer());
    rec.callPointer(offset);

    if (true) {
        // TODO: only restore if next instr isn't x87
        rec.restoreState();
    }

    u64 ripreg_offset = rip + instruction.length - rec.getCurrentRipregValue();
    if (ripreg_offset != 0) {
        biscuit::GPR ripreg = Allocations::RIP();
        rec.setCurrentRipregValue(rec.getCurrentRipregValue() + ripreg_offset);
        rec.addi(ripreg, ripreg, ripreg_offset);
    }
    rec.insertSafepoint();
}

#define X87_HANDLE(name)                                                                                                                             \
    FAST_HANDLE(name##_80) {                                                                                                                         \
        x87_Operation(rec, rip, as, instruction, operands, felix86_x87_##name, offsetof(ThreadState, felix86_x87_##name));                           \
    }

FAST_HANDLE(FNSTCW_80) {
    fast_FNSTCW(rec, as, state);
}

FAST_HANDLE(FLDCW_80) {
    fast_FLDCW(rec, as, state);
}

FAST_HANDLE(FNCLEX_80) {
    fast_FNCLEX(rec, as, state);
}

FAST_HANDLE(FXSAVE_80) {
    fast_FXSAVE(rec, as, state);
}

FAST_HANDLE(FXSAVE64_80) {
    fast_FXSAVE64(rec, as, state);
}

FAST_HANDLE(FXRSTOR_80) {
    fast_FXRSTOR(rec, as, state);
}

FAST_HANDLE(FXRSTOR64_80) {
    fast_FXRSTOR64(rec, as, state);
}

FAST_HANDLE(FWAIT_80) {
    WARN("FWAIT encountered, treating as NOP");
}

X87_HANDLE(FLD);

X87_HANDLE(FILD);

X87_HANDLE(FST);

X87_HANDLE(FSTP);

X87_HANDLE(FDIV);

X87_HANDLE(FDIVP);

X87_HANDLE(FIDIV);

X87_HANDLE(FDIVR);

X87_HANDLE(FDIVRP);

X87_HANDLE(FIDIVR);

X87_HANDLE(FMUL);

X87_HANDLE(FMULP);

X87_HANDLE(FIMUL);

X87_HANDLE(FABS);

X87_HANDLE(FADD);

X87_HANDLE(FADDP);

X87_HANDLE(FIADD);

X87_HANDLE(FSUB);

X87_HANDLE(FSUBP);

X87_HANDLE(FISUB);

X87_HANDLE(FSUBR);

X87_HANDLE(FSUBRP);

X87_HANDLE(FISUBR);

X87_HANDLE(FSQRT);

X87_HANDLE(FSIN);

X87_HANDLE(FCOS);

X87_HANDLE(FSINCOS);

X87_HANDLE(FPATAN);

X87_HANDLE(FPTAN);

X87_HANDLE(FPREM);

X87_HANDLE(FPREM1);

X87_HANDLE(FINCSTP);

X87_HANDLE(FDECSTP);

FAST_HANDLE(FNSTSW_80) {
    fast_FNSTSW(rec, as, state);
}

FAST_HANDLE(FNSTENV_80) {
    fast_FNSTENV(rec, as, state);
}

FAST_HANDLE(FLDENV_80) {
    fast_FLDENV(rec, as, state);
}

X87_HANDLE(FXCH);

X87_HANDLE(FTST);

X87_HANDLE(FCOM);

X87_HANDLE(FCOMP);

X87_HANDLE(FCOMPP);

X87_HANDLE(FUCOM);

X87_HANDLE(FUCOMP);

X87_HANDLE(FUCOMPP);

X87_HANDLE(FCOMI);

X87_HANDLE(FCOMIP);

X87_HANDLE(FUCOMI);

X87_HANDLE(FUCOMIP);

X87_HANDLE(FICOM);

X87_HANDLE(FICOMP);

X87_HANDLE(FRNDINT);

X87_HANDLE(F2XM1);

X87_HANDLE(FYL2X);

X87_HANDLE(FYL2XP1);

X87_HANDLE(FSCALE);

X87_HANDLE(FXTRACT);

X87_HANDLE(FLDZ);

X87_HANDLE(FLD1);

X87_HANDLE(FLDL2T);

X87_HANDLE(FLDL2E);

X87_HANDLE(FLDPI);

X87_HANDLE(FLDLG2);

X87_HANDLE(FLDLN2);

X87_HANDLE(FIST);

X87_HANDLE(FISTP);

X87_HANDLE(FISTTP);

X87_HANDLE(FCHS);

X87_HANDLE(FBLD);

X87_HANDLE(FBSTP);

void FCMOV_80(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, biscuit::GPR cond) {
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();
    biscuit::Label not_true;
    as.BEQZ(cond, &not_true);
    x86_ref_e src = rec.zydisToRef(operands[1].reg.value);
    ASSERT(src >= X86_REF_ST0 && src <= X86_REF_ST7);
    int index = src - X86_REF_ST0;
    biscuit::GPR top = rec.getTOP();
    biscuit::GPR top0 = rec.scratch();
    biscuit::GPR topi = rec.scratch();
    as.ADDI(topi, top, index);
    as.ANDI(topi, topi, 0b111);
    as.MV(top0, top);
    as.SH2ADD(top0, top0, top0);
    as.SLLI(top0, top0, 1);
    as.SH2ADD(topi, topi, topi);
    as.SLLI(topi, topi, 1);
    as.ADD(top0, top0, Allocations::threadStatePointer());
    as.ADD(topi, topi, Allocations::threadStatePointer());
    as.LD(temp1, offsetof(ThreadState, ctx.st), topi);
    as.LHU(temp2, offsetof(ThreadState, ctx.st) + sizeof(u64), topi);
    as.SD(temp1, offsetof(ThreadState, ctx.st), top0);
    as.SH(temp2, offsetof(ThreadState, ctx.st) + sizeof(u64), top0);
    as.LBU(temp1, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
    as.BSET(temp1, temp1, top);
    as.SB(temp1, offsetof(ThreadState, ctx.fpu_tw), Allocations::threadStatePointer());
    as.Bind(&not_true);
}

FAST_HANDLE(FCMOVB_80) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    FCMOV_80(rec, as, operands, cf);
}

FAST_HANDLE(FCMOVE_80) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    FCMOV_80(rec, as, operands, zf);
}

FAST_HANDLE(FCMOVBE_80) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.OR(cond, cf, zf);
    FCMOV_80(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVU_80) {
    biscuit::GPR pf = rec.flag(X86_REF_PF);
    FCMOV_80(rec, as, operands, pf);
}

FAST_HANDLE(FCMOVNB_80) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, cf, 1);
    FCMOV_80(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNE_80) {
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, zf, 1);
    FCMOV_80(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNBE_80) {
    biscuit::GPR cf = rec.flag(X86_REF_CF);
    biscuit::GPR zf = rec.flag(X86_REF_ZF);
    biscuit::GPR cond = rec.scratch();
    as.OR(cond, cf, zf);
    as.XORI(cond, cond, 1);
    FCMOV_80(rec, as, operands, cond);
}

FAST_HANDLE(FCMOVNU_80) {
    biscuit::GPR pf = rec.flag(X86_REF_PF);
    biscuit::GPR cond = rec.scratch();
    as.XORI(cond, pf, 1);
    FCMOV_80(rec, as, operands, cond);
}

FAST_HANDLE(FNINIT_80) {
    fast_FNINIT(rec, as, state);
}

X87_HANDLE(FXAM);

FAST_HANDLE(FNSAVE_80) {
    fast_FNSAVE(rec, as, state);
}

FAST_HANDLE(FRSTOR_80) {
    fast_FRSTOR(rec, as, state);
}

FAST_HANDLE(FFREE_80) {
    fast_FFREE(rec, as, state);
}

X87_HANDLE(FFREEP);

#undef X87_HANDLE

FAST_HANDLE(INT3) {
    WARN_ONCE("INT3 instruction being compiled?");
    as.SD(x0, 0, x0);
    // This hint will tell the handle_synchronous signal handler to change si_code to SI_KERNEL
    // which is the behavior on x86
    as.SLTIU(x0, x0, FELIX86_HINT_INT3);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(INT1) {
    WARN("INT1 encountered");
    as.SD(x0, 0, x0);
    as.SLTIU(x0, x0, FELIX86_HINT_INT1);
    // Unreachable
    as.C_UNDEF();
    as.C_UNDEF();
}

FAST_HANDLE(INT) {
    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE);
    if (operands[0].imm.value.u == 0x80) {
        // Flush any potential x87 and MMX state so we can insert a safepoint
        rec.flushX87();

        if (Seccomp::hasFilters() && !g_config.seccomp_always_allow) {
            // Copy the filters over at the start of the syscall
            Seccomp::emitFilters(as);
        }

        u64 offset = rip - rec.getCurrentRipregValue();
        biscuit::GPR ripreg = Allocations::RIP();
        if (offset != 0) {
            rec.setCurrentRipregValue(rec.getCurrentRipregValue() + offset);
            rec.addi(ripreg, ripreg, offset);
        }
        rec.insertSafepoint();
        rec.writebackState();
        as.MV(a0, sp);
        as.ADDI(a1, ripreg, instruction.length);
        as.LI(a3, 1);
        rec.callSyscallThunk();
        rec.restoreState();

        biscuit::Label after;
        // TODO: we can get this faster by returning
        biscuit::GPR temp = rec.scratch();
        biscuit::Label changed;
        as.LBU(temp, offsetof(ThreadState, sigreturned), Allocations::threadStatePointer());
        as.BNEZ(temp, &changed);
        as.LI(temp, rip);
        as.BNE(ripreg, temp, &changed);
        as.LHU(temp, offsetof(ThreadState, ctx.cs), Allocations::threadStatePointer());
        as.ADDI(temp, temp, MODE32 ? -0x23 : -0x33);
        as.BEQZ(temp, &after);
        as.Bind(&changed);
        // RIP or CS changed during syscall. This happens on sigreturn. Go back to dispatcher
        rec.backToDispatcher(MODE32, false, true);
        as.Bind(&after);

        rec.setCurrentRipregValue(rec.getCurrentRipregValue() + instruction.length);
        rec.addi(ripreg, ripreg, instruction.length);
        rec.insertSafepoint(Safepoint::AfterSyscall); // See SYSCALL handler
        rec.exitIfPendingCacheClear();
    } else if (operands[0].imm.value.u == 3) {
        fast_INT3(rec, as, state);
    } else {
        WARN("INT encountered with unknown immediate: %lx", operands[0].imm.value.u);
        as.SD(x0, 0, x0);
        // This hint will tell the handle_synchronous signal handler to change si_code from SEGV_MAPERR to SI_KERNEL
        // which is the behavior on x86
        as.SLTIU(x0, x0, FELIX86_HINT_INT_GP);
        // Also expose the vector
        as.SLTIU(x0, x0, operands[0].imm.value.u & 0xFF);
        // Unreachable
        as.C_UNDEF();
        as.C_UNDEF();
    }

    if (MODE32) {
        ASSERT(rec.getCurrentRipregValue() <= UINT32_MAX);
    }
}

static void callThunkTrampoline(Recompiler& rec, Assembler& as, u64 rip_after, void* trampoline) {
    biscuit::GPR ripreg = Allocations::RIP();
    u64 offset = rip_after - rec.getCurrentRipregValue();
    if (offset != 0) {
        rec.setCurrentRipregValue(rip_after);
        rec.addi(ripreg, ripreg, offset);
    }
    rec.writebackState();
    CommonEmit::call(as, (u64)trampoline, true);
    rec.restoreState();
}

// INVLPG is used during thunking to do various special stuff based on the operand
// It is an instruction that no userspace program should ever use which is why it was picked
// ----------------------------------------------------------------------------------------------------
// <!> <!> See src/felix86/hle/guest_libs/README.md for more info on these functions <!> <!>
FAST_HANDLE(INVLPG) {
    enum {
        INVLPG_GENERATE_TRAMPOLINE = ZYDIS_REGISTER_RAX,
        INVLPG_THUNK_CONSTRUCTOR = ZYDIS_REGISTER_RBX,
        INVLPG_GENERATE_TRAMPOLINE_PTR = ZYDIS_REGISTER_RCX,
        INVLPG_GUEST_CODE_FINISHED = ZYDIS_REGISTER_RDX,
        INVLPG_VDSO = ZYDIS_REGISTER_RSI,
    };

    ASSERT(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY);

    if ((int)operands[0].mem.base != INVLPG_VDSO) {
        if (g_config.thunks_path.empty()) {
            ERROR("INVLPG while thunking path not set?");
        }

        ASSERT_MSG(instruction.length == 3, "Hit INVLPG instruction but it's not 3 bytes?");
    }

    switch (operands[0].mem.base) {
    case INVLPG_VDSO: {
        rec.writebackState();
        as.MV(a0, Allocations::threadStatePointer());
        as.LI(a1, operands[0].mem.disp.value);
        CommonEmit::call(as, (u64)VDSO::dispatch, true);
        rec.restoreState();
        break;
    }
    case INVLPG_GENERATE_TRAMPOLINE: {
        const char* name = (const char*)(rip + instruction.length);
        size_t name_size = strlen(name);
        ASSERT(name_size > 0);
        VERBOSE("Generating trampoline for %s", name);
        void* trampoline = Thunks::getTrampoline(name);
        ASSERT_MSG(trampoline != nullptr, "Failed to install trampoline for \"%s\" (%lx)", name, (u64)name);
        callThunkTrampoline(rec, as, rip + instruction.length + name_size + 1, trampoline);
        break;
    }
    case INVLPG_GENERATE_TRAMPOLINE_PTR: {
        // Instead of generating a trampoline using a name, generate one using a ptr
        // This is good when we want to generate a trampoline when we have a host ptr ie. from getprocaddr functions
        // and we know its signature but we need a way to make the guest switch to host code when it tries to jump to that host ptr
        u64* address_ptr = (u64*)(rip + instruction.length);
        u64 address = *address_ptr;
        const char* signature = (const char*)(rip + instruction.length + 8);
        size_t signature_size = strlen(signature);
        const char* name = (const char*)(rip + instruction.length + 8 + signature_size + 1);
        size_t name_size = strlen(name);
        VERBOSE("Generating trampoline for %lx (%s %s)", address, name, signature);
        void* trampoline = Thunks::getTrampoline(name, signature, address);
        ASSERT_MSG(trampoline != nullptr, "Failed to install trampoline for %lx", address);
        callThunkTrampoline(rec, as, rip + instruction.length + 8 + signature_size + 1 + name_size + 1, trampoline);
        break;
    }
    case INVLPG_THUNK_CONSTRUCTOR: {
        u8* signature = (u8*)(rip + instruction.length + 1);
        ASSERT_MSG(*(u32*)signature == 0x12345678, "Signature check failed on library constructor");
        u8* offset_addr = signature + 4;
        i32 rel_offset = *(i32*)offset_addr;
        u64 pointers = (u64)offset_addr + 4 + rel_offset;
        ASSERT_MSG((pointers & 0b111) == 0, "Pointer table not aligned?");

        const char* name = (const char*)*(u64*)pointers;
        GuestPointers* guest_pointers = (GuestPointers*)(pointers + 8);
        ASSERT_MSG(name, "Library name is null?");
        ASSERT_MSG(strlen(name) < 30, "Library name too long? For thunked library %s", name);
        VERBOSE("Running constructor for thunked library %s", name);

        Thunks::runConstructor(name, guest_pointers);
        break;
    }
    case INVLPG_GUEST_CODE_FINISHED: {
        rec.writebackState();
        as.MV(a0, sp);
        rec.callPointer(offsetof(ThreadState, felix86_exit_dispatcher));
        break;
    }
    default: {
        ERROR("Unknown INVLPG instruction base operand?");
        break;
    }
    }
}

FAST_HANDLE(ANDN) {
    biscuit::GPR result = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::GPR src1 = rec.getGPR(&operands[1], X86_SIZE_QWORD);
    biscuit::GPR src2;
    if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        src2 = rec.getGPR(&operands[2]);
    } else {
        src2 = rec.getGPR(&operands[2], X86_SIZE_QWORD);
    }
    as.ANDN(result, src2, src1);
    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        rec.updateSign(result, rec.zydisToSize(operands[0].size));
    }
    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        rec.updateZero(result, rec.zydisToSize(operands[0].size));
    }
    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        rec.clearFlag(X86_REF_OF);
    }
    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        rec.clearFlag(X86_REF_CF);
    }
    rec.setGPR(&operands[0], result);
}

// AVX starts here...
FAST_HANDLE(VMOVAPS) {
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER &&
        operands[0].reg.value == operands[1].reg.value && operands[0].size == 128) {
        rec.vzeroTopBits(src, src);
    }
    rec.setVec(&operands[0], src);
}

FAST_HANDLE(VMOVAPD) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVUPS) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVUPD) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VLDDQU) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVDQA) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVDQU) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVNTDQ) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVNTDQA) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVNTPS) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVNTPD) {
    fast_VMOVAPS(rec, as, state);
}

FAST_HANDLE(VMOVD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        if (rec.isXMM(rec.zydisToRef(operands[0].reg.value))) {
            biscuit::Vec dst = rec.getVec(&operands[0]);
            biscuit::Vec src;
            if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY || rec.isXMM(rec.zydisToRef(operands[1].reg.value))) {
                src = rec.getVec(&operands[1]);
            } else {
                rec.setVectorState(SEW::E32, 8);
                ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && rec.isGPR(operands[1].reg.value));
                src = rec.scratchVec();
                biscuit::GPR reg = rec.getGPR(&operands[1], X86_SIZE_QWORD);
                as.VMV_SX(src, reg);
            }
            rec.setVectorState(SEW::E32, 8);
            as.VMV(v0, 0b1);
            as.VMNOT(v0, v0);
            rec.v0Modified();
            as.VMERGE(dst, src, 0);
            rec.setVec(&operands[0], dst);
        } else {
            biscuit::GPR dst = rec.scratch();
            biscuit::Vec src = rec.getVec(&operands[1]);
            rec.setVectorState(SEW::E32, 1);
            as.VMV_XS(dst, src);
            rec.setGPR(&operands[0], dst);
        }
    } else {
    }
}

FAST_HANDLE(VMOVQ) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        if (rec.isXMM(rec.zydisToRef(operands[0].reg.value))) {
            biscuit::Vec dst = rec.getVec(&operands[0]);
            biscuit::Vec src;
            if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY || rec.isXMM(rec.zydisToRef(operands[1].reg.value))) {
                src = rec.getVec(&operands[1]);
            } else {
                rec.setVectorState(SEW::E64, 4);
                ASSERT(operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && rec.isGPR(operands[1].reg.value));
                src = rec.scratchVec();
                biscuit::GPR reg = rec.getGPR(&operands[1], X86_SIZE_QWORD);
                as.VMV_SX(src, reg);
            }
            rec.setVectorState(SEW::E64, 4);
            as.VMV(v0, 0b1110);
            rec.v0Modified();
            as.VMERGE(dst, src, 0);
            rec.setVec(&operands[0], dst);
        } else {
            biscuit::GPR dst = rec.scratch();
            biscuit::Vec src = rec.getVec(&operands[1]);
            rec.setVectorState(SEW::E64, 1);
            as.VMV_XS(dst, src);
            rec.setGPR(&operands[0], dst);
        }
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(VMOVSS) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        rec.setVectorState(SEW::E32, 1);
        as.VMV1R(result, src1);
        as.VMV(result, src2);
        rec.setVec(&operands[0], result);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec dst = rec.getVec(&operands[0]);
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E32, 8);
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E32, 1);
        as.VMV(result, src);
        as.VMV1R(dst, result); // skip zero extending because of xmm
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VMOVSD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        rec.setVectorState(SEW::E64, 1);
        as.VMV1R(result, src1);
        as.VMV(result, src2);
        rec.setVec(&operands[0], result);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVec(&operands[0], src);
    } else if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec dst = rec.getVec(&operands[0]);
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 4);
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E64, 1);
        as.VMV(result, src);
        as.VMV1R(dst, result); // skip zero extending because of xmm
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VMOVSHDUP) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();

    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 4);
    as.VSRL(right, src, shift);
    as.VSLL(left, right, shift);
    as.VOR(dst, left, right);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VMOVSLDUP) {
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();

    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 4);
    as.VSLL(left, src, shift);
    as.VSRL(right, left, shift);
    as.VOR(dst, left, right);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VZEROUPPER) {
    biscuit::GPR temp = rec.scratch();
    biscuit::Vec first_group = rec.allocatedVec(X86_REF_XMM0);
    biscuit::Vec second_group = rec.allocatedVec(X86_REF_XMM8);
    as.VSETVLI(temp, x0, SEW::E8);
    rec.vsplat(v0, 0b11001100);
    as.VSETVLI(temp, x0, SEW::E64, LMUL::M8);
    as.VXOR(first_group, first_group, first_group, VecMask::Yes);
    if (!MODE32) {
        as.VXOR(second_group, second_group, second_group, VecMask::Yes);
    }
    rec.v0Modified();
    rec.resetVectorState();
}

FAST_HANDLE(VZEROALL) {
    biscuit::GPR temp = rec.scratch();
    biscuit::Vec first_group = rec.allocatedVec(X86_REF_XMM0);
    biscuit::Vec second_group = rec.allocatedVec(X86_REF_XMM8);
    as.VSETVLI(temp, x0, SEW::E64, LMUL::M8);
    as.VXOR(first_group, first_group, first_group);
    if (!MODE32) {
        as.VXOR(second_group, second_group, second_group);
    }
    rec.resetVectorState();
}

FAST_HANDLE(VMASKMOVDQU) {
    x86_size_e address_width = rec.zydisToSize(instruction.address_width);
    biscuit::GPR address = rec.getGPR(X86_REF_RDI, address_width);
    biscuit::Vec data = rec.getVec(&operands[0]);
    biscuit::Vec mask = rec.getVec(&operands[1]);
    biscuit::GPR imm = rec.scratch();
    as.LI(imm, 0x7F);
    rec.setVectorState(SEW::E8, 16);
    as.VMSGTU(v0, mask, imm); // >= 0x80 -> bit 7 set in element
    as.VSE8(data, address, VecMask::Yes);
    rec.v0Modified();
}

FAST_HANDLE(VMASKMOVPD) {
    int elements = instruction.raw.vex.L ? 4 : 2;
    biscuit::Vec mask = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, elements);
    as.VMSLT(v0, mask, x0);
    rec.v0Modified();
    if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec temp = rec.scratchVec();
        biscuit::GPR address = rec.lea(&operands[2]);
        as.VLE64(temp, address, VecMask::Yes);
        as.VMNOT(v0, v0);
        rec.v0Modified();
        as.VXOR(temp, temp, temp, VecMask::Yes);
        rec.setVec(&operands[0], temp);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec data = rec.getVec(&operands[2]);
        biscuit::GPR address = rec.lea(&operands[0]);
        as.VSE64(data, address, VecMask::Yes);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(VMASKMOVPS) {
    int elements = instruction.raw.vex.L ? 8 : 4;
    biscuit::Vec mask = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, elements);
    as.VMSLT(v0, mask, x0);
    rec.v0Modified();
    if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec temp = rec.scratchVec();
        biscuit::GPR address = rec.lea(&operands[2]);
        as.VLE32(temp, address, VecMask::Yes);
        as.VMNOT(v0, v0);
        rec.v0Modified();
        as.VXOR(temp, temp, temp, VecMask::Yes);
        rec.setVec(&operands[0], temp);
    } else if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec data = rec.getVec(&operands[2]);
        biscuit::GPR address = rec.lea(&operands[0]);
        as.VSE32(data, address, VecMask::Yes);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(VPMASKMOVD) {
    fast_VMASKMOVPS(rec, as, state);
}

FAST_HANDLE(VPMASKMOVQ) {
    fast_VMASKMOVPD(rec, as, state);
}

using FuncPtr2 = void (Assembler::*)(biscuit::Vec, biscuit::Vec, biscuit::VecMask);
using FuncPtr3 = void (Assembler::*)(biscuit::Vec, biscuit::Vec, biscuit::Vec, biscuit::VecMask);

template <typename Func>
inline static void AVX_Operation(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, Func operation,
                                 SEW sew, int elements) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    int element_count = elements == 1 ? 1 : elements / (is_xmms ? 2 : 1);

    // In 1 element operations like vaddss or vsqrtss, bits 127:32/127:64 are src1 bits
    if (element_count == 1 && dst != src1) {
        ASSERT(is_xmms); // aka dst == scratchVec
        as.VMV1R(dst, src1);
    }

    biscuit::Vec src2 = instruction.operand_count == 3 ? rec.getVec(&operands[2]) : src1;
    rec.setVectorState(sew, element_count);
    if constexpr (std::is_same_v<Func, FuncPtr3>) {
        (as.*operation)(dst, src1, src2, VecMask::No);
    } else if constexpr (std::is_same_v<Func, FuncPtr2>) {
        (as.*operation)(dst, src2, VecMask::No);
    } else {
        static_assert(false);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMULHRSW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E16, 16);
    as.VWMUL(product, src1, src2);
    rec.setVectorState(SEW::E32, 16, LMUL::M2);
    as.VSRL(product, product, 14);
    as.VADD(product, product, 1);
    rec.setVectorState(SEW::E16, 16);
    as.VNSRL(dst, product, 1);
    rec.setVec(&operands[0], dst);
}

static void VPSIGN(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vl) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, vl);

    as.VMSLT(v0, src2, x0);
    as.VMV(result, src1);
    as.VRSUB(result, src1, x0, VecMask::Yes);
    as.VMSEQ(v0, src2, x0);
    as.VXOR(result, result, result, VecMask::Yes);

    rec.v0Modified();
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VPSIGND) {
    VPSIGN(rec, rip, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPSIGNW) {
    VPSIGN(rec, rip, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPSIGNB) {
    VPSIGN(rec, rip, as, instruction, operands, SEW::E8, 32);
}

FAST_HANDLE(VADDSS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFADD, SEW::E32, 1);
}

FAST_HANDLE(VSUBSS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFSUB, SEW::E32, 1);
}

FAST_HANDLE(VMULSS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFMUL, SEW::E32, 1);
}

FAST_HANDLE(VDIVSS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFDIV, SEW::E32, 1);
}

FAST_HANDLE(VSQRTSS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFSQRT, SEW::E32, 1);
}

FAST_HANDLE(VADDSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFADD, SEW::E64, 1);
}

FAST_HANDLE(VSUBSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFSUB, SEW::E64, 1);
}

FAST_HANDLE(VMULSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFMUL, SEW::E64, 1);
}

FAST_HANDLE(VDIVSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFDIV, SEW::E64, 1);
}

FAST_HANDLE(VSQRTSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFSQRT, SEW::E64, 1);
}

FAST_HANDLE(VADDPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFADD, SEW::E32, 8);
}

FAST_HANDLE(VSUBPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFSUB, SEW::E32, 8);
}

FAST_HANDLE(VMULPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFMUL, SEW::E32, 8);
}

FAST_HANDLE(VDIVPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFDIV, SEW::E32, 8);
}

FAST_HANDLE(VSQRTPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFSQRT, SEW::E32, 8);
}

FAST_HANDLE(VADDPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFADD, SEW::E64, 4);
}

FAST_HANDLE(VSUBPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFSUB, SEW::E64, 4);
}

FAST_HANDLE(VMULPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFMUL, SEW::E64, 4);
}

FAST_HANDLE(VDIVPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VFDIV, SEW::E64, 4);
}

FAST_HANDLE(VSQRTPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFSQRT, SEW::E64, 4);
}

FAST_HANDLE(VPMULLW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMUL, SEW::E16, 16);
}

FAST_HANDLE(VPMULHW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMULH, SEW::E16, 16);
}

FAST_HANDLE(VPMULHUW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMULHU, SEW::E16, 16);
}

FAST_HANDLE(VPMULLD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMUL, SEW::E32, 8);
}

FAST_HANDLE(VPMULUDQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec shifted_src1 = rec.scratchVec();
    biscuit::Vec shifted_src2 = rec.scratchVec();
    biscuit::GPR shift = rec.scratch();
    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 4);
    as.VSLL(shifted_src1, src1, shift);
    as.VSLL(shifted_src2, src2, shift);
    as.VSRL(shifted_src1, shifted_src1, shift);
    as.VSRL(shifted_src2, shifted_src2, shift);
    as.VMUL(dst, shifted_src1, shifted_src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMULDQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec shifted_src1 = rec.scratchVec();
    biscuit::Vec shifted_src2 = rec.scratchVec();
    biscuit::GPR shift = rec.scratch();
    as.LI(shift, 32);
    rec.setVectorState(SEW::E64, 4);
    as.VSLL(shifted_src1, src1, shift);
    as.VSLL(shifted_src2, src2, shift);
    as.VSRA(shifted_src1, shifted_src1, shift);
    as.VSRA(shifted_src2, shifted_src2, shift);
    as.VMUL(dst, shifted_src1, shifted_src2);
    rec.setVec(&operands[0], dst);
}

// PS variants are more likely to be adjacent to other PS variants thus using E32/8 should save vsetivlis sometimes
FAST_HANDLE(VANDPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VAND, SEW::E32, 8);
}

FAST_HANDLE(VANDPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VAND, SEW::E64, 4);
}

FAST_HANDLE(VPAND) {
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (!rec.isCurrentLength256() && (!is_xmms || !rec.isCurrentLength128())) {
        rec.setVectorState(SEW::E64, 4);
    }
    as.VAND(dst, src1, src2);
    rec.setVec(&operands[0], dst);
}

static void VRCP(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec onevec = rec.scratchVec();
    int element_count = elements == 1 ? 1 : elements / (is_xmms ? 2 : 1);

    // In 1 element operations like vaddss or vsqrtss, bits 127:32/127:64 are src1 bits
    if (element_count == 1 && dst != src1) {
        ASSERT(is_xmms); // aka dst == scratchVec
        as.VMV1R(dst, src1);
    }

    biscuit::Vec src2 = instruction.operand_count == 3 ? rec.getVec(&operands[2]) : src1;
    rec.setVectorState(sew, element_count);
    biscuit::GPR ones = rec.scratch();
    as.LI(ones, 0x3F800000);
    as.VMV(onevec, ones);
    as.VFDIV(dst, onevec, src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VRCPSS) {
    VRCP(rec, as, instruction, operands, SEW::E32, 1);
}

FAST_HANDLE(VRCPPS) {
    VRCP(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VAESENC) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses VAESENC");
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E32, 8);
    as.VMV1R(result, src1);
    as.VAESEM_VV(result, src2);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VAESENCLAST) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses VAESENCLAST");
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E32, 8);
    as.VMV1R(result, src1);
    as.VAESEF_VV(result, src2);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VAESDEC) {
    // See AESDEC
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses VAESDEC");
    u64 constant = 0x63636363;
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec vtemp = rec.scratchVec();
    biscuit::Vec zeroes = rec.scratchVec();
    biscuit::Vec srctemp = rec.scratchVec();
    biscuit::GPR temp = rec.scratch();
    rec.setVectorState(SEW::E32, 8);
    as.VMV1R(srctemp, src1);
    as.VXOR(zeroes, zeroes, zeroes);
    as.VAESDF_VV(srctemp, zeroes);
    as.LI(temp, constant);
    as.VMV(vtemp, temp);
    as.VAESDM_VV(vtemp, srctemp);
    as.VXOR(srctemp, vtemp, src2);
    rec.setVec(&operands[0], srctemp);
}

FAST_HANDLE(VAESDECLAST) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses VAESDECLAST");
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E32, 8);
    as.VMV1R(result, src1);
    as.VAESDF_VV(result, src2);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VAESIMC) {
    ASSERT(Extensions::Zvkned);
    WARN_ONCE("This program uses VAESIMC");
    biscuit::GPR temp = rec.scratch();
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E32, 4);
    u64 constant = 0x63636363; // see AESDEC
    as.LI(temp, constant);
    as.VMV(dst, temp);
    as.VAESDM_VV(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VAESKEYGENASSIST) {
    fast_AESKEYGENASSIST(rec, as, state);
    biscuit::Vec dst = rec.getVec(&operands[0]);
    rec.vzeroTopBits(dst, dst);
}

FAST_HANDLE(VPERMD) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec iota = rec.getVec(&operands[1]);
    biscuit::Vec data = rec.getVec(&operands[2]);
    biscuit::Vec masked_iota = rec.scratchVec();
    rec.setVectorState(SEW::E32, 8);
    as.VAND(masked_iota, iota, 0b111);
    if (dst == data) {
        // VRGATHER can't overlap dst/src register groups
        dst = rec.scratchVec();
    }
    as.VRGATHER(dst, data, masked_iota);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPERMQ) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec data = rec.getVec(&operands[1]);
    biscuit::Vec iota_vec = rec.scratchVec();
    u64 iota = rec.getImmediate(&operands[2]);
    u64 expanded_iota = (iota & 0b11) | ((iota >> 2) & 0b11) << 16 | ((iota >> 4) & 0b11) << 32 | ((iota >> 6) & 0b11) << 48;
    rec.setVectorState(SEW::E64, 4);
    rec.vsplat(iota_vec, expanded_iota);
    if (dst == data) {
        // VRGATHER can't overlap dst/src register groups
        dst = rec.scratchVec();
    }
    as.VRGATHEREI16(dst, data, iota_vec);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPERMPS) {
    fast_VPERMD(rec, as, state);
}

FAST_HANDLE(VPERMPD) {
    fast_VPERMQ(rec, as, state);
}

FAST_HANDLE(VPERMILPS) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec data = rec.getVec(&operands[1]);
        biscuit::Vec iota_vec = rec.scratchVec();
        u64 iota = rec.getImmediate(&operands[2]);
        u64 expanded_iota = (iota & 0b11) | ((iota >> 2) & 0b11) << 16 | ((iota >> 4) & 0b11) << 32 | ((iota >> 6) & 0b11) << 48;
        rec.setVectorState(SEW::E64, 2);
        rec.vsplat(iota_vec, expanded_iota);
        rec.setVectorState(SEW::E16, 8);
        // Make a mask for the upper elements
        as.VID(v0);
        as.VMSGT(v0, v0, 3);
        rec.v0Modified();
        // Upper elements can pick elements > 4
        as.VOR(iota_vec, iota_vec, 0b100, VecMask::Yes);
        rec.setVectorState(SEW::E32, 8);
        as.VRGATHEREI16(result, data, iota_vec);
        rec.setVec(&operands[0], result);
    } else {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec data = rec.getVec(&operands[1]);
        biscuit::Vec iota = rec.getVec(&operands[2]);
        biscuit::Vec modified_iota = rec.scratchVec();
        rec.setVectorState(SEW::E32, 8);
        // Make a mask for the upper elements
        as.VID(v0);
        as.VMSGT(v0, v0, 3);
        rec.v0Modified();
        as.VAND(modified_iota, iota, 0b11);
        // Upper elements can pick elements > 4
        as.VOR(modified_iota, modified_iota, 0b100, VecMask::Yes);
        as.VRGATHER(result, data, modified_iota);
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VPERMILPD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec data = rec.getVec(&operands[1]);
        biscuit::Vec iota_vec = rec.scratchVec();
        u64 iota = rec.getImmediate(&operands[2]);
        u64 expanded_iota = (iota & 0b1) | ((iota >> 1) & 0b1) << 16 | (((iota >> 2) & 0b1) + 0b10) << 32 | (((iota >> 3) & 0b1) + 0b10) << 48;
        rec.setVectorState(SEW::E64, 4);
        rec.vsplat(iota_vec, expanded_iota);
        as.VRGATHEREI16(result, data, iota_vec);
        rec.setVec(&operands[0], result);
    } else {
        biscuit::Vec result = rec.scratchVec();
        biscuit::Vec data = rec.getVec(&operands[1]);
        biscuit::Vec iota = rec.getVec(&operands[2]);
        biscuit::Vec modified_iota = rec.scratchVec();
        rec.setVectorState(SEW::E64, 4);
        // Make a mask for the upper elements
        as.VID(v0);
        as.VMSGT(v0, v0, 1);
        rec.v0Modified();
        as.VSRL(modified_iota, iota, 1);
        as.VAND(modified_iota, modified_iota, 1);
        // Upper elements can pick element 2 or 3
        as.VOR(modified_iota, modified_iota, 0b10, VecMask::Yes);
        as.VRGATHER(result, data, modified_iota);
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VPERM2I128) {
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u64 imm = rec.getImmediate(&operands[3]);
    biscuit::Vec result = rec.scratchVec();
    bool zero_low = imm & 0b1000;
    bool zero_high = imm & 0b1000'0000;
    u8 low = imm & 0b11;
    u8 high = (imm >> 4) & 0b11;

    if (zero_low && zero_high) {
        rec.setVectorState(SEW::E64, 4);
        as.VXOR(result, result, result);
        rec.setVec(&operands[0], result);
        return;
    }

    if (zero_high) {
        rec.setVectorState(SEW::E64, 4);
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E64, 2);
        switch (low) {
        case 0b00: {
            as.VMV(result, src1);
            break;
        }
        case 0b01: {
            as.VSLIDEDOWN(result, src1, 2);
            break;
        }
        case 0b10: {
            as.VMV(result, src2);
            break;
        }
        case 0b11: {
            as.VSLIDEDOWN(result, src2, 2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        rec.setVec(&operands[0], result);
        return;
    } else if (zero_low) {
        rec.setVectorState(SEW::E64, 4);
        switch (high) {
        case 0b00: {
            as.VSLIDEUP(result, src1, 2);
            break;
        }
        case 0b01: {
            as.VMV1R(result, src1);
            break;
        }
        case 0b10: {
            as.VSLIDEUP(result, src2, 2);
            break;
        }
        case 0b11: {
            as.VMV1R(result, src2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        as.VMV(v0, 0b11);
        as.VXOR(result, result, result, VecMask::Yes);
        rec.v0Modified();
        rec.setVec(&operands[0], result);
        return;
    }

    if (low == 0b00 && high == 0b01) {
        rec.setVec(&operands[0], src1);
    } else if (low == 0b10 && high == 0b11) {
        rec.setVec(&operands[0], src2);
    } else if (high == 0b01) {
        as.VMV1R(result, src1);
        rec.setVectorState(SEW::E64, 2);
        switch (low) {
        case 0b01: {
            as.VSLIDEDOWN(result, src1, 2);
            break;
        }
        case 0b10: {
            as.VMV(result, src2);
            break;
        }
        case 0b11: {
            as.VSLIDEDOWN(result, src2, 2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        rec.setVec(&operands[0], result);
    } else if (high == 0b11) {
        as.VMV1R(result, src2);
        rec.setVectorState(SEW::E64, 2);
        switch (low) {
        case 0b00: {
            as.VMV(result, src1);
            break;
        }
        case 0b01: {
            as.VSLIDEDOWN(result, src1, 2);
            break;
        }
        case 0b11: {
            as.VSLIDEDOWN(result, src2, 2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        rec.setVec(&operands[0], result);
    } else {
        rec.setVectorState(SEW::E64, 4);
        switch (low) {
        case 0b00: {
            as.VMV1R(result, src1);
            break;
        }
        case 0b01: {
            as.VSLIDEDOWN(result, src1, 2);
            break;
        }
        case 0b10: {
            as.VMV1R(result, src2);
            break;
        }
        case 0b11: {
            as.VSLIDEDOWN(result, src2, 2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        switch (high) {
        case 0b00: {
            as.VSLIDEUP(result, src1, 2);
            break;
        }
        case 0b10: {
            as.VSLIDEUP(result, src2, 2);
            break;
        }
        default: {
            UNREACHABLE();
        }
        }
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VPERM2F128) {
    fast_VPERM2I128(rec, as, state);
}

FAST_HANDLE(VPCMPISTRI) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ImplicitIndex);
}

FAST_HANDLE(VPCMPESTRI) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ExplicitIndex);
}

FAST_HANDLE(VPCMPISTRM) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ImplicitMask);
}

FAST_HANDLE(VPCMPESTRM) {
    PCMPXSTRX(rec, rip, as, instruction, operands, pcmpxstrx::ExplicitMask);
}

FAST_HANDLE(VCVTPH2PS) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E16, 8, LMUL::MF2);
    as.VFWCVT_F_F(result, src);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTPS2PH) {
    biscuit::GPR new_rounding = rec.scratch();
    biscuit::GPR old_rounding = rec.scratch();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 imm = rec.getImmediate(&operands[2]);
    rec.setVectorState(SEW::E16, 8, LMUL::MF2);
    if (operands[1].size == 128) {
        as.VMV(result, 0);
        rec.setVectorState(SEW::E16, 4, LMUL::MF2);
    }
    if (!(imm & 0b100)) {
        RMode rmode = rounding_mode(x86RoundingMode(imm & 0b11));
        as.LI(new_rounding, (int)rmode);
        as.FSRM(old_rounding, new_rounding);
    }
    as.VFNCVT_F_F(result, src);
    rec.setVec(&operands[0], result);
    if (!(imm & 0b100)) {
        as.FSRM(old_rounding);
    }
}

static void VRSQRT(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec onevec = rec.scratchVec();
    biscuit::Vec sqrt = rec.scratchVec();
    int element_count = elements == 1 ? 1 : elements / (is_xmms ? 2 : 1);

    // In 1 element operations like vaddss or vsqrtss, bits 127:32/127:64 are src1 bits
    if (element_count == 1 && dst != src1) {
        ASSERT(is_xmms); // aka dst == scratchVec
        as.VMV1R(dst, src1);
    }

    biscuit::Vec src2 = instruction.operand_count == 3 ? rec.getVec(&operands[2]) : src1;
    rec.setVectorState(sew, element_count);
    biscuit::GPR ones = rec.scratch();
    as.LI(ones, 0x3F800000);
    as.VMV(onevec, ones);
    as.VFSQRT(sqrt, src2);
    as.VFDIV(dst, onevec, sqrt);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VRSQRTSS) {
    VRSQRT(rec, as, instruction, operands, SEW::E32, 1);
}

FAST_HANDLE(VRSQRTPS) {
    VRSQRT(rec, as, instruction, operands, SEW::E32, 8);
}

static void VPABS(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec neg = rec.scratchVec();

    rec.setVectorState(sew, elements);
    as.VNEG(neg, src);
    as.VMAX(dst, src, neg);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPABSB) {
    VPABS(rec, as, instruction, operands, SEW::E8, 32);
}

FAST_HANDLE(VPABSW) {
    VPABS(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPABSD) {
    VPABS(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPSHUFB) {
    biscuit::GPR temp = rec.scratch();
    biscuit::GPR bitmask = rec.scratch();
    biscuit::Vec iota_dup = rec.scratchVec();
    biscuit::Vec iota_add = rec.scratchVec();
    biscuit::Vec dst = rec.scratchVec(); // TODO: can be non-scratch when dst != src and ymms
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec iota = rec.getVec(&operands[2]);

    // Doing it this way saves needing to mask or change vsetivli too many times
    rec.setVectorState(SEW::E8, 32);
    as.LI(temp, 0b10000);
    as.LI(bitmask, 0b10001111);
    as.VMV1R(iota_add, iota);
    // Keep 0...3 for regular shifting and bit 7 which indicates resulting element goes to 0, maps well with vrgather this way
    as.VAND(iota_add, iota_add, bitmask);
    as.VOR(iota_add, iota_add, temp);
    as.VMV1R(iota_dup, iota);
    as.VAND(iota_dup, iota_dup, bitmask);
    as.VSLIDEDOWN(iota_add, iota_add, 16);
    as.VSLIDEUP(iota_dup, iota_add, 16);
    as.VRGATHER(dst, src, iota_dup);

    rec.setVec(&operands[0], dst);

    ASSERT_MSG(Extensions::VLEN < 2048, "Woah... How did you get a 2048-bit VLEN device? Our PSHUFB implementation would break");
}

FAST_HANDLE(VPSHUFLW) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec iota = rec.scratchVec();
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::GPR mask = rec.scratch();
    rec.setVectorState(SEW::E64, 4);
    as.LI(mask, 0b1111'0000'1111);
    as.VMV(v0, mask);
    rec.v0Modified();

    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;
    u64 low = el0 | el1 << 16 | el2 << 32 | el3 << 48;
    rec.vsplat(temp, low);
    as.VMV1R(iota, temp);

    rec.setVectorState(SEW::E16, 16);
    as.VOR(temp, temp, 8);
    as.VSLIDEUP(iota, temp, 8);
    as.VMV1R(result, src);
    as.VRGATHER(result, src, iota, VecMask::Yes);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VPSHUFHW) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec iota = rec.scratchVec();
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::GPR mask = rec.scratch();
    rec.setVectorState(SEW::E64, 4);
    as.LI(mask, 0b1111'0000'1111'0000);
    as.VMV(v0, mask);
    rec.v0Modified();

    u64 el0 = imm & 0b11;
    u64 el1 = (imm >> 2) & 0b11;
    u64 el2 = (imm >> 4) & 0b11;
    u64 el3 = (imm >> 6) & 0b11;
    u64 low = el0 | el1 << 16 | el2 << 32 | el3 << 48;
    rec.vsplat(temp, low);
    as.VMV1R(iota, temp);

    rec.setVectorState(SEW::E16, 16);
    as.VOR(temp, temp, 12);
    as.VOR(iota, iota, 4);
    as.VSLIDEUP(iota, temp, 8);
    as.VMV1R(result, src);
    as.VRGATHER(result, src, iota, VecMask::Yes);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VPACKUSWB) {
    biscuit::GPR iota = rec.scratch();
    as.LI(iota, 0 | (2 << 16) | (1ull << 32) | (3ull << 48));
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    as.VMV1R(temp, src1); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 512) {
        rec.setVectorState(SEW::E64, 8);
        as.VSLIDEUP(temp, src2, 4);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src2);
    }
    biscuit::GPR scratch = rec.scratch();
    as.VSETVLI(scratch, x0, SEW::E16, Extensions::VLEN == 256 ? LMUL::M2 : LMUL::M1);
    as.VMAX(temp, temp, x0);
    as.VSETVLI(scratch, x0, SEW::E8); // TODO: mode in setVectorState that accepts 0 and does this
    as.VNCLIPU(result, temp, 0);
    rec.resetVectorState();
    rec.setVectorState(SEW::E64, 4);
    as.VMV_SX(iota_vec, iota);
    as.VRGATHEREI16(dst, result, iota_vec);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPACKUSDW) {
    biscuit::GPR iota = rec.scratch();
    as.LI(iota, 0 | (2 << 16) | (1ull << 32) | (3ull << 48));
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    as.VMV1R(temp, src1); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 512) {
        rec.setVectorState(SEW::E64, 8);
        as.VSLIDEUP(temp, src2, 4);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src2);
    }
    rec.setVectorState(SEW::E32, 16, Extensions::VLEN == 256 ? LMUL::M2 : LMUL::M1);
    as.VMAX(temp, temp, x0);
    rec.setVectorState(SEW::E16, 16);
    as.VNCLIPU(result, temp, 0);
    rec.setVectorState(SEW::E64, 4);
    as.VMV_SX(iota_vec, iota);
    as.VRGATHEREI16(dst, result, iota_vec);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPACKSSWB) {
    biscuit::GPR iota = rec.scratch();
    as.LI(iota, 0 | (2 << 16) | (1ull << 32) | (3ull << 48));
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    as.VMV1R(temp, src1); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 512) {
        rec.setVectorState(SEW::E64, 8);
        as.VSLIDEUP(temp, src2, 4);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src2);
    }
    biscuit::GPR scratch = rec.scratch();
    as.VSETVLI(scratch, x0, SEW::E8); // TODO: mode in setVectorState that accepts 0 and does this
    as.VNCLIP(result, temp, 0);
    rec.resetVectorState();
    rec.setVectorState(SEW::E64, 4);
    as.VMV_SX(iota_vec, iota);
    as.VRGATHEREI16(dst, result, iota_vec);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPACKSSDW) {
    biscuit::GPR iota = rec.scratch();
    as.LI(iota, 0 | (2 << 16) | (1ull << 32) | (3ull << 48));
    biscuit::Vec temp = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    as.VMV1R(temp, src1); // TODO: can be optimized away by sliding in dst if dst == src and signal rewrite
    if (Extensions::VLEN >= 512) {
        rec.setVectorState(SEW::E64, 8);
        as.VSLIDEUP(temp, src2, 4);
    } else {
        as.VMV1R(biscuit::Vec(temp.Index() + 1), src2);
    }
    rec.setVectorState(SEW::E16, 16);
    as.VNCLIP(result, temp, 0);
    rec.setVectorState(SEW::E64, 4);
    as.VMV_SX(iota_vec, iota);
    as.VRGATHEREI16(dst, result, iota_vec);
    rec.setVec(&operands[0], dst);
}

static void VPCMPEQ(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec zero = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, vlen);
    if (src1 == src2) {
        as.VMV(dst, -1);
    } else {
        as.VMV(zero, 0);
        as.VMSEQ(v0, src1, src2);
        as.VMERGE(dst, zero, -1ll);
        rec.v0Modified();
    }
    rec.setVec(&operands[0], dst);
}

static void VPCMPGT(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    biscuit::Vec zero = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, vlen);
    as.VMV(zero, 0);
    as.VMSLT(v0, src2, src1);
    as.VMERGE(dst, zero, -1ll);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPCMPEQB) {
    VPCMPEQ(rec, rip, as, instruction, operands, SEW::E8, 32);
}

FAST_HANDLE(VPCMPEQW) {
    VPCMPEQ(rec, rip, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPCMPEQD) {
    VPCMPEQ(rec, rip, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPCMPEQQ) {
    VPCMPEQ(rec, rip, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPCMPGTB) {
    VPCMPGT(rec, rip, as, instruction, operands, SEW::E8, 32);
}

FAST_HANDLE(VPCMPGTW) {
    VPCMPGT(rec, rip, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPCMPGTD) {
    VPCMPGT(rec, rip, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPCMPGTQ) {
    VPCMPGT(rec, rip, as, instruction, operands, SEW::E64, 4);
}

static void VANDN(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (!rec.isCurrentLength256() && (!is_xmms || !rec.isCurrentLength128())) {
        rec.setVectorState(sew, elements);
    }
    if (Extensions::Zvbb) {
        as.VANDN(dst, src2, src1);
    } else {
        biscuit::Vec temp = rec.scratchVec();
        as.VNOT(temp, src1);
        as.VAND(dst, src2, temp);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VANDNPS) {
    VANDN(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VANDNPD) {
    VANDN(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPANDN) {
    VANDN(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VORPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VOR, SEW::E32, 8);
}

FAST_HANDLE(VORPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VOR, SEW::E64, 4);
}

FAST_HANDLE(VPOR) {
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (!rec.isCurrentLength256() && (!is_xmms || !rec.isCurrentLength128())) {
        rec.setVectorState(SEW::E64, 4);
    }
    as.VOR(dst, src1, src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VXORPS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VXOR, SEW::E32, 8);
}

FAST_HANDLE(VXORPD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VXOR, SEW::E64, 4);
}

FAST_HANDLE(VPXOR) {
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (!rec.isCurrentLength256() && (!is_xmms || !rec.isCurrentLength128())) {
        rec.setVectorState(SEW::E64, 4);
    }
    as.VXOR(dst, src1, src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPADDB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VADD, SEW::E8, 32);
}

FAST_HANDLE(VPADDW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VADD, SEW::E16, 16);
}

FAST_HANDLE(VPADDD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VADD, SEW::E32, 8);
}

FAST_HANDLE(VPADDQ) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VADD, SEW::E64, 4);
}

FAST_HANDLE(VPSUBB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSUB, SEW::E8, 32);
}

FAST_HANDLE(VPSUBW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSUB, SEW::E16, 16);
}

FAST_HANDLE(VPSUBD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSUB, SEW::E32, 8);
}

FAST_HANDLE(VPSUBQ) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSUB, SEW::E64, 4);
}

FAST_HANDLE(VPSUBSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSSUB, SEW::E8, 32);
}

FAST_HANDLE(VPSUBSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSSUB, SEW::E16, 16);
}

FAST_HANDLE(VPSUBUSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSSUBU, SEW::E8, 32);
}

FAST_HANDLE(VPSUBUSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSSUBU, SEW::E16, 16);
}

FAST_HANDLE(VPADDSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSADD, SEW::E8, 32);
}

FAST_HANDLE(VPADDSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSADD, SEW::E16, 16);
}

FAST_HANDLE(VPADDUSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSADDU, SEW::E8, 32);
}

FAST_HANDLE(VPADDUSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VSADDU, SEW::E16, 16);
}

FAST_HANDLE(VPAVGB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VAADDU, SEW::E8, 32);
}

FAST_HANDLE(VPAVGW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VAADDU, SEW::E16, 16);
}

FAST_HANDLE(VPMAXUB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAXU, SEW::E8, 32);
}

FAST_HANDLE(VPMAXUW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAXU, SEW::E16, 16);
}

FAST_HANDLE(VPMAXUD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAXU, SEW::E32, 8);
}

FAST_HANDLE(VPMAXSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAX, SEW::E8, 32);
}

FAST_HANDLE(VPMAXSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAX, SEW::E16, 16);
}

FAST_HANDLE(VPMAXSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMAX, SEW::E32, 8);
}

FAST_HANDLE(VPMINUB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMINU, SEW::E8, 32);
}

FAST_HANDLE(VPMINUW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMINU, SEW::E16, 16);
}

FAST_HANDLE(VPMINUD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMINU, SEW::E32, 8);
}

FAST_HANDLE(VPMINSB) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMIN, SEW::E8, 32);
}

FAST_HANDLE(VPMINSW) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMIN, SEW::E16, 16);
}

FAST_HANDLE(VPMINSD) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr3)&Assembler::VMIN, SEW::E32, 8);
}

FAST_HANDLE(VHSUBPS) {
    biscuit::Vec final = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec src1_slide = rec.scratchVec();
    biscuit::Vec src2_slide = rec.scratchVec();
    rec.setVectorState(SEW::E32, 8);
    as.VSLIDEDOWN(src1_slide, src1, 1);
    as.VSLIDEDOWN(src2_slide, src2, 1);
    as.VFSUB(result1, src1, src1_slide);
    as.VFSUB(result2, src2, src2_slide);

    // TODO: Literal pool
    Label after;
    struct Iota {
        u32 data[8];
    };
    Iota data;
    data.data[0] = 0;
    data.data[1] = 2;
    data.data[2] = 0;
    data.data[3] = 2;
    data.data[4] = 4;
    data.data[5] = 6;
    data.data[6] = 4;
    data.data[7] = 6;
    Literal<Iota> iota(data);
    as.J(&after);
    as.Place(&iota);
    as.Bind(&after);

    biscuit::GPR address = rec.scratch();
    as.LILiteral(address, &iota);
    as.VLE32(iota_vec, address);
    as.VRGATHER(src1_slide, result1, iota_vec);
    as.VRGATHER(src2_slide, result2, iota_vec);
    rec.vsplat(v0, 0b11001100);
    rec.v0Modified();
    as.VMERGE(final, src1_slide, src2_slide);

    rec.setVec(&operands[0], final);
}

FAST_HANDLE(VHSUBPD) {
    biscuit::Vec final = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec src1_slide = rec.scratchVec();
    biscuit::Vec src2_slide = rec.scratchVec();
    rec.setVectorState(SEW::E64, 4);
    as.VSLIDEDOWN(src1_slide, src1, 1);
    as.VSLIDEUP(src2_slide, src2, 1);
    as.VFSUB(result1, src1, src1_slide);
    as.VFSUB(result2, src2_slide, src2);
    as.VMV(v0, 0b1010);
    rec.v0Modified();
    as.VMERGE(final, result1, result2);
    rec.setVec(&operands[0], final);
}

FAST_HANDLE(VHADDPS) {
    biscuit::Vec final = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec iota_vec = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec src1_slide = rec.scratchVec();
    biscuit::Vec src2_slide = rec.scratchVec();
    rec.setVectorState(SEW::E32, 8);
    as.VSLIDEDOWN(src1_slide, src1, 1);
    as.VSLIDEDOWN(src2_slide, src2, 1);
    as.VFADD(result1, src1, src1_slide);
    as.VFADD(result2, src2, src2_slide);

    // TODO: Literal pool
    Label after;
    struct Iota {
        u32 data[8];
    };
    Iota data;
    data.data[0] = 0;
    data.data[1] = 2;
    data.data[2] = 0;
    data.data[3] = 2;
    data.data[4] = 4;
    data.data[5] = 6;
    data.data[6] = 4;
    data.data[7] = 6;
    Literal<Iota> iota(data);
    as.J(&after);
    as.Place(&iota);
    as.Bind(&after);

    biscuit::GPR address = rec.scratch();
    as.LILiteral(address, &iota);
    as.VLE32(iota_vec, address);
    as.VRGATHER(src1_slide, result1, iota_vec);
    as.VRGATHER(src2_slide, result2, iota_vec);
    rec.vsplat(v0, 0b11001100);
    rec.v0Modified();
    as.VMERGE(final, src1_slide, src2_slide);

    rec.setVec(&operands[0], final);
}

FAST_HANDLE(VHADDPD) {
    biscuit::Vec final = rec.scratchVec();
    biscuit::Vec result1 = rec.scratchVec();
    biscuit::Vec result2 = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec src1_slide = rec.scratchVec();
    biscuit::Vec src2_slide = rec.scratchVec();
    rec.setVectorState(SEW::E64, 4);
    as.VSLIDEDOWN(src1_slide, src1, 1);
    as.VSLIDEUP(src2_slide, src2, 1);
    as.VFADD(result1, src1, src1_slide);
    as.VFADD(result2, src2, src2_slide);
    as.VMV(v0, 0b1010);
    rec.v0Modified();
    as.VMERGE(final, result1, result2);
    rec.setVec(&operands[0], final);
}

static void VROUND(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, u8 vlen) {
    u8 imm;
    biscuit::GPR old_rounding = rec.scratch();
    biscuit::GPR new_rounding = rec.scratch();
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src;
    if (vlen == 1) {
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        src = rec.getVec(&operands[2]);
        imm = rec.getImmediate(&operands[3]);
        as.VMV1R(result, src1);
    } else {
        src = rec.getVec(&operands[1]);
        imm = rec.getImmediate(&operands[2]);
    }

    bool dyn_round = imm & 0b100;
    if (!(imm & 0b1000)) {
        WARN("Ignore precision bit not set for roundsd/roundss");
    }

    rec.setVectorState(sew, vlen);
    RMode rmode = rounding_mode(x86RoundingMode(imm & 0b11));
    as.LI(new_rounding, (int)rmode);
    if (!dyn_round) {
        as.FSRM(old_rounding, new_rounding);
    }

    if (g_config.unsafe_math) {
        as.VFCVT_X_F(temp, src);
        as.VFCVT_F_X(result, temp);

        // There's sign differences when rounding towards zero. For example, round(-0.5) becomes -0.0 in x86, 0.0 in RISC-V
        // So we restore the sign bit after rounding
        as.VFSGNJ(result, result, src);
    } else {
        biscuit::Vec mask = rec.scratchVec();
        biscuit::Vec rounded = rec.scratchVec();
        biscuit::GPR exponent_mask_gpr = rec.scratch();
        biscuit::GPR exponent_max_gpr = rec.scratch();

        int mantissa_bits;
        int exponent_mask;
        int exponent_max;

        if (sew == SEW::E32) {
            mantissa_bits = 23;
            exponent_mask = 255;
            exponent_max = 150;
        } else {
            mantissa_bits = 52;
            exponent_mask = 2047;
            exponent_max = 1075;
        }

        // Extract the exponent bits.
        as.LI(exponent_mask_gpr, exponent_mask);
        if (mantissa_bits <= 31) {
            as.VSRL(mask, src, mantissa_bits);
        } else {
            as.VSRL(mask, src, 31);
            as.VSRL(mask, mask, mantissa_bits - 31);
        }
        as.VAND(mask, mask, exponent_mask_gpr);

        // If the exponent bits are greater than or equal to 150, it means the float is either infinite, NAN, or an integer, so ignore rounding
        // to more accurately mimic x86 VROUND behaviour. Make a mask of which vector elements satisfy this.
        as.LI(exponent_max_gpr, exponent_max - 1);
        as.VMSGTU(v0, mask, exponent_max_gpr);

        as.VFCVT_X_F(temp, src);
        as.VFCVT_F_X(rounded, temp);

        // There's sign differences when rounding towards zero. For example, round(-0.5) becomes -0.0 in x86, 0.0 in RISC-V
        // So we restore the sign bit after rounding
        as.VFSGNJ(rounded, rounded, src);

        as.VMERGE(result, rounded, src);
        rec.v0Modified();
    }

    rec.setVec(&operands[0], result);
    if (!dyn_round) {
        as.FSRM(old_rounding);
    }
}

FAST_HANDLE(VROUNDSS) {
    VROUND(rec, rip, as, instruction, operands, SEW::E32, 1);
}

FAST_HANDLE(VROUNDSD) {
    VROUND(rec, rip, as, instruction, operands, SEW::E64, 1);
}

FAST_HANDLE(VROUNDPS) {
    VROUND(rec, rip, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VROUNDPD) {
    VROUND(rec, rip, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VINSERTPS) {
    u8 immediate = rec.getImmediate(&operands[3]);
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec src_shifted = rec.scratchVec();

    u8 count_s = 0;
    u8 count_d = (immediate >> 4) & 0b11;
    u8 zmask = immediate & 0b1111;
    if (operands[2].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        count_s = (immediate >> 6) & 0b11;
    }

    u8 mask = (1 << count_d) & 0b1111;

    // Need to shift src down by count_s, then shift it up by count_d to insert it there
    int count = count_s - count_d;

    rec.setVectorState(SEW::E32, 4);
    as.VMV1R(dst, src1);
    if (count < 0) {
        as.VSLIDEUP(src_shifted, src2, -count);
    } else if (count > 0) {
        as.VSLIDEDOWN(src_shifted, src2, count);
    } else {
        src_shifted = src2;
    }

    as.VMV(v0, mask);
    as.VMERGE(dst, dst, src_shifted);

    if (zmask) {
        as.VMV(v0, zmask);
        as.VXOR(dst, dst, dst, VecMask::Yes);
    }

    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VCVTDQ2PD) {
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFWCVT_F_X(result, src);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTPD2DQ) {
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFNCVT_X_F(result, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, result, X86_SIZE_QWORD, src, 4);
    }

    bool is_xmms = !instruction.raw.vex.L;
    if (is_xmms) {
        rec.setVectorState(SEW::E64, 4);
        biscuit::Vec dst = rec.getVec(&operands[0]);
        rec.vsplat(v0, 0b1110);
        as.VAND(result, result, 0, VecMask::Yes);
        rec.v0Modified();
        as.VMV1R(dst, result); // saves having to use the mask to zero upper bits
        rec.setVec(&operands[0], dst);
    } else {
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VCVTPD2PS) {
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFNCVT_F_F(result, src);

    bool is_xmms = !instruction.raw.vex.L;
    if (is_xmms) {
        rec.setVectorState(SEW::E64, 4);
        biscuit::Vec dst = rec.getVec(&operands[0]);
        rec.vsplat(v0, 0b1110);
        as.VAND(result, result, 0, VecMask::Yes);
        rec.v0Modified();
        as.VMV1R(dst, result); // saves having to use the mask to zero upper bits
        rec.setVec(&operands[0], dst);
    } else {
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VCVTPS2PD) {
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFWCVT_F_F(result, src);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTDQ2PS) {
    AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFCVT_F_X, SEW::E32, 8);
}

FAST_HANDLE(VCVTPS2DQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    dst = dst == src ? rec.scratchVec() : dst;
    int element_count = 8 / (is_xmms ? 2 : 1);

    rec.setVectorState(SEW::E32, element_count);
    as.VFCVT_X_F(dst, src);
    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, element_count);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VCVTTPS2DQ) {
    if (!g_config.unsafe_math) {
        bool is_xmms = !instruction.raw.vex.L;
        int element_count = is_xmms ? 4 : 8;
        biscuit::Vec dst = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        dst = dst == src ? rec.scratchVec() : dst;
        rec.setVectorState(SEW::E32, element_count);
        as.VFCVT_RTZ_X_F(dst, src);
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_DWORD, src, element_count, RMode::RTZ);
        rec.setVec(&operands[0], dst);
    } else {
        AVX_Operation(rec, as, instruction, operands, (FuncPtr2)&Assembler::VFCVT_RTZ_X_F, SEW::E32, 8);
    }
}

FAST_HANDLE(VCVTTPD2DQ) {
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec dst;

    rec.setVectorState(SEW::E32, 4, LMUL::MF2);
    as.VFNCVT_RTZ_X_F(result, src);

    bool is_xmms = !instruction.raw.vex.L;
    if (is_xmms) {
        rec.setVectorState(SEW::E64, 4);
        dst = g_config.unsafe_math ? rec.getVec(&operands[0]) : rec.scratchVec();
        rec.vsplat(v0, 0b1110);
        as.VAND(result, result, 0, VecMask::Yes);
        rec.v0Modified();
        as.VMV1R(dst, result); // saves having to use the mask to zero upper bits
    } else {
        dst = result;
    }

    if (!g_config.unsafe_math) {
        VCVT_indefiniteCheck(rec, as, X86_SIZE_DWORD, dst, X86_SIZE_QWORD, src, is_xmms ? 2 : 4, RMode::RTZ);
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VCVTSD2SI) {
    fast_CVTSD2SI(rec, as, state);
}

FAST_HANDLE(VCVTTSD2SI) {
    fast_CVTTSD2SI(rec, as, state);
}

FAST_HANDLE(VCVTSS2SI) {
    fast_CVTSS2SI(rec, as, state);
}

FAST_HANDLE(VCVTTSS2SI) {
    fast_CVTTSS2SI(rec, as, state);
}

FAST_HANDLE(VCVTSI2SS) {
    x86_size_e gpr_size = rec.getSize(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::GPR src2 = rec.getGPR(&operands[2]);
    biscuit::FPR temp = rec.scratchFPR();

    as.VMV1R(result, src1);
    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_S_W(temp, src2);
        rec.setVectorState(SEW::E32, 1);
        as.VFMV_SF(result, temp);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_S_L(temp, src2);
        rec.setVectorState(SEW::E32, 1);
        as.VFMV_SF(result, temp);
    } else {
        UNREACHABLE();
    }

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTSI2SD) {
    x86_size_e gpr_size = rec.getSize(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::GPR src2 = rec.getGPR(&operands[2]);
    biscuit::FPR temp = rec.scratchFPR();

    as.VMV1R(result, src1);
    if (gpr_size == X86_SIZE_DWORD) {
        as.FCVT_D_W(temp, src2);
        rec.setVectorState(SEW::E64, 1);
        as.VFMV_SF(result, temp);
    } else if (gpr_size == X86_SIZE_QWORD) {
        as.FCVT_D_L(temp, src2);
        rec.setVectorState(SEW::E64, 1);
        as.VFMV_SF(result, temp);
    } else {
        UNREACHABLE();
    }

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTSS2SD) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E32, 1, LMUL::MF2);
    as.VMV1R(result, src1);
    as.VFWCVT_F_F(result, src2);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCVTSD2SS) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E32, 1, LMUL::MF2);
    as.VMV1R(result, src1);
    as.VFNCVT_F_F(result, src2);

    rec.setVec(&operands[0], result);
}

static void VMAXP(Recompiler& rec, Assembler& as, ZydisDecodedInstruction instruction, ZydisDecodedOperand* operands, SEW sew, int len) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src0 = rec.getVec(&operands[1]);
    biscuit::Vec src1 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, len);
    as.VMFLT(v0, src1, src0);
    as.VMERGE(dst, src1, src0);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

static void VMINP(Recompiler& rec, Assembler& as, ZydisDecodedInstruction instruction, ZydisDecodedOperand* operands, SEW sew, int len) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src0 = rec.getVec(&operands[1]);
    biscuit::Vec src1 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, len);
    as.VMFLT(v0, src0, src1);
    as.VMERGE(dst, src1, src0);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

static void VMAXS(Recompiler& rec, Assembler& as, ZydisDecodedInstruction instruction, ZydisDecodedOperand* operands, SEW sew) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src0 = rec.getVec(&operands[1]);
    biscuit::Vec src1 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, 1);
    as.VMV1R(dst, src0);
    as.VMFLT(v0, src1, src0);
    as.VMERGE(dst, src1, src0);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

static void VMINS(Recompiler& rec, Assembler& as, ZydisDecodedInstruction instruction, ZydisDecodedOperand* operands, SEW sew) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src0 = rec.getVec(&operands[1]);
    biscuit::Vec src1 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, 1);
    as.VMV1R(dst, src0);
    as.VMFLT(v0, src0, src1);
    as.VMERGE(dst, src1, src0);
    rec.v0Modified();
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VMAXPS) {
    VMAXP(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VMINPS) {
    VMINP(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VMAXPD) {
    VMAXP(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VMINPD) {
    VMINP(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VMAXSS) {
    VMAXS(rec, as, instruction, operands, SEW::E32);
}

FAST_HANDLE(VMINSS) {
    VMINS(rec, as, instruction, operands, SEW::E32);
}

FAST_HANDLE(VMAXSD) {
    VMAXS(rec, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(VMINSD) {
    VMINS(rec, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(VLDMXCSR) {
    fast_LDMXCSR(rec, as, state);
}

FAST_HANDLE(VSTMXCSR) {
    fast_STMXCSR(rec, as, state);
}

FAST_HANDLE(VPSADBW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::GPR scratch = rec.scratch();
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::Vec result_high = biscuit::Vec(result.Index() + 1);
    biscuit::Vec mask = rec.scratchVec();
    biscuit::Vec mask_high = rec.scratchVec();
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec zero = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E8, is_xmms ? 16 : 32, is_xmms ? LMUL::MF2 : LMUL::M1);
    as.VWSUBU(result, src1, src2);
    rec.setVectorState(SEW::E16, is_xmms ? 16 : 32, (is_xmms || Extensions::VLEN > 256) ? LMUL::M1 : LMUL::M2);
    as.VSRA(mask, result, 15);
    as.VXOR(result, result, mask);
    as.VSUB(result, result, mask);
    rec.setVectorState(SEW::E16, 16);
    as.LI(scratch, 0xFF);
    as.VMV_SX(v0, scratch);
    rec.v0Modified();
    as.VMV(zero, 0);
    if (is_xmms) {
        as.VMV(mask, 0);
        as.VREDSUM(mask, result, zero, VecMask::Yes);
        as.VMNOT(v0, v0);
        as.VREDSUM(zero, result, zero, VecMask::Yes);
        as.VSLIDEUP(mask, zero, 4);
        rec.setVec(&operands[0], mask);
    } else {
        as.VMV(temp, 0);
        as.VMV(mask, 0);
        if (Extensions::VLEN > 256) {
            as.VSLIDEDOWN(result_high, result, 16);
        }
        as.VREDSUM(temp, result, zero, VecMask::Yes);
        as.VREDSUM(mask, result_high, zero, VecMask::Yes);
        as.VMNOT(v0, v0);
        as.VMV(mask_high, 0);
        as.VREDSUM(mask_high, result, zero, VecMask::Yes);
        as.VREDSUM(zero, result_high, zero, VecMask::Yes);
        as.VSLIDEUP(temp, mask_high, 4);
        as.VSLIDEUP(mask, zero, 4);
        as.VSLIDEUP(temp, mask, 8);
        rec.setVec(&operands[0], temp);
    }
}

FAST_HANDLE(VMOVDDUP) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec iota = rec.scratchVec();

    rec.setVectorState(SEW::E64, 4);
    as.VID(iota);
    as.VAND(iota, iota, 0b10); // By masking like this we create the iota {2, 2, 0, 0}
    as.VRGATHER(result, src, iota);

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VINSERTF128) {
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 immediate = rec.getImmediate(&operands[3]);

    as.VMV1R(result, src1);
    if ((immediate & 1) == 1) {
        rec.setVectorState(SEW::E64, 4);
        as.VSLIDEUP(result, src2, 2);
    } else {
        rec.setVectorState(SEW::E64, 2);
        as.VMV(result, src2);
    }

    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VINSERTI128) {
    fast_VINSERTF128(rec, as, state);
}

FAST_HANDLE(VDPPS) {
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 immediate = rec.getImmediate(&operands[3]);
    DPPS_impl(rec, as, dst, src1, src2, immediate, is_xmms ? 4 : 8);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VEXTRACTF128) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 imm = rec.getImmediate(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    if (imm & 1) {
        as.VSLIDEDOWN(temp, src, 2);
    } else {
        as.VMV1R(temp, src);
    }

    rec.setVec(&operands[0], temp);
}

FAST_HANDLE(VEXTRACTI128) {
    fast_VEXTRACTF128(rec, as, state);
}

FAST_HANDLE(VEXTRACTPS) {
    biscuit::Vec temp = rec.scratchVec();
    biscuit::GPR result = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);
    u8 imm = rec.getImmediate(&operands[2]) & 0b11;

    rec.setVectorState(SEW::E32, 8);
    as.VSLIDEDOWN(temp, src, imm);
    as.VMV_XS(result, temp);

    rec.setGPR(&operands[0], result);
}

FAST_HANDLE(VPMOVZXBQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VZEXTVF8(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVZXBD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E32, 8);
    as.VZEXTVF4(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVZXBW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E16, 16);
    as.VZEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVZXWD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E32, 8);
    as.VZEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVZXWQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VZEXTVF4(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVZXDQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VZEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXBQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VSEXTVF8(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXBD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E32, 8);
    as.VSEXTVF4(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXBW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E16, 16);
    as.VSEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXWD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E32, 8);
    as.VSEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXWQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VSEXTVF4(dst, src);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPMOVSXDQ) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (dst == src) {
        dst = rec.scratchVec();
    }
    rec.setVectorState(SEW::E64, 4);
    as.VSEXTVF2(dst, src);
    rec.setVec(&operands[0], dst);
}

static void VGATHER(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements,
                    bool sign_extend_index) {
    if (operands[1].mem.base == ZYDIS_REGISTER_NONE) {
        WARN("VGATHER with base == x0");
    }
    ASSERT(operands[1].mem.index != ZYDIS_REGISTER_NONE);
    ASSERT(operands[0].reg.value != operands[1].mem.index);
    ASSERT(operands[0].reg.value != operands[2].reg.value);
    ASSERT(operands[1].mem.index != operands[2].reg.value);
    u8 scale = operands[1].mem.scale;
    ASSERT(scale == 1 || scale == 2 || scale == 4 || scale == 8);
    biscuit::GPR address = rec.scratch();
    biscuit::Vec shifted_index = rec.scratchVecM2();
    biscuit::Vec sexted_index = rec.scratchVecM2();
    biscuit::Vec result = rec.scratchVecM2();
    biscuit::GPR base =
        operands[1].mem.base != ZYDIS_REGISTER_NONE ? rec.getGPR(rec.zydisToRef(operands[1].mem.base), rec.zydisToSize(operands[1].mem.base)) : x0;
    biscuit::Vec index = rec.getVec(operands[1].mem.index);
    biscuit::Vec mask = rec.getVec(&operands[2]);
    u64 disp = operands[1].mem.disp.value;

    if (disp != 0) {
        rec.addi(address, base, disp);
    } else {
        address = base;
    }

    if (sign_extend_index) {
        // Because RVV indexed load/stores like VLUXEI32 will zero-extend the index elements before adding to address
        // we need to sign-extend them since AVX2 gather can do negative indexing
        rec.setVectorState(SEW::E64, 8, LMUL::M2);
        as.VSEXTVF2(sexted_index, index);
    } else if (sew == SEW::E32 && scale == 1 && index.Index() % 2 != 0) {
        // In this scenario shifted_index won't be used but index is odd and EMUL is 2
        // So we need to copy index to an even register
        as.VMV1R(sexted_index, index);
    } else {
        sexted_index = index;
    }
    if (scale != 1) {
        rec.setVectorState(SEW::E64, 8, sign_extend_index ? LMUL::M2 : LMUL::M1);
        as.VSLL(shifted_index, sexted_index, std::log2(scale));
    } else {
        shifted_index = sexted_index;
    }
    // Since both 128/256-bit VGATHERQPS versions use XMMs we use the L bit in VEX for detection
    bool is_128_version = instruction.raw.vex.L == 0;
    // Make sure to not load more than we need
    rec.setVectorState(sew, is_128_version ? elements / 2 : elements);
    as.VMSLT(v0, mask, x0);
    rec.v0Modified();
    as.VLUXEI64(result, address, shifted_index, VecMask::Yes);

    rec.setVectorState(sew, sew == SEW::E32 ? 8 : 4);
    as.VXOR(mask, mask, mask);

    biscuit::Vec dst = rec.getVec(&operands[0]);
    as.VMERGE(result, dst, result);

    if (is_128_version && sew == SEW::E32 && elements == 4) {
        // Special case for VGATHERQPS 128-bit version:
        // it zeroes from [256:64] instead of [128:64], so let's zero it at once instead of both
        // zeroing the second 64-bit element and the top 128-bit element
        rec.setVectorState(SEW::E64, 4);
        as.VMV(v0, 0b1110);
        as.VXOR(result, result, result, VecMask::Yes);
        as.VMV1R(dst, result);
        rec.v0Modified();
        rec.setVec(&operands[0], dst); // doesn't zero upper since operand==dst
    } else {
        rec.setVec(&operands[0], result);
    }
    rec.setVec(&operands[2], mask);
}

FAST_HANDLE(VGATHERDPS) {
    VGATHER(rec, as, instruction, operands, SEW::E32, 8, true);
}

FAST_HANDLE(VGATHERDPD) {
    VGATHER(rec, as, instruction, operands, SEW::E64, 4, true);
}

FAST_HANDLE(VGATHERQPS) {
    VGATHER(rec, as, instruction, operands, SEW::E32, 4, false);
}

FAST_HANDLE(VGATHERQPD) {
    VGATHER(rec, as, instruction, operands, SEW::E64, 4, false);
}

FAST_HANDLE(VPGATHERDD) {
    VGATHER(rec, as, instruction, operands, SEW::E32, 8, true);
}

FAST_HANDLE(VPGATHERDQ) {
    VGATHER(rec, as, instruction, operands, SEW::E64, 4, true);
}

FAST_HANDLE(VPGATHERQD) {
    VGATHER(rec, as, instruction, operands, SEW::E32, 4, false);
}

FAST_HANDLE(VPGATHERQQ) {
    VGATHER(rec, as, instruction, operands, SEW::E64, 4, false);
}

FAST_HANDLE(VPCLMULQDQ) {
    ASSERT(Extensions::Zvbc);

    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec X;
    biscuit::Vec Y;
    biscuit::Vec dst_low = rec.scratchVec();
    biscuit::Vec dst_high = rec.scratchVec();
    u8 imm = rec.getImmediate(&operands[3]);
    rec.setVectorState(SEW::E64, 4);
    if (imm & 1) {
        as.VSLIDEDOWN(temp, src1, 1);
        X = temp;
    } else {
        X = src1;
    }
    if (imm & 0b10000) {
        as.VSLIDEDOWN(temp2, src2, 1);
        Y = temp2;
    } else {
        Y = src2;
    }
    as.VCLMUL(dst_low, X, Y);
    as.VCLMULH(dst_high, X, Y);
    as.VSLIDEUP(temp, dst_high, 1);
    rec.vsplat(v0, 0b1010);
    rec.v0Modified();
    as.VMERGE(dst_low, dst_low, temp);

    rec.setVec(&operands[0], dst_low);
}

FAST_HANDLE(VDPPD) {
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 immediate = rec.getImmediate(&operands[3]);
    DPPD_impl(rec, as, dst, src1, src2, immediate);
    rec.setVec(&operands[0], dst);
}

static void VCMP(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 imm = rec.getImmediate(&operands[3]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec temp1 = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    rec.setVectorState(sew, elements);
    switch (imm & 0b11111) {
    case EQ_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case EQ_OQ: {
        as.VMFEQ(v0, src1, src2);
        break;
    }
    case LT_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case LT_OQ: {
        as.VMFLT(v0, src1, src2);
        break;
    }
    case LE_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case LE_OQ: {
        as.VMFLE(v0, src1, src2);
        break;
    }
    case UNORD_S: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case UNORD_Q: {
        // Set if either are NaN
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMOR(v0, temp1, temp2);
        break;
    }
    case NEQ_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NEQ_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFNE(v0, src1, src2);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NLT_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NLT_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFLE(v0, src2, src1);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NLE_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NLE_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFLT(v0, src2, src1);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case ORD_S: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case ORD_Q: {
        // Set if neither are NaN
        as.VMFEQ(temp1, src1, src1);
        as.VMFEQ(temp2, src2, src2);
        as.VMAND(v0, temp1, temp2);
        break;
    }
    case EQ_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case EQ_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFEQ(v0, src1, src2);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NGE_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NGE_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFLT(v0, src1, src2);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case NGT_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NGT_UQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFLE(v0, src1, src2);
        as.VMOR(v0, v0, temp1);
        as.VMOR(v0, v0, temp2);
        break;
    }
    case FALSE_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case FALSE_OQ: {
        as.VMV(v0, x0);
        break;
    }
    case NEQ_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case NEQ_OQ: {
        as.VMFNE(temp1, src1, src1);
        as.VMFNE(temp2, src2, src2);
        as.VMFNE(v0, src1, src2);
        as.VMANDNOT(v0, v0, temp1);
        as.VMANDNOT(v0, v0, temp2);
        break;
    }
    case GE_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case GE_OQ: {
        as.VMFLE(v0, src2, src1);
        break;
    }
    case GT_OS: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case GT_OQ: {
        as.VMFLT(v0, src2, src1);
        break;
    }
    case TRUE_US: {
        WARN("Signaling comparison at rip=%lx", rec.getCurrentRip());
        [[fallthrough]];
    }
    case TRUE_UQ: {
        as.VMV(v0, -1);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }

    // Set to 1s where the mask is set
    if (elements == 1) {
        as.VMV1R(result, src1);
    }
    as.VMV(result, 0);
    as.VOR(result, result, -1, VecMask::Yes);

    rec.v0Modified();
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VCMPSS) {
    VCMP(rec, as, instruction, operands, SEW::E32, 1);
}

FAST_HANDLE(VCMPSD) {
    VCMP(rec, as, instruction, operands, SEW::E64, 1);
}

FAST_HANDLE(VCMPPS) {
    VCMP(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VCMPPD) {
    VCMP(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VCOMISD) {
    COMIS(rec, rip, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(VUCOMISD) {
    COMIS(rec, rip, as, instruction, operands, SEW::E64);
}

FAST_HANDLE(VCOMISS) {
    COMIS(rec, rip, as, instruction, operands, SEW::E32);
}

FAST_HANDLE(VUCOMISS) {
    COMIS(rec, rip, as, instruction, operands, SEW::E32);
}

FAST_HANDLE(VPALIGNR) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec group_low = rec.scratchVec();
    biscuit::Vec group_high = rec.scratchVec();
    biscuit::Vec rlow = rec.scratchVec();
    biscuit::Vec rhigh = rec.scratchVec();
    ASSERT(group_low.Index() + 1 == group_high.Index());
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 imm = rec.getImmediate(&operands[3]);
    rec.setVectorState(SEW::E64, 4);

    if (imm >= 32) {
        as.VXOR(rlow, rlow, rlow);
        rec.setVec(&operands[0], rlow);
        return;
    }

    as.VXOR(rlow, rlow, rlow);
    as.VXOR(rhigh, rhigh, rhigh);
    as.VMV1R(group_low, src2);
    as.VSLIDEUP(group_low, src1, 2);

    if (!is_xmms) {
        rec.setVectorState(SEW::E64, 2);
        as.VMV1R(group_high, src1);
        as.VSLIDEDOWN(group_high, src2, 2);
    }

    if (imm > 16) {
        rec.setVectorState(SEW::E8, 32 - imm);
    } else {
        rec.setVectorState(SEW::E8, 16);
    }

    biscuit::GPR temp = rec.scratch();
    as.LI(temp, imm); // TODO: optimize
    as.VSLIDEDOWN(rlow, group_low, temp);
    as.VSLIDEDOWN(rhigh, group_high, temp);
    rec.setVectorState(SEW::E64, 4);
    as.VSLIDEUP(rlow, rhigh, 2);

    rec.setVec(&operands[0], rlow);
}

FAST_HANDLE(VPMOVMSKB) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec temp = rec.scratchVec();
    biscuit::GPR result = rec.scratch();
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E8, 32);
    as.VMSLT(temp, src, 0);

    rec.setVectorState(SEW::E64, 1);
    as.VMV_XS(result, temp);

    rec.zext(dst, result, is_xmms ? X86_SIZE_WORD : X86_SIZE_DWORD);
    rec.setGPR(&operands[0], dst, is_xmms ? 16 : 32);
}

FAST_HANDLE(VPUNPCKLBW) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b0101);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E8, 32);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKLWD) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b0101);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E16, 16);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKLDQ) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b0101);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E32, 8);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKLQDQ) {
    biscuit::Vec temp1 = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(v0, 0b0101);
    rec.v0Modified();
    as.VMV(temp1, src1);
    as.VSLIDE1UP(temp2, src2, x0);
    as.VMERGE(result, temp2, temp1);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VPUNPCKHBW) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b1010);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E8, 32);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKHWD) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b1010);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E16, 16);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKHDQ) {
    biscuit::Vec temp1 = rec.scratchVecM2();
    biscuit::Vec temp2 = rec.scratchVecM2();
    biscuit::Vec temp3 = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(temp3, 0b1010);
    as.VCOMPRESS(temp2, src1, temp3);
    as.VCOMPRESS(temp1, src2, temp3);
    rec.setVectorState(SEW::E32, 8);
    as.VWADDU(temp3, temp2, x0);
    as.VWADDU(temp2, temp1, x0);
    as.VSLIDE1UP(temp1, temp2, x0);
    as.VOR(temp2, temp1, temp3);

    rec.setVec(&operands[0], temp2);
}

FAST_HANDLE(VPUNPCKHQDQ) {
    biscuit::Vec temp1 = rec.scratchVec();
    biscuit::Vec temp2 = rec.scratchVec();
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(SEW::E64, 4);
    as.VMV(v0, 0b0101);
    rec.v0Modified();
    as.VMV(temp1, src2);
    as.VSLIDE1DOWN(temp2, src1, x0);
    as.VMERGE(result, temp1, temp2);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VMPSADBW) {
    u8 imm = rec.getImmediate(&operands[3]);
    if (instruction.raw.vex.L) {
        // TODO: move to literal pool eventually
        struct Iota {
            u8 data[32] = {0, 1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, 8, 2, 3, 4, 5, 6, 7, 8, 9, 3, 4, 5, 6, 7, 8, 9, 10};
        } iota_data;
        for (int i = 0; i < 32; i++) {
            iota_data.data[i] += !!(imm & 0b100) * 4;
        }
        Literal<Iota> iota_literal(iota_data);
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        biscuit::Vec iota1 = rec.scratchVec();
        biscuit::Vec iota2 = rec.scratchVec();
        biscuit::Vec temp1 = rec.scratchVec();
        biscuit::Vec temp2 = rec.scratchVec();
        biscuit::Vec temp3 = rec.scratchVec();
        biscuit::Vec result = rec.scratchVec();
        biscuit::GPR scratch = rec.scratch();
        biscuit::GPR address = rec.scratch();
        as.LI(scratch, 0x80);
        as.LILiteral(address, &iota_literal);
        rec.setVectorState(SEW::E8, 32);
        as.VMV(temp2, scratch);
        as.VIOTA(iota2, temp2);
        u8 offset = (imm & 0b11) * 4;
        if (offset != 0) {
            as.VADD(iota2, iota2, offset);
        }
        as.VLE8(iota1, address);
        rec.setVectorState(SEW::E8, 32);
        as.VRGATHER(temp1, src1, iota1);
        as.VRGATHER(temp2, src2, iota2);
        as.VMAXU(temp3, temp1, temp2);
        as.VMINU(temp1, temp1, temp2);
        as.VSUB(temp1, temp3, temp1);
        as.VSLIDEDOWN(temp2, temp1, 16);
        rec.setVectorState(SEW::E8, 16, LMUL::MF2);
        as.VWADDU(temp3, temp1, temp2);
        rec.setVectorState(SEW::E16, 8);
        as.VSLIDEDOWN(temp2, temp3, 8);
        as.VADD(result, temp3, temp2);

        rec.setVectorState(SEW::E8, 32);
        as.LI(scratch, 16 + (!!(imm & 0b100000) - !!(imm & 0b100)) * 4);
        as.VADD(iota1, iota1, scratch);
        as.LI(scratch, 16 + (((imm >> 3) & 0b11) - (imm & 0b11)) * 4);
        as.VADD(iota2, iota2, scratch);
        as.VRGATHER(temp1, src1, iota1);
        as.VRGATHER(temp2, src2, iota2);
        as.VMAXU(temp3, temp1, temp2);
        as.VMINU(temp1, temp1, temp2);
        as.VSUB(temp1, temp3, temp1);
        as.VSLIDEDOWN(temp2, temp1, 16);
        rec.setVectorState(SEW::E8, 16, LMUL::MF2);
        as.VWADDU(temp3, temp1, temp2);
        rec.setVectorState(SEW::E16, 16);
        as.VSLIDEDOWN(temp2, temp3, 8);
        as.VADD(temp1, temp3, temp2);
        as.VSLIDEUP(result, temp1, 8);

        rec.setVec(&operands[0], result);

        Label after;
        as.J(&after);
        as.Place(&iota_literal);
        as.Bind(&after);
    } else {
        // TODO: move to literal pool eventually
        struct Iota {
            u8 data[32] = {0, 1, 2, 3, 4, 5, 6, 7, 1, 2, 3, 4, 5, 6, 7, 8, 2, 3, 4, 5, 6, 7, 8, 9, 3, 4, 5, 6, 7, 8, 9, 10};
        } iota_data;
        for (int i = 0; i < 32; i++) {
            iota_data.data[i] += !!(imm & 0b100) * 4;
        }
        Literal<Iota> iota_literal(iota_data);
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        biscuit::Vec iota1 = rec.scratchVec();
        biscuit::Vec iota2 = rec.scratchVec();
        biscuit::Vec temp1 = rec.scratchVec();
        biscuit::Vec temp2 = rec.scratchVec();
        biscuit::Vec result = rec.scratchVec();
        biscuit::GPR scratch = rec.scratch();
        biscuit::GPR address = rec.scratch();
        as.LI(scratch, 0x80);
        as.LILiteral(address, &iota_literal);
        rec.setVectorState(SEW::E8, 32);
        as.VMV(temp2, scratch);
        as.VIOTA(iota2, temp2);
        u8 offset = (imm & 0b11) * 4;
        if (offset != 0) {
            as.VADD(iota2, iota2, offset);
        }
        as.VLE8(iota1, address);
        rec.setVectorState(SEW::E8, 32);
        as.VRGATHER(temp1, src1, iota1);
        as.VRGATHER(temp2, src2, iota2);
        as.VMAXU(iota1, temp1, temp2);
        as.VMINU(iota2, temp1, temp2);
        as.VSUB(iota1, iota1, iota2);
        as.VSLIDEDOWN(iota2, iota1, 16);
        rec.setVectorState(SEW::E8, 16, LMUL::MF2);
        as.VWADDU(temp1, iota1, iota2);
        rec.setVectorState(SEW::E16, 8);
        as.VSLIDEDOWN(temp2, temp1, 8);
        as.VADD(result, temp1, temp2);
        rec.setVec(&operands[0], result);

        Label after;
        as.J(&after);
        as.Place(&iota_literal);
        as.Bind(&after);
    }
}

FAST_HANDLE(VSHUFPS) {
    struct Iota {
        u32 data[8];
    };

    u8 imm = rec.getImmediate(&operands[3]);

    Iota iota;
    for (int i = 0; i < 4; i++) {
        iota.data[i] = (imm >> (i * 2)) & 0b11;
        iota.data[4 + i] = ((imm >> (i * 2)) & 0b11) + 4; // pick from high elements
    }

    // TODO: move to literal pool eventually
    Literal<Iota> iota_literal(iota);
    Label after;
    as.J(&after);
    as.Place(&iota_literal);
    as.Bind(&after);

    biscuit::Vec iota_reg = rec.scratchVec();
    biscuit::GPR address = rec.scratch();

    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec shuffled_src1 = rec.scratchVec();
    biscuit::Vec shuffled_src2 = rec.scratchVec();

    rec.setVectorState(SEW::E32, 8);
    as.LILiteral(address, &iota_literal);
    as.VLE32(iota_reg, address);
    as.VRGATHER(shuffled_src1, src1, iota_reg);
    as.VRGATHER(shuffled_src2, src2, iota_reg);
    rec.vsplat(v0, 0b11001100);
    rec.v0Modified();
    as.VMERGE(dst, shuffled_src1, shuffled_src2);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VSHUFPD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec shuffled_src1 = rec.scratchVec();
    biscuit::Vec shuffled_src2 = rec.scratchVec();
    biscuit::Vec iota_reg = rec.scratchVec();

    u8 imm = rec.getImmediate(&operands[3]);
    u64 el0 = (imm >> 0) & 1;
    u64 el1 = (imm >> 1) & 1;
    u64 el2 = 2 + ((imm >> 2) & 1);
    u64 el3 = 2 + ((imm >> 3) & 1);
    u64 iota = el0 | el1 << 16 | el2 << 32 | el3 << 48;

    rec.setVectorState(SEW::E64, 4);
    rec.vsplat(iota_reg, iota);
    as.VRGATHEREI16(shuffled_src1, src1, iota_reg);
    as.VRGATHEREI16(shuffled_src2, src2, iota_reg);
    as.VMV(v0, 0b1010);
    rec.v0Modified();
    as.VMERGE(dst, shuffled_src1, shuffled_src2);

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPSHUFD) {
    struct Iota {
        u32 data[8];
    };

    u8 imm = rec.getImmediate(&operands[2]);

    Iota iota;
    for (int i = 0; i < 4; i++) {
        iota.data[i] = (imm >> (i * 2)) & 0b11;
        iota.data[4 + i] = ((imm >> (i * 2)) & 0b11) + 4; // pick from high elements
    }

    // TODO: move to literal pool eventually
    Literal<Iota> iota_literal(iota);
    Label after;
    as.J(&after);
    as.Place(&iota_literal);
    as.Bind(&after);

    biscuit::Vec dst = rec.scratchVec(); // TODO: can be non-scratch when dst != src and ymms
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec iota_reg = rec.scratchVec();
    biscuit::GPR address = rec.scratch();
    rec.setVectorState(SEW::E32, 8);
    as.LILiteral(address, &iota_literal);
    as.VLE32(iota_reg, address);
    as.VRGATHER(dst, src, iota_reg);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VMOVMSKPS) {
    biscuit::GPR mask = rec.scratch();
    biscuit::Vec mask_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E32, 8);
    as.VMSLT(mask_vec, src, 0);
    as.VMV_XS(mask, mask_vec);
    as.ANDI(dst, mask, is_xmms ? 0b1111 : 0b1111'1111);

    rec.setGPR(&operands[0], dst, 8);
}

FAST_HANDLE(VMOVMSKPD) {
    biscuit::GPR mask = rec.scratch();
    biscuit::Vec mask_vec = rec.scratchVec();
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::GPR dst = rec.getGPR(&operands[0], X86_SIZE_QWORD);
    biscuit::Vec src = rec.getVec(&operands[1]);

    rec.setVectorState(SEW::E64, 4);
    as.VMSLT(mask_vec, src, 0);
    as.VMV_XS(mask, mask_vec);
    as.ANDI(dst, mask, is_xmms ? 0b11 : 0b1111);

    rec.setGPR(&operands[0], dst, 8);
}

FAST_HANDLE(VMOVHLPS) {
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    rec.setVectorState(SEW::E64, 1);
    as.VMV1R(result, src1);
    as.VSLIDEDOWN(result, src2, 1);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VMOVLHPS) {
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    rec.setVectorState(SEW::E64, 4);
    as.VMV1R(result, src1);
    as.VSLIDEUP(result, src2, 1);
    rec.setVec(&operands[0], result);
}

FAST_HANDLE(VMOVHPD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR address = rec.lea(&operands[0]);
        biscuit::Vec temp = rec.scratchVec();
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 1);
        as.VSLIDEDOWN(temp, src, 1);
        as.VSE64(temp, address);
    } else if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        biscuit::Vec result = rec.scratchVec();
        rec.setVectorState(SEW::E64, 4);
        as.VMV1R(result, src1);
        as.VSLIDEUP(result, src2, 1);
        rec.setVec(&operands[0], result);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(VMOVHPS) {
    fast_VMOVHPD(rec, as, state);
}

FAST_HANDLE(VMOVLPD) {
    if (operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR address = rec.lea(&operands[0]);
        biscuit::Vec src = rec.getVec(&operands[1]);
        rec.setVectorState(SEW::E64, 1);
        as.VSE64(src, address);
    } else if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::Vec src1 = rec.getVec(&operands[1]);
        biscuit::Vec src2 = rec.getVec(&operands[2]);
        biscuit::Vec result = rec.scratchVec();
        rec.setVectorState(SEW::E64, 1);
        as.VMV1R(result, src1);
        as.VMV(result, src2);
        rec.setVec(&operands[0], result);
    } else {
        UNREACHABLE();
    }
}

FAST_HANDLE(VMOVLPS) {
    fast_VMOVLPD(rec, as, state);
}

static void VADDSUB(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec negated_src = rec.scratchVec();
    biscuit::Vec v0_storage = rec.scratchVec();
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);

    rec.setVectorState(sew, is_xmms ? elements / 2 : elements);

    if (is_xmms && rec.v0HasMask()) {
        // Save mask and restore it later
        as.VMMV(v0_storage, v0);
    }

    // Construct mask. One more instruction compared to LI+VMV_SX but doesn't need GPR->Vec cross
    as.VID(temp);
    as.VAND(temp, temp, 1); // mask even/odd bit
    as.VMSEQ(v0, temp, 0);

    // For elements in mask (even elements), set sign bit
    as.VMV(negated_src, src2);
    as.VFNEG(negated_src, negated_src, VecMask::Yes);
    as.VFADD(dst, src1, negated_src);

    if (is_xmms && rec.v0HasMask()) {
        as.VMMV(v0, v0_storage);
    } else {
        rec.v0Modified();
    }

    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VADDSUBPS) {
    VADDSUB(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VADDSUBPD) {
    VADDSUB(rec, as, instruction, operands, SEW::E64, 4);
}

static void VBLEND(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    u8 imm = rec.getImmediate(&operands[3]);
    if (sew == SEW::E16) {
        rec.setVectorState(SEW::E8, 2);
        rec.vsplat(v0, imm);
        rec.setVectorState(sew, is_xmms ? elements / 2 : elements);
    } else {
        rec.setVectorState(sew, is_xmms ? elements / 2 : elements);
        rec.vsplat(v0, imm);
    }
    rec.v0Modified(); // TODO: store and restore v0 if already set
    as.VMERGE(dst, src1, src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VBLENDPS) {
    VBLEND(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VBLENDPD) {
    VBLEND(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPBLENDD) {
    VBLEND(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPBLENDW) {
    VBLEND(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPBROADCASTB) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    rec.setVectorState(SEW::E8, is_xmms ? 16 : 32);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR mem = rec.getGPR(&operands[1]);
        as.VMV(dst, mem);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (dst == src) {
            dst = rec.scratchVec();
        }
        as.VRGATHER(dst, src, 0);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPBROADCASTW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    rec.setVectorState(SEW::E16, 16);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR mem = rec.getGPR(&operands[1]);
        as.VMV(dst, mem);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (dst == src) {
            dst = rec.scratchVec();
        }
        as.VRGATHER(dst, src, 0);
    }
    rec.setVec(&operands[0], dst);
}

static void VPEXTR(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_mem = operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY;
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::GPR dst = rec.scratch();
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::Vec slide_down = rec.scratchVec();
    rec.setVectorState(sew, elements);
    u8 masked_imm = imm & (elements - 1);
    as.VSLIDEDOWN(slide_down, src, masked_imm);
    as.VMV_XS(dst, slide_down);
    if (is_mem) {
        rec.setGPR(&operands[0], dst);
    } else {
        rec.zext(dst, dst, rec.zydisToSize(sew_to_bits(sew)));
        rec.setGPR(&operands[0], dst, sew_to_bits(sew));
    }
}

FAST_HANDLE(VPEXTRB) {
    VPEXTR(rec, as, operands, SEW::E8, 16);
}

FAST_HANDLE(VPEXTRW) {
    VPEXTR(rec, as, operands, SEW::E16, 8);
}

FAST_HANDLE(VPEXTRD) {
    VPEXTR(rec, as, operands, SEW::E32, 4);
}

FAST_HANDLE(VPEXTRQ) {
    VPEXTR(rec, as, operands, SEW::E64, 2);
}

template <FuncPtr3 operation>
static void VPH(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int vlen) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec group = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::GPR temp = rec.scratch();
    biscuit::Vec iota_vec = rec.scratchVec();
    as.VMV1R(group, src1);
    if (Extensions::VLEN >= operands[0].size * 2) {
        rec.setVectorState(sew, is_xmms ? vlen : vlen * 2);
        as.VSLIDEUP(group, src2, is_xmms ? vlen / 2 : vlen);
    } else {
        as.VMV1R(biscuit::Vec(group.Index() + 1), src2);
    }
    rec.setVectorState(sew, vlen);
    as.VNSRL(narrow1, group, 0);
    int shift = sew_to_bits(sew);
    if (shift >= 32) {
        biscuit::GPR shiftreg = rec.scratch();
        as.LI(shiftreg, shift);
        as.VNSRL(narrow2, group, shiftreg);
    } else {
        as.VNSRL(narrow2, group, shift);
    }
    if (is_xmms) {
        (as.*operation)(dst, narrow1, narrow2, VecMask::No);
    } else {
        (as.*operation)(group, narrow1, narrow2, VecMask::No);
        rec.setVectorState(SEW::E64, 4);
        u64 iota = (0ull << 0) | (2ull << 16) | (1ull << 32) | (3ull << 48);
        as.LI(temp, iota);
        as.VMV_SX(iota_vec, temp);
        as.VRGATHEREI16(dst, group, iota_vec);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPHADDW) {
    VPH<&Assembler::VADD>(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPHADDSW) {
    VPH<&Assembler::VSADD>(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPHADDD) {
    VPH<&Assembler::VADD>(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPHSUBW) {
    VPH<&Assembler::VSUB>(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPHSUBSW) {
    VPH<&Assembler::VSSUB>(rec, as, instruction, operands, SEW::E16, 16);
}

FAST_HANDLE(VPHSUBD) {
    VPH<&Assembler::VSUB>(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPMADDWD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::GPR shift = rec.scratch();
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec left = rec.scratchVec();
    biscuit::Vec right = rec.scratchVec();
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    as.LI(shift, 32);
    rec.setVectorState(SEW::E16, 32);
    as.VWMUL(product, src1, src2);
    rec.setVectorState(SEW::E32, 8);
    as.VNSRL(left, product, 0);
    as.VNSRL(right, product, shift);
    as.VADD(dst, left, right);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VUNPCKLPS) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec wide1 = rec.scratchVecM2();
    biscuit::Vec wide2 = rec.scratchVecM2();
    biscuit::Vec slide = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (Extensions::Zvbb) {
        biscuit::GPR shift = rec.scratch();
        as.LI(shift, 32);
        rec.setVectorState(SEW::E32, is_xmms ? 4 : 8);
        as.VWSLL(wide1, src2, shift);
        as.VWADDUW(wide1, wide1, src1);
        if (!is_xmms) {
            if (Extensions::VLEN == 256) {
                as.VSLIDEUP(wide1, biscuit::Vec(wide1.Index() + 1), 4);
            } else {
                rec.setVectorState(SEW::E64, 2);
                as.VSLIDEDOWN(wide2, wide1, 4);
                rec.setVectorState(SEW::E64, 4);
                as.VSLIDEUP(wide1, wide2, 2);
            }
        }
        rec.setVec(&operands[0], wide1);
    } else {
        if (is_xmms) {
            rec.setVectorState(SEW::E32, 8);
            as.VWADDU(wide1, src1, x0);
            as.VWADDU(wide2, src2, x0);
            as.VSLIDE1UP(slide, wide2, x0);
            as.VOR(wide1, wide1, slide);
            rec.setVec(&operands[0], wide1);
        } else {
            rec.setVectorState(SEW::E32, 8);
            as.VWADDU(wide1, src1, x0);
            as.VWADDU(wide2, src2, x0);
            rec.setVectorState(SEW::E32, 16, LMUL::M2);
            as.VSLIDE1UP(slide, wide2, x0);
            as.VOR(wide1, wide1, slide);
            as.VSLIDEDOWN(wide2, wide1, 8);
            rec.setVectorState(SEW::E32, 8);
            as.VSLIDEUP(wide1, wide2, 4);
            rec.setVec(&operands[0], wide1);
        }
    }
}

FAST_HANDLE(VUNPCKHPS) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec wide1 = rec.scratchVecM2();
    biscuit::Vec wide2 = rec.scratchVecM2();
    biscuit::Vec slide = rec.scratchVecM2();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (Extensions::Zvbb) {
        biscuit::GPR shift = rec.scratch();
        as.LI(shift, 32);
        rec.setVectorState(SEW::E32, is_xmms ? 4 : 8);
        as.VWSLL(wide1, src2, shift);
        as.VWADDUW(wide1, wide1, src1);
        if (is_xmms) {
            if (Extensions::VLEN == 256) {
                biscuit::Vec dst = rec.getVec(&operands[0]);
                rec.setVectorState(SEW::E32, 8);
                as.VSLIDEDOWN(dst, wide1, 4);
                wide1 = dst;
            } else {
                as.VSLIDEDOWN(wide2, wide1, 4);
                wide1 = wide2;
            }
        } else {
            biscuit::Vec upper = biscuit::Vec(wide1.Index() + 1);
            if (Extensions::VLEN > 256) {
                rec.setVectorState(SEW::E64, 4);
                as.VSLIDEDOWN(wide2, wide1, 4);
                upper = wide2;
                rec.setVectorState(SEW::E32, 8);
            }
            biscuit::Vec dst = rec.getVec(&operands[0]);
            as.VSLIDEDOWN(wide1, wide1, 4);
            rec.setVectorState(SEW::E64, 4);
            if (!rec.v0HasMask()) {
                as.VMV(v0, -4);
            }
            as.VMERGE(dst, wide1, upper);
            wide1 = dst;
        }
        rec.setVec(&operands[0], wide1);
    } else {
        if (is_xmms) {
            rec.setVectorState(SEW::E32, 8);
            as.VWADDU(wide1, src1, x0);
            as.VWADDU(wide2, src2, x0);
            as.VSLIDE1UP(slide, wide2, x0);
            as.VOR(wide1, wide1, slide);
            as.VSLIDEDOWN(wide1, wide1, 4);
            rec.setVec(&operands[0], wide1);
        } else {
            rec.setVectorState(SEW::E32, 8);
            as.VWADDU(wide1, src1, x0);
            as.VWADDU(wide2, src2, x0);
            rec.setVectorState(SEW::E32, 16, LMUL::M2);
            as.VSLIDE1UP(slide, wide2, x0);
            as.VOR(wide1, wide1, slide);
            as.VSLIDEDOWN(wide1, wide1, 4);
            as.VSLIDEDOWN(wide2, wide1, 8);
            rec.setVectorState(SEW::E32, 8);
            as.VSLIDEUP(wide1, wide2, 4);
            rec.setVec(&operands[0], wide1);
        }
    }
}

FAST_HANDLE(VUNPCKLPD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E64, 4);
    if (is_xmms) {
        as.VMV1R(temp, src1);
        as.VSLIDEUP(temp, src2, 1);
        rec.setVec(&operands[0], temp);
    } else {
        biscuit::Vec dst = rec.getVec(&operands[0]);
        as.VSLIDEUP(temp, src2, 1);
        as.VMV(v0, 0b1010);
        as.VMERGE(dst, src1, temp);
        rec.v0Modified();
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VUNPCKHPD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec temp = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    if (is_xmms) {
        as.VMV1R(temp, src2);
        rec.setVectorState(SEW::E64, 1);
        as.VSLIDEDOWN(temp, src1, 1);
        rec.setVec(&operands[0], temp);
    } else {
        biscuit::Vec dst = rec.getVec(&operands[0]);
        rec.setVectorState(SEW::E64, 4);
        as.VSLIDEDOWN(temp, src1, 1);
        as.VMV(v0, 0b1010);
        as.VMERGE(dst, temp, src2);
        rec.v0Modified();
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VPMADDUBSW) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec product = rec.scratchVecM2();
    biscuit::Vec narrow1 = rec.scratchVec();
    biscuit::Vec narrow2 = rec.scratchVec();
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E8, 32);
    as.VWMULSU(product, src2, src1);
    rec.setVectorState(SEW::E16, 16);
    as.VNSRL(narrow1, product, 0);
    as.VNSRL(narrow2, product, 16);
    rec.setVectorState(SEW::E16, 16);
    as.VSADD(dst, narrow1, narrow2);
    rec.setVec(&operands[0], dst);
}

static void VPINSR(Recompiler& rec, Assembler& as, ZydisDecodedOperand* operands, SEW sew, u8 imm) {
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec src = rec.getVec(&operands[1]);
    as.VMV1R(dst, src);
    biscuit::Vec src_vec;

    if (imm == 0) {
        // If inserting to element 0 we can save some instructions
        if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            biscuit::GPR address = rec.lea(&operands[2], false);
            rec.readMemory(dst, address, operands[2].size);
        } else {
            biscuit::GPR reg = rec.getGPR(&operands[2], X86_SIZE_QWORD);
            rec.setVectorState(sew, 1);
            as.VMV_SX(dst, reg);
        }
        rec.setVec(&operands[0], dst);
    } else {
        if (operands[2].type == ZYDIS_OPERAND_TYPE_MEMORY) {
            src_vec = rec.getVec(&operands[2]);
        } else {
            rec.setVectorState(sew, imm + 1);
            src_vec = rec.scratchVec();
            biscuit::GPR src = rec.getGPR(&operands[2], X86_SIZE_QWORD);
            as.VMV_SX(src_vec, src);
        }
        rec.setVectorState(sew, imm + 1);
        as.VSLIDEUP(dst, src_vec, imm);
        rec.setVec(&operands[0], dst);
    }
}

FAST_HANDLE(VPINSRB) {
    u8 imm = rec.getImmediate(&operands[3]) & 0b1111;
    VPINSR(rec, as, operands, SEW::E8, imm);
}

FAST_HANDLE(VPINSRW) {
    u8 imm = rec.getImmediate(&operands[3]) & 0b111;
    VPINSR(rec, as, operands, SEW::E16, imm);
}

FAST_HANDLE(VPINSRD) {
    u8 imm = rec.getImmediate(&operands[3]) & 0b11;
    VPINSR(rec, as, operands, SEW::E32, imm);
}

FAST_HANDLE(VPINSRQ) {
    u8 imm = rec.getImmediate(&operands[3]) & 0b1;
    VPINSR(rec, as, operands, SEW::E64, imm);
}

static void VBLENDV(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src1 = rec.getVec(&operands[1]);
    biscuit::Vec src2 = rec.getVec(&operands[2]);
    biscuit::Vec mask = rec.getVec(&operands[3]);
    rec.setVectorState(sew, is_xmms ? elements / 2 : elements);
    as.VMSLT(v0, mask, x0);
    rec.v0Modified(); // TODO: store and restore v0 if already set
    as.VMERGE(dst, src1, src2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPTEST) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec and_temp = rec.scratchVec();
    biscuit::Vec andn_temp = rec.scratchVec();
    biscuit::Vec mask1 = rec.scratchVec();
    biscuit::Vec mask2 = rec.scratchVec();
    biscuit::Vec not1 = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();

    rec.setVectorState(SEW::E64, is_xmms ? 2 : 4);

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        as.VAND(mask1, src1, src2);
        as.VMSNE(and_temp, mask1, x0);
        as.VMV_XS(temp1, and_temp);
        as.ANDI(temp1, temp1, is_xmms ? 0b11 : 0b1111);
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.SEQZ(zf, temp1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        as.VNOT(not1, src1);
        as.VAND(mask2, not1, src2);
        as.VMSNE(andn_temp, mask2, x0);
        as.VMV_XS(temp2, andn_temp);
        as.ANDI(temp2, temp2, is_xmms ? 0b11 : 0b1111);
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SEQZ(cf, temp2);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        as.SB(x0, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.MV(of, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        biscuit::GPR sf = rec.flag(X86_REF_SF);
        as.MV(sf, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        as.SB(x0, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    }
}

static void VTEST(Recompiler& rec, u64 rip, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int vl) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec and_temp = rec.scratchVec();
    biscuit::Vec andn_temp = rec.scratchVec();
    biscuit::Vec mask1 = rec.scratchVec();
    biscuit::Vec mask2 = rec.scratchVec();
    biscuit::Vec not1 = rec.scratchVec();
    biscuit::Vec src1 = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::GPR temp1 = rec.scratch();
    biscuit::GPR temp2 = rec.scratch();

    rec.setVectorState(sew, is_xmms ? vl / 2 : vl);

    if (rec.shouldEmitFlag(rip, X86_REF_ZF)) {
        as.VAND(mask1, src1, src2);
        as.VMSLT(and_temp, mask1, x0);
        as.VMV_XS(temp1, and_temp);
        as.ANDI(temp1, temp1, is_xmms ? ((1 << (vl / 2)) - 1) : ((1 << vl) - 1));
        biscuit::GPR zf = rec.flag(X86_REF_ZF);
        as.SEQZ(zf, temp1);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_CF)) {
        as.VNOT(not1, src1);
        as.VAND(mask2, not1, src2);
        as.VMSLT(andn_temp, mask2, x0);
        as.VMV_XS(temp2, andn_temp);
        as.ANDI(temp2, temp2, is_xmms ? ((1 << (vl / 2)) - 1) : ((1 << vl) - 1));
        biscuit::GPR cf = rec.flag(X86_REF_CF);
        as.SEQZ(cf, temp2);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_AF)) {
        as.SB(x0, offsetof(ThreadState, ctx.af), Allocations::threadStatePointer());
    }

    if (rec.shouldEmitFlag(rip, X86_REF_OF)) {
        biscuit::GPR of = rec.flag(X86_REF_OF);
        as.MV(of, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_SF)) {
        biscuit::GPR sf = rec.flag(X86_REF_SF);
        as.MV(sf, x0);
    }

    if (rec.shouldEmitFlag(rip, X86_REF_PF)) {
        as.SB(x0, offsetof(ThreadState, ctx.pf), Allocations::threadStatePointer());
    }
}

FAST_HANDLE(VTESTPS) {
    VTEST(rec, rip, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VTESTPD) {
    VTEST(rec, rip, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VBLENDVPS) {
    VBLENDV(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VBLENDVPD) {
    VBLENDV(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPBLENDVB) {
    VBLENDV(rec, as, instruction, operands, SEW::E8, 32);
}

FAST_HANDLE(VBROADCASTSS) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    rec.setVectorState(SEW::E32, 8);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR mem = rec.getGPR(&operands[1]);
        as.VMV(dst, mem);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (dst == src) {
            dst = rec.scratchVec();
        }
        as.VRGATHER(dst, src, 0);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VBROADCASTSD) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    rec.setVectorState(SEW::E64, 4);
    if (operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        biscuit::GPR mem = rec.getGPR(&operands[1]);
        as.VMV(dst, mem);
    } else {
        biscuit::Vec src = rec.getVec(&operands[1]);
        if (dst == src) {
            dst = rec.scratchVec();
        }
        as.VRGATHER(dst, src, 0);
    }
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VBROADCASTF128) {
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(SEW::E64, 4);
    as.VMV1R(dst, src);
    as.VSLIDEUP(dst, src, 2);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VBROADCASTI128) {
    fast_VBROADCASTF128(rec, as, state);
}

FAST_HANDLE(VPHMINPOSUW) {
    fast_PHMINPOSUW(rec, as, state);
}

FAST_HANDLE(VPBROADCASTD) {
    fast_VBROADCASTSS(rec, as, state);
}

FAST_HANDLE(VPBROADCASTQ) {
    fast_VBROADCASTSD(rec, as, state);
}

static void VPSHIFT_imm(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements,
                        bool left) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, elements);
    u8 val = rec.getImmediate(&operands[2]);
    if (val >= sew_to_bits(sew)) {
        as.VXOR(dst, dst, dst);
    } else {
        if (val >= 32) {
            biscuit::GPR temp = rec.scratch();
            as.LI(temp, val);
            if (left) {
                as.VSLL(dst, src, temp);
            } else {
                as.VSRL(dst, src, temp);
            }
        } else {
            if (left) {
                as.VSLL(dst, src, val);
            } else {
                as.VSRL(dst, src, val);
            }
        }
    }
    rec.setVec(&operands[0], dst);
}

static void VPSHIFT_reg(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements,
                        bool left) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR count = rec.scratch();
    biscuit::GPR mask = rec.scratch();
    biscuit::Vec shifted = rec.scratchVec();
    biscuit::Vec shift = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E64, 4);
    as.VMV_XS(count, shift); // for some reason, bits 0-63 need to be considered for the shift
    rec.setVectorState(sew, elements);
    // Make a mask to zero elements if shift is >= element size in bits
    as.SLTIU(mask, count, sew_to_bits(sew));
    as.NEG(mask, mask);
    if (left) {
        as.VSLL(shifted, src, count);
    } else {
        as.VSRL(shifted, src, count);
    }
    as.VAND(dst, shifted, mask);
    rec.setVec(&operands[0], dst);
}

static void VPSRA_imm(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    rec.setVectorState(sew, elements);
    u8 val = rec.getImmediate(&operands[2]);
    if (val >= sew_to_bits(sew)) {
        val = sew_to_bits(sew) - 1;
    }
    if (val >= 32) {
        biscuit::GPR temp = rec.scratch();
        as.LI(temp, val);
        as.VSRA(dst, src, temp);
    } else {
        as.VSRA(dst, src, val);
    }
    rec.setVec(&operands[0], dst);
}

static void VPSRA_reg(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int elements) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = is_xmms ? rec.scratchVec() : rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    biscuit::GPR count = rec.scratch();
    biscuit::GPR max = rec.scratch();
    biscuit::Vec shift = rec.getVec(&operands[2]);
    rec.setVectorState(SEW::E64, 4);
    as.VMV_XS(count, shift); // for some reason, bits 0-63 need to be considered for the shift
    rec.setVectorState(sew, elements);
    as.LI(max, sew_to_bits(sew) - 1);
    as.MINU(count, max, count); // TODO: do the same for psraw & co
    as.VSRA(dst, src, count);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPSRLQ) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E64, 4, false);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E64, 4, false);
    }
}

FAST_HANDLE(VPSRLD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E32, 8, false);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E32, 8, false);
    }
}

FAST_HANDLE(VPSRLW) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E16, 16, false);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E16, 16, false);
    }
}

FAST_HANDLE(VPSLLQ) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E64, 4, true);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E64, 4, true);
    }
}

FAST_HANDLE(VPSLLD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E32, 8, true);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E32, 8, true);
    }
}

FAST_HANDLE(VPSLLW) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSHIFT_imm(rec, as, instruction, operands, SEW::E16, 16, true);
    } else {
        VPSHIFT_reg(rec, as, instruction, operands, SEW::E16, 16, true);
    }
}

FAST_HANDLE(VPSLLDQ) {
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (imm > 15) {
        rec.setVectorState(SEW::E64, 4);
        as.VXOR(dst, dst, dst);
        rec.setVec(&operands[0], dst);
    } else {
        u16 mask = ((0xFFFF << imm) & 0xFFFF);
        rec.setVectorState(SEW::E16, 16);
        rec.vsplat(v0, mask);
        rec.v0Modified();
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E8, 32);
        as.VSLIDEUP(result, src, imm, VecMask::Yes);
        rec.setVec(&operands[0], result);
    }
}

FAST_HANDLE(VPSRLDQ) {
    u8 imm = rec.getImmediate(&operands[2]);
    biscuit::Vec result = rec.scratchVec();
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src = rec.getVec(&operands[1]);
    if (imm > 15) {
        rec.setVectorState(SEW::E64, 4);
        as.VXOR(dst, dst, dst);
        rec.setVec(&operands[0], dst);
    } else {
        u16 mask = ((0xFFFF >> imm) & 0xFFFF);
        rec.setVectorState(SEW::E16, 16);
        rec.vsplat(v0, mask);
        rec.v0Modified();
        as.VXOR(result, result, result);
        rec.setVectorState(SEW::E8, 32);
        as.VSLIDEDOWN(result, src, imm, VecMask::Yes);
        rec.setVec(&operands[0], result);
    }
}

template <void (Assembler::*operation)(Vec, Vec, Vec, VecMask)>
static void VPSHIFTV(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int vl) {
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec data = rec.getVec(&operands[1]);
    biscuit::Vec shift = rec.getVec(&operands[2]);
    biscuit::GPR max = rec.scratch();
    as.LI(max, sew_to_bits(sew) - 1);
    rec.setVectorState(sew, vl);
    as.VMSGTU(v0, shift, max);
    rec.v0Modified();
    (as.*operation)(dst, data, shift, VecMask::No);
    as.VXOR(dst, dst, dst, VecMask::Yes);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPSLLVD) {
    VPSHIFTV<&Assembler::VSLL>(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPSLLVQ) {
    VPSHIFTV<&Assembler::VSLL>(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPSRLVD) {
    VPSHIFTV<&Assembler::VSRL>(rec, as, instruction, operands, SEW::E32, 8);
}

FAST_HANDLE(VPSRLVQ) {
    VPSHIFTV<&Assembler::VSRL>(rec, as, instruction, operands, SEW::E64, 4);
}

FAST_HANDLE(VPSRAVD) {
    biscuit::Vec dst = rec.scratchVec();
    biscuit::Vec data = rec.getVec(&operands[1]);
    biscuit::Vec shift = rec.getVec(&operands[2]);
    biscuit::Vec shift_modified = rec.scratchVec();
    biscuit::GPR max = rec.scratch();
    as.LI(max, 31);
    rec.setVectorState(SEW::E32, 8);
    as.VMINU(shift_modified, shift, max);
    as.VSRA(dst, data, shift_modified);
    rec.setVec(&operands[0], dst);
}

FAST_HANDLE(VPSRAD) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSRA_imm(rec, as, instruction, operands, SEW::E32, 8);
    } else {
        VPSRA_reg(rec, as, instruction, operands, SEW::E32, 8);
    }
}

FAST_HANDLE(VPSRAW) {
    if (operands[2].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
        VPSRA_imm(rec, as, instruction, operands, SEW::E16, 16);
    } else {
        VPSRA_reg(rec, as, instruction, operands, SEW::E16, 16);
    }
}

static void VFMADD(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int length,
                   int order) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::Vec src3 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, (!is_xmms || length == 1) ? length : length / 2);
    switch (order) {
    case 132: {
        as.VFMADD(dst, src3, src2);
        break;
    }
    case 213: {
        as.VFMADD(dst, src2, src3);
        break;
    }
    case 231: {
        as.VFMACC(dst, src2, src3);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
    if (is_xmms) {
        rec.vzeroTopBits(dst, dst);
    }
    rec.setVec(&operands[0], dst);
}

static void VFNMADD(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int length,
                    int order) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::Vec src3 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, (!is_xmms || length == 1) ? length : length / 2);
    switch (order) {
    case 132: {
        as.VFNMSUB(dst, src3, src2);
        break;
    }
    case 213: {
        as.VFNMSUB(dst, src2, src3);
        break;
    }
    case 231: {
        as.VFNMSAC(dst, src2, src3);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
    if (is_xmms) {
        rec.vzeroTopBits(dst, dst);
    }
    rec.setVec(&operands[0], dst);
}

static void VFMSUB(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int length,
                   int order) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::Vec src3 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, (!is_xmms || length == 1) ? length : length / 2);
    switch (order) {
    case 132: {
        as.VFMSUB(dst, src3, src2);
        break;
    }
    case 213: {
        as.VFMSUB(dst, src2, src3);
        break;
    }
    case 231: {
        as.VFMSAC(dst, src2, src3);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
    if (is_xmms) {
        rec.vzeroTopBits(dst, dst);
    }
    rec.setVec(&operands[0], dst);
}

static void VFNMSUB(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int length,
                    int order) {
    ASSERT(operands[0].size == 128 || operands[0].size == 256);
    bool is_xmms = operands[0].size == 128;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::Vec src3 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, (!is_xmms || length == 1) ? length : length / 2);
    switch (order) {
    case 132: {
        as.VFNMADD(dst, src3, src2);
        break;
    }
    case 213: {
        as.VFNMADD(dst, src2, src3);
        break;
    }
    case 231: {
        as.VFNMACC(dst, src2, src3);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
    if (is_xmms) {
        rec.vzeroTopBits(dst, dst);
    }
    rec.setVec(&operands[0], dst);
}

static void VFMADDSUB(Recompiler& rec, Assembler& as, ZydisDecodedInstruction& instruction, ZydisDecodedOperand* operands, SEW sew, int length,
                      int order, bool reverse) {
    bool is_xmms = !instruction.raw.vex.L;
    biscuit::Vec dst = rec.getVec(&operands[0]);
    biscuit::Vec src2 = rec.getVec(&operands[1]);
    biscuit::Vec src3 = rec.getVec(&operands[2]);
    rec.setVectorState(sew, !is_xmms ? length : length / 2);
    rec.vsplat(v0, reverse ? 0b01010101 : 0b10101010);
    rec.v0Modified();
    switch (order) {
    case 132: {
        as.VFMADD(dst, src3, src2, VecMask::Yes);
        as.VMNOT(v0, v0);
        as.VFMSUB(dst, src3, src2, VecMask::Yes);
        break;
    }
    case 213: {
        as.VFMADD(dst, src2, src3, VecMask::Yes);
        as.VMNOT(v0, v0);
        as.VFMSUB(dst, src2, src3, VecMask::Yes);
        break;
    }
    case 231: {
        as.VFMACC(dst, src2, src3, VecMask::Yes);
        as.VMNOT(v0, v0);
        as.VFMSAC(dst, src2, src3, VecMask::Yes);
        break;
    }
    default: {
        UNREACHABLE();
        break;
    }
    }
    if (is_xmms) {
        rec.vzeroTopBits(dst, dst);
    }
    rec.setVec(&operands[0], dst);
}

#define FMA(name)                                                                                                                                    \
    FAST_HANDLE(VF##name##132SS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 1, 132);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##213SS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 1, 213);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##231SS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 1, 231);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##132SD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 1, 132);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##213SD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 1, 213);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##231SD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 1, 231);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##132PS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 8, 132);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##213PS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 8, 213);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##231PS) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E32, 8, 231);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##132PD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 4, 132);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##213PD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 4, 213);                                                                                  \
    }                                                                                                                                                \
    FAST_HANDLE(VF##name##231PD) {                                                                                                                   \
        VF##name(rec, as, instruction, operands, SEW::E64, 4, 231);                                                                                  \
    }

FMA(MADD)
FMA(MSUB)
FMA(NMADD)
FMA(NMSUB)

FAST_HANDLE(VFMADDSUB132PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 132, false);
}

FAST_HANDLE(VFMADDSUB213PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 213, false);
}

FAST_HANDLE(VFMADDSUB231PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 231, false);
}

FAST_HANDLE(VFMADDSUB132PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 132, false);
}

FAST_HANDLE(VFMADDSUB213PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 213, false);
}

FAST_HANDLE(VFMADDSUB231PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 231, false);
}

FAST_HANDLE(VFMSUBADD132PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 132, true);
}

FAST_HANDLE(VFMSUBADD213PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 213, true);
}

FAST_HANDLE(VFMSUBADD231PS) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E32, 8, 231, true);
}

FAST_HANDLE(VFMSUBADD132PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 132, true);
}

FAST_HANDLE(VFMSUBADD213PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 213, true);
}

FAST_HANDLE(VFMSUBADD231PD) {
    VFMADDSUB(rec, as, instruction, operands, SEW::E64, 4, 231, true);
}

#undef FMA

bool Handlers::isImplemented(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
#define X(name)                                                                                                                                      \
    case ZYDIS_MNEMONIC_##name:                                                                                                                      \
        return ptr_##name != UnimplementedHandler;
#include "mnemonics.inc"
#undef X
    default: {
        return false;
    }
    }
}

void Handlers::initialize() {
#define X(name) Handlers::ptr_##name = fast_##name;
#define SIMD(name)
#define X87(name)
#define AVX(name)
#include "handlers.inc"
#undef X
#undef SIMD
#undef X87
#undef AVX
#define X(name)
#define SIMD(name) Handlers::ptr_##name = fast_##name;
#define X87(name)
#define AVX(name) Handlers::ptr_##name = fast_##name;
#include "handlers.inc"
#undef X
#undef SIMD
#undef X87
#undef AVX
// When we support 80-bit mode, this will be changed
#define X(name)
#define SIMD(name)
#define X87(name) Handlers::ptr_##name = g_config.reduced_precision ? fast_##name : fast_##name##_80;
#define AVX(name)
#include "handlers.inc"
#undef X
#undef SIMD
#undef X87
#undef AVX

    if (!Extensions::Zbc) {
        Handlers::ptr_CRC32 = UnimplementedHandler;
    }

    if (!Extensions::Zvbc) {
        Handlers::ptr_PCLMULQDQ = UnimplementedHandler;
        Handlers::ptr_VPCLMULQDQ = UnimplementedHandler;
    }

    if (!Extensions::Zvkned) {
        Handlers::ptr_AESENC = UnimplementedHandler;
        Handlers::ptr_AESENCLAST = UnimplementedHandler;
        Handlers::ptr_AESDEC = UnimplementedHandler;
        Handlers::ptr_AESDECLAST = UnimplementedHandler;
        Handlers::ptr_AESIMC = UnimplementedHandler;
        Handlers::ptr_VAESENC = UnimplementedHandler;
        Handlers::ptr_VAESENCLAST = UnimplementedHandler;
        Handlers::ptr_VAESDEC = UnimplementedHandler;
        Handlers::ptr_VAESDECLAST = UnimplementedHandler;
        Handlers::ptr_VAESIMC = UnimplementedHandler;
    }
}
