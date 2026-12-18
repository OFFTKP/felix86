#pragma once

#include <array>
#include <biscuit/registers.hpp>
#include "felix86/common/types.hpp"

struct ThreadState;

constexpr static std::array saved_gprs = {biscuit::ra, biscuit::sp, biscuit::tp, biscuit::s0, biscuit::s1, biscuit::s2,  biscuit::s3, biscuit::s4,
                                          biscuit::s5, biscuit::s6, biscuit::s7, biscuit::s8, biscuit::s9, biscuit::s10, biscuit::s11};

struct VectorConstants {
    u32 dpps_masks[16][8];
    u64 dpps_swap_halves[4];
    u64 dppd_masks[4][2];
    u32 horizontal_indices[2][8];
};

constexpr VectorConstants makeVectorConstants() {
    VectorConstants constants{};
    for (int bits = 0; bits < 16; bits++) {
        for (int i = 0; i < 8; i++) {
            constants.dpps_masks[bits][i] = ((bits >> (i & 3)) & 1) ? 0xFFFFFFFF : 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        constants.dpps_swap_halves[i] = i ^ 1;
    }
    for (int bits = 0; bits < 4; bits++) {
        for (int i = 0; i < 2; i++) {
            constants.dppd_masks[bits][i] = ((bits >> i) & 1) ? 0xFFFFFFFFFFFFFFFF : 0;
        }
    }
    for (int i = 0; i < 8; i++) {
        constants.horizontal_indices[0][i] = (i & 4) + (i & 1) * 2;
        constants.horizontal_indices[1][i] = constants.horizontal_indices[0][i] + 1;
    }
    return constants;
}

extern const VectorConstants g_vector_constants;

// A frame in the host stack that contains saved host registers
// This is used to restore the context before entering the dispatcher and to also store multiple contexts
// (for example callbacks from thunked libraries)
struct alignas(16) felix86_frame {
    constexpr static u64 expected_magic = 0x6814'8664'0000'FE86;
    u64 magic; // to make sure this is indeed a frame
    ThreadState* state;
    u64 invalidate_caller_thunk_ptr;
    // We keep two versions of the address cache lookup, the 32-bit one NOTs the address, see tagged_address.hpp for reasoning
    u64 compile_next_handler_ptr;
    u64 compile_next_32_handler_ptr;
    u64 compile_next_skip_address_cache_ptr;
    u64 syscall_thunk_ptr;
    u64 restore_and_compile_next_ptr;
    const VectorConstants* vector_constants;
    u64 gprs[saved_gprs.size()];
    // We don't modify the saved FPRs so we don't need to save them
};
