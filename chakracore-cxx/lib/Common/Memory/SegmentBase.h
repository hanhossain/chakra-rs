#pragma once
#include "Interface/EnumHelp.h"

namespace Memory {
class SecondaryAllocator;
class PageAllocatorBaseCommon;
class VirtualAllocWrapper;

class SegmentBaseCommon {
    // Disable create instance of PageAllocatorBaseCommon directly
protected:
    SegmentBaseCommon(PageAllocatorBaseCommon *allocator);

    ~SegmentBaseCommon() {}

protected:
    PageAllocatorBaseCommon *allocator;

public:
    bool IsInPreReservedHeapPageAllocator() const;
};

/*
 * A segment is a collection of pages. A page corresponds to the concept of an
 * OS memory page. Segments allocate memory using the OS VirtualAlloc call.
 * It'll allocate the pageCount * page size number of bytes, the latter being
 * a system-wide constant.
 */
template <typename TVirtualAlloc>
class SegmentBase : public SegmentBaseCommon {
    PREVENT_STANDALONE_HEAPINSTANCE();

public:
    SegmentBase(PageAllocatorBase<TVirtualAlloc> *allocator, size_t pageCount, bool enableWriteBarrier);
    ~SegmentBase();

    size_t GetPageCount() const;

    // Some pages are reserved upfront for secondary allocations
    // which are done by a secondary allocator as opposed to the PageAllocator
    size_t GetAvailablePageCount() const;
    char *GetSecondaryAllocStartAddress() const;
    uint GetSecondaryAllocSize() const;
    uint GetSecondaryAllocPageCount() const;
    char *GetAddress() const;
    char *GetEndAddress() const;
    bool CanAllocSecondary();
    PageAllocatorBase<TVirtualAlloc> *GetAllocator() const;
    bool Initialize(uint32_t allocFlags, bool excludeGuardPages);

#if DBG
    bool IsPageSegment() const;
#endif

    bool IsInSegment(void *address) const;
    bool IsInCustomHeapAllocator() const;
    SecondaryAllocator *GetSecondaryAllocator() const;
    bool IsWriteBarrierAllowed() const;
    bool IsWriteBarrierEnabled() const;

protected:
    static constexpr uint VirtualAllocThreshold =
        1048576; // 1MB As per spec : when we cross this threshold of bytes, we should add guard pages
    static constexpr uint maxGuardPages = 15;
    static constexpr uint minGuardPages = 1;

    SecondaryAllocator *secondaryAllocator;
    char *address;
    size_t segmentPageCount;
    uint trailingGuardPageCount;
    uint leadingGuardPageCount;
    uint secondaryAllocPageCount;

    bool isWriteBarrierAllowed : 1;
    bool isWriteBarrierEnabled : 1;
#if DBG
    bool isPageSegment : 1;
#endif
};
} // namespace Memory
