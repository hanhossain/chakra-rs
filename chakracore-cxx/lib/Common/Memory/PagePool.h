//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// PagePool caches freed pages in a pool for reuse, and more importantly,
// defers freeing them until ReleaseFreePages is called.
// This allows us to free the pages when we know it is multi-thread safe to do so,
// e.g. after all parallel marking is completed.
#pragma once
#include "Memory/PageAllocator.h"

namespace Memory
{
class PagePoolPage
{
private:
    PageAllocatorBase<VirtualAllocWrapper> * pageAllocator;
    PageSegmentBase<VirtualAllocWrapper> *pageSegment;
    bool isReserved;

public:
    static PagePoolPage * New(PageAllocatorBase<VirtualAllocWrapper> * pageAllocator, bool isReserved = false)
    {
        PageSegmentBase<VirtualAllocWrapper> *pageSegment;
        PagePoolPage * newPage = reinterpret_cast<PagePoolPage*>(pageAllocator->AllocPages(1, &pageSegment));
        if (newPage == nullptr)
        {
            return nullptr;
        }

        newPage->pageAllocator = pageAllocator;
        newPage->pageSegment = pageSegment;
        newPage->isReserved = isReserved;

        return newPage;
    }

    void Free()
    {
        this->pageAllocator->ReleasePages(this, 1, this->pageSegment);
    }

    bool IsReserved()
    {
        return isReserved;
    }
};

class PagePool
{
private:
    class PagePoolFreePage : public PagePoolPage
    {
    public:
        PagePoolFreePage * nextFreePage;
    };

    PageAllocatorBase<VirtualAllocWrapper> pageAllocator;
    PagePoolFreePage * freePageList;

    // List of pre-allocated pages that are
    // freed only when the page pool is destroyed
    PagePoolFreePage * reservedPageList;

public:
    PagePool(Js::ConfigFlagsTable& flagsTable) :
        pageAllocator(NULL, flagsTable, PageAllocatorType_GCThread,
            PageAllocatorBase<VirtualAllocWrapper>::DefaultMaxFreePageCount, false,
            nullptr,
            PageAllocatorBase<VirtualAllocWrapper>::DefaultMaxAllocPageCount, 0, true),
        freePageList(nullptr),
        reservedPageList(nullptr)
    {
    }

    void ReservePages(uint reservedPageCount)
    {
        for (uint i = 0; i < reservedPageCount; i++)
        {
            PagePoolPage* page = PagePoolPage::New(&pageAllocator, true);

            if (page == nullptr)
            {
                Js::Throw::OutOfMemory();
            }
            FreeReservedPage(page);
        }
    }

    ~PagePool()
    {
        Assert(freePageList == nullptr);

        if (reservedPageList != nullptr)
        {
            while (reservedPageList != nullptr)
            {
                PagePoolFreePage * page = reservedPageList;
                Assert(page->IsReserved());
                reservedPageList = reservedPageList->nextFreePage;
                page->Free();
            }
        }
    }

    PageAllocatorBase<VirtualAllocWrapper> * GetPageAllocator() { return &this->pageAllocator; }

    PagePoolPage * GetPage(bool useReservedPages = false)
    {
        if (freePageList != nullptr)
        {
            PagePoolPage * page = freePageList;
            freePageList = freePageList->nextFreePage;
            Assert(!page->IsReserved());
            return page;
        }

        if (useReservedPages && reservedPageList != nullptr)
        {
            PagePoolPage * page = reservedPageList;
            reservedPageList = reservedPageList->nextFreePage;
            Assert(page->IsReserved());
            return page;
        }

        return PagePoolPage::New(&pageAllocator);
    }

    void FreePage(PagePoolPage * page)
    {
        PagePoolFreePage * freePage = static_cast<PagePoolFreePage*>(page);
        if (freePage->IsReserved())
        {
            return FreeReservedPage(page);

        }

        freePage->nextFreePage = freePageList;
        freePageList = freePage;
    }

    void ReleaseFreePages()
    {
        while (freePageList != nullptr)
        {
            PagePoolFreePage * page = freePageList;
            Assert(!page->IsReserved());
            freePageList = freePageList->nextFreePage;
            page->Free();
        }
    }

    void Decommit()
    {
        pageAllocator.DecommitNow();
    }

#if DBG
    bool IsEmpty() const { return (freePageList == nullptr); }
#endif

private:
    void FreeReservedPage(PagePoolPage * page)
    {
        Assert(page->IsReserved());
        PagePoolFreePage * freePage = static_cast<PagePoolFreePage*>(page);

        freePage->nextFreePage = reservedPageList;
        reservedPageList = freePage;
    }
 };
}
