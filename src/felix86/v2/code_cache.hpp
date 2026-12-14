#pragma once

#include <map>
#include <unordered_map>
#include <vector>
#include "felix86/common/process_lock.hpp"
#include "felix86/common/tagged_address.hpp"
#include "felix86/common/types.hpp"

#define FELIX86_HINT_NOT_MAPPED 0x4e
#define FELIX86_HINT_NOT_READ 0x15
#define FELIX86_HINT_NOT_EXEC 0xec
#define FELIX86_ERESTARTNOINTR 513

constexpr static u64 block_code_alignment = 4;

struct TranslationSize {
    u16 x86_instruction_size : 4;
    u16 riscv_instructions_size : 12;
};
static_assert(sizeof(TranslationSize) == sizeof(u16));

struct LinkSite {
    u32 offset;
    bool return_hint;
    TaggedAddress target;
};

struct PublishInfo {
    void* riscv_code;
    u64 size;
    u64 guest_rip;
    const TranslationSize* translation_sizes;
    u64 translation_count;
    const u16* dirty_upper_gprs;
    bool mode32;
    bool self_validating;
    bool has_loop_heads;
};

using InterruptibleSyscallFunc = u64 (*)(u64* effective_deferred_signals, u64 nr, u64 arg1, u64 arg2, u64 arg3, u64 arg4, u64 arg5, u64 arg6);

struct ThreadState;
struct felix86_frame;

enum class PendingLinkFlags : u64 {
    HasReturnHint = 0x8000'0000'0000'0000,
};

enum class InvalidationKind {
    Reset,
    Modify,
    NoExec,
};

// This metadata is part of the code cache. This way once a segment is cleared, the block metadata associated with
// the blocks in that segment go with it. The block slots live in the heap and point to this. When an invalidated block
// is reached, invalidateAt makes the pointer in its slot null.
struct BlockMetadata {
    u32 offset;              // offset into the code cache
    u32 count : 24;          // instruction count
    u32 self_validating : 1; // whether it's a sv block
    u32 has_dirty_upper : 1;
    u32 has_loop_heads : 1;
    u32 unused : 5;
    TaggedAddress guest_address;
    // This gives us a count of x86 instructions per block, the size of each instruction
    // and the size of the risc-v instructions used to translate it
    TranslationSize translation_sizes[/* count sized */];

    const u16* dirtyUpperGprs() const {
        return has_dirty_upper ? (const u16*)(translation_sizes + count) : nullptr;
    }

    u64 firstPage() const {
        return guest_address.rip() & ~0xFFFull;
    }

    u64 guestEnd() const {
        u64 end = guest_address.rip();
        for (u32 i = 0; i < count; i++) {
            end += translation_sizes[i].x86_instruction_size;
        }
        return end;
    }

    u64 lastPage() const {
        return (guestEnd() - 1) & ~0xFFFull;
    }

    static u64 recordSize(const PublishInfo& info) {
        return sizeof(BlockMetadata) + info.translation_count * sizeof(TranslationSize) +
               (info.dirty_upper_gprs ? info.translation_count * sizeof(u16) : 0);
    }
};
static_assert(sizeof(BlockMetadata) == sizeof(u64) * 2);

struct BlockSlot {
    BlockMetadata* get() const {
        return __atomic_load_n(&metadata, __ATOMIC_ACQUIRE);
    }

    void set(BlockMetadata* block) {
        __atomic_store_n(&metadata, block, __ATOMIC_RELEASE);
    }

    bool clearIf(BlockMetadata* expected) {
        return __atomic_compare_exchange_n(&metadata, &expected, nullptr, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    }

private:
    BlockMetadata* metadata{};
};
static_assert(sizeof(BlockSlot) == sizeof(BlockMetadata*));

struct CodeCachePointers {
    u64 not_mapped{};
    u64 not_read{};
    u64 not_exec{};
    InterruptibleSyscallFunc interruptible_syscall{};
    u64 interruptible_syscall_ecall{};
    u64 interruptible_syscall_eintr{};
    void (*enter_dispatcher)(ThreadState*){};
    void (*exit_dispatcher)(felix86_frame*){};
    u64 compile_next{};
    u64 compile_next_32{};
    u64 compile_next_skip_address_cache{};
    u64 restore_state{};
};

struct CodeCache {
    virtual ~CodeCache();
    CodeCache(const CodeCache&) = delete;
    CodeCache& operator=(const CodeCache&) = delete;

    static constexpr u64 thunk_area_size = 4096;

    const CodeCachePointers& getPointers() const {
        return pointers;
    }

    CodeCachePointers& getPointers() {
        return pointers;
    }

    u8* getThunkArea() const {
        return thunk_area;
    }

    u8* getBlockArea() const {
        return block_area;
    }

    u64 getBlockAreaSize() const {
        return block_area_size;
    }

    virtual bool isInUsedArea(u64 pc) const = 0;

    virtual bool usesQSBR() const = 0;

    bool isInThunkArea(u64 pc) const {
        return pc >= (u64)getThunkArea() && pc < (u64)getThunkArea() + thunk_area_size;
    }

    u8* getBlockCode(const BlockMetadata* metadata) const {
        return mapping_start + metadata->offset;
    }

    BlockSlot& getSlot(TaggedAddress address) {
        if (!lock_slots) {
            return block_slots[address];
        }
        auto guard = slots_lock.lock();
        return block_slots[address];
    }

    BlockMetadata* getPublishedBlock(TaggedAddress address) {
        return getSlot(address).get();
    }

    bool blockExists(TaggedAddress address) {
        return getPublishedBlock(address) != nullptr;
    }

    void addBlockToPages(BlockMetadata* block);

    void removeBlockFromPages(BlockMetadata* block);

    void setPublishedBlock(TaggedAddress address, BlockMetadata* block);

    void addHostPcLookup(u64 last_host_byte, BlockMetadata* block) {
        auto guard = host_pc_lock.lock();
        host_pc_map[last_host_byte] = block;
    }

    BlockMetadata* getBlockByHostPc(u64 host_pc);

    u64 getGuestRip(BlockMetadata* block, u64 host_pc, u32* index = nullptr);

    void addPendingLink(TaggedAddress address, u64 link) {
        pending_links[address].push_back(link);
    }

    std::vector<u64> takePendingLinks(TaggedAddress address) {
        auto it = pending_links.find(address);
        if (it == pending_links.end()) {
            return {};
        }
        std::vector<u64> links = std::move(it->second);
        pending_links.erase(it);
        return links;
    }

    template <typename ShouldErase>
    int eraseBlocksInRange(u64 start, u64 end, ShouldErase&& should_erase) {
        auto guard = page_map_lock.lock();
        auto lower = page_map.lower_bound(start);
        auto upper = page_map.upper_bound(end - 1);

        int blocks = 0;
        std::vector<BlockMetadata*> blocks_outside_range;
        for (auto it = lower; it != upper; it++) {
            const u64 page = it->first;
            blocks += std::erase_if(it->second, [&](BlockMetadata* block) {
                if (!should_erase(block, page)) {
                    return false;
                }
                // If the block spans more pages than the invalidated range, we need to
                // erase it from those pages as well
                if (block->firstPage() < start || block->lastPage() > end - 1) {
                    blocks_outside_range.push_back(block);
                }
                return true;
            });
        }
        for (BlockMetadata* block : blocks_outside_range) {
            removeBlockFromPagesLocked(block);
        }
        return blocks;
    }

    int invalidateRange(u64 start, u64 end, InvalidationKind kind, std::vector<u64>& smc_pages);

    bool invalidateBlock(BlockMetadata* block);

    virtual BlockMetadata* copyBlock(const PublishInfo& info) = 0;

    virtual void clear() = 0;

    [[nodiscard]] SemaphoreGuard lockLinks() {
        return links_lock.lock();
    }

    virtual u64 codeGeneration(u64 pc) const = 0;

    static bool isRetiring(u64 generation) {
        return generation & 1;
    }

    bool isCodeRuined(u64 pc, u64 old_generation) const {
        return isRetiring(old_generation) || codeGeneration(pc) != old_generation;
    }

    virtual void flushCode(u64 start, u64 end) const = 0;

    void lockBeforeFork();

    void unlockAfterFork();

protected:
    CodeCache() = default;

    void reserve(u64 total_size, u64 initial_size);

    void setAreas(u8* thunk_area, u8* block_area, u64 block_area_size);

    BlockMetadata* writeBlock(u8* code, u64 code_size, u8* record, const PublishInfo& info);

    void removeBlockFromPagesLocked(BlockMetadata* block);

    u8* mapping_start{};
    void* reservation_base{};
    u64 reservation_size{};
    u8* thunk_area{};
    u8* block_area{};
    u64 block_area_size{};
    CodeCachePointers pointers{};

    bool lock_slots = false;
    Semaphore slots_lock;
    std::unordered_map<TaggedAddress, BlockSlot> block_slots{};

    // Pointers to blocks to be linked. The top 7 bits are used to denote various flags
    // related to the block as a bitset.
    std::unordered_map<TaggedAddress, std::vector<u64>> pending_links{};

    Semaphore page_map_lock;
    std::map<u64, std::vector<BlockMetadata*>> page_map{};

    Semaphore links_lock;

    // For fast host pc -> block metadata lookup (binary search vs looking up one by one)
    // on signal handlers
    Semaphore host_pc_lock;
    std::map<u64, BlockMetadata*> host_pc_map{};
};

struct CodeCacheManager {
    static CodeCache* createPrivate();
};
