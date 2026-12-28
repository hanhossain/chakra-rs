#include "PageSegmentBase.h"

#include "SecondaryAllocator.h"
#include "VirtualAllocWrapper.h"

namespace Memory {
template <typename T>
PageSegmentBase<T>::PageSegmentBase(PageAllocatorBase<T> *allocator, bool committed, bool allocated,
                                    bool enableWriteBarrier)
    : SegmentBase<T>(allocator, allocator->maxAllocPageCount, enableWriteBarrier), decommitPageCount(0) {
#if DBG
    this->isPageSegment = true;
#endif // DBG
    Assert(this->segmentPageCount == allocator->maxAllocPageCount + allocator->secondaryAllocPageCount);

    uint maxPageCount = GetMaxPageCount();

    if (committed) {
        Assert(!allocated);
        this->freePageCount = this->GetAvailablePageCount();
        this->SetRangeInFreePagesBitVector(0, this->freePageCount);
        if (this->freePageCount != maxPageCount) {
            this->ClearRangeInFreePagesBitVector(this->freePageCount, (maxPageCount - this->freePageCount));
        }

        Assert(this->GetCountOfFreePages() == this->freePageCount);
    } else {
        this->freePageCount = 0;
        this->ClearAllInFreePagesBitVector();
        if (!allocated) {
            this->decommitPageCount = this->GetAvailablePageCount();
            this->SetRangeInDecommitPagesBitVector(0, this->decommitPageCount);

            if (this->decommitPageCount != maxPageCount) {
                this->ClearRangeInDecommitPagesBitVector(this->decommitPageCount,
                                                         (maxPageCount - this->decommitPageCount));
            }
        }
    }
}

template <typename T>
PageSegmentBase<T>::PageSegmentBase(PageAllocatorBase<T> *allocator, void *address, uint pageCount, uint committedCount,
                                    bool enableWriteBarrier)
    : SegmentBase<T>(allocator, allocator->maxAllocPageCount, enableWriteBarrier), decommitPageCount(0),
      freePageCount(0) {
#if DBG
    this->isPageSegment = true;
#endif // DBG
    this->address = static_cast<char *>(address);
    this->segmentPageCount = pageCount;
}

#ifdef PAGEALLOCATOR_PROTECT_FREEPAGE
template <typename T>
bool PageSegmentBase<T>::Initialize(uint32_t allocFlags, bool excludeGuardPages) {
    Assert(freePageCount + this->GetAllocator()->secondaryAllocPageCount == this->segmentPageCount ||
           freePageCount == 0);
    if (Base::Initialize(allocFlags, excludeGuardPages)) {
        if (freePageCount != 0) {
            uint32_t oldProtect;
            BOOL vpresult = VirtualProtect(this->address, this->GetAvailablePageCount() * AutoSystemInfo::PageSize,
                                           PAGE_NOACCESS, &oldProtect);
            if (vpresult == FALSE) {
                Assert(UNREACHED);
                return false;
            }
            Assert(oldProtect == PAGE_READWRITE);
        }
        return true;
    }
    return false;
}
#endif

template <typename TVirtualAlloc>
uint PageSegmentBase<TVirtualAlloc>::GetFreePageCount() const {
    return freePageCount;
}

template <typename TVirtualAlloc>
uint PageSegmentBase<TVirtualAlloc>::GetAvailablePageCount() const {
    size_t availablePageCount = Base::GetAvailablePageCount();
    Assert(availablePageCount < std::numeric_limits<uint32_t>::max());
    return static_cast<uint>(availablePageCount);
}

template <typename T>
void PageSegmentBase<T>::Prime() {
#ifndef PAGEALLOCATOR_PROTECT_FREEPAGE
    for (uint i = 0; i < this->GetAvailablePageCount(); i++) {
        this->address[i * AutoSystemInfo::PageSize] = 0;
    }
#endif
}

template <typename TVirtualAlloc>
uint PageSegmentBase<TVirtualAlloc>::GetDecommitPageCount() const {
    return decommitPageCount;
}

template <typename T>
bool PageSegmentBase<T>::IsAllocationPageAligned(char *address, size_t pageCount, uint *nextIndex) {
    // Require that allocations are aligned at a boundary
    // corresponding to the page count
    // REVIEW: This might actually lead to additional address space fragmentation
    // because of the leading guard pages feature in the page allocator
    // We can restrict the guard pages to be an even number to improve the chances
    // of having the first allocation be aligned but that reduces the effectiveness
    // of having a random number of guard pages
    uintptr_t mask = (pageCount * AutoSystemInfo::PageSize) - 1;
    if ((reinterpret_cast<uintptr_t>(address) & mask) == 0) {
        return true;
    }

    if (nextIndex != nullptr) {
        *nextIndex = static_cast<uint>((reinterpret_cast<uintptr_t>(address) % (mask + 1)) / AutoSystemInfo::PageSize);
    }

    return false;
}

template <typename T>
template <bool notPageAligned>
char *PageSegmentBase<T>::AllocPages(uint pageCount) {
    Assert(freePageCount != 0);
    Assert(freePageCount == this->GetCountOfFreePages());
    if (freePageCount < pageCount) {
        return nullptr;
    }
    Assert(!IsFull());

    uint index = this->GetNextBitInFreePagesBitVector(0);
    while (index != -1) {
        Assert(index < this->GetAllocator()->GetMaxAllocPageCount());

        if (GetAvailablePageCount() - index < pageCount) {
            break;
        }
        if (pageCount == 1 || this->TestRangeInFreePagesBitVector(index, pageCount)) {
            char *allocAddress = this->address + index * AutoSystemInfo::PageSize;

            if (pageCount > 1 && !notPageAligned) {
                uint nextIndex = 0;
                if (!IsAllocationPageAligned(allocAddress, pageCount, &nextIndex)) {
                    if (index + nextIndex >= this->GetAllocator()->GetMaxAllocPageCount()) {
                        return nullptr;
                    }
                    index = this->freePages.GetNextBit(index + nextIndex);
                    continue;
                }
            }

            this->ClearRangeInFreePagesBitVector(index, pageCount);
            freePageCount -= pageCount;
            Assert(freePageCount == this->GetCountOfFreePages());

#ifdef PAGEALLOCATOR_PROTECT_FREEPAGE
            uint32_t oldProtect;
            BOOL vpresult =
                VirtualProtect(allocAddress, pageCount * AutoSystemInfo::PageSize, PAGE_READWRITE, &oldProtect);
            if (vpresult == FALSE) {
                Assert(UNREACHED);
                return nullptr;
            }
            Assert(oldProtect == PAGE_NOACCESS);
#endif
            return allocAddress;
        }
        index = this->GetNextBitInFreePagesBitVector(index + 1);
    }
    return nullptr;
}

template <typename TVirtualAlloc>
template <typename T, bool notPageAligned>
char *PageSegmentBase<TVirtualAlloc>::AllocDecommitPages(uint pageCount, T freePages, T decommitPages) {
    Assert(freePageCount == this->GetCountOfFreePages());
    Assert(decommitPageCount == this->GetCountOfDecommitPages());
    Assert(decommitPageCount != 0);
    if (freePageCount + decommitPageCount < pageCount) {
        return nullptr;
    }
    Assert(this->secondaryAllocator == nullptr || this->secondaryAllocator->CanAllocate());

    T freeAndDecommitPages = freePages;

    freeAndDecommitPages.Or(&decommitPages);

    uint oldFreePageCount = freePageCount;
    uint index = freeAndDecommitPages.GetNextBit(0);
    while (index != -1) {
        Assert(index < this->GetAllocator()->GetMaxAllocPageCount());

        if (GetAvailablePageCount() - index < pageCount) {
            break;
        }
        if (pageCount == 1 || freeAndDecommitPages.TestRange(index, pageCount)) {
            char *pages = this->address + index * AutoSystemInfo::PageSize;

            if (!notPageAligned) {
                uint nextIndex = 0;
                if (!IsAllocationPageAligned(pages, pageCount, &nextIndex)) {
                    if (index + nextIndex >= this->GetAllocator()->GetMaxAllocPageCount()) {
                        return nullptr;
                    }
                    index = freeAndDecommitPages.GetNextBit(index + nextIndex);
                    continue;
                }
            }

            void *ret = this->GetAllocator()->GetVirtualAllocator()->AllocPages(
                pages, pageCount, MEM_COMMIT, PAGE_READWRITE, this->IsInCustomHeapAllocator());
            if (ret != nullptr) {
                Assert(ret == pages);

                this->ClearRangeInFreePagesBitVector(index, pageCount);
                this->ClearRangeInDecommitPagesBitVector(index, pageCount);

                uint newFreePageCount = this->GetCountOfFreePages();
                freePageCount = freePageCount - oldFreePageCount + newFreePageCount;
                decommitPageCount -= pageCount - (oldFreePageCount - newFreePageCount);

                Assert(freePageCount == this->GetCountOfFreePages());
                Assert(decommitPageCount == this->GetCountOfDecommitPages());

                return pages;
            } else if (pageCount == 1) {
                // if we failed to commit one page, we should just give up.
                return nullptr;
            }
        }
        index = freeAndDecommitPages.GetNextBit(index + 1);
    }

    return nullptr;
}

template <typename T>
void PageSegmentBase<T>::ReleasePages(void *address, uint pageCount) {
    Assert(address >= this->address);
    Assert(pageCount <= this->GetAllocator()->maxAllocPageCount);
    Assert(static_cast<uint>(static_cast<char *>(address) - this->address) <=
           (this->GetAllocator()->maxAllocPageCount - pageCount) * AutoSystemInfo::PageSize);
    Assert(!IsFreeOrDecommitted(address, pageCount));

    uint base = this->GetBitRangeBase(address);
    this->SetRangeInFreePagesBitVector(base, pageCount);
    this->freePageCount += pageCount;
    Assert(freePageCount == this->GetCountOfFreePages());

#ifdef PAGEALLOCATOR_PROTECT_FREEPAGE
    uint32_t oldProtect;
    BOOL vpresult = VirtualProtect(address, pageCount * AutoSystemInfo::PageSize, PAGE_NOACCESS, &oldProtect);
    Assert(vpresult != FALSE);
    Assert(oldProtect == PAGE_READWRITE);
#endif
}

template <typename T>
template <bool onlyUpdateState>
void PageSegmentBase<T>::DecommitPages(void *address, uint pageCount) {
    Assert(address >= this->address);
    Assert(pageCount <= this->GetAllocator()->maxAllocPageCount);
    Assert(static_cast<uint>(static_cast<char *>(address) - this->address) <=
           (this->GetAllocator()->maxAllocPageCount - pageCount) * AutoSystemInfo::PageSize);

    Assert(!IsFreeOrDecommitted(address, pageCount));
    uint base = this->GetBitRangeBase(address);

    this->SetRangeInDecommitPagesBitVector(base, pageCount);
    this->decommitPageCount += pageCount;

    if (!onlyUpdateState) {
#pragma warning(suppress : 6250)
        this->GetAllocator()->GetVirtualAllocator()->Free(address, pageCount * AutoSystemInfo::PageSize, MEM_DECOMMIT);
    }

    Assert(decommitPageCount == this->GetCountOfDecommitPages());
}

template <typename T>
void PageSegmentBase<T>::DecommitFreePagesInternal(uint index, uint pageCount) {
    Assert(pageCount > 0 && (index + pageCount) <= this->GetAvailablePageCount());
    this->ClearRangeInFreePagesBitVector(index, pageCount);
    this->SetRangeInDecommitPagesBitVector(index, pageCount);

    char *currentAddress = this->address + (index * AutoSystemInfo::PageSize);
#pragma warning(suppress : 6250)
    this->GetAllocator()->GetVirtualAllocator()->Free(currentAddress, pageCount * AutoSystemInfo::PageSize,
                                                      MEM_DECOMMIT);
}

template <typename TVirtualAlloc>
uint PageSegmentBase<TVirtualAlloc>::GetBitRangeBase(void *address) const {
    uint base = ((uint)(((char *)address) - this->address)) / AutoSystemInfo::PageSize;
    return base;
}

template <typename T>
size_t PageSegmentBase<T>::DecommitFreePages(size_t pageToDecommit) {
    Assert(pageToDecommit != 0 && this->GetAvailablePageCount() > 0);

    uint startIndex = 0, index = 0, decommitCount = 0;
    do {
        if (!this->TestInFreePagesBitVector(index)) {
            if (startIndex < index) {
                uint pageCount = index - startIndex;
                this->DecommitFreePagesInternal(startIndex, pageCount);
            }
            startIndex = index + 1;
        } else {
            decommitCount++;
        }
    } while (++index < this->GetAvailablePageCount() && decommitCount < pageToDecommit);

    if (startIndex < index) {
        uint pageCount = index - startIndex;
        this->DecommitFreePagesInternal(startIndex, pageCount);
    }

    Assert(decommitCount <= this->freePageCount);
    this->decommitPageCount += decommitCount;
    this->freePageCount -= decommitCount;
    return decommitCount;
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::IsEmpty() const {
    return this->freePageCount == this->GetAvailablePageCount();
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::IsFull() const {
    return (this->freePageCount == 0 && !ShouldBeInDecommittedList()) ||
        (this->secondaryAllocator != nullptr && !this->secondaryAllocator->CanAllocate());
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::IsAllDecommitted() const {
    return this->GetAvailablePageCount() == this->decommitPageCount;
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::ShouldBeInDecommittedList() const {
    return this->decommitPageCount != 0;
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::IsFreeOrDecommitted(void *address, uint pageCount) const {
    Assert(this->IsInSegment(address));

    uint base = GetBitRangeBase(address);
    return this->TestRangeInDecommitPagesBitVector(base, pageCount) ||
        this->TestRangeInFreePagesBitVector(base, pageCount);
}

template <typename TVirtualAlloc>
bool PageSegmentBase<TVirtualAlloc>::IsFreeOrDecommitted(void *address) const {
    Assert(this->IsInSegment(address));

    uint base = GetBitRangeBase(address);
    return this->TestInDecommitPagesBitVector(base) || this->TestInFreePagesBitVector(base);
}

template <typename TVirtualAlloc>
typename PageSegmentBase<TVirtualAlloc>::PageBitVector PageSegmentBase<TVirtualAlloc>::GetUnAllocatedPages() const {
    PageBitVector unallocPages = freePages;
    unallocPages.Or(&decommitPages);
    return unallocPages;
}

template <typename T>
uint PageSegmentBase<T>::GetCountOfFreePages() const {
    return this->freePages.Count();
}

template <typename T>
uint PageSegmentBase<T>::GetNextBitInFreePagesBitVector(uint index) const {
    return this->freePages.GetNextBit(index);
}

template <typename T>
BOOLEAN PageSegmentBase<T>::TestRangeInFreePagesBitVector(uint index, uint pageCount) const {
    return this->freePages.TestRange(index, pageCount);
}

template <typename T>
BOOLEAN PageSegmentBase<T>::TestInFreePagesBitVector(uint index) const {
    return this->freePages.Test(index);
}

template <typename T>
void PageSegmentBase<T>::ClearAllInFreePagesBitVector() {
    return this->freePages.ClearAll();
}

template <typename T>
void PageSegmentBase<T>::ClearRangeInFreePagesBitVector(uint index, uint pageCount) {
    return this->freePages.ClearRange(index, pageCount);
}

template <typename T>
void PageSegmentBase<T>::SetRangeInFreePagesBitVector(uint index, uint pageCount) {
    return this->freePages.SetRange(index, pageCount);
}

template <typename T>
void PageSegmentBase<T>::ClearBitInFreePagesBitVector(uint index) {
    return this->freePages.Clear(index);
}

template <typename T>
BOOLEAN PageSegmentBase<T>::TestInDecommitPagesBitVector(uint index) const {
    return this->decommitPages.Test(index);
}

template <typename T>
BOOLEAN PageSegmentBase<T>::TestRangeInDecommitPagesBitVector(uint index, uint pageCount) const {
    return this->decommitPages.TestRange(index, pageCount);
}

template <typename T>
void PageSegmentBase<T>::SetRangeInDecommitPagesBitVector(uint index, uint pageCount) {
    return this->decommitPages.SetRange(index, pageCount);
}

template <typename T>
void PageSegmentBase<T>::ClearRangeInDecommitPagesBitVector(uint index, uint pageCount) {
    return this->decommitPages.ClearRange(index, pageCount);
}

template <typename T>
uint PageSegmentBase<T>::GetCountOfDecommitPages() const {
    return this->decommitPages.Count();
}

template <typename T>
void PageSegmentBase<T>::SetBitInDecommitPagesBitVector(uint index) {
    this->decommitPages.Set(index);
}

template <typename T>
template <bool noPageAligned>
char *PageSegmentBase<T>::DoAllocDecommitPages(uint pageCount) {
    return this->AllocDecommitPages<PageSegmentBase<T>::PageBitVector, noPageAligned>(pageCount, this->freePages,
                                                                                      this->decommitPages);
}

template <typename T>
uint PageSegmentBase<T>::GetMaxPageCount() {
    return MaxPageCount;
}

template class PageSegmentBase<VirtualAllocWrapper>;
template char *PageSegmentBase<VirtualAllocWrapper>::AllocPages<false>(uint);
template char *PageSegmentBase<VirtualAllocWrapper>::AllocPages<true>(uint);
template void PageSegmentBase<VirtualAllocWrapper>::DecommitPages<false>(void*, unsigned int);
template char *PageSegmentBase<VirtualAllocWrapper>::DoAllocDecommitPages<false>(unsigned int);
template char *PageSegmentBase<VirtualAllocWrapper>::DoAllocDecommitPages<true>(unsigned int);

#if ENABLE_NATIVE_CODEGEN
template class PageSegmentBase<PreReservedVirtualAllocWrapper>;
template char* PageSegmentBase<PreReservedVirtualAllocWrapper>::AllocPages<true>(unsigned int);
template void PageSegmentBase<VirtualAllocWrapper>::DecommitPages<true>(void*, unsigned int);
template void PageSegmentBase<PreReservedVirtualAllocWrapper>::DecommitPages<false>(void*, unsigned int);
template void PageSegmentBase<PreReservedVirtualAllocWrapper>::DecommitPages<true>(void*, unsigned int);
template char* PageSegmentBase<PreReservedVirtualAllocWrapper>::DoAllocDecommitPages<true>(unsigned int);
#endif
} // namespace Memory
