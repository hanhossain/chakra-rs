#pragma once
#include "PageAllocatorBaseCommon.h"
#include "DataStructures/DList.h"

namespace Memory {
class SecondaryAllocator;
class PageAllocation;

template <typename TVirtualAlloc>
class SegmentBase;
template<typename TVirtualAlloc>
class PageSegmentBase;

/*
 * This allocator is responsible for allocating and freeing pages. It does
 * so by virtue of allocating segments for groups of pages, and then handing
 * out memory in these segments. It's also responsible for free segments.
 * This class also controls the idle decommit thread, which decommits pages
 * when they're no longer needed
 */
template <typename TVirtualAlloc>
class PageAllocatorBase : public PageAllocatorBaseCommon {
    // Allowing recycler to report external memory allocation.
    friend class HeapInfo;

public:
    static uint const DefaultMaxFreePageCount = 0x400; // 4 MB
    static uint const DefaultLowMaxFreePageCount = 0x100; // 1 MB for low-memory process

    static uint const MinPartialDecommitFreePageCount = 0x1000; // 16 MB

    static uint const DefaultMaxAllocPageCount = 32; // 128K
    static uint const DefaultSecondaryAllocPageCount = 0;

    static size_t GetProcessUsedBytes();

    static size_t GetAndResetMaxUsedBytes();

    // xplat TODO: implement a platform agnostic version of interlocked linked lists
    struct FreePageEntry {
        FreePageEntry *Next;
        PageSegmentBase<TVirtualAlloc> *segment;
        uint pageCount;
    };

    struct BackgroundPageQueue {
        FreePageEntry *bgFreePageList;
        std::recursive_mutex backgroundPageQueueCriticalSection;

#if DBG
        bool isZeroPageQueue;
#endif

        BackgroundPageQueue() : bgFreePageList(nullptr) { DebugOnly(this->isZeroPageQueue = false); }

        FreePageEntry *PopFreePageEntry() {
            std::unique_lock<std::recursive_mutex> autoCS(backgroundPageQueueCriticalSection);
            FreePageEntry *head = bgFreePageList;
            if (head) {
                bgFreePageList = bgFreePageList->Next;
            }
            return head;
        }

        void PushFreePageEntry(FreePageEntry *entry) {
            std::unique_lock<std::recursive_mutex> autoCS(backgroundPageQueueCriticalSection);
            entry->Next = bgFreePageList;
            bgFreePageList = entry;
        }
    };

    struct ZeroPageQueue : BackgroundPageQueue {
        FreePageEntry *pendingZeroPageList;

        ZeroPageQueue() : BackgroundPageQueue(), pendingZeroPageList(nullptr) {
            DebugOnly(this->isZeroPageQueue = true);
        }

        FreePageEntry *PopZeroPageEntry() {
            std::unique_lock<std::recursive_mutex> autoCS(this->backgroundPageQueueCriticalSection);
            FreePageEntry *head = pendingZeroPageList;
            if (head) {
                pendingZeroPageList = pendingZeroPageList->Next;
            }
            return head;
        }

        void PushZeroPageEntry(FreePageEntry *entry) {
            std::unique_lock<std::recursive_mutex> autoCS(this->backgroundPageQueueCriticalSection);
            entry->Next = pendingZeroPageList;
            pendingZeroPageList = entry;
        }

        unsigned short QueryDepth() {
            std::unique_lock<std::recursive_mutex> autoCS(this->backgroundPageQueueCriticalSection);
            FreePageEntry *head = pendingZeroPageList;
            size_t count = 0;
            while (head) {
                head = head->Next;
                count++;
            }
            // If the specified singly linked list contains more than 65535 entries, QueryDepthSList returns the number
            // of entries in the list modulo 65535
            return (unsigned short)(count % 65536);
        }
    };

    PageAllocatorBase(AllocationPolicyManager *policyManager,
                      Js::ConfigFlagsTable &flags = Js::Configuration::Global.flags,
                      PageAllocatorType type = PageAllocatorType_Max, uint maxFreePageCount = DefaultMaxFreePageCount,
                      bool zeroPages = false, BackgroundPageQueue *backgroundPageQueue = nullptr,
                      uint maxAllocPageCount = DefaultMaxAllocPageCount,
                      uint secondaryAllocPageCount = DefaultSecondaryAllocPageCount,
                      bool stopAllocationOnOutOfMemory = false, bool excludeGuardPages = false,
                      bool enableWriteBarrier = false);

    ~PageAllocatorBase();

    bool IsClosed() const { return isClosed; }

    void Close() {
        Assert(!isClosed);
        isClosed = true;
    }

    AllocationPolicyManager *GetAllocationPolicyManager() const { return policyManager; }

    uint GetMaxAllocPageCount();

    // VirtualAllocator APIs
    TVirtualAlloc *GetVirtualAllocator() const;

    PageAllocation *AllocPagesForBytes(size_t requestedBytes);
    PageAllocation *AllocAllocation(size_t pageCount);

    void ReleaseAllocation(PageAllocation *allocation);
    void ReleaseAllocationNoSuspend(PageAllocation *allocation);

    char *Alloc(size_t *pageCount, SegmentBase<TVirtualAlloc> **segment);

    void Release(void *address, size_t pageCount, void *segment);

    char *AllocPages(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);
    char *AllocPagesPageAligned(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);

    void ReleasePages(void *address, uint pageCount, void *pageSegment);
    void BackgroundReleasePages(void *address, uint pageCount, PageSegmentBase<TVirtualAlloc> *pageSegment);
    void MemSetLocal(_In_ void *dst, int val, size_t sizeInBytes);

    // Decommit
    void DecommitNow(bool all = true);
    void SuspendIdleDecommit();
    void ResumeIdleDecommit();

    void StartQueueZeroPage();
    void StopQueueZeroPage();
    void ZeroQueuedPages();
    void BackgroundZeroQueuedPages();
    void FlushBackgroundPages();

    bool DisableAllocationOutOfMemory() const { return disableAllocationOutOfMemory; }

    void ResetDisableAllocationOutOfMemory() { disableAllocationOutOfMemory = false; }

#ifdef RECYCLER_MEMORY_VERIFY
    void EnableVerify() { verifyEnabled = true; }
#endif
#if defined(RECYCLER_NO_PAGE_REUSE) || defined(ARENA_MEMORY_VERIFY)
    bool DisablePageReuse() {
        bool wasDisablePageReuse = disablePageReuse;
        disablePageReuse = true;
        return wasDisablePageReuse;
    }

    bool IsPageReuseDisabled() const { return disablePageReuse; }
#endif

#if DBG
    bool HasZeroQueuedPages() const;

    virtual void SetDisableThreadAccessCheck() { disableThreadAccessCheck = true; }

    virtual void SetEnableThreadAccessCheck() { disableThreadAccessCheck = false; }

    virtual bool IsIdleDecommitPageAllocator() const { return false; }

    virtual bool HasMultiThreadAccess() const { return false; }

    bool ValidThreadAccess() {
        uint32_t currentThreadId = ::GetCurrentThreadId();
        return disableThreadAccessCheck ||
            (this->concurrentThreadId == -1 && this->threadContextHandle == NULL) || // JIT thread after close
            (this->concurrentThreadId != -1 && this->concurrentThreadId == currentThreadId) ||
            this->threadContextHandle == GetCurrentThreadContextId();
    }

    virtual void UpdateThreadContextHandle(ThreadContextId updatedThreadContextHandle) {
        threadContextHandle = updatedThreadContextHandle;
    }

    void SetConcurrentThreadId(uint32_t threadId) { this->concurrentThreadId = threadId; }

    void ClearConcurrentThreadId() { this->concurrentThreadId = (uint32_t)-1; }

    uint32_t GetConcurrentThreadId() { return this->concurrentThreadId; }

    uint32_t HasConcurrentThreadId() { return this->concurrentThreadId != -1; }
#endif

    bool IsWriteWatchEnabled() { return (allocFlags & MEM_WRITE_WATCH) == MEM_WRITE_WATCH; }

#if DBG_DUMP
    char16_t const *debugName;
#endif

protected:
    void InitVirtualAllocator(TVirtualAlloc *virtualAllocator);

    SegmentBase<TVirtualAlloc> *AllocSegment(size_t pageCount);
    void ReleaseSegment(SegmentBase<TVirtualAlloc> *segment);

    template <bool doPageAlign>
    char *AllocInternal(size_t *pageCount, SegmentBase<TVirtualAlloc> **segment);

    template <bool notPageAligned>
    char *SnailAllocPages(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);
    void OnAllocFromNewSegment(uint pageCount, void *pages, SegmentBase<TVirtualAlloc> *segment);

    template <bool notPageAligned>
    char *TryAllocFreePages(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);
    char *TryAllocFromZeroPagesList(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment, BackgroundPageQueue *bgPageQueue,
                                    bool isPendingZeroList);
    char *TryAllocFromZeroPages(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);

    template <bool notPageAligned>
    char *TryAllocDecommittedPages(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);

    DListBase<PageSegmentBase<TVirtualAlloc>> *GetSegmentList(PageSegmentBase<TVirtualAlloc> *segment);
    void TransferSegment(PageSegmentBase<TVirtualAlloc> *segment, DListBase<PageSegmentBase<TVirtualAlloc>> *fromSegmentList);

    void FillAllocPages(void *address, uint pageCount);
    void FillFreePages(void *address, uint pageCount);

    bool IsPageSegment(SegmentBase<TVirtualAlloc> *segment) { return segment->GetAvailablePageCount() <= maxAllocPageCount; }

#if DBG_DUMP
    virtual void DumpStats() const;
#endif
    PageSegmentBase<TVirtualAlloc> *AddPageSegment(DListBase<PageSegmentBase<TVirtualAlloc>> &segmentList);
    static PageSegmentBase<TVirtualAlloc> *AllocPageSegment(DListBase<PageSegmentBase<TVirtualAlloc>> &segmentList,
                                          PageAllocatorBase<TVirtualAlloc> *pageAllocator,
                                          void *address, uint pageCount, uint committedCount, bool enableWriteBarrier);
    static PageSegmentBase<TVirtualAlloc> *AllocPageSegment(DListBase<PageSegmentBase<TVirtualAlloc>> &segmentList,
                                          PageAllocatorBase<TVirtualAlloc> *pageAllocator,
                                          bool committed, bool allocated, bool enableWriteBarrier);

    // Zero Pages
    void AddPageToZeroQueue(void *address, uint pageCount, PageSegmentBase<TVirtualAlloc> *pageSegment);
    bool HasZeroPageQueue() const;

    bool ZeroPages() const { return zeroPages; }

    bool QueueZeroPages() const { return queueZeroPages; }

    FreePageEntry *PopPendingZeroPage();

#if DBG
    void Check();
    bool disableThreadAccessCheck;
#endif

protected:
    // Data
    DListBase<PageSegmentBase<TVirtualAlloc>> segments;
    DListBase<PageSegmentBase<TVirtualAlloc>> fullSegments;
    DListBase<PageSegmentBase<TVirtualAlloc>> emptySegments;
    DListBase<PageSegmentBase<TVirtualAlloc>> decommitSegments;

    DListBase<SegmentBase<TVirtualAlloc>> largeSegments;

    uint maxAllocPageCount;
    uint32_t allocFlags;
    uint maxFreePageCount;
    size_t freePageCount;
    uint secondaryAllocPageCount;
    bool isClosed;
    bool stopAllocationOnOutOfMemory;
    bool disableAllocationOutOfMemory;
    bool excludeGuardPages;
    bool enableWriteBarrier;
    AllocationPolicyManager *policyManager;

    Js::ConfigFlagsTable &pageAllocatorFlagTable;

    // zero pages
    bool zeroPages;
    BackgroundPageQueue *backgroundPageQueue;
    bool queueZeroPages;
    bool hasZeroQueuedPages;

    // Idle Decommit
    bool isUsed;
    // A flag to indicate we are trying to enter IdleDecommit again and back-off from decommit in DecommitNow. This is
    // to prevent blocking UI thread for too long. We have seen hangs under AppVerifier and believe this may be due to
    // the decommit being slower under AppVerifier. This shouldn't be a problem otherwise.
    bool waitingToEnterIdleDecommit;

#if DBG
    uint idleDecommitBackOffCount;
#endif

    size_t minFreePageCount;
    uint idleDecommitEnterCount;

    void UpdateMinFreePageCount();
    void ResetMinFreePageCount();
    void ClearMinFreePageCount();
    void AddFreePageCount(uint pageCount);

    static uint GetFreePageLimit() { return 0; }

#if DBG
    size_t debugMinFreePageCount;
    ThreadContextId threadContextHandle;
    uint32_t concurrentThreadId;
#endif
#if DBG_DUMP
    size_t decommitPageCount;
#endif
#ifdef RECYCLER_MEMORY_VERIFY
    bool verifyEnabled;
#endif
#if defined(RECYCLER_NO_PAGE_REUSE) || defined(ARENA_MEMORY_VERIFY)
    bool disablePageReuse;
#endif

    friend SegmentBase<TVirtualAlloc>;
    friend PageSegmentBase<TVirtualAlloc>;
    friend class IdleDecommit;

protected:
    virtual bool CreateSecondaryAllocator(SegmentBase<TVirtualAlloc> *segment, bool committed, SecondaryAllocator **allocator) {
        *allocator = nullptr;
        return true;
    }

    bool IsAddressInSegment(void *address, const PageSegmentBase<TVirtualAlloc> &segment);
    bool IsAddressInSegment(void *address, const SegmentBase<TVirtualAlloc> &segment);

private:
    uint GetSecondaryAllocPageCount() const { return this->secondaryAllocPageCount; }

    void IntegrateSegments(DListBase<PageSegmentBase<TVirtualAlloc>> &segmentList, uint segmentCount, size_t pageCount);
    void QueuePages(void *address, uint pageCount, PageSegmentBase<TVirtualAlloc> *pageSegment);

    template <bool notPageAligned>
    char *AllocPagesInternal(uint pageCount, PageSegmentBase<TVirtualAlloc> **pageSegment);

    size_t usedBytes;
    PageAllocatorType type;

    size_t reservedBytes;
    size_t committedBytes;
    size_t numberOfSegments;

    void AddReservedBytes(size_t bytes);
    void SubReservedBytes(size_t bytes);
    void AddCommittedBytes(size_t bytes);
    void SubCommittedBytes(size_t bytes);
    void AddUsedBytes(size_t bytes);
    void SubUsedBytes(size_t bytes);
    void AddNumberOfSegments(size_t segmentCount);
    void SubNumberOfSegments(size_t segmentCount);

public:
    size_t GetReservedBytes() const { return this->reservedBytes; };

    size_t GetCommittedBytes() const { return this->committedBytes; }

    size_t GetUsedBytes() const { return this->usedBytes; }

    size_t GetNumberOfSegments() const { return this->numberOfSegments; }

private:
    bool RequestAlloc(size_t byteCount) {
        if (disableAllocationOutOfMemory) {
            return false;
        }

        if (policyManager != nullptr) {
            return policyManager->RequestAlloc(byteCount);
        }

        return true;
    }

    void ReportExternalAlloc(size_t byteCount) {
        if (policyManager != nullptr) {
            policyManager->RequestAlloc(byteCount, true);
        }
    }

    void ReportFree(size_t byteCount) {
        if (policyManager != nullptr) {
            policyManager->ReportFree(byteCount);
        }
    }

    template <typename T>
    void ReleaseSegmentList(DListBase<T> *segmentList);

protected:
    // Instrumentation
    void LogAllocSegment(SegmentBase<TVirtualAlloc> *segment);
    void LogAllocSegment(uint segmentCount, size_t pageCount);
    void LogFreeSegment(SegmentBase<TVirtualAlloc> *segment);
    void LogFreeDecommittedSegment(SegmentBase<TVirtualAlloc> *segment);
    void LogFreePartiallyDecommittedPageSegment(PageSegmentBase<TVirtualAlloc> *pageSegment);

    void LogAllocPages(size_t pageCount);
    void LogFreePages(size_t pageCount);
    void LogCommitPages(size_t pageCount);
    void LogRecommitPages(size_t pageCount);
    void LogDecommitPages(size_t pageCount);

    void ReportFailure(size_t byteCount) {
        if (this->stopAllocationOnOutOfMemory) {
            this->disableAllocationOutOfMemory = true;
        }

        if (policyManager != nullptr) {
            policyManager->ReportFailure(byteCount);
        }
    }
};
} // namespace Memory
