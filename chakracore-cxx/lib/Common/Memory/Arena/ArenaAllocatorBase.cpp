#include "ArenaAllocatorBase.h"

#include "InlineCacheFreeListPolicy.h"
#include "StandAloneFreeListPolicy.h"
#include "InPlaceFreeListPolicy.h"
#include "ArenaMemoryBlock.h"
#include "PageAllocation.h"

#define ASSERT_THREAD()                                                                                                \
    AssertMsg(this->pageAllocator->ValidThreadAccess(), "Arena allocation should only be used by a single thread")

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                           MaxObjectSize>::ArenaAllocatorBase(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator,
                                                              void (*outOfMemoryFunc)(), void (*recoverMemoryFunc)())
    : Allocator(outOfMemoryFunc, recoverMemoryFunc), ArenaData(pageAllocator),
#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
      freeListSize(0),
#endif
      freeList(nullptr), largestHole(0), cacheBlockEnd(nullptr), blockState(0) {
#if DBG
    needsDelayFreeList = false;
#endif
    ArenaMemoryTracking::ArenaCreated(this, name);
}

template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment,
          size_t MaxObjectSize>
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                   MaxObjectSize>::ArenaAllocatorBase(char16_t const *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator,
                                                      void (*outOfMemoryFunc)())
    : ArenaAllocatorBase(name, pageAllocator, outOfMemoryFunc, JsUtil::ExternalApi::RecoverUnusedMemory) {}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                           MaxObjectSize>::~ArenaAllocatorBase() {
    Assert(!lockBlockList);
    ArenaMemoryTracking::ReportFreeAll(this);
    ArenaMemoryTracking::ArenaDestroyed(this);

    if (!pageAllocator->IsClosed()) {
        ReleasePageMemory();
    }
    ReleaseHeapMemory();
    TFreeListPolicy::Release(this->freeList);
}

template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment,
          size_t MaxObjectSize>
ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                   MaxObjectSize>::ArenaAllocatorBase(ArenaAllocatorBase &&other) noexcept
    : Allocator(std::move(other)), ArenaData(std::move(other)), cacheBlockEnd(std::move(other.cacheBlockEnd)),
      largestHole(other.largestHole), blockState(other.blockState),
#if DBG
      needsDelayFreeList(other.needsDelayFreeList),
#endif
      freeListSize(other.freeListSize), freeList(other.freeList) {
}

template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment,
          size_t MaxObjectSize>
ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize> &
ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::operator=(
    ArenaAllocatorBase &&other) noexcept {
    if (this == &other)
        return *this;
    Allocator::operator=(std::move(other));
    ArenaData::operator=(std::move(other));
    cacheBlockEnd = std::move(other.cacheBlockEnd);
    largestHole = other.largestHole;
    blockState = other.blockState;
#if DBG
    needsDelayFreeList = other.needsDelayFreeList;
#endif
    freeListSize = other.freeListSize;
    freeList = other.freeList;
    return *this;
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::Reset() {
    ASSERT_THREAD();
    Assert(!lockBlockList);

    freeList = TFreeListPolicy::Reset(freeList);
    ArenaMemoryTracking::ReportFreeAll(this);

    if (this->blockState == 1) {
        Assert(this->bigBlocks != nullptr && this->fullBlocks == nullptr && this->mallocBlocks == nullptr &&
               this->bigBlocks->nextBigBlock == nullptr);
        Assert(this->largestHole == 0);
        Assert(cacheBlockEnd == bigBlocks->GetBytes() + bigBlocks->nbytes);
        Assert(bigBlocks->GetBytes() <= cacheBlockCurrent && cacheBlockCurrent <= cacheBlockEnd);
        cacheBlockCurrent = bigBlocks->GetBytes();
        return;
    }
    FullReset();
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::Clear() {
    ASSERT_THREAD();
    Assert(!lockBlockList);
    ArenaMemoryTracking::ReportFreeAll(this);

    freeList = TFreeListPolicy::Reset(freeList);
#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
    this->freeListSize = 0;
#endif
    ReleaseMemory();
    this->cacheBlockCurrent = nullptr;
    this->cacheBlockEnd = nullptr;
    this->bigBlocks = nullptr;
    this->fullBlocks = nullptr;
    this->largestHole = 0;
    this->mallocBlocks = nullptr;
    this->blockState = 0;
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
size_t Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                  MaxObjectSize>::AllocatedSize(ArenaMemoryBlock *blockList) {
    ArenaMemoryBlock *memoryBlock = blockList;
    size_t totalBytes = 0;
    while (memoryBlock != NULL) {
        totalBytes += memoryBlock->nbytes;
        memoryBlock = memoryBlock->next;
    }
    return totalBytes;
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
size_t Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                  MaxObjectSize>::AllocatedSize() {
    UpdateCacheBlock();
    return AllocatedSize(this->fullBlocks) + AllocatedSize(this->bigBlocks) + AllocatedSize(this->mallocBlocks);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
size_t
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::Size() {
    UpdateCacheBlock();
    return Size(this->fullBlocks) + Size(this->bigBlocks) + AllocatedSize(this->mallocBlocks);
}

template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment,
          size_t MaxObjectSize>
size_t
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::FreeListSize()
    const {
#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
    return this->freeListSize;
#else
    return 0;
#endif
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
size_t
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::Size(
    BigBlock *blockList) {
    BigBlock *memoryBlock = blockList;
    size_t totalBytes = 0;
    while (memoryBlock != NULL) {
        totalBytes += memoryBlock->currentByte;
        memoryBlock = static_cast<BigBlock *>(memoryBlock->next);
    }
    return totalBytes;
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
char *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                 MaxObjectSize>::RealAlloc(size_t nbytes) {
    return RealAllocInlined(nbytes);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
char *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                 MaxObjectSize>::RealAllocInlined(size_t nbytes) {
    Assert(nbytes != 0);

    Assert(cacheBlockEnd >= cacheBlockCurrent);
    char *p = cacheBlockCurrent;
    if (static_cast<size_t>(cacheBlockEnd - p) >= nbytes) {
        Assert(cacheBlockEnd == bigBlocks->GetBytes() + bigBlocks->nbytes);
        Assert(bigBlocks->GetBytes() <= cacheBlockCurrent && cacheBlockCurrent <= cacheBlockEnd);
        cacheBlockCurrent = p + nbytes;

        ArenaMemoryTracking::ReportAllocation(this, p, nbytes);

        return (p);
    }

    return SnailAlloc(nbytes);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::SetCacheBlock(BigBlock *newCacheBlock) {
    if (bigBlocks != nullptr) {
        Assert(cacheBlockEnd == bigBlocks->GetBytes() + bigBlocks->nbytes);
        Assert(bigBlocks->GetBytes() <= cacheBlockCurrent && cacheBlockCurrent <= cacheBlockEnd);

        bigBlocks->currentByte = (cacheBlockCurrent - bigBlocks->GetBytes());
        uint cacheBlockRemainBytes = static_cast<uint>(cacheBlockEnd - cacheBlockCurrent);
        if (cacheBlockRemainBytes < ObjectAlignment && !lockBlockList) {
            BigBlock *cacheBlock = bigBlocks;
            bigBlocks = bigBlocks->nextBigBlock;
            cacheBlock->next = fullBlocks;
            fullBlocks = cacheBlock;
        } else {
            largestHole = std::max(largestHole, static_cast<size_t>(cacheBlockRemainBytes));
        }
    }
    cacheBlockCurrent = newCacheBlock->GetBytes() + newCacheBlock->currentByte;
    cacheBlockEnd = newCacheBlock->GetBytes() + newCacheBlock->nbytes;
    newCacheBlock->nextBigBlock = bigBlocks;
    bigBlocks = newCacheBlock;
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
char *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                 MaxObjectSize>::SnailAlloc(size_t nbytes) {
    BigBlock *blockp = NULL;
    size_t currentLargestHole = 0;

    if (nbytes <= largestHole) {
        Assert(bigBlocks != nullptr);
        Assert(cacheBlockEnd == bigBlocks->GetBytes() + bigBlocks->nbytes);
        Assert(bigBlocks->GetBytes() <= cacheBlockCurrent && cacheBlockCurrent <= cacheBlockEnd);

        BigBlock *cacheBlock = bigBlocks;
        BigBlock **pPrev = &(bigBlocks->nextBigBlock);
        blockp = bigBlocks->nextBigBlock;
        int giveUpAfter = 10;
        do {
            size_t remainingBytes = blockp->nbytes - blockp->currentByte;
            if (remainingBytes >= nbytes) {
                char *p = blockp->GetBytes() + blockp->currentByte;
                blockp->currentByte += nbytes;
                if (remainingBytes == largestHole || currentLargestHole > largestHole) {
                    largestHole = currentLargestHole;
                }
                remainingBytes -= nbytes;
                if (remainingBytes > cacheBlock->nbytes - cacheBlock->currentByte) {
                    *pPrev = blockp->nextBigBlock;
                    SetCacheBlock(blockp);
                } else if (remainingBytes < ObjectAlignment && !lockBlockList) {
                    *pPrev = blockp->nextBigBlock;
                    blockp->nextBigBlock = fullBlocks;
                    fullBlocks = blockp;
                }

                ArenaMemoryTracking::ReportAllocation(this, p, nbytes);

                return (p);
            }
            currentLargestHole = std::max(currentLargestHole, remainingBytes);
            if (--giveUpAfter == 0) {
                break;
            }
            pPrev = &(blockp->nextBigBlock);
            blockp = blockp->nextBigBlock;
        } while (blockp != nullptr);
    }

    blockp = AddBigBlock(nbytes);
    if (blockp == nullptr) {
        return AllocFromHeap<false>(nbytes); // Passing DoRecoverMemory=false as we already tried recovering memory in
                                             // AddBigBlock, and it is costly.
    }

    this->blockState++;
    SetCacheBlock(blockp);
    char *p = cacheBlockCurrent;
    Assert(p + nbytes <= cacheBlockEnd);
    cacheBlockCurrent += nbytes;

    ArenaMemoryTracking::ReportAllocation(this, p, nbytes);

    return (p);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
template <bool DoRecoverMemory>
char *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                 MaxObjectSize>::AllocFromHeap(size_t requestBytes) {
    size_t allocBytes = AllocSizeMath::Add(requestBytes, sizeof(ArenaMemoryBlock));

    char *buffer = HeapNewNoThrowArray(char, allocBytes);

    if (buffer == nullptr) {
        if (DoRecoverMemory && recoverMemoryFunc) {
            // Try to recover some memory and see if after that we can allocate.
            recoverMemoryFunc();
            buffer = HeapNewNoThrowArray(char, allocBytes);
        }

        if (buffer == nullptr) {
            if (outOfMemoryFunc) {
                outOfMemoryFunc();
            }
            return nullptr;
        }
    }

    ArenaMemoryBlock *memoryBlock = reinterpret_cast<ArenaMemoryBlock *>(buffer);
    memoryBlock->nbytes = requestBytes;
    memoryBlock->next = this->mallocBlocks;
    this->mallocBlocks = memoryBlock;
    this->blockState = 2; // set the block state to 2 to disable the reset fast path.

    ArenaMemoryTracking::ReportAllocation(this, buffer + sizeof(ArenaMemoryBlock), requestBytes);

    return buffer + sizeof(ArenaMemoryBlock);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
BigBlock *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                     MaxObjectSize>::AddBigBlock(size_t requestBytes) {

    size_t allocBytes = AllocSizeMath::Add(requestBytes, sizeof(BigBlock));

    PageAllocation *allocation = this->GetPageAllocator()->AllocPagesForBytes(allocBytes);

    if (allocation == nullptr) {
        // Try to recover some memory and see if after that we can allocate.
        if (recoverMemoryFunc) {
            recoverMemoryFunc();
            allocation = this->GetPageAllocator()->AllocPagesForBytes(allocBytes);
        }
        if (allocation == nullptr) {
            return nullptr;
        }
    }
    BigBlock *blockp = reinterpret_cast<BigBlock *>(allocation->GetAddress());
    blockp->allocation = allocation;
    blockp->nbytes = allocation->GetSize() - sizeof(BigBlock);
    blockp->currentByte = 0;

    return (blockp);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::FullReset() {
    BigBlock *initBlock = this->bigBlocks;
    if (initBlock != nullptr) {
        this->bigBlocks = initBlock->nextBigBlock;
    }
    Clear();
    if (initBlock != nullptr) {
        this->blockState = 1;
        initBlock->currentByte = 0;
        SetCacheBlock(initBlock);
    }
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::ReleaseMemory() {
    ReleasePageMemory();
    ReleaseHeapMemory();
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::ReleasePageMemory() {
    pageAllocator->SuspendIdleDecommit();
    BigBlock *blockp = bigBlocks;
    while (blockp != NULL) {
        PageAllocation *allocation = blockp->allocation;
        blockp = blockp->nextBigBlock;
        GetPageAllocator()->ReleaseAllocationNoSuspend(allocation);
    }

    blockp = fullBlocks;
    while (blockp != NULL) {
        PageAllocation *allocation = blockp->allocation;
        blockp = blockp->nextBigBlock;
        GetPageAllocator()->ReleaseAllocationNoSuspend(allocation);
    }

    pageAllocator->ResumeIdleDecommit();
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::ReleaseHeapMemory() {
    ArenaMemoryBlock *memoryBlock = this->mallocBlocks;
    while (memoryBlock != nullptr) {
        ArenaMemoryBlock *next = memoryBlock->next;
        HeapDeleteArray(memoryBlock->nbytes + sizeof(ArenaMemoryBlock), reinterpret_cast<char *>(memoryBlock));
        memoryBlock = next;
    }
}

template char *Memory::ArenaAllocatorBase<InPlaceFreeListPolicy, 0, 0, 0>::AllocInternal(size_t requestedBytes);

// otherwise duplicate instantination of AllocInternal Error
template char *Memory::ArenaAllocatorBase<InPlaceFreeListPolicy, 3, 0, 0>::AllocInternal(size_t requestedBytes);

template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment,
          size_t MaxObjectSize>
size_t
ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::GetAlignedSize(
    size_t size) {
    return AllocSizeMath::Align(size, ArenaAllocatorBase::ObjectAlignment);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
char *Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                 MaxObjectSize>::AllocInternal(size_t requestedBytes) {
    Assert(requestedBytes != 0);

    if (MaxObjectSize > 0) {
        Assert(requestedBytes <= MaxObjectSize);
    }

    if (RequireObjectAlignment) {
        Assert(requestedBytes % ObjectAlignment == 0);
    }

    ASSERT_THREAD();

    size_t nbytes;
    if (freeList != nullptr && requestedBytes > 0 && requestedBytes <= ArenaAllocatorBase::MaxSmallObjectSize) {
        // We have checked the size requested, so no integer overflow check
        nbytes = Math::Align(requestedBytes, ArenaAllocator::ObjectAlignment);
        Assert(nbytes <= ArenaAllocator::MaxSmallObjectSize);
        void *freeObject = TFreeListPolicy::Allocate(this->freeList, nbytes);

        if (freeObject != nullptr) {
#ifdef ARENA_MEMORY_VERIFY
            TFreeListPolicy::VerifyFreeObjectIsFreeMemFilled(freeObject, nbytes);
#endif

#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
            this->freeListSize -= nbytes;
#endif

            ArenaMemoryTracking::ReportAllocation(this, freeObject, nbytes);
            return static_cast<char *>(freeObject);
        }
    } else {
        nbytes = AllocSizeMath::Align(requestedBytes, ArenaAllocator::ObjectAlignment);
    }
    // TODO: Support large object free listing
    return ArenaAllocatorBase::RealAllocInlined(nbytes);
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::Free(void *buffer, size_t byteSize) {
    ASSERT_THREAD();
    Assert(byteSize != 0);

    if (MaxObjectSize > 0) {
        Assert(byteSize <= MaxObjectSize);
    }

    if (RequireObjectAlignment) {
        Assert(byteSize % ObjectAlignment == 0);
    }

    // Since we successfully allocated, we shouldn't have integer overflow here
    size_t size = Math::Align(byteSize, ArenaAllocator::ObjectAlignment);
    Assert(size >= byteSize);

    ArenaMemoryTracking::ReportFree(this, buffer, byteSize);

    if (buffer == cacheBlockCurrent - byteSize) {
        cacheBlockCurrent = static_cast<char *>(buffer);
        return;
    } else if (this->pageAllocator->IsClosed()) {
        return;
    } else if (size <= ArenaAllocator::MaxSmallObjectSize) {
        // If we plan to free-list this object, we must prepare (typically, debug pattern fill) its memory here, in case
        // we fail to allocate the free list because we're out of memory (see below), and we never get to call
        // TFreeListPolicy::Free.
        TFreeListPolicy::PrepareFreeObject(buffer, size);

        if (freeList == nullptr) {
            // Caution: TFreeListPolicy::New may fail silently if we're out of memory.
            freeList = TFreeListPolicy::New(this);

            if (freeList == nullptr) {
                return;
            }
        }

        void **policy = &this->freeList;
#if DBG
        void *delayFreeList;
        if (needsDelayFreeList) {
            delayFreeList =
                reinterpret_cast<FreeObject **>(this->freeList) + (MaxSmallObjectSize >> ObjectAlignmentBitShift);
            policy = &delayFreeList;
        }
#endif
        *policy = TFreeListPolicy::Free(*policy, buffer, size);

#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
        this->freeListSize += size;
#endif

        return;
    }

    // TODO: Free list bigger objects
}

template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
char *
Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment, MaxObjectSize>::Realloc(
    void *buffer, size_t existingBytes, size_t requestedBytes) {
    ASSERT_THREAD();

    if (existingBytes == 0) {
        Assert(buffer == nullptr);
        return AllocInternal(requestedBytes);
    }

    if (MaxObjectSize > 0) {
        Assert(requestedBytes <= MaxObjectSize);
    }

    if (RequireObjectAlignment) {
        Assert(requestedBytes % ObjectAlignment == 0);
    }

    size_t nbytes = AllocSizeMath::Align(requestedBytes, ArenaAllocator::ObjectAlignment);

    // Since we successfully allocated, we shouldn't have integer overflow here
    size_t nbytesExisting = Math::Align(existingBytes, ArenaAllocator::ObjectAlignment);
    Assert(nbytesExisting >= existingBytes);

    if (nbytes == nbytesExisting) {
        return static_cast<char *>(buffer);
    }

    if (nbytes < nbytesExisting) {
        ArenaMemoryTracking::ReportReallocation(this, buffer, nbytesExisting, nbytes);

        Free(static_cast<char *>(buffer) + nbytes, nbytesExisting - nbytes);
        return static_cast<char *>(buffer);
    }

    char *replacementBuf = nullptr;
    if (requestedBytes > 0) {
        replacementBuf = AllocInternal(requestedBytes);
        if (replacementBuf != nullptr) {
            js_memcpy_s(replacementBuf, requestedBytes, buffer, existingBytes);
        }
    }

    if (nbytesExisting > 0) {
        Free(buffer, nbytesExisting);
    }

    return replacementBuf;
}

#if DBG
template <class TFreeListPolicy, size_t ObjectAlignmentBitShiftArg, bool RequireObjectAlignment, size_t MaxObjectSize>
void Memory::ArenaAllocatorBase<TFreeListPolicy, ObjectAlignmentBitShiftArg, RequireObjectAlignment,
                                MaxObjectSize>::MergeDelayFreeList() {
    Assert(needsDelayFreeList);
    TFreeListPolicy::MergeDelayFreeList(freeList);
}
#endif

namespace Memory {
template class ArenaAllocatorBase<InPlaceFreeListPolicy>;
template class ArenaAllocatorBase<StandAloneFreeListPolicy>;
template class ArenaAllocatorBase<InlineCacheFreeListPolicy, InlineCacheAllocatorInfo::ObjectAlignmentBitShift, true, InlineCacheAllocatorInfo::MaxObjectSize>;
}
