#pragma once
#include "Memory/Arena/StandAloneFreeListPolicy.h"

namespace Memory {
class CacheAllocator : public ArenaAllocatorBase<StandAloneFreeListPolicy> {
public:
    CacheAllocator(const char16_t *name, PageAllocator *pageAllocator, void (*outOfMemoryFunc)())
        : ArenaAllocatorBase(name, pageAllocator, outOfMemoryFunc)
#if DBG
          ,
          verifiedAllZeroAndLockedDown(false)
#endif
    {
    }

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
    ~CacheAllocator();
    void CheckIsAllZero(bool lockdown);
    void Unlock();
    void Free(void *buffer, size_t byteSize) {
        Unlock();
        ArenaAllocatorBase::Free(buffer, byteSize);
    }
#endif

    void ZeroAll();
};
} // namespace Memory
