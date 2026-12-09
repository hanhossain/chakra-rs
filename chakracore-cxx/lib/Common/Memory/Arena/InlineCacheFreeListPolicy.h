#pragma once
#include "InlineCacheAllocatorInfo.h"

namespace Memory {
#define InlineCacheFreeListTag 0x01
#define InlineCacheAllocatorTraits                                                                                     \
    InlineCacheFreeListPolicy, InlineCacheAllocatorInfo::ObjectAlignmentBitShift, true,                                \
        InlineCacheAllocatorInfo::MaxObjectSize

class InlineCacheFreeListPolicy : public InlineCacheAllocatorInfo {
public:
#ifdef DBG
    static const unsigned char DbgFreeMemFill = DbgMemFill;
#endif
    static void *New(ArenaAllocatorBase<InlineCacheAllocatorTraits> *allocator);
    static void *Allocate(void *policy, size_t size);
    static void *Free(void *policy, void *object, size_t size);
    static void *Reset(void *policy);
    static void Release(void *policy);
    static void PrepareFreeObject(_Out_writes_bytes_all_(size) void *object, _In_ size_t size) {
#ifdef ARENA_MEMORY_VERIFY
        // In debug builds if we're verifying arena memory to avoid "use after free" problems, we want to fill the whole
        // object with the debug pattern here. There is a very subtle point here.  Inline caches can be allocated and
        // freed in batches. This happens commonly when a PolymorphicInlineCache grows, frees up its old array of inline
        // caches, and allocates a bigger one.  ArenaAllocatorBase::AllocInternal when allocating an object from the
        // free list will verify that the entire object - not just its first sizeof(InlineCache) worth of bytes - is
        // filled with the debug pattern.
        memset(object, StandAloneFreeListPolicy::DbgFreeMemFill, size);
#else
        // On the other hand, in retail builds when we don't do arena memory validation we want to zero out the whole
        // object, so that during every subsequent garbage collection we don't try to trace pointers from freed objects
        // (inside ClearCacheIfHasDeadWeakRefs) and check if they are still reachable.  Note that in
        // ClearCacheIfHasDeadWeakRefs we cannot distinguish between live inline caches and portions of free objects.
        // That's again because inline caches may be allocated and freed in batches, in which case only the first cache
        // in the batch gets the free object's next pointer tag.  The rest of the batch is indistinguishable from a
        // batch of live caches.  Hence, we scan them all for pointers to unreachable objects, and it makes good sense
        // to zero these bytes out, to avoid unnecessary Recycler::IsObjectMarked calls.
        memset(object, NULL, size);
#endif
    }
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
