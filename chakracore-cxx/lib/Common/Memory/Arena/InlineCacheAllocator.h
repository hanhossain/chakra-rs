#pragma once
#include "Memory/Arena/InlineCacheAllocatorInfo.h"
#include "Memory/Arena/InlineCacheFreeListPolicy.h"
#include "Memory/Arena/ArenaAllocatorBase.h"

namespace Memory {
class InlineCacheAllocator
    : public InlineCacheAllocatorInfo,
      public ArenaAllocatorBase<InlineCacheFreeListPolicy, InlineCacheAllocatorInfo::ObjectAlignmentBitShift, true,
                                InlineCacheAllocatorInfo::MaxObjectSize> {
public:
    // Zeroing and freeing w/o leaking is not implemented for large objects
    static_assert(MaxObjectSize <= MaxSmallObjectSize);

    InlineCacheAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                         void (*recoverMemoryFunc)() = JsUtil::ExternalApi::RecoverUnusedMemory)
        : ArenaAllocatorBase(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc), hasUsedInlineCache(false),
          hasProtoOrStoreFieldInlineCache(false)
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

    void SetHasUsedInlineCache(bool value);
    bool GetHasUsedInlineCache() { return hasUsedInlineCache; }
    void SetHasProtoOrStoreFieldInlineCache(bool value) { hasProtoOrStoreFieldInlineCache = value; }
    bool GetHasProtoOrStoreFieldInlineCache() { return hasProtoOrStoreFieldInlineCache; }

    char *Alloc(size_t requestedBytes);
    char *AllocZero(size_t nbytes);

#if DBG
    // TODO (hanhossain): why is the dtor only implemented in debug?
    ~InlineCacheAllocator();
    void CheckIsAllZero(bool lockdown); // lockdown means make the page read only so no need to do the check again
    void Unlock();
    void Free(void *buffer, size_t byteSize);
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

private:
    bool hasUsedInlineCache;
    bool hasProtoOrStoreFieldInlineCache;
#ifdef POLY_INLINE_CACHE_SIZE_STATS
    size_t polyCacheAllocSize;
#endif

#if DBG
    bool verifiedAllZeroAndLockedDown;
#endif
};
} // namespace Memory
