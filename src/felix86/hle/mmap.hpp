#pragma once

#include <array>
#include <atomic>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>
#include <sys/types.h>
#include "felix86/common/freelist.hpp"
#include "felix86/common/process_lock.hpp"
#include "felix86/common/types.hpp"
#include "felix86/common/utility.hpp"

struct GuestRegion {
    /// Inclusive end address.
    u64 start;
    /// Non inclusive end address.
    u64 end;
    /// Protection levels of the mapped region.
    int prot;
    /// The device containing the file.
    dev_t dev;
    /// The associated inode. This is an incrementing value in case of anonmyous mapping.
    ino_t ino;
    /// Offset into the associated file.
    u64 offset;
    /// The id if shmat was used for the guest region.
    // If the region is not allocated by shmat, this is -1.
    int shmid;
    /// If the allocated region is shared memory.
    bool shmem;
    /// Determines if the mapping is anonymous.
    bool anonymous;
};

// TODO: add verifications using /proc/self/maps and optional debugging mode that always verifies
struct Mapper {
    [[nodiscard]] void* map(bool mode32, void* addr, u64 size, int prot, int flags, int fd, u64 offset);
    int unmap(bool mode32, void* addr, u64 size);
    [[nodiscard]] void* remap(bool mode32, void* old_address, u64 old_size, u64 new_size, int flags, void* new_address);
    int protect(void* addr, u64 size, int prot);

    [[nodiscard]] void* map32(void* addr, u64 size, int prot, int flags, int fd, u64 offset);
    int unmap32(void* addr, u64 size);
    [[nodiscard]] void* remap32(void* old_address, u64 old_size, u64 new_size, int flags, void* new_address);

    int shmat(bool mode32, int shmid, void* address, int flags, u64* result_address);
    int shmdt(bool mode32, void* address);

    // Directly allocate in the freelist
    void* allocate(u64 addr, u64 size) {
        return freelist.allocate(addr, size);
    }

    /// Return the total amount of bytes allocated by the guest.
    uint64_t total_mapped_memory();

    /// Is the provided address mapped by the guest.
    bool is_guest_address(void* address);

    /// Return the tracked allocated regions.
    std::vector<GuestRegion> get_guest_regions();

    std::optional<int> get_region_protections(void* address);

    void before_fork() {
        rwlock.before_fork();
        ro_host_pages_rwlock.before_fork();
    }

    void after_fork_parent() {
        ro_host_pages_rwlock.after_fork_parent();
        rwlock.after_fork_parent();
    }

    void after_fork_child() {
        ro_host_pages_rwlock.after_fork_child();
        rwlock.after_fork_child();
    }

    void bump_smc(u64 start, u64 end);

    std::vector<u32> get_smc_trackers(u64 address, u64 size);

    // Returns whether any pages have been modified since last check
    bool check_smc_trackers(u64 address, u64 size, const std::vector<u32>& old);

    void add_smc_hits(const std::vector<u64>& pages, u32 now_ms);

    void add_smc_hit(u64 page, u32 now_ms);

    bool is_smc_hot(u64 page, u32 now_ms);

    void reset_smc_hits(u64 start, u64 end);

    void mark_ro(u64 address, u64 size);

    void mark_rw(u64 address, u64 size);

    [[nodiscard]] SemaphoreGuard lock_smc() {
        return smc_lock.lock();
    }

    void lock_before_fork();

    void unlock_after_fork();

private:
    // We don't lock the entire compile section, we use smc_counters to check if protections have changed
    // This short lived lock ensures the block invalidation to the smc_counters bump doesn't race
    Semaphore smc_lock;

    union PageSmcInfo {
        struct {
            // How many times this block was recompiled. After smc_threshold it will no longer protect the page
            // and instead emit a self-validating block
            u64 smc_hits : 8;
            u64 last_smc_ms : 32;
            u64 unused : 24;
        };
        u64 raw{};
    };

    void lock_smc_pages() {
        while (smc_pages_locked.exchange(true, std::memory_order_acquire)) {
            while (smc_pages_locked.load(std::memory_order_relaxed)) {
            }
        }
    }

    void unlock_smc_pages() {
        smc_pages_locked.store(false, std::memory_order_release);
    }

    void count_smc_hit(PageSmcInfo& info, u32 now_ms);

    std::atomic<bool> smc_pages_locked{};
    std::atomic<u64> smc_pages_count{};
    std::unordered_map<u64, PageSmcInfo> smc_pages{};

    Freelist freelist;
    std::unordered_map<u64, int> page_to_shmid{};
    /// Tracks the amount of currently mapped regions in memory.
    /// This will merge multiple mappings together.
    std::map<u64, GuestRegion> allocated_regions;
    std::set<u64> ro_host_pages;
    ino_t ino_anon_ctr{0};
    RWLock rwlock{};
    RWLock ro_host_pages_rwlock{};

    std::array<std::atomic<u32>, 4096> smc_counters{};

    std::vector<std::pair<u32, u32>> getRegions();

    friend void verifyRegions(Mapper& mapper, const std::vector<std::pair<u32, u32>>& regions);

    void add_tracked_region(u64 address, u64 len, int prot, dev_t dev, ino_t ino, u64 offset, bool shmem, int shmid, bool anon);
    void move_tracked_region(u64 old_address, u64 old_len, u64 new_address, u64 new_len, bool remove_source, int new_prot = -1, bool can_grow = true);
    void remove_tracked_region(u64 address, u64 len, bool only_shmat);
    std::map<u64, GuestRegion>::iterator first_region_ending_after(u64 address);
    std::optional<int> get_region_protections_impl(void* address);
};
