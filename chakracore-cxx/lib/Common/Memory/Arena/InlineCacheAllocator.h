#pragma once
namespace Memory {
class InlineCacheAllocator : public InlineCacheAllocatorInfo, public ArenaAllocatorBase<InlineCacheAllocatorTraits> {
#ifdef POLY_INLINE_CACHE_SIZE_STATS
private:
    size_t polyCacheAllocSize;
#endif

    bool hasUsedInlineCache;
    bool hasProtoOrStoreFieldInlineCache;

public:
    // Zeroing and freeing w/o leaking is not implemented for large objects
    static_assert(MaxObjectSize <= MaxSmallObjectSize);

    InlineCacheAllocator(const char16_t *name, PageAllocator *pageAllocator, void (*outOfMemoryFunc)(),
                         void (*recoverMemoryFunc)() = JsUtil::ExternalApi::RecoverUnusedMemory)
        : ArenaAllocatorBase<InlineCacheAllocatorTraits>(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc),
          hasUsedInlineCache(false), hasProtoOrStoreFieldInlineCache(false)
#ifdef POLY_INLINE_CACHE_SIZE_STATS
          ,
          polyCacheAllocSize(0)
#endif
#if DBG
          ,
          verifiedAllZeroAndLockedDown(false)
#endif
    {
    }

    void SetHasUsedInlineCache(bool value) {
        hasUsedInlineCache = value;
#if DBG
        if (hasUsedInlineCache) {
            Unlock();
        }
#endif
    }
    bool GetHasUsedInlineCache() { return hasUsedInlineCache; }
    void SetHasProtoOrStoreFieldInlineCache(bool value) { hasProtoOrStoreFieldInlineCache = value; }
    bool GetHasProtoOrStoreFieldInlineCache() { return hasProtoOrStoreFieldInlineCache; }

    char *Alloc(size_t requestedBytes) {
        DebugOnly(Unlock());
        return AllocInternal(requestedBytes);
    }

    char *AllocZero(size_t nbytes) {
        char *buffer = Alloc(nbytes);
        memset(buffer, 0, nbytes);
#if DBG
        // Since we successfully allocated, we shouldn't have integer overflow here
        memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
        return buffer;
    }

#if DBG
    bool verifiedAllZeroAndLockedDown;
    ~InlineCacheAllocator();
    void CheckIsAllZero(bool lockdown); // lockdown means make the page read only so no need to do the check again
    void Unlock();
    void Free(void *buffer, size_t byteSize) {
        Unlock();
        ArenaAllocatorBase::Free(buffer, byteSize);
    }
#endif
    void ZeroAll();

    bool IsDeadWeakRef(Recycler *recycler, void *ptr);
    bool CacheHasDeadWeakRefs(Recycler *recycler, CacheLayout *cache);
    bool HasNoDeadWeakRefs(Recycler *recycler);
    void ClearCacheIfHasDeadWeakRefs(Recycler *recycler, CacheLayout *cache);
    void ClearCachesWithDeadWeakRefs(Recycler *recycler);

#ifdef POLY_INLINE_CACHE_SIZE_STATS
    size_t GetPolyInlineCacheSize() { return this->polyCacheAllocSize; }
    void LogPolyCacheAlloc(size_t size) { this->polyCacheAllocSize += size; }
    void LogPolyCacheFree(size_t size) { this->polyCacheAllocSize -= size; }
#endif
};
} // namespace Memory
