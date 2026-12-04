#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iterator>
#include <sys/mman.h>
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/perf.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/v2/code_cache.hpp"
#include "felix86/v2/recompiler.hpp"

constexpr static u64 code_cache_sizes[] = {
    4 * MB,
    8 * MB,
    16 * MB,
    32 * MB,
};

constexpr static u64 code_cache_sizes_count = std::size(code_cache_sizes);
constexpr static u64 max_code_cache_size = code_cache_sizes[code_cache_sizes_count - 1];

CodeCache::CodeCache() {
    constexpr size_t total_size = max_code_cache_size;
    // Try allocating code cache near program so that rip-relative immediates can be made in fewer instructions
    u64 min = std::min(g_executable_start, g_interpreter_start);
    void* address = MAP_FAILED;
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
    u8* first_chunk =
        (u8*)::mmap((u8*)address, code_cache_sizes[0], PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    ASSERT(first_chunk == (u8*)address);
    mapping_start = first_chunk;
    pointers.start_of_code_cache = (u64)getBlockArea();
    cursor = getBlockArea();
    record_cursor = getMappedEnd();

    int result = madvise(address, total_size, MADV_HUGEPAGE);
    if (result != 0) {
        WARN("Failed to set MADV_HUGEPAGE for code cache");
    }

    if (g_config.perf_global) {
        std::string name = "felix86 code cache " + std::to_string(gettid());
        u64 end_of_reservation = (u64)getBlockArea() + getBlockAreaSize();
        g_process_globals.perf->addToFile(pointers.start_of_code_cache, end_of_reservation - pointers.start_of_code_cache, name);
    }
}

CodeCache::~CodeCache() {
    munmap(reservation_base, reservation_size);
}

u64 CodeCache::getBlockAreaSize() const {
    return (u64)mapping_start + max_code_cache_size - (u64)getBlockArea();
}

u8* CodeCache::getMappedEnd() const {
    return mapping_start + code_cache_sizes[size_index];
}

bool CodeCache::grow() {
    if (size_index == code_cache_sizes_count - 1) {
        return false;
    }

    // Allocate more of our reserved buffer
    u64 old_size = code_cache_sizes[size_index];
    u8* past_end = mapping_start + old_size;
    ASSERT(!((u64)past_end & 0xFFF));
    size_index++;
    u64 new_size = code_cache_sizes[size_index];
    u64 size_difference = new_size - old_size;

    void* address = ::mmap(past_end, size_difference, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (address != past_end) {
        // TODO: investigate
        // Unsure what causes this to happen, but it does. In that case, clear code cache and carry on
        // Perhaps PR_MDWE_REFUSE_EXEC_GAIN
        WARN("Couldn't increment code cache because mmap returned %p (errno: %s), clearing code cache", address, strerror(errno));

        // Undo the size increment
        size_index--;
        return false;
    }

    madvise(address, size_difference, MADV_HUGEPAGE);
    cursor = past_end;
    record_cursor = getMappedEnd();
    return true;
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
    metadata->unused = 0;
    std::copy(info.translation_sizes, info.translation_sizes + info.translation_count, metadata->translation_sizes);
    if (info.dirty_upper_gprs) {
        std::copy(info.dirty_upper_gprs, info.dirty_upper_gprs + info.translation_count,
                  (u16*)(metadata->translation_sizes + info.translation_count));
    }
    ASSERT(metadata->guestEnd() > info.guest_rip);
    return metadata;
}

BlockMetadata* CodeCache::copyBlock(const PublishInfo& info) {
    u64 code_size = (info.size + block_code_alignment - 1) & ~(block_code_alignment - 1);
    u64 metadata_size = BlockMetadata::recordSize(info);
    metadata_size = (metadata_size + alignof(BlockMetadata) - 1) & ~(alignof(BlockMetadata) - 1);
    while (code_size + metadata_size > (u64)(record_cursor - cursor)) {
        if (!grow()) {
            return nullptr;
        }
    }

    u8* code = cursor;
    record_cursor -= metadata_size;
    BlockMetadata* metadata = writeBlock(code, code_size, record_cursor, info);
    cursor += code_size;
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
        }
    }
}

void CodeCache::setPublishedBlock(TaggedAddress address, BlockMetadata* block) {
    getSlot(address).set(block);
}

BlockMetadata* CodeCache::getBlockByHostPc(u64 host_pc) {
    auto it = host_pc_map.lower_bound(host_pc);
    if (it == host_pc_map.end()) {
        WARN("PC: %lx not inside any block?", host_pc);
        return nullptr;
    }
    BlockMetadata* block = it->second;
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
    return Recompiler::patchBlockEntry((u64)getBlockCode(block));
}

void CodeCache::clear() {
    {
        auto guard = page_map_lock.lock();
        page_map.clear();
    }

    block_slots.clear();

    pending_links.clear();

    host_pc_map.clear();
    cursor = getBlockArea();
    record_cursor = getMappedEnd();
}
