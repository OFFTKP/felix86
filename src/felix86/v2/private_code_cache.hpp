#pragma once

#include "felix86/v2/code_cache.hpp"

struct PrivateCodeCache final : CodeCache {
    PrivateCodeCache();

    BlockMetadata* copyBlock(const PublishInfo& info) override;

    void clear() override;

    u64 codeGeneration(u64) const override {
        return __atomic_load_n(&generation, __ATOMIC_ACQUIRE);
    }

    void flushCode(u64 start, u64 end) const override;

    bool isInUsedArea(u64 pc) const override {
        return pc >= (u64)getBlockArea() && pc < (u64)cursor;
    }

    bool usesQSBR() const override {
        return false;
    }

private:
    u8* getMappedEnd() const;

    bool grow();

    u64 size_index = 0;
    u8* cursor{};
    u8* record_cursor{};
    u64 generation = 0;
};
