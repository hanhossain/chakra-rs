#include "InlineCacheFreeListPolicy.h"

#include "StandAloneFreeListPolicy.h"

namespace Memory {
void *InlineCacheFreeListPolicy::New(
    ArenaAllocatorBase<InlineCacheFreeListPolicy, ObjectAlignmentBitShift, true, MaxObjectSize> *allocator) {
    return NewInternal();
}

InlineCacheFreeListPolicy *InlineCacheFreeListPolicy::NewInternal() {
    InlineCacheFreeListPolicy *_this = HeapNewNoThrowZ(InlineCacheFreeListPolicy);
    return _this;
}

InlineCacheFreeListPolicy::InlineCacheFreeListPolicy() { Assert(AreFreeListBucketsEmpty()); }

bool InlineCacheFreeListPolicy::AreFreeListBucketsEmpty() {
    for (int b = 0; b < bucketCount; b++) {
        if (this->freeListBuckets[b] != 0)
            return false;
    }
    return true;
}

void *InlineCacheFreeListPolicy::Allocate(void *policy, size_t size) {
    Assert(policy);

    FreeObject **freeObjectLists = reinterpret_cast<FreeObject **>(policy);
    size_t index = (size >> InlineCacheAllocatorInfo::ObjectAlignmentBitShift) - 1;
    FreeObject *freeObject = freeObjectLists[index];

    if (NULL != freeObject) {
        freeObjectLists[index] =
            reinterpret_cast<FreeObject *>(reinterpret_cast<intptr_t>(freeObject->next) & ~Tag);

#ifdef ARENA_MEMORY_VERIFY
        // Make sure the next pointer bytes are also DbgFreeMemFill-ed, before we give them out.
        memset(&freeObject->next, DbgFreeMemFill, sizeof(freeObject->next));
#endif
    }

    return freeObject;
}

void *InlineCacheFreeListPolicy::Free(void *policy, void *object, size_t size) {
    Assert(policy);

    FreeObject **freeObjectLists = reinterpret_cast<FreeObject **>(policy);
    FreeObject *freeObject = reinterpret_cast<FreeObject *>(object);
    size_t index = (size >> InlineCacheAllocatorInfo::ObjectAlignmentBitShift) - 1;

    freeObject->next =
        reinterpret_cast<FreeObject *>(reinterpret_cast<intptr_t>(freeObjectLists[index]) | Tag);
    freeObjectLists[index] = freeObject;
    return policy;
}

void *InlineCacheFreeListPolicy::Reset(void *policy) {
    Assert(policy);

    InlineCacheFreeListPolicy *_this = reinterpret_cast<InlineCacheFreeListPolicy *>(policy);
    HeapDelete(_this);

    return NULL;
}

#if DBG
void InlineCacheFreeListPolicy::MergeDelayFreeList(void *freeList) {
    AssertMsg(0, "Inline policy, merge lists not supported");
}
#endif

#ifdef ARENA_MEMORY_VERIFY
void InlineCacheFreeListPolicy::VerifyFreeObjectIsFreeMemFilled(void *object, size_t size) {
    unsigned char *bytes = reinterpret_cast<unsigned char *>(object);
    for (size_t i = 0; i < size; i++) {
        // We must allow for zero-filled free listed objects (at least their weakRefs/blankSlots bytes), because during
        // garbage collection, we may zero out some of the weakRefs (those that have become unreachable), and this is
        // NOT a sign of "use after free" problem.  It would be nice if during collection we could reliably distinguish
        // free-listed objects from live caches, but that's not possible because caches can be allocated and freed in
        // batches (see more on that in comments inside InlineCacheFreeListPolicy::PrepareFreeObject).
        Assert(bytes[i] == NULL || bytes[i] == InlineCacheFreeListPolicy::DbgFreeMemFill);
    }
}
#endif

void InlineCacheFreeListPolicy::Release(void *policy) {
    if (NULL != policy) {
        Reset(policy);
    }
}
void InlineCacheFreeListPolicy::PrepareFreeObject(void *object, size_t size) {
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
} // namespace Memory
