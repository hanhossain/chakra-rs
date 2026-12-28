#pragma once
#include "HeapPageAllocator.h"

namespace Memory {
#if ENABLE_NATIVE_CODEGEN
class PreReservedVirtualAllocWrapper;
#endif

/*
 * A Page Allocation is an allocation made by a page allocator
 * This has a base address, and tracks the number of pages that
 * were allocated from the segment
 */
class PageAllocation {
public:
    char *GetAddress() const {
        return const_cast<char *>(reinterpret_cast<const char *>(this)) + sizeof(PageAllocation);
    }

    size_t GetSize() const { return pageCount * AutoSystemInfo::PageSize - sizeof(PageAllocation); }

    size_t GetPageCount() const { return pageCount; }

    void *GetSegment() const { return segment; }

private:
    size_t pageCount;
    void *segment;

    friend class PageAllocatorBase<VirtualAllocWrapper>;
#if ENABLE_NATIVE_CODEGEN
    friend class PageAllocatorBase<PreReservedVirtualAllocWrapper>;
#endif
    friend class HeapPageAllocator<VirtualAllocWrapper>;
};
} // namespace Memory
