#include "PagePool.h"

#include "PageAllocatorBase.h"

namespace Memory {

PagePoolPage *PagePoolPage::New(PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, bool isReserved) {
    PageSegmentBase<VirtualAllocWrapper> *pageSegment;
    PagePoolPage *newPage = reinterpret_cast<PagePoolPage *>(pageAllocator->AllocPages(1, &pageSegment));
    if (newPage == nullptr) {
        return nullptr;
    }

    newPage->pageAllocator = pageAllocator;
    newPage->pageSegment = pageSegment;
    newPage->isReserved = isReserved;

    return newPage;
}

void PagePoolPage::Free() { this->pageAllocator->ReleasePages(this, 1, this->pageSegment); }

bool PagePoolPage::IsReserved() const { return isReserved; }
} // namespace Memory
