#include "HeapPageAllocator.h"

#include "SecondaryAllocator.h"
#include "VirtualAllocWrapper.h"

#if PDATA_ENABLED
#include "Memory/XDataAllocator.h"
#endif

#if DBG
#define ASSERT_THREAD() AssertMsg(this->ValidThreadAccess(), "Page allocation should only be used by a single thread");
#else
#define ASSERT_THREAD()
#endif

#define UpdateMinimum(dst, src)                                                                                        \
    if (dst > src) {                                                                                                   \
        dst = src;                                                                                                     \
    }

/// Number of pages per page segment (32 pages) reserved for xdata.
static constexpr unsigned int XDATA_RESERVE_PAGE_COUNT = 2;

namespace Memory {
template <typename T>
HeapPageAllocator<T>::HeapPageAllocator(AllocationPolicyManager *policyManager, bool allocXdata, bool excludeGuardPages,
                                        T *virtualAllocator)
    : PageAllocatorBase<T>(policyManager, Js::Configuration::Global.flags, PageAllocatorType_CustomHeap,
                           /*maxFreePageCount*/ 0,
                           /*zeroPages*/ false,
                           /*zeroPageQueue*/ nullptr,
                           /*maxAllocPageCount*/
                           allocXdata ? (Base::DefaultMaxAllocPageCount - XDATA_RESERVE_PAGE_COUNT)
                                      : Base::DefaultMaxAllocPageCount,
                           /*secondaryAllocPageCount=*/allocXdata ? XDATA_RESERVE_PAGE_COUNT : 0,
                           /*stopAllocationOnOutOfMemory*/ false, excludeGuardPages),
      allocXdata(allocXdata) {
    this->InitVirtualAllocator(virtualAllocator);
}

template <typename T>
void HeapPageAllocator<T>::ReleaseDecommitted(void *address, size_t pageCount, void *segmentParam) {
    SegmentBase<T> *segment = static_cast<SegmentBase<T> *>(segmentParam);
    if (pageCount > this->maxAllocPageCount) {
        Assert(address == segment->GetAddress());
        Assert(pageCount == segment->GetAvailablePageCount());
        this->ReleaseDecommittedSegment(segment);
    } else {
        Assert(pageCount <= UINT_MAX);
        this->TrackDecommittedPages(address, static_cast<uint>(pageCount), reinterpret_cast<PageSegmentBase<VirtualAllocWrapper> *>(segment));
    }
}

template <typename T>
void HeapPageAllocator<T>::ReleaseDecommittedSegment(SegmentBase<T> *segment) {
    ASSERT_THREAD();

    this->LogFreeDecommittedSegment(segment);
    this->largeSegments.RemoveElement(&NoThrowNoMemProtectHeapAllocator::Instance, segment);
}

// decommit the page but don't release it
template <typename T>
void HeapPageAllocator<T>::DecommitPages(char *address, size_t pageCount /* = 1 */) {
    Assert(pageCount <= std::numeric_limits<uint32_t>::max());
#pragma prefast(suppress : __WARNING_WIN32UNRELEASEDVADS, "The remainder of the clean-up is done later.");
    this->GetVirtualAllocator()->Free(address, pageCount * AutoSystemInfo::PageSize, MEM_DECOMMIT);
    this->LogFreePages(pageCount);
    this->LogDecommitPages(pageCount);
}

template <typename T>
BOOL HeapPageAllocator<T>::ProtectPages(char *address, size_t pageCount, void *segmentParam,
                                        uint32_t dwVirtualProtectFlags, uint32_t desiredOldProtectFlag) {
    SegmentBase<T> *segment = static_cast<SegmentBase<T> *>(segmentParam);
#if DBG
    Assert(address >= segment->GetAddress());
    Assert((static_cast<uint>(address - segment->GetAddress()) <=
            (segment->GetPageCount() - pageCount) * AutoSystemInfo::PageSize));

    if (this->IsPageSegment(segment)) {
        PageSegmentBase<T> *pageSegment = static_cast<PageSegmentBase<T> *>(segment);
        AssertMsg(pageCount <= std::numeric_limits<uint32_t>::max(),
                  "PageSegment should always be smaller than 4G pages");
        Assert(!pageSegment->IsFreeOrDecommitted(address, static_cast<uint>(pageCount)));
    }
#endif

    // check address alignment, and that the address is in correct range
    if ((reinterpret_cast<uintptr_t>(address) & (AutoSystemInfo::PageSize - 1)) != 0 ||
        address < segment->GetAddress() ||
        (static_cast<uint>(address - segment->GetAddress()) >
         (segment->GetPageCount() - pageCount) * AutoSystemInfo::PageSize)) {
        // OOPJIT TODO: don't bring down the whole JIT process
        CustomHeap_BadPageState_unrecoverable_error(reinterpret_cast<size_t>(this));
        return FALSE;
    }

    MEMORY_BASIC_INFORMATION memBasicInfo;

    // check old protection on all pages about to change, ensure the fidelity
    size_t bytes = VirtualQuery(address, &memBasicInfo, sizeof(memBasicInfo));
    if (bytes == 0 || memBasicInfo.RegionSize < pageCount * AutoSystemInfo::PageSize ||
        desiredOldProtectFlag != memBasicInfo.Protect) {
        CustomHeap_BadPageState_unrecoverable_error(reinterpret_cast<size_t>(this));
        return FALSE;
    }

    uint32_t oldProtect; // this is only for first page
    BOOL retVal = VirtualProtect(address, pageCount * AutoSystemInfo::PageSize, dwVirtualProtectFlags, &oldProtect);
    if (retVal == FALSE) {
        CustomHeap_BadPageState_unrecoverable_error(reinterpret_cast<size_t>(this));
    } else {
        Assert(oldProtect == desiredOldProtectFlag);
    }

    return retVal;
}

template <typename T>
void HeapPageAllocator<T>::TrackDecommittedPages(void *address, uint pageCount, void *segmentParam) {
    PageSegmentBase<T> *segment = static_cast<PageSegmentBase<T> *>(segmentParam);
    ASSERT_THREAD();
    Assert(!this->HasMultiThreadAccess());
    Assert(pageCount <= this->maxAllocPageCount);

    DListBase<PageSegmentBase<T>> *fromSegmentList = this->GetSegmentList(segment);

    // Update the state of the segment with the decommitted pages
    segment->template DecommitPages<true>(address, pageCount);
    // Move the segment to its appropriate list
    this->TransferSegment(segment, fromSegmentList);
}

template <typename T>
bool HeapPageAllocator<T>::AllocSecondary(void *segmentParam, size_t functionStart, uint32_t functionSize,
                                          ushort pdataCount, ushort xdataSize, SecondaryAllocation *allocation) {
    SegmentBase<T> *segment = static_cast<SegmentBase<T> *>(segmentParam);
    Assert(segment->GetSecondaryAllocator());

    bool success;
    if (this->IsPageSegment(segment)) {
        PageSegmentBase<T> *pageSegment = static_cast<PageSegmentBase<T> *>(segment);

        // We should get the segment list BEFORE xdata allocation happens.
        DListBase<PageSegmentBase<T>> *fromSegmentList = this->GetSegmentList(pageSegment);

        success =
            segment->GetSecondaryAllocator()->Alloc(functionStart, functionSize, pdataCount, xdataSize, allocation);

        // If no more XDATA allocations can take place.
        if (success && !pageSegment->CanAllocSecondary() && fromSegmentList != &this->fullSegments) {
            AssertMsg(this->GetSegmentList(pageSegment) == &this->fullSegments,
                      "This segment should now be in the full list if it can't allocate secondary");

            OUTPUT_TRACE(Js::EmitterPhase, u"XDATA Wasted pages:%u\n", pageSegment->GetFreePageCount());
            this->freePageCount -= pageSegment->GetFreePageCount();
            fromSegmentList->MoveElementTo(pageSegment, &this->fullSegments);
#if DBG
            UpdateMinimum(this->debugMinFreePageCount, this->freePageCount);
#endif
        }
    } else {
        // A large segment should always be able to do secondary allocations
        Assert(segment->CanAllocSecondary());
        success =
            segment->GetSecondaryAllocator()->Alloc(functionStart, functionSize, pdataCount, xdataSize, allocation);
    }

#ifdef _M_X64
    // In ARM it's OK to have xdata size be 0
    AssertMsg(allocation->address != nullptr,
              "All segments that cannot allocate xdata should have been already moved to full segments list");
#endif
    return success;
}

template <typename T>
bool HeapPageAllocator<T>::ReleaseSecondary(const SecondaryAllocation &allocation, void *segmentParam) {
    SegmentBase<T> *segment = static_cast<SegmentBase<T> *>(segmentParam);
    Assert(allocation.address != nullptr);
    Assert(segment->GetSecondaryAllocator());

    if (this->IsPageSegment(segment)) {
        PageSegmentBase<T> *pageSegment = static_cast<PageSegmentBase<T> *>(segment);
        auto fromList = this->GetSegmentList(pageSegment);

        pageSegment->GetSecondaryAllocator()->Release(allocation);

        auto toList = this->GetSegmentList(pageSegment);

        if (fromList != toList) {
            OUTPUT_TRACE(Js::EmitterPhase, u"XDATA reclaimed pages:%u\n", pageSegment->GetFreePageCount());
            fromList->MoveElementTo(pageSegment, toList);

            AssertMsg(fromList == &this->fullSegments,
                      "Releasing a secondary allocator should make a state change only if the segment was originally "
                      "in the full list");
            AssertMsg(pageSegment->CanAllocSecondary(), "It should be allocate secondary now");
            this->AddFreePageCount(pageSegment->GetFreePageCount());
            return true;
        }
    } else {
        Assert(segment->CanAllocSecondary());
        segment->GetSecondaryAllocator()->Release(allocation);
    }
    return false;
}

template <typename T>
bool HeapPageAllocator<T>::IsAddressFromAllocator(void *address) {
    typename DListBase<PageSegmentBase<T>>::Iterator segmentsIterator(&this->segments);
    while (segmentsIterator.Next()) {
        if (this->IsAddressInSegment(address, segmentsIterator.Data())) {
            return true;
        }
    }

    typename DListBase<PageSegmentBase<T>>::Iterator fullSegmentsIterator(&this->fullSegments);
    while (fullSegmentsIterator.Next()) {
        if (this->IsAddressInSegment(address, fullSegmentsIterator.Data())) {
            return true;
        }
    }

    typename DListBase<SegmentBase<T>>::Iterator largeSegmentsIterator(&this->largeSegments);
    while (largeSegmentsIterator.Next()) {
        if (this->IsAddressInSegment(address, largeSegmentsIterator.Data())) {
            return true;
        }
    }

    typename DListBase<PageSegmentBase<T>>::Iterator decommitSegmentsIterator(&this->decommitSegments);
    while (decommitSegmentsIterator.Next()) {
        if (this->IsAddressInSegment(address, decommitSegmentsIterator.Data())) {
            return true;
        }
    }

    return false;
}

#if PDATA_ENABLED

template <typename T>
bool HeapPageAllocator<T>::CreateSecondaryAllocator(SegmentBase<T> *segment, bool committed,
                                                    SecondaryAllocator **allocator) {
    Assert(segment->GetAllocator() == this);
    Assert(segment->IsInCustomHeapAllocator());

    // If we are not allocating xdata there is nothing to do

    // ARM might allocate XDATA but not have a reserved region for it (no secondary alloc reserved space)
    if (!allocXdata) {
        Assert(segment->GetSecondaryAllocSize() == 0);
        *allocator = nullptr;
        return true;
    }

    if (!committed && segment->GetSecondaryAllocSize() != 0 &&
        !this->GetVirtualAllocator()->AllocPages(segment->GetSecondaryAllocStartAddress(),
                                                 segment->GetSecondaryAllocPageCount(), MEM_COMMIT, PAGE_READWRITE,
                                                 true)) {
        *allocator = nullptr;
        return false;
    }

    XDataAllocator *secondaryAllocator =
        HeapNewNoThrow(XDataAllocator, reinterpret_cast<uint8_t *>(segment->GetSecondaryAllocStartAddress()),
                       segment->GetSecondaryAllocSize());
    bool success = false;
    if (secondaryAllocator) {
        if (secondaryAllocator->Initialize(reinterpret_cast<uint8_t *>(segment->GetAddress()),
                                           reinterpret_cast<uint8_t *>(segment->GetEndAddress()))) {
            success = true;
        } else {
            HeapDelete(secondaryAllocator);
            secondaryAllocator = nullptr;
        }
    }
    *allocator = secondaryAllocator;
    return success;
}
#endif

template class HeapPageAllocator<VirtualAllocWrapper>;
#if ENABLE_NATIVE_CODEGEN
template class HeapPageAllocator<PreReservedVirtualAllocWrapper>;
#endif
} // namespace Memory
