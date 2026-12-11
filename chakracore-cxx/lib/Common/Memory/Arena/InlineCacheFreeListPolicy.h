#pragma once
#include "Memory/Allocator.h"
#include "Memory/Arena/InlineCacheAllocatorInfo.h"
#include "Memory/Arena/ArenaAllocatorBase.h"

namespace Memory {
class InlineCacheFreeListPolicy : public InlineCacheAllocatorInfo {
public:
    static constexpr std::size_t Tag = 0x01;
#ifdef DBG
    static constexpr unsigned char DbgFreeMemFill = DbgMemFill;
#endif
    static void *
    New(ArenaAllocatorBase<InlineCacheFreeListPolicy, ObjectAlignmentBitShift, true, MaxObjectSize> *allocator);
    static void *Allocate(void *policy, size_t size);
    static void *Free(void *policy, void *object, size_t size);
    static void *Reset(void *policy);
    static void Release(void *policy);
    static void PrepareFreeObject(_Out_writes_bytes_all_(size) void *object, _In_ size_t size);
#if DBG
    static void MergeDelayFreeList(void *freeList);
#endif
#ifdef ARENA_MEMORY_VERIFY
    static void VerifyFreeObjectIsFreeMemFilled(void *object, size_t size);
#endif

private:
    static const uint bucketCount = MaxObjectSize >> ObjectAlignmentBitShift;

    FreeObject *freeListBuckets[bucketCount];

    static InlineCacheFreeListPolicy *NewInternal();

    InlineCacheFreeListPolicy();

    bool AreFreeListBucketsEmpty();
};
} // namespace Memory
