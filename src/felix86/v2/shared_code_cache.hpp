#pragma once

#include <atomic>
#include <memory>
#include <unordered_set>
#include <vector>
#include "felix86/v2/code_cache.hpp"

struct SharedCodeCache final : CodeCache {
    static constexpr u64 segment_size = MB;
    static constexpr u64 trampoline_area_size = segment_size / 16;
    static constexpr u64 segment_code_size = segment_size - trampoline_area_size;
    static constexpr u64 trampoline_size = 2 * sizeof(u32);
    static_assert(segment_size <= MB);

    explicit SharedCodeCache(u64 segment_count = 256 * MB / segment_size);

    BlockMetadata* copyBlock(const PublishInfo& info) override;
    void clear() override;
    void linkSites(u8* code, u64 size, const std::vector<LinkSite>& sites);
    void linkPendingSites(TaggedAddress address, const BlockMetadata* block);
    void relinkInvalidatedSite(u8* caller, u8* invalid_code);
    u64 codeGeneration(u64 pc) const override;

    bool isInUsedArea(u64 pc) const override {
        return pc >= (u64)getBlockArea() && pc < (u64)getBlockArea() + getBlockAreaSize();
    }

    bool usesQSBR() const override {
        return true;
    }

    void flushCode(u64 start, u64 end) const override;

    void lockSegmentsBeforeFork() {
        segment_lock.lock_before_fork();
    }

    void unlockSegmentsAfterFork() {
        segment_lock.unlock_after_fork();
    }

private:
    struct LinkRecord {
        u8* site;
        u8* linked_target;
        TaggedAddress target;
        u32 unlink_instruction;
        u32 pending_index{};
    };

    static_assert(sizeof(LinkRecord) == 32);

    struct Segment {
        std::pair<u8*, u8*> allocate(u32 code_size, u32 metadata_size);

        u8* base{};
        alignas(64) std::atomic<u64> offsets{};
        std::atomic<u64> generation{};
        u64 retire_epoch{};
        bool full{};
        std::unordered_map<u8*, LinkRecord> outgoing;
        std::unordered_set<LinkRecord*> incoming;
        std::unordered_map<u8*, u8*> trampolines;
    };

    Segment& segmentOf(const void* pointer) const {
        return segments[((u64)pointer - (u64)getBlockArea()) / segment_size];
    }

    void setLinkLocked(LinkRecord& record, bool defer_flush = false);
    u8* linkDestination(u8* site, u8* code);
    void unlinkIncoming(Segment& segment);
    void dropOutgoing(Segment& segment);
    void advanceSegment(Segment* full, u64 generation);
    void retireSegment(Segment& segment);
    void forgetSegmentCode(Segment& segment);

    const u64 segment_count;
    std::unique_ptr<Segment[]> segments;
    std::atomic<Segment*> active{};
    Semaphore segment_lock;
    std::unordered_map<TaggedAddress, std::vector<LinkRecord*>> pending_sites;
};
