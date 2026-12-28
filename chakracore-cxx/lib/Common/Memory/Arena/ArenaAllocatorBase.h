#pragma once
#include "Memory/Allocator.h"
#include "Memory/Arena/ArenaData.h"
#include "Memory/RecyclerPointers.h"

#include <cstddef>
namespace Memory {
// Implements most of memory management operations over ArenaData.
// The TFreeListPolicy handles free-listing for "small objects". There
// is no support for free-listing for "large objects".
// Some data structures such as jmp_buf expect to be 16 byte aligned on AMD64.
template <class TFreeListPolicy, std::size_t ObjectAlignmentBitShiftArg = 4, bool RequireObjectAlignment = false,
          size_t MaxObjectSize = 0>
class ArenaAllocatorBase : public Allocator, public ArenaData {
private:
    // cacheBlockEnd may be the start address of actual GC memory, tag it to
    // avoid GC false positive
    TaggedPointer<char> cacheBlockEnd;

    size_t largestHole;
    uint blockState; // 0 = no block, 1 = one big block, other more then one big block or have malloc blocks

#if DBG
    bool needsDelayFreeList;
#endif

public:
    static constexpr size_t ObjectAlignmentBitShift = ObjectAlignmentBitShiftArg;
    static constexpr size_t ObjectAlignment = 1 << ObjectAlignmentBitShift;
    static constexpr size_t ObjectAlignmentMask = ObjectAlignment - 1;
    static constexpr bool FakeZeroLengthArray = true;
    static constexpr size_t MaxSmallObjectSize = 1024;

    ArenaAllocatorBase(char16_t const *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                       void (*recoverMemoryFunc)());
    ArenaAllocatorBase(char16_t const *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)());
    ~ArenaAllocatorBase();

    ArenaAllocatorBase(const ArenaAllocatorBase &other) = delete;
    ArenaAllocatorBase(ArenaAllocatorBase &&other) noexcept;
    ArenaAllocatorBase &operator=(const ArenaAllocatorBase &other) = delete;
    ArenaAllocatorBase &operator=(ArenaAllocatorBase &&other) noexcept;

    void Reset();

    void Clear();

    size_t AllocatedSize(); // amount of memory allocated
    size_t Size(); // amount of allocated memory is used.
    size_t FreeListSize() const;
    static size_t GetAlignedSize(size_t size);

    char *AllocInternal(size_t requestedBytes);
    char *Realloc(void *buffer, size_t existingBytes, size_t requestedBytes);
    void Free(void *buffer, size_t byteSize);
#if DBG
    bool HasDelayFreeList() const { return needsDelayFreeList; }
    void SetNeedsDelayFreeList() { needsDelayFreeList = true; }
    void MergeDelayFreeList();
#endif

protected:
    char *RealAlloc(size_t nbytes);
    char *RealAllocInlined(size_t nbytes);

private:
    static size_t AllocatedSize(ArenaMemoryBlock *blockList);
    static size_t Size(BigBlock *blockList);
    void FullReset();
    void SetCacheBlock(BigBlock *cacheBlock);
    template <bool DoRecoverMemory>
    char *AllocFromHeap(size_t nbytes);
    void ReleaseMemory();
    void ReleasePageMemory();
    void ReleaseHeapMemory();
    char *SnailAlloc(size_t nbytes);
    BigBlock *AddBigBlock(size_t pages);

#ifdef ARENA_ALLOCATOR_FREE_LIST_SIZE
    size_t freeListSize;
#endif
    void *freeList;
};
} // namespace Memory
