#include "InlineCacheAllocator.h"

#include "Memory/Verifier.h"
#include "Memory/Arena/ArenaMemoryBlock.h"
#include "Memory/PageAllocation.h"

namespace Memory {
#if DBG
void InlineCacheAllocator::CheckIsAllZero(bool lockdown) {
    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        Assert(memoryBlock->nbytes % sizeof(CacheLayout) == 0);
        ArenaMemoryBlock *next = memoryBlock->next;
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes() + memoryBlock->nbytes);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes()); cache < endPtr; cache++) {
            unsigned char *weakRefBytes = reinterpret_cast<unsigned char *>(cache->weakRefs);
#ifdef ARENA_MEMORY_VERIFY
            Assert(Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), 0) ||
                   Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), InlineCacheFreeListPolicy::DbgFreeMemFill));
#else
            Assert(Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), 0));
#endif
        }

        memoryBlock = next;
    }

    if (verifiedAllZeroAndLockedDown && lockdown) {
        return;
    }

    UpdateCacheBlock();

    // See InlineCacheAllocator::ZeroAll for why we ignore the strongRef slot of the CacheLayout.

    BigBlock *bigBlock = this->bigBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            unsigned char *weakRefBytes = reinterpret_cast<unsigned char *>(cache->weakRefs);
            // If we're verifying arena memory (in debug builds) caches on the free list
            // will be debug pattern filled (specifically, at least their weak reference slots).
            // All other caches must be zeroed out (again, at least their weak reference slots).
#ifdef ARENA_MEMORY_VERIFY
            Assert(Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), 0) ||
                   Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), InlineCacheFreeListPolicy::DbgFreeMemFill));
#else
            Assert(Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), 0));
#endif
        }

        if (lockdown) {
            // make it read only, so we verify all zero once and it won't change afterwards
            uint32_t oldProtect;
            VirtualProtect(bigBlock->allocation->GetAddress(), bigBlock->allocation->GetSize(), PAGE_READONLY,
                           &oldProtect);
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    bigBlock = this->fullBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            char *weakRefBytes = reinterpret_cast<char *>(cache->weakRefs);

#ifdef ARENA_MEMORY_VERIFY
            Assert(Verifier::IsAll(reinterpret_cast<byte *>(weakRefBytes), sizeof(cache->weakRefs), 0) ||
                   Verifier::IsAll(reinterpret_cast<byte *>(weakRefBytes), sizeof(cache->weakRefs),
                                   InlineCacheFreeListPolicy::DbgFreeMemFill));
#else
            Assert(Verifier::IsAll(weakRefBytes, sizeof(cache->weakRefs), 0));
#endif
        }
        if (lockdown) {
            uint32_t oldProtect;
            VirtualProtect(bigBlock->allocation->GetAddress(), bigBlock->allocation->GetSize(), PAGE_READONLY,
                           &oldProtect);
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    if (lockdown) {
        verifiedAllZeroAndLockedDown = true;
    }
}

void InlineCacheAllocator::Unlock() {
    if (verifiedAllZeroAndLockedDown) {
        // restore the pages to read-write before returning to page allocator
        BigBlock *bigBlock = this->bigBlocks;
        while (bigBlock != NULL) {
            uint32_t oldProtect;
            VirtualProtect(bigBlock->allocation->GetAddress(), bigBlock->allocation->GetSize(), PAGE_READWRITE,
                           &oldProtect);
            bigBlock = bigBlock->nextBigBlock;
        }

        bigBlock = this->fullBlocks;
        while (bigBlock != NULL) {
            uint32_t oldProtect;
            VirtualProtect(bigBlock->allocation->GetAddress(), bigBlock->allocation->GetSize(), PAGE_READWRITE,
                           &oldProtect);

            bigBlock = bigBlock->nextBigBlock;
        }

        verifiedAllZeroAndLockedDown = false;
    }
}
void InlineCacheAllocator::Free(void *buffer, size_t byteSize) {
    Unlock();
    ArenaAllocatorBase::Free(buffer, byteSize);
}

InlineCacheAllocator::~InlineCacheAllocator() { Unlock(); }
#endif

void InlineCacheAllocator::SetHasUsedInlineCache(bool value) {
    hasUsedInlineCache = value;
#if DBG
    if (hasUsedInlineCache) {
        Unlock();
    }
#endif
}
char *InlineCacheAllocator::Alloc(size_t requestedBytes) {
    DebugOnly(Unlock());
    return AllocInternal(requestedBytes);
}
char *InlineCacheAllocator::AllocZero(size_t nbytes) {
    char *buffer = Alloc(nbytes);
    memset(buffer, 0, nbytes);
#if DBG
    // Since we successfully allocated, we shouldn't have integer overflow here
    memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
    return buffer;
}

void InlineCacheAllocator::ZeroAll() {
    UpdateCacheBlock();

    // We zero the weakRefs part of each cache in the arena unconditionally.  The strongRef slot is zeroed only
    // if it isn't tagged with InlineCacheFreeListPolicy::Tag.  That's so we don't lose our free list, which is
    // formed by caches linked via their strongRef slot tagged with InlineCacheFreeListPolicy::Tag.  On the other hand,
    // inline caches that require invalidation use the same slot as a pointer (untagged) to the cache's address
    // in the invalidation list.  Hence, we must zero the strongRef slot when untagged to ensure the cache
    // doesn't appear registered for invalidation when it's actually blank (which would trigger asserts in
    // InlineCache::VerifyRegistrationForInvalidation).

    BigBlock *bigBlock = this->bigBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            memset(cache->weakRefs, 0, sizeof(cache->weakRefs));
            // We want to preserve the free list, whose next pointers are tagged with InlineCacheFreeListPolicy::Tag.
            if ((cache->strongRef & InlineCacheFreeListPolicy::Tag) == 0)
                cache->strongRef = 0;

            if (cache->weakRefs[0] != NULL || cache->weakRefs[1] != NULL || cache->weakRefs[2] != NULL) {
                AssertMsg(false, "Inline cache arena is not zeroed!");
            }
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    bigBlock = this->fullBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            memset(cache->weakRefs, 0, sizeof(cache->weakRefs));
            // We want to preserve the free list, whose next pointers are tagged with InlineCacheFreeListPolicy::Tag.
            if ((cache->strongRef & InlineCacheFreeListPolicy::Tag) == 0)
                cache->strongRef = 0;

            if (cache->weakRefs[0] != NULL || cache->weakRefs[1] != NULL || cache->weakRefs[2] != NULL) {
                AssertMsg(false, "Inline cache arena is not zeroed!");
            }
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        Assert(memoryBlock->nbytes % sizeof(CacheLayout) == 0);
        ArenaMemoryBlock *next = memoryBlock->next;
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes() + memoryBlock->nbytes);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes()); cache < endPtr; cache++) {
            memset(cache->weakRefs, 0, sizeof(cache->weakRefs));
            // We want to preserve the free list, whose next pointers are tagged with InlineCacheFreeListPolicy::Tag.
            if ((cache->strongRef & InlineCacheFreeListPolicy::Tag) == 0)
                cache->strongRef = 0;

            if (cache->weakRefs[0] != NULL || cache->weakRefs[1] != NULL || cache->weakRefs[2] != NULL) {
                AssertMsg(false, "Inline cache arena is not zeroed!");
            }
        }
        memoryBlock = next;
    }
}

bool InlineCacheAllocator::IsDeadWeakRef(Recycler *recycler, void *ptr) { return recycler->IsObjectMarked(ptr); }

bool InlineCacheAllocator::CacheHasDeadWeakRefs(Recycler *recycler, CacheLayout *cache) {
    for (intptr_t *curWeakRefPtr = cache->weakRefs; curWeakRefPtr < &cache->strongRef; curWeakRefPtr++) {
        intptr_t curWeakRef = *curWeakRefPtr;

        if (curWeakRef == 0) {
            continue;
        }

        curWeakRef &= ~static_cast<intptr_t>(InlineCacheAuxSlotTypeTag);

        if ((curWeakRef & (HeapConstants::ObjectGranularity - 1)) != 0) {
            continue;
        }

        if (!recycler->IsObjectMarked(reinterpret_cast<void *>(curWeakRef))) {
            return true;
        }
    }

    return false;
}

bool InlineCacheAllocator::HasNoDeadWeakRefs(Recycler *recycler) {
    UpdateCacheBlock();

    BigBlock *bigBlock = this->bigBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            if (CacheHasDeadWeakRefs(recycler, cache)) {
                return false;
            }
        }
        bigBlock = bigBlock->nextBigBlock;
    }
    bigBlock = this->fullBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            if (CacheHasDeadWeakRefs(recycler, cache)) {
                return false;
            }
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        Assert(memoryBlock->nbytes % sizeof(CacheLayout) == 0);
        ArenaMemoryBlock *next = memoryBlock->next;
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes() + memoryBlock->nbytes);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes()); cache < endPtr; cache++) {
            if (CacheHasDeadWeakRefs(recycler, cache)) {
                return false;
            }
        }
        memoryBlock = next;
    }

    return true;
}

void InlineCacheAllocator::ClearCacheIfHasDeadWeakRefs(Recycler *recycler, CacheLayout *cache) {
    for (intptr_t *curWeakRefPtr = cache->weakRefs; curWeakRefPtr < &cache->strongRef; curWeakRefPtr++) {
        intptr_t curWeakRef = *curWeakRefPtr;

        if (curWeakRef == 0) {
            continue;
        }

        curWeakRef &= ~static_cast<intptr_t>(InlineCacheAuxSlotTypeTag);

        if ((curWeakRef & (HeapConstants::ObjectGranularity - 1)) != 0) {
            continue;
        }

        if (!recycler->IsObjectMarked(reinterpret_cast<void *>(curWeakRef))) {
            cache->weakRefs[0] = 0;
            cache->weakRefs[1] = 0;
            cache->weakRefs[2] = 0;
            break;
        }
    }
}

void InlineCacheAllocator::ClearCachesWithDeadWeakRefs(Recycler *recycler) {
    UpdateCacheBlock();

    BigBlock *bigBlock = this->bigBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            ClearCacheIfHasDeadWeakRefs(recycler, cache);
        }
        bigBlock = bigBlock->nextBigBlock;
    }
    bigBlock = this->fullBlocks;
    while (bigBlock != NULL) {
        Assert(bigBlock->currentByte % sizeof(CacheLayout) == 0);
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes() + bigBlock->currentByte);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(bigBlock->GetBytes()); cache < endPtr; cache++) {
            ClearCacheIfHasDeadWeakRefs(recycler, cache);
        }
        bigBlock = bigBlock->nextBigBlock;
    }

    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        Assert(memoryBlock->nbytes % sizeof(CacheLayout) == 0);
        ArenaMemoryBlock *next = memoryBlock->next;
        CacheLayout *endPtr = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes() + memoryBlock->nbytes);
        for (CacheLayout *cache = reinterpret_cast<CacheLayout *>(memoryBlock->GetBytes()); cache < endPtr; cache++) {
            ClearCacheIfHasDeadWeakRefs(recycler, cache);
        }
        memoryBlock = next;
    }
}
} // namespace Memory
