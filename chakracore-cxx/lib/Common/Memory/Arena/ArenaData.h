#pragma once

namespace Memory {
struct BigBlock;
struct ArenaMemoryBlock;

template <typename TVirtualAlloc, typename TSegment, typename TPageSegment>
class PageAllocatorBase;
class VirtualAllocWrapper;
template <typename TVirtualAlloc>
class SegmentBase;
template<typename TVirtualAlloc>
class PageSegmentBase;
typedef PageAllocatorBase<VirtualAllocWrapper, SegmentBase<VirtualAllocWrapper>, PageSegmentBase<VirtualAllocWrapper>>
    PageAllocator;

// Basic data layout of arena allocators. This data should be all that is needed
// to perform operations that traverse all allocated memory in the arena:
// the recycler used this to mark through registered arenas and inline cache
// allocator uses this to zero out allocated memory.
class ArenaData {
protected:
    ArenaData(PageAllocator *pageAllocator);

public:
    ArenaData(const ArenaData &other) = delete;
    ArenaData(ArenaData &&other) noexcept;

    ArenaData &operator=(const ArenaData &other) = delete;
    ArenaData &operator=(ArenaData &&other) noexcept;

protected:
    BigBlock *bigBlocks;
    BigBlock *fullBlocks;
    ArenaMemoryBlock *mallocBlocks;
    PageAllocator *pageAllocator;
    char *cacheBlockCurrent;
    bool lockBlockList;

public:
    BigBlock *GetBigBlocks(bool background) const;
    BigBlock *GetFullBlocks() const;
    ArenaMemoryBlock *GetMemoryBlocks() const;
    PageAllocator *GetPageAllocator() const;

    bool IsBlockListLocked() const;
    void SetLockBlockList(bool lock);

protected:
    void UpdateCacheBlock() const;
};
} // namespace Memory
