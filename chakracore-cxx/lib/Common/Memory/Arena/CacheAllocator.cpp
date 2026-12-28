#include "CacheAllocator.h"

#include "Memory/Verifier.h"
#include "Memory/Arena/ArenaMemoryBlock.h"
#include "Memory/PageAllocation.h"

namespace Memory {
CacheAllocator::CacheAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)())
    : ArenaAllocatorBase(name, pageAllocator, outOfMemoryFunc)
#if DBG
      ,
      verifiedAllZeroAndLockedDown(false)
#endif
{
}

char *CacheAllocator::Alloc(size_t requestedBytes) {
    DebugOnly(Unlock());
    return AllocInternal(requestedBytes);
}

char *CacheAllocator::AllocZero(size_t nbytes) {
    char *buffer = Alloc(nbytes);
    memset(buffer, 0, nbytes);
#if DBG
    // Since we successfully allocated, we shouldn't have integer overflow here
    memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
    return buffer;
}

#if DBG
void CacheAllocator::CheckIsAllZero(bool lockdown) {
    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        Assert(Verifier::IsAll(reinterpret_cast<byte *>(memoryBlock->GetBytes()), memoryBlock->nbytes, 0));
        memoryBlock = memoryBlock->next;
    }

    if (verifiedAllZeroAndLockedDown && lockdown) {
        return;
    }
    UpdateCacheBlock();
    BigBlock *blockp = this->bigBlocks;
    while (blockp != NULL) {
        Assert(Verifier::IsAll(reinterpret_cast<byte *>(blockp->GetBytes()), blockp->currentByte, 0));
        if (lockdown) {
            uint32_t oldProtect;
            VirtualProtect(blockp->allocation->GetAddress(), blockp->allocation->GetSize(), PAGE_READONLY, &oldProtect);
        }
        blockp = blockp->nextBigBlock;
    }

    blockp = this->fullBlocks;
    while (blockp != NULL) {
        Assert(Verifier::IsAll(reinterpret_cast<byte *>(blockp->GetBytes()), blockp->currentByte, 0));
        if (lockdown) {
            uint32_t oldProtect;
            VirtualProtect(blockp->allocation->GetAddress(), blockp->allocation->GetSize(), PAGE_READONLY, &oldProtect);
        }
        blockp = blockp->nextBigBlock;
    }

    if (lockdown) {
        verifiedAllZeroAndLockedDown = true;
    }
}

void CacheAllocator::Unlock() {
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

void CacheAllocator::Free(void *buffer, size_t byteSize) {
    Unlock();
    ArenaAllocatorBase::Free(buffer, byteSize);
}

CacheAllocator::~CacheAllocator() { Unlock(); }

#endif

void CacheAllocator::ZeroAll() {
    UpdateCacheBlock();
    BigBlock *blockp = this->bigBlocks;
    while (blockp != NULL) {
        memset(blockp->GetBytes(), 0, blockp->currentByte);
        blockp = blockp->nextBigBlock;
    }
    blockp = this->fullBlocks;
    while (blockp != NULL) {
        memset(blockp->GetBytes(), 0, blockp->currentByte);
        blockp = blockp->nextBigBlock;
    }

    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        ArenaMemoryBlock *next = memoryBlock->next;
        memset(memoryBlock->GetBytes(), 0, memoryBlock->nbytes);
        memoryBlock = next;
    }
}
} // namespace Memory
