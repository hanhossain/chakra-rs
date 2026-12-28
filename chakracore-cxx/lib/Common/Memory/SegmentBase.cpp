#include "SegmentBase.h"

#include "SecondaryAllocator.h"
#include "VirtualAllocWrapper.h"

namespace Memory {
SegmentBaseCommon::SegmentBaseCommon(PageAllocatorBaseCommon *allocator) : allocator(allocator) {}

bool SegmentBaseCommon::IsInPreReservedHeapPageAllocator() const {
#if ENABLE_NATIVE_CODEGEN
    return allocator->GetAllocatorType() == PageAllocatorBaseCommon::AllocatorType::PreReservedVirtualAlloc
#else
    return false
#endif
        ;
}

template <typename T>
SegmentBase<T>::SegmentBase(PageAllocatorBase<T> *allocator, size_t pageCount, bool enableWriteBarrier)
    : SegmentBaseCommon(allocator), address(nullptr), trailingGuardPageCount(0), leadingGuardPageCount(0),
      secondaryAllocPageCount(allocator->secondaryAllocPageCount), secondaryAllocator(nullptr),
      isWriteBarrierAllowed(false), isWriteBarrierEnabled(enableWriteBarrier)
#if DBG
      ,
      isPageSegment(false)
#endif // DBG
{
    this->segmentPageCount = pageCount + secondaryAllocPageCount;
}

template <typename T>
SegmentBase<T>::~SegmentBase() {
    Assert(this->allocator != nullptr);

    // Cleanup secondaryAllocator before releasing pages so the destructor
    // still has access to segment memory.
    if (this->secondaryAllocator) {
        this->secondaryAllocator->Delete();
        this->secondaryAllocator = nullptr;
    }

    if (this->address) {
        char *originalAddress = this->address - (leadingGuardPageCount * AutoSystemInfo::PageSize);
        GetAllocator()->GetVirtualAllocator()->Free(originalAddress, GetPageCount() * AutoSystemInfo::PageSize,
                                                    MEM_RELEASE);
        GetAllocator()->ReportFree(this->segmentPageCount *
                                   AutoSystemInfo::PageSize); // Note: We reported the guard pages free when we
                                                              // decommitted them during segment initialization
        RecyclerWriteBarrierManager::OnSegmentFree(this->address, this->segmentPageCount);
    }
}

template <typename TVirtualAlloc>
size_t SegmentBase<TVirtualAlloc>::GetPageCount() const {
    return segmentPageCount;
}

template <typename TVirtualAlloc>
size_t SegmentBase<TVirtualAlloc>::GetAvailablePageCount() const {
    return segmentPageCount - secondaryAllocPageCount;
}

template <typename TVirtualAlloc>
char *SegmentBase<TVirtualAlloc>::GetSecondaryAllocStartAddress() const {
    return (this->address + GetAvailablePageCount() * AutoSystemInfo::PageSize);
}

template <typename TVirtualAlloc>
uint SegmentBase<TVirtualAlloc>::GetSecondaryAllocSize() const {
    return this->secondaryAllocPageCount * AutoSystemInfo::PageSize;
}

template <typename TVirtualAlloc>
uint SegmentBase<TVirtualAlloc>::GetSecondaryAllocPageCount() const {
    return this->secondaryAllocPageCount;
}

template <typename TVirtualAlloc>
char *SegmentBase<TVirtualAlloc>::GetAddress() const {
    return address;
}

template <typename TVirtualAlloc>
char *SegmentBase<TVirtualAlloc>::GetEndAddress() const {
    return GetSecondaryAllocStartAddress();
}

template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::CanAllocSecondary() {
    Assert(secondaryAllocator);
    return secondaryAllocator->CanAllocate();
}

template <typename TVirtualAlloc>
PageAllocatorBase<TVirtualAlloc> *SegmentBase<TVirtualAlloc>::GetAllocator() const {
    return static_cast<PageAllocatorBase<TVirtualAlloc> *>(allocator);
}

template <typename T>
bool SegmentBase<T>::Initialize(uint32_t allocFlags, bool excludeGuardPages) {
    Assert(this->address == nullptr);
    char *originalAddress = nullptr;
    bool addGuardPages = false;
    if (!excludeGuardPages) {
        addGuardPages = (this->segmentPageCount * AutoSystemInfo::PageSize) > VirtualAllocThreshold;
#if DEBUG
        addGuardPages = addGuardPages || Js::Configuration::Global.flags.ForceGuardPages;
#endif
        if (addGuardPages) {
            unsigned int randomNumber = static_cast<unsigned int>(Math::Rand());
            this->leadingGuardPageCount = randomNumber % maxGuardPages + minGuardPages;
            this->trailingGuardPageCount = minGuardPages;
        }
    }

    // We can only allocate with this granularity using VirtualAlloc
    size_t totalPages = Math::Align<size_t>(this->segmentPageCount + leadingGuardPageCount + trailingGuardPageCount,
                                            AutoSystemInfo::Data.GetAllocationGranularityPageCount());
    this->segmentPageCount = totalPages - (leadingGuardPageCount + trailingGuardPageCount);

    if (!this->GetAllocator()->RequestAlloc(totalPages * AutoSystemInfo::PageSize)) {
        return false;
    }

    this->address = static_cast<char *>(GetAllocator()->GetVirtualAllocator()->AllocPages(
        NULL, totalPages, MEM_RESERVE | allocFlags, PAGE_READWRITE, this->IsInCustomHeapAllocator()));

    if (this->address == nullptr) {
        this->GetAllocator()->ReportFailure(totalPages * AutoSystemInfo::PageSize);
        return false;
    }

    Assert((reinterpret_cast<size_t>(this->address) % (64 * 1024)) == 0);

    originalAddress = this->address;
    bool committed = (allocFlags & MEM_COMMIT) != 0;
    if (addGuardPages) {
#if DBG_DUMP
        if (Js::Configuration::Global.flags.PrintGuardPageBounds) {
            Output::Print(u"Number of Leading Guard Pages: %d\n", leadingGuardPageCount);
            Output::Print(u"Starting address of Leading Guard Pages: 0x%p\n", address);
            Output::Print(u"Offset of Segment Start address: 0x%p\n", this->address + (leadingGuardPageCount * AutoSystemInfo::PageSize));
            Output::Print(u"Starting address of Trailing Guard Pages: 0x%p\n", address + ((leadingGuardPageCount + this->segmentPageCount) * AutoSystemInfo::PageSize));
        }
#endif
        if (committed) {
            GetAllocator()->GetVirtualAllocator()->Free(address, leadingGuardPageCount * AutoSystemInfo::PageSize,
                                                        MEM_DECOMMIT);

            GetAllocator()->GetVirtualAllocator()->Free(
                address + ((leadingGuardPageCount + this->segmentPageCount) * AutoSystemInfo::PageSize),
                trailingGuardPageCount * AutoSystemInfo::PageSize, MEM_DECOMMIT);
        }
        this->GetAllocator()->ReportFree((leadingGuardPageCount + trailingGuardPageCount) * AutoSystemInfo::PageSize);

        this->address = this->address + (leadingGuardPageCount * AutoSystemInfo::PageSize);
    }

    if (!GetAllocator()->CreateSecondaryAllocator(this, committed, &this->secondaryAllocator)) {
        GetAllocator()->GetVirtualAllocator()->Free(originalAddress, GetPageCount() * AutoSystemInfo::PageSize,
                                                    MEM_RELEASE);
        this->GetAllocator()->ReportFailure(GetPageCount() * AutoSystemInfo::PageSize);
        this->address = nullptr;
        return false;
    }

    bool registerBarrierResult = RecyclerWriteBarrierManager::OnSegmentAlloc(this->address, this->segmentPageCount);

    if (!registerBarrierResult) {
        GetAllocator()->GetVirtualAllocator()->Free(originalAddress, GetPageCount() * AutoSystemInfo::PageSize,
                                                    MEM_RELEASE);
        this->GetAllocator()->ReportFailure(GetPageCount() * AutoSystemInfo::PageSize);
        this->address = nullptr;
        return false;
    }

    this->isWriteBarrierAllowed = true;
    return true;
}

#if DBG
template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::IsPageSegment() const {
    return isPageSegment;
}
#endif

template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::IsInSegment(void *address) const {
    void *start = static_cast<void *>(GetAddress());
    void *end = static_cast<void *>(GetEndAddress());
    return (address >= start && address < end);
}

template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::IsInCustomHeapAllocator() const {
    return this->GetAllocator()->type == PageAllocatorType::PageAllocatorType_CustomHeap;
}

template <typename TVirtualAlloc>
SecondaryAllocator *SegmentBase<TVirtualAlloc>::GetSecondaryAllocator() const {
    return secondaryAllocator;
}

template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::IsWriteBarrierAllowed() const {
    return isWriteBarrierAllowed;
}

template <typename TVirtualAlloc>
bool SegmentBase<TVirtualAlloc>::IsWriteBarrierEnabled() const {
    return this->isWriteBarrierEnabled;
}

template class SegmentBase<VirtualAllocWrapper>;
#if ENABLE_NATIVE_CODEGEN
template class SegmentBase<PreReservedVirtualAllocWrapper>;
#endif
} // namespace Memory
