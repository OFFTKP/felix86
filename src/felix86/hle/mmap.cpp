#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "felix86/common/config.hpp"
#include "felix86/common/global.hpp"
#include "felix86/common/log.hpp"
#include "felix86/common/utility.hpp"
#include "felix86/hle/mmap.hpp"

static inline void mprotect_assert(void* address, u64 size, int prot) {
    ASSERT_MSG(::mprotect(address, size, prot) == 0, "mprotect failed on address %lx with size %lx and prot %d", (u64)address, size, prot);
}

static inline bool is_thunk_storage(u8* address) {
    u8* riscv_start = g_thunk_storage.getRiscvStorageStart();
    u8* riscv_end = g_thunk_storage.getRiscvStorageEnd();
    u8* x86_start = g_thunk_storage.getX86StorageStart();
    u8* x86_end = g_thunk_storage.getX86StorageEnd();
    return (address >= riscv_start && address < riscv_end) || (address >= x86_start && address < x86_end);
}

void* Mapper::map32(void* addr, u64 size, int prot, int flags, int fd, u64 offset) {
    size = (size + 0xFFFull) & ~0xFFFull;
    auto guard = rwlock.lock_write();

    struct stat64 stat{0};
    stat.st_ino = ino_anon_ctr++;
    if ((flags & MAP_ANONYMOUS) == 0) {
        fstat64(fd, &stat);
    }

    if ((flags & MAP_FIXED) || (flags & MAP_FIXED_NOREPLACE)) {
        // Fixed mapping, make sure it's inside 32-bit address space
        ASSERT_MSG((u64)addr <= UINT32_MAX, "felix86_mmap tried to FIXED allocate outside of 32-bit address space");

        // MAP_FIXED says allocate it at that address, and we don't care if it overlaps with other stuff
        // MAP_FIXED_NOREPLACE will fail if other stuff is at that address
        // If the mapping succeeds, we need to update our freelist accordingly
        void* result = mmap(addr, size, prot, flags, fd, offset);
        if (result == MAP_FAILED) {
            // For some reason the kernel rejected our mapping
            // Just return the result
            i64 error = -errno;
            if (!(flags & MAP_FIXED_NOREPLACE)) {
                WARN("MAP_FIXED 32-bit mapping rejected by kernel: %ld", error);
            } else {
                // Don't warn here, programs can use MAP_FIXED_NOREPLACE to probe memory regions
            }
            return (void*)error;
        }

        if (flags & MAP_FIXED) {
            // Since this mapping could be overwritting another existing mapping, let's do the quick
            // and dirty solution of unallocating it in freelist so we can reallocate it
            ASSERT((u64)result < UINT32_MAX);
            freelist.deallocate((u64)result, size);
            remove_tracked_region((u64)result, size, false);
        }

        void* mapping = freelist.allocate((u64)result, size);
        ASSERT_MSG(mapping == result, "Failed with mmap(%p, %lx, %x, %x, %d, %lx)", addr, size, prot, flags, fd, offset);
        add_tracked_region((u64)result, size, prot, stat.st_dev, stat.st_ino, offset, (flags & MAP_SHARED) != 0, -1, (flags & MAP_ANONYMOUS) != 0);
        return result;
    } else {
        void* address = freelist.allocate(0, size);
        if ((i64)address < 0) {
            WARN("freelistAllocate failed for map32: %ld", (i64)address);
            return address;
        }

        void* result = mmap(address, size, prot, flags | MAP_FIXED_NOREPLACE, fd, offset);
        i64 error = -errno;
        if (result == MAP_FAILED) {
            freelist.deallocate((u64)address, size);
            WARN("Even though our freelist says we have memory at %lx-%lx, mmap failed with: %ld", (u64)address, (u64)address + size, error);
            return (void*)error;
        }

        add_tracked_region((u64)result, size, prot, stat.st_dev, stat.st_ino, offset, (flags & MAP_SHARED) != 0, -1, (flags & MAP_ANONYMOUS) != 0);
        ASSERT(result == address);
        return address;
    }
}

int Mapper::unmap32(void* addr, u64 size) {
    auto guard = rwlock.lock_write();
    size = (size + 0xFFFull) & ~0xFFFull;
    ASSERT((u64)addr <= UINT32_MAX);
    int result = munmap(addr, size);
    if (result != -1) {
        // unmap it from our freelist as well
        freelist.deallocate((u64)addr, size);
        // also unmap it from the allocation tracker.
        remove_tracked_region((u64)addr, size, false);

        return result;
    } else {
        return -errno;
    }
}

void* Mapper::remap32(void* old_address, u64 old_size, u64 new_size, int flags, void* new_address) {
    ASSERT(old_address);
    ASSERT(old_size);
    ASSERT(new_size);

    old_size = (old_size + 0xFFFull) & ~0xFFFull;
    new_size = (new_size + 0xFFFull) & ~0xFFFull;

    auto guard = rwlock.lock_write();

    if ((flags & MREMAP_FIXED) || !(flags & MREMAP_MAYMOVE)) {

        // Give it to the kernel first
        ASSERT((u64)new_address <= UINT32_MAX);
        void* result = ::mremap(old_address, old_size, new_size, flags, new_address);
        if (result == MAP_FAILED) {
            return MAP_FAILED;
        }

        // Since the mapping succeeded we also need to update our freelist allocator
        if (!(flags & MREMAP_DONTUNMAP)) {
            freelist.deallocate((u64)old_address, old_size);
        }

        freelist.deallocate((u64)result, new_size);
        void* mapping = freelist.allocate((u64)result, new_size);
        move_tracked_region((u64)old_address, old_size, (u64)result, new_size, !(flags & MREMAP_DONTUNMAP));
        ASSERT(!(flags & MREMAP_FIXED) || result == new_address);
        ASSERT(mapping == result);

        return result;
    } else {
        // If we are here it means there's MREMAP_MAYMOVE and not MREMAP_FIXED
        // So we need to find an adequate mapping, pass that to host mremap with MREMAP_FIXED and unmap from freelist
        // Host mremap should not fail if everything is ok
        // Find an adequate mapping in our freelist first
        void* new_address = freelist.allocate(0, new_size);
        if ((i64)new_address <= 0) {
            WARN("freelistAllocate failed with %ld", (i64)new_address);
            return new_address;
        }

        // Actually perform the remap now, but make it fixed
        void* result = ::mremap(old_address, old_size, new_size, flags | MREMAP_MAYMOVE | MREMAP_FIXED, new_address);
        if (result == MAP_FAILED) {
            freelist.deallocate((u64)new_address, new_size);
            return MAP_FAILED;
        }

        // After everything goes ok we can unmap the old region
        if (!(flags & MREMAP_DONTUNMAP)) {
            freelist.deallocate((u64)old_address, old_size);
        }

        move_tracked_region((u64)old_address, old_size, (u64)result, new_size, !(flags & MREMAP_DONTUNMAP));

        ASSERT(result == new_address);
        return result;
    }
}

void* Mapper::map(bool mode32, void* addr, u64 size, int prot, int flags, int fd, u64 offset) {
    if (mode32) {
        return map32(addr, size, prot, flags, fd, offset);
    } else {
        auto guard = rwlock.lock_write();

        size = (size + 0xFFFull) & ~0xFFFull;
        void* result = mmap(addr, size, prot, flags, fd, offset);

        // On success, add tracked allocation.
        if (result != (void*)-1) {
            if ((u64)result <= (u64)UINT32_MAX) {
                u64 to_alloc_s = (u64)result;
                u64 to_alloc_e = std::min(to_alloc_s + size, (u64)UINT32_MAX + 1);
                freelist.allocate(to_alloc_s, to_alloc_e - to_alloc_s);
            }

            struct stat64 stat{0};
            stat.st_ino = ino_anon_ctr++;
            if ((flags & MAP_ANONYMOUS) == 0) {
                fstat64(fd, &stat);
            }

            add_tracked_region((u64)result, size, prot, stat.st_dev, stat.st_ino, offset, (flags & MAP_SHARED) != 0, -1,
                               (flags & MAP_ANONYMOUS) != 0);
        }

        return result;
    }
}

int Mapper::unmap(bool mode32, void* addr, u64 size) {
    if (mode32) {
        return unmap32(addr, size);
    } else {
        auto guard = rwlock.lock_write();

        size = (size + 0xFFFull) & ~0xFFFull;
        int result = munmap(addr, size);

        // On success, remove tracked allocation.
        if (result != -1) {
            remove_tracked_region((u64)addr, size, false);
            if ((u64)addr <= (u64)UINT32_MAX) {
                u64 to_free_s = std::max((u64)addr, mmap_min_addr());
                u64 to_free_e = std::min((u64)addr + size, (u64)UINT32_MAX + 1);
                if (to_free_e > to_free_s)
                    freelist.deallocate(to_free_s, to_free_e - to_free_s);
            }
        }

        return result;
    }
}

void* Mapper::remap(bool mode32, void* old_address, u64 old_size, u64 new_size, int flags, void* new_address) {
    if (mode32) {
        return remap32(old_address, old_size, new_size, flags, new_address);
    } else {
        // Lock access to 'allocated_regions'.
        auto guard = rwlock.lock_write();

        old_size = (old_size + 0xFFFull) & ~0xFFFull;
        new_size = (new_size + 0xFFFull) & ~0xFFFull;

        void* result = ::mremap(old_address, old_size, new_size, flags, new_address);

        // On success, remap the tracked allocation
        if (result != (void*)-1) {
            if ((u64)old_address <= (u64)UINT32_MAX && !(flags & MREMAP_DONTUNMAP)) {
                u64 to_free_s = std::max((u64)old_address, mmap_min_addr());
                u64 to_free_e = std::min((u64)old_address + old_size, (u64)UINT32_MAX + 1);
                if (to_free_e > to_free_s)
                    freelist.deallocate(to_free_s, to_free_e - to_free_s);
            }
            if ((u64)result <= (u64)UINT32_MAX) {
                u64 to_alloc_s = (u64)result;
                u64 to_alloc_e = std::min(to_alloc_s + new_size, (u64)UINT32_MAX + 1);
                freelist.deallocate(to_alloc_s, to_alloc_e - to_alloc_s);
                freelist.allocate(to_alloc_s, to_alloc_e - to_alloc_s);
            }
            move_tracked_region((u64)old_address, old_size, (u64)result, new_size, !(flags & MREMAP_DONTUNMAP));
        }

        return result;
    }
}

int Mapper::protect(void* addr, u64 size, int prot) {
    auto guard = rwlock.lock_write();
    int res = ::mprotect(addr, size, prot);
    if (res != -1) {
        u64 start = (u64)addr;
        if (prot & PROT_GROWSDOWN) {
            auto it = first_region_ending_after(start);
            if (it != allocated_regions.end() && it->second.start <= start) {
                size += start - it->second.start;
                start = it->second.start;
            }
        }
        move_tracked_region((u64)start, size, (u64)start, size, true, prot & (PROT_READ | PROT_WRITE | PROT_EXEC), false);
    }

    return res;
}

std::vector<std::pair<u32, u32>> Mapper::getRegions() {
    auto guard = rwlock.lock_read();
    return freelist.getRegions();
}

int Mapper::shmat(bool mode32, int shmid, void* address, int flags, u64* result_address) {
    auto guard = rwlock.lock_write();

    struct shmid_ds ds;
    int result = shmctl(shmid, IPC_STAT, &ds);
    if (result != 0) {
        WARN("Invalid shmid %d? Could not determine size", shmid);
        return -EINVAL;
    }

    size_t size = ds.shm_segsz;

    if (size & 0xFFF) {
        size_t new_size = (size + 0xFFFull) & ~0xFFFull;
        WARN("shmctl returned size not aligned to a page: %lx, setting to new size: %lx", size, new_size);
        size = new_size;
    }

    int error = 0;
    void *our_mem, *shm_mem;
    if (mode32 && address == nullptr) {
        // Use our freelist allocator to find a region in memory, but don't mmap it
        our_mem = freelist.allocate(0, size);
        if ((i64)our_mem < 0) {
            WARN("freelistAllocate failed for shmat: %ld", (i64)our_mem);
            return (i64)our_mem;
        }

        // Now we need to place the shmat exactly at that address. If that fails then we return an error
        // We can't let the shmat decide for itself what address it wants to go in, because it will
        // almost always choose a 64-bit address which can't be used in 32-bit mode
        shm_mem = ::shmat(shmid, our_mem, flags);
        error = errno;
    } else {
        if (mode32 && (u64)address + size > (u64)UINT32_MAX + 1) {
            return -EINVAL;
        }

        // Since an address is provided by the application, we are going to assume it's
        // inside 32-bit address space and just check after the shmat
        shm_mem = ::shmat(shmid, address, flags);
        error = errno;
        if ((i64)shm_mem != -1) {
            u64 top_bits = (u64)shm_mem >> 32;
            ASSERT_MSG(!mode32 || top_bits == 0 || top_bits == 0xFFFF'FFFF, "shmat returned address in 64-bit address space?");

            // Now remove it from the freelist to avoid overlaps
            if (mode32) {
                our_mem = freelist.allocate((u64)shm_mem, size);
                if ((i64)our_mem < 0) {
                    ERROR("shmat succeeded, but freelistAllocate failed for address: %p", address);
                    return (i64)our_mem;
                }
            }
        } else {
            return (i64)-error;
        }
    }

    if (mode32 && shm_mem != our_mem) {
        if ((u64)our_mem > 0) {
            freelist.deallocate((u64)our_mem, size);
        }
        return (i64)-error;
    }

    u64 top_bits = (u64)shm_mem >> 32;
    ASSERT_MSG(!mode32 || top_bits == 0 || top_bits == 0xFFFF'FFFF, "shmat returned address in 64-bit address space?");
    *result_address = (u64)shm_mem;
    page_to_shmid[(u64)shm_mem & ~0xFFFull] = shmid;
    int prot = PROT_READ | PROT_WRITE;
    if ((flags & SHM_EXEC) != 0)
        prot |= PROT_EXEC;
    if ((flags & SHM_RDONLY) != 0)
        prot &= ~PROT_WRITE;
    add_tracked_region((u64)shm_mem, size, prot, 0, 0, 0, true, shmid, false);

    return 0;
}

int Mapper::shmdt(bool mode32, void* address) {
    auto guard = rwlock.lock_write();

    auto it = page_to_shmid.find((u64)address & ~0xFFFull);
    if (it == page_to_shmid.end()) {
        IMPORTANT("Could not find page during shmdt: %lx", (u64)address & ~0xFFFul);
        return ::shmdt(address);
    }

    int shmid = it->second;
    size_t size = 0;
    bool size_known = false;
    struct shmid_ds ds;
    if (shmctl(shmid, IPC_STAT, &ds) == 0) {
        size = ds.shm_segsz;
        if (size & 0xFFF) {
            size_t new_size = (size + 0xFFFull) & ~0xFFFull;
            WARN("shmctl returned size not aligned to a page: %lx, setting to new size: %lx", size, new_size);
            size = new_size;
        }
        size_known = true;
    } else {
        WARN("shmctl returned error %d", -errno);
    }

    int result = ::shmdt(address);

    if (result == 0) {
        if (size_known) {
            if ((u64)address <= UINT32_MAX) {
                if (g_config.guest_memory_tracking_enabled) {
                    // We need to check what guest regions are actually allocated by shmat
                    // and add those regions to the freelist explicitly.
                    for (auto& [_, region] : allocated_regions) {
                        // Region is not allocated by shmat.
                        if (region.shmid == -1) {
                            continue;
                        }

                        u64 start = (u64)address;
                        u64 end = start + size;

                        if (region.start >= end) {
                            break;
                        }

                        if (region.end < start) {
                            continue;
                        }

                        if (region.start >= start) {
                            u64 size = end - region.start;
                            freelist.deallocate((u64)region.start, size);
                        }
                    }
                } else {
                    // In case guest memory trackiong is disabled, then use an incorrect
                    // but unlikely to cause bug solution of just assuming the entire
                    // region may be deallocated by shmdt. This could cause a bug where memory
                    // which is not freed is marked freed in the freelist, but solving this
                    // without guest memory tracking is an issue in of itself.
                    freelist.deallocate((u64)address, size);
                }
            }
            remove_tracked_region((u64)address, size, true);
        }
        page_to_shmid.erase(it);
    }

    return result;
}

std::map<u64, GuestRegion>::iterator Mapper::first_region_ending_after(u64 address) {
    auto it = allocated_regions.upper_bound(address);
    if (it != allocated_regions.begin()) {
        auto prev = std::prev(it);
        if (prev->second.end > address) {
            return prev;
        }
    }
    return it;
}

static bool can_guest_regions_merge(GuestRegion& l, GuestRegion& h) {
    return
        // Mappings must share protection.
        l.prot == h.prot
        // Mappings must share device id.
        && l.dev == h.dev
        // If both mappings are not anonymous, do they share the same backing file? If both are anonymous, it is irrelevant.
        && ((l.anonymous && h.anonymous) || ((l.offset + (l.end - l.start) == h.offset) && (l.ino == h.ino)))
        // If both mappings are shared memory, do they refer to the same underlying file/anonymous memory?
        && ((!l.shmem && !h.shmem) || (l.ino == h.ino));
}

void Mapper::add_tracked_region(u64 address, u64 len, int prot, dev_t dev, ino_t ino, u64 offset, bool shmem, int shmid, bool anon) {
    if (!g_config.guest_memory_tracking_enabled) {
        return;
    }

    if (len == 0)
        return;

    // Assume 4KiB alignment.
    address = address & ~0xfff;
    u64 end = address + len;
    end = (end + 0xfff) & ~0xfff;

    GuestRegion v = GuestRegion{address, end, prot, dev, ino, offset, shmid, shmem, anon};

    remove_tracked_region(address, len, false);
    auto it = allocated_regions.lower_bound(address);
    if (it != allocated_regions.begin()) {
        GuestRegion& r = std::prev(it)->second;
        if (r.end == address && can_guest_regions_merge(r, v)) {
            r.end = std::max(r.end, end);
            while (it != allocated_regions.end() && it->second.start <= r.end && can_guest_regions_merge(r, it->second)) {
                r.end = std::max(r.end, it->second.end);
                it = allocated_regions.erase(it);
            }
            return;
        }
    }

    if (it != allocated_regions.end() && it->second.start == end && can_guest_regions_merge(v, it->second)) {
        GuestRegion merged = it->second;
        merged.start = address;
        merged.offset = offset;
        allocated_regions.erase(it);
        allocated_regions.emplace(address, merged);
        return;
    }

    allocated_regions.emplace(address, v);
}

void Mapper::move_tracked_region(u64 old_address, u64 old_len, u64 new_address, u64 new_len, bool remove_src, int new_prot, bool can_grow) {
    if (!g_config.guest_memory_tracking_enabled) {
        return;
    }

    old_address &= ~0xfff;
    old_len = (old_len + 0xfff) & ~0xfff;
    new_address &= ~0xfff;
    new_len = (new_len + 0xfff) & ~0xfff;

    std::vector<GuestRegion> to_add;

    bool is_increase = new_len > old_len;
    u64 old_end = old_address + old_len;

    for (auto it = first_region_ending_after(old_address); it != allocated_regions.end();) {
        auto& r = it->second;
        if (r.end <= old_address) {
            it++;
            continue;
        }
        if (r.start >= old_end) {
            break;
        }

        auto n = r;
        n.prot = new_prot == -1 ? n.prot : new_prot;

        if (old_address >= r.start && old_end <= r.end) {
            n.start = new_address;
            n.end = can_grow ? new_address + new_len : new_address + old_len;
            n.offset += old_address - r.start;
            to_add.push_back(n);
            it++;
            continue;
        }

        n.offset += std::max(r.start, old_address) - r.start;
        n.start = new_address + std::min((std::max(r.start, old_address) - old_address), new_len);
        n.end = new_address + (is_increase && can_grow ? new_len : std::min((std::min(r.end, old_end) - old_address), new_len));
        to_add.push_back(n);
        it++;

        if (is_increase)
            break;
    }

    ASSERT(!is_increase || to_add.size() <= 1);

    if (remove_src)
        remove_tracked_region(old_address, old_len, false);

    remove_tracked_region(new_address, new_len, false);
    for (auto add : std::move(to_add)) {
        add_tracked_region(add.start, add.end - add.start, add.prot, add.dev, add.ino, add.offset, add.shmem, add.shmid, add.anonymous);
    }
}

void Mapper::remove_tracked_region(u64 address, u64 len, bool only_shmat) {
    if (!g_config.guest_memory_tracking_enabled) {
        return;
    }

    if (len == 0)
        return;

    address = address & ~0xfff;
    u64 end = address + len;
    end = (end + 0xfff) & ~0xfff;

    {
        auto lock = ro_host_pages_rwlock.lock_write();
        ro_host_pages.erase(ro_host_pages.lower_bound(address), ro_host_pages.lower_bound(end));
    }

    for (auto it = first_region_ending_after(address); it != allocated_regions.end();) {
        auto& r = it->second;

        // If shmid is -1, the memory was not allocated by a call to shmat.
        if (r.shmid == -1 && only_shmat) {
            it++;
            continue;
        }

        // When removing only shmat, base address must align and entire regions must be removed.
        if (only_shmat) {
            if (r.start >= address && r.start < address + len) {
                it = allocated_regions.erase(it);
            } else {
                it++;
            }

            continue;
        }

        // Because the map is ordered, we know if the start address is greater than end,
        // then there is no more regions to remove with this unmap.
        if (end <= r.start || address == end) {
            break;
        }

        /// The mapped region is entirely within the unmapped region
        if (address <= r.start && end >= r.end) {
            it = allocated_regions.erase(it);
            continue;
        }

        /// The unmapped region is entirely within an existing region.
        if (r.start <= address && r.end >= end) {
            auto m = r;
            allocated_regions.erase(it);

            if (address - m.start > 0) {
                allocated_regions.emplace(m.start, GuestRegion{m.start, address, m.prot, m.dev, m.ino, m.offset, m.shmid, m.shmem, m.anonymous});
            }
            if (m.end - end > 0) {
                allocated_regions.emplace(end,
                                          GuestRegion{end, m.end, m.prot, m.dev, m.ino, m.offset + (end - m.start), m.shmid, m.shmem, m.anonymous});
            }
            break;
        }

        u64 new_start = r.start;
        u64 new_end = r.end;
        u64 new_offset = r.offset;

        /// The unmapped region removes from the left side.
        if (new_start >= address && new_start < end) {
            new_offset += end - new_start;
            new_start = end;
        }

        /// The unmapped region removes from the right side.
        if (new_end > address && new_end <= end) {
            new_end = address;
        }

        if (new_start >= new_end) {
            it = allocated_regions.erase(it);
        } else if (new_start != r.start) {
            GuestRegion trimmed = r;
            trimmed.start = new_start;
            trimmed.end = new_end;
            trimmed.offset = new_offset;
            it = allocated_regions.erase(it);
            allocated_regions.emplace(new_start, trimmed);
        } else {
            r.end = new_end;
            r.offset = new_offset;
            it++;
        }
    }
}

uint64_t Mapper::total_mapped_memory() {
    // Ensure no race conditions.
    auto guard = rwlock.lock_read();

    uint64_t total_bytes = 0;
    for (auto& [_, r] : allocated_regions) {
        total_bytes += r.end - r.start;
    }

    return total_bytes;
}

bool Mapper::is_guest_address(void* address) {
    // Ensure no race conditions.
    auto guard = rwlock.lock_read();

    // TODO: could maybe be done faster using caching?
    // Optionally, an ordered map could maybe be iterated faster?
    u64 a = (u64)address;
    auto it = first_region_ending_after(a);
    return it != allocated_regions.end() && it->second.start <= a;
}

std::vector<GuestRegion> Mapper::get_guest_regions() {
    // Ensure no race conditions.
    auto guard = rwlock.lock_read();

    std::vector<GuestRegion> regions;
    for (auto& [_, region] : allocated_regions) {
        regions.push_back(region);
    }
    return regions;
}

std::optional<int> Mapper::get_region_protections(void* address) {
    auto guard = rwlock.lock_read();
    return get_region_protections_impl(address);
}

std::optional<int> Mapper::get_region_protections_impl(void* address) {
    u64 a = (u64)address;
    auto it = first_region_ending_after(a);
    if (it != allocated_regions.end() && it->second.start <= a) {
        return it->second.prot;
    }

    return std::nullopt; // not mapped
}

void Mapper::bump_smc(u64 start, u64 end) {
    if (end <= start) {
        return;
    }

    const u64 start_page = start & ~0xFFFull;
    const u64 end_page = (end - 1) & ~0xFFFull;
    if (((end_page - start_page) >> 12) >= smc_counters.size()) {
        for (auto& counter : smc_counters) {
            counter.fetch_add(1);
        }
    } else {
        for (u64 i = start_page; i <= end_page; i += 4096) {
            smc_counters[(i >> 12) % smc_counters.size()].fetch_add(1);
        }
    }
}

std::vector<u32> Mapper::get_smc_trackers(u64 address, u64 size) {
    std::vector<u32> ret;
    const u64 start_page = address & ~0xFFFull;
    const u64 end_page = (address + size - 1) & ~0xFFFull;
    for (u64 i = start_page; i <= end_page; i += 4096) {
        ret.push_back(smc_counters[(i >> 12) % smc_counters.size()].load());
    }

    if (g_config.protect_pages) {
        mark_ro(start_page, end_page - start_page + 0x1000);
    }
    return ret;
}

bool Mapper::check_smc_trackers(u64 address, u64 size, const std::vector<u32>& old) {
    auto guard = smc_lock.lock();
    const u64 start_page = address & ~0xFFFull;
    const u64 end_page = (address + size - 1) & ~0xFFFull;
    for (u64 i = start_page, j = 0; i <= end_page; i += 4096, j++) {
        if (smc_counters[(i >> 12) % smc_counters.size()].load() != old[j]) {
            return true;
        }
    }
    return false;
}

u32 Mapper::smc_clock_ms() {
    timespec now;
    clock_gettime(CLOCK_MONOTONIC_COARSE, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1'000'000;
}

void Mapper::count_smc_hit(PageSmcInfo& info, u32 now_ms) {
    if (info.smc_hits == 0 || (u32)(now_ms - info.last_smc_ms) > g_config.smc_window_ms) {
        info.smc_hits = 1;
    } else if (info.smc_hits < g_config.smc_threshold) {
        info.smc_hits++;
    }
    info.last_smc_ms = now_ms;
}

void Mapper::add_smc_hits(const std::vector<u64>& pages) {
    if (pages.empty()) {
        return;
    }

    const u32 now_ms = smc_clock_ms();
    auto guard = smc_pages_rwlock.lock_write();
    for (u64 page : pages) {
        count_smc_hit(smc_pages[page], now_ms);
    }
    smc_pages_count.store(smc_pages.size(), std::memory_order_release);
}

void Mapper::add_smc_hit(u64 page) {
    const u32 now_ms = smc_clock_ms();
    auto guard = smc_pages_rwlock.lock_write();
    count_smc_hit(smc_pages[page], now_ms);
    smc_pages_count.store(smc_pages.size(), std::memory_order_release);
}

bool Mapper::is_smc_hot(u64 start, u64 end) {
    if (smc_pages_count.load(std::memory_order_acquire) == 0) {
        return false;
    }

    const u64 start_page = start & ~0xFFFull;
    const u64 end_page = (end - 1) & ~0xFFFull;
    std::optional<u32> now_ms;
    auto guard = smc_pages_rwlock.lock_read();
    for (u64 page = start_page; page <= end_page; page += 0x1000) {
        auto it = smc_pages.find(page);
        if (it != smc_pages.end() && it->second.smc_hits >= g_config.smc_threshold) {
            if (!now_ms) {
                now_ms = smc_clock_ms();
            }
            if ((u32)(*now_ms - it->second.last_smc_ms) <= g_config.smc_window_ms) {
                return true;
            }
        }
    }
    return false;
}

void Mapper::reset_smc_hits(u64 start, u64 end) {
    ASSERT_MSG((start & 0xFFF) == 0, "Unaligned SMC reset start %lx", start);
    ASSERT_MSG(end >= start, "Bad SMC reset range %lx-%lx", start, end);
    if (smc_pages_count.load(std::memory_order_acquire) == 0) {
        return;
    }

    if (end == start) {
        return;
    }

    const u64 page_count = (end - start - 1) / 0x1000 + 1;
    auto guard = smc_pages_rwlock.lock_write();
    if (page_count < smc_pages.size()) {
        for (u64 i = 0; i < page_count; i++) {
            smc_pages.erase(start + i * 0x1000);
        }
    } else {
        std::erase_if(smc_pages, [&](const auto& entry) { return entry.first >= start && entry.first < end; });
    }
    smc_pages_count.store(smc_pages.size(), std::memory_order_release);
}

void Mapper::lock_before_fork() {
    smc_lock.lock_before_fork();
}

void Mapper::unlock_after_fork() {
    smc_lock.unlock_after_fork();
}

void Mapper::mark_ro(u64 address, u64 size) {
    if (is_thunk_storage((u8*)address)) {
        return;
    }

    if (g_config.guest_memory_tracking_enabled) {
        const u64 start_page = address & ~0xFFFull;
        const u64 end_page = (address + size - 1) & ~0xFFFull;
        int i = 0;
        std::optional<int> prots[10];
        {
            auto lock = rwlock.lock_read();
            for (u64 page = start_page; page <= end_page; page += 4096) {
                std::optional<int> prot = get_region_protections_impl((void*)page);
                prots[i++] = prot;
                ASSERT(i < 10);
            }
        }

        auto needs_protection = [&](int index) { return !prots[index] || (*prots[index] & PROT_WRITE); };

        bool any_unprotected = false;
        {
            auto lock = ro_host_pages_rwlock.lock_read();
            i = 0;
            for (u64 page = start_page; page <= end_page; page += 4096) {
                if (needs_protection(i++) && !ro_host_pages.contains(page)) {
                    any_unprotected = true;
                    break;
                }
            }
        }

        if (any_unprotected) {
            auto lock = ro_host_pages_rwlock.lock_write();
            i = 0;
            for (u64 page = start_page; page <= end_page; page += 4096) {
                if (needs_protection(i++) && ro_host_pages.insert(page).second) {
                    mprotect_assert((void*)page, 0x1000, PROT_READ);
                }
            }
        }
    } else {
        mprotect_assert((void*)address, size, PROT_READ);
    }
}

void Mapper::mark_rw(u64 address, u64 size) {
    if (is_thunk_storage((u8*)address)) {
        return;
    }

    if (g_config.guest_memory_tracking_enabled) {
        auto lock = ro_host_pages_rwlock.lock_write();
        const u64 start_page = address & ~0xFFFull;
        const u64 end_page = (address + size - 1) & ~0xFFFull;
        for (u64 page = start_page; page <= end_page; page += 4096) {
            ro_host_pages.erase(page);
        }
        mprotect_assert((void*)address, size, PROT_READ | PROT_WRITE);
    } else {
        mprotect_assert((void*)address, size, PROT_READ | PROT_WRITE);
    }

    // Bump counters after changing protection to finalize
    bump_smc(address, address + size);
}
