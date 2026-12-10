#include "InlineCacheFreeListPolicy.h"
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
} // namespace Memory
