#pragma once

#include "Memory/Allocator.h"
#include "Memory/Arena/ArenaAllocatorBase.h"

#include <cstdint>

namespace Memory {
// Implements free-listing in-place. Bucketizes allocation sizes, there is a free list
// per bucket. The freed memory is treated as nodes in the lists.
class InPlaceFreeListPolicy {
public:
#ifdef DBG
    static constexpr unsigned char DbgFreeMemFill = DbgMemFill;
#endif
    static void *New(ArenaAllocatorBase<InPlaceFreeListPolicy> *allocator);
    static void *Allocate(void *policy, size_t size);
    static void *Free(void *policy, void *object, size_t size);
    static void *Reset(void *policy);
#if DBG
    static void MergeDelayFreeList(void *freeList);
#endif
    static void PrepareFreeObject(__out_bcount(size) void *object, _In_ size_t size) {
#ifdef ARENA_MEMORY_VERIFY
        memset(object, InPlaceFreeListPolicy::DbgFreeMemFill, size);
#endif
    }
#ifdef ARENA_MEMORY_VERIFY
    static void VerifyFreeObjectIsFreeMemFilled(void *object, size_t size);
#endif
    static void Release(void *policy) {}

private:
    // Free list support;
    struct FreeObject {
        FreeObject *next;
    };
    static constexpr uint32_t buckets = ArenaAllocatorBase<InPlaceFreeListPolicy>::MaxSmallObjectSize >>
        ArenaAllocatorBase<InPlaceFreeListPolicy>::ObjectAlignmentBitShift;
};
} // namespace Memory
