#pragma once
#include "Memory/Arena/StandAloneFreeListPolicy.h"
#include "Memory/Arena/ArenaAllocatorBase.h"

namespace Memory {
class CacheAllocator : public ArenaAllocatorBase<StandAloneFreeListPolicy> {
public:
    CacheAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)());
    char *Alloc(size_t requestedBytes);
    char *AllocZero(size_t nbytes);

#if DBG
    bool verifiedAllZeroAndLockedDown;
    ~CacheAllocator();
    void CheckIsAllZero(bool lockdown);
    void Unlock();
    void Free(void *buffer, size_t byteSize);
#endif

    void ZeroAll();
};
} // namespace Memory
