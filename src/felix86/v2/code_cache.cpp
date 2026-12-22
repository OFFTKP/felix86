#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/mman.h>
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/perf.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/v2/code_cache.hpp"
#include "felix86/v2/private_code_cache.hpp"
#include "felix86/v2/recompiler.hpp"

CodeCache::~CodeCache() {
    munmap(reservation_base, reservation_size);
}

void CodeCache::reserve(u64 total_size, u64 initial_size) {
    void* address = MAP_FAILED;
    // Try allocating code cache near the program so that rip-relative immediates can be made in fewer instructions
    u64 min = std::min(g_executable_start, g_interpreter_start);
    // If the program is allocated in 32-bit address space then it's not worth performing this optimization
    // as to not interfere with MAP_32BIT and because immediates can be made in 2 instructions
    if (min > 5 * GB) {
        for (int i = 0; i < 56; i++) {
            min -= total_size;
            min &= ~(2 * MB - 1);
            address = ::mmap((void*)min, total_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
            if (address != MAP_FAILED) {
                reservation_base = address;
                reservation_size = total_size;
                break;
            }
        }

        if (address == MAP_FAILED) {
            WARN("Failed to allocate code cache near executable");
        }
    }
    if (address == MAP_FAILED) {
        // Allocate an extra 2MB of virtual address space and skip it so that the mapping is aligned
        // to 2MB for the MADV_HUGEPAGE to work
        void* raw = ::mmap(nullptr, total_size + 2 * MB, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (raw != MAP_FAILED) {
            reservation_base = raw;
            reservation_size = total_size + 2 * MB;
            address = (void*)(((u64)raw + 2 * MB - 1) & ~(2 * MB - 1));
        } else {
            address = MAP_FAILED;
        }
    }
    ASSERT_MSG(address != MAP_FAILED, "Failed to reserve code cache for thread %d?", gettid());
    u8* first_chunk = (u8*)::mmap((u8*)address, initial_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    ASSERT(first_chunk == (u8*)address);
    mapping_start = first_chunk;

    int result = madvise(address, total_size, MADV_HUGEPAGE);
    if (result != 0) {
        WARN("Failed to set MADV_HUGEPAGE for code cache");
    }
}

void CodeCache::setAreas(u8* thunk_area, u8* block_area, u64 block_area_size) {
    this->thunk_area = thunk_area;
    this->block_area = block_area;
    this->block_area_size = block_area_size;

    if (g_config.perf_global) {
        std::string name = "felix86 code cache " + std::to_string(gettid());
        g_process_globals.perf->addToFile((u64)getBlockArea(), getBlockAreaSize(), name);
    }
}

BlockMetadata* CodeCache::writeBlock(u8* code, u64 code_size, u8* record, const PublishInfo& info) {
    ASSERT(code_size >= info.size);
    memcpy(code, info.riscv_code, info.size);
    memset(code + info.size, 0, code_size - info.size);
    BlockMetadata* metadata = (BlockMetadata*)record;
    metadata->offset = code - mapping_start;
    metadata->count = info.translation_count;
    metadata->guest_address = TaggedAddress::make(info.guest_rip, info.mode32);
    metadata->self_validating = info.self_validating;
    metadata->has_dirty_upper = info.dirty_upper_gprs != nullptr;
    metadata->has_loop_heads = info.has_loop_heads;
    metadata->unused = 0;
    std::copy(info.translation_sizes, info.translation_sizes + info.translation_count, metadata->translation_sizes);
    if (info.dirty_upper_gprs) {
        std::copy(info.dirty_upper_gprs, info.dirty_upper_gprs + info.translation_count,
                  (u16*)(metadata->translation_sizes + info.translation_count));
    }
    ASSERT(metadata->guestEnd() > info.guest_rip);
    return metadata;
}

void CodeCache::addBlockToPages(BlockMetadata* block) {
    auto guard = page_map_lock.lock();
    const u64 last_page = block->lastPage();
    for (u64 page = block->firstPage(); page <= last_page; page += 0x1000) {
        page_map[page].push_back(block);
    }
}

void CodeCache::removeBlockFromPages(BlockMetadata* block) {
    auto guard = page_map_lock.lock();
    removeBlockFromPagesLocked(block);
}

void CodeCache::removeBlockFromPagesLocked(BlockMetadata* block) {
    const u64 last_page = block->lastPage();
    for (u64 page = block->firstPage(); page <= last_page; page += 0x1000) {
        auto it = page_map.find(page);
        if (it != page_map.end()) {
            std::erase(it->second, block);
            if (it->second.empty()) {
                page_map.erase(it);
            }
        }
    }
}

bool CodeCache::clearSlotLocked(BlockMetadata* block) {
    auto it = block_slots.find(block->guest_address);
    if (it == block_slots.end() || it->second != block) {
        return false;
    }
    block_slots.erase(it);
    return true;
}

bool CodeCache::clearPublishedBlock(BlockMetadata* block) {
    if (!lock_slots) {
        return clearSlotLocked(block);
    }
    auto guard = slots_lock.lock_write();
    return clearSlotLocked(block);
}

bool CodeCache::setPublishedBlock(TaggedAddress address, BlockMetadata* block, u64 generation) {
    if (!lock_slots) {
        block_slots[address] = block;
        return true;
    }

    auto guard = slots_lock.lock_write();
    if (isCodeRuined((u64)getBlockCode(block), generation)) {
        return false;
    }
    block_slots[address] = block;
    return true;
}

BlockMetadata* CodeCache::getBlockByHostPc(u64 host_pc) {
    BlockMetadata* block;
    {
        auto guard = host_pc_lock.lock();
        auto it = host_pc_map.lower_bound(host_pc);
        if (it == host_pc_map.end()) {
            WARN("PC: %lx not inside any block?", host_pc);
            return nullptr;
        }
        block = it->second;
    }
    u64 address_start = (u64)getBlockCode(block);
    u64 address_end = address_start;
    for (u32 i = 0; i < block->count; i++) {
        address_end += block->translation_sizes[i].riscv_instructions_size;
    }
    if (!(host_pc >= address_start && host_pc < address_end)) {
        WARN("PC: %lx not inside range %lx-%lx?", host_pc, address_start, address_end);
        return nullptr;
    }
    return block;
}

int CodeCache::invalidateRange(u64 start, u64 end, InvalidationKind kind, std::vector<u64>& smc_pages) {
    const bool is_smc = kind != InvalidationKind::Reset;
    const bool keep_self_validating = kind == InvalidationKind::Modify;
    return eraseBlocksInRange(start, end, [&](BlockMetadata* block, u64 page) {
        if (keep_self_validating && block->self_validating) {
            // Don't invalidate self-validating blocks
            return false;
        }
        if (invalidateBlock(block) && is_smc && (smc_pages.empty() || smc_pages.back() != page)) {
            smc_pages.push_back(page);
        }
        return true;
    });
}

bool CodeCache::invalidateBlock(BlockMetadata* block) {
    const u64 code = (u64)getBlockCode(block);
    if (block->has_loop_heads) {
        Recompiler::patchLoopHeads(block, code);
    }
    return Recompiler::patchBlockEntry(code);
}

u64 CodeCache::getGuestRip(BlockMetadata* block, u64 host_pc, u32* index) {
    u64 host_address = (u64)getBlockCode(block);
    u64 rip = block->guest_address.rip();
    for (u32 i = 0; i < block->count; i++) {
        const u64 size = block->translation_sizes[i].riscv_instructions_size;
        if (host_pc >= host_address && host_pc < host_address + size) {
            if (index) {
                *index = i;
            }
            return rip;
        }
        host_address += size;
        rip += block->translation_sizes[i].x86_instruction_size;
    }
    return 0;
}

void CodeCache::lockBeforeFork() {
    links_lock.lock_before_fork();
    page_map_lock.lock_before_fork();
    slots_lock.lock_exclusive_before_fork();
    host_pc_lock.lock_before_fork();
}

void CodeCache::unlockAfterFork() {
    host_pc_lock.unlock_after_fork();
    slots_lock.unlock_exclusive_after_fork();
    page_map_lock.unlock_after_fork();
    links_lock.unlock_after_fork();
}

CodeCache* CodeCacheManager::createPrivate() {
    return new PrivateCodeCache();
}
