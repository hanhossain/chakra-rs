#pragma once
#include "Interface/CommonDefines.h"
#include "Interface/EnumHelp.h"
#include "Memory/PageAllocatorBase.h"

namespace Memory {
class SecondaryAllocator;
struct SecondaryAllocation;

template <typename TVirtualAlloc>
class HeapPageAllocator : public PageAllocatorBase<TVirtualAlloc> {
    typedef PageAllocatorBase<TVirtualAlloc> Base;

    PREVENT_STANDALONE_HEAPINSTANCE();

public:
    HeapPageAllocator(AllocationPolicyManager *policyManager, bool allocXdata, bool excludeGuardPages,
                      TVirtualAlloc *virtualAllocator);

    BOOL ProtectPages(char *address, size_t pageCount, void *segment, uint32_t dwVirtualProtectFlags,
                      uint32_t desiredOldProtectFlag);
    bool AllocSecondary(void *segment, size_t functionStart, uint32_t functionSize, ushort pdataCount, ushort xdataSize,
                        SecondaryAllocation *allocation);
    bool ReleaseSecondary(const SecondaryAllocation &allocation, void *segment);
    void TrackDecommittedPages(void *address, uint pageCount, void *segment);
    void DecommitPages(char *address, size_t pageCount = 1);

    // Release pages that has already been decommitted
    void ReleaseDecommitted(void *address, size_t pageCount, void *segment);
    bool IsAddressFromAllocator(void *address);

    bool AllocXdata() { return allocXdata; }

private:
    bool allocXdata;
    void ReleaseDecommittedSegment(SegmentBase<TVirtualAlloc> *segment);
#if PDATA_ENABLED
    virtual bool CreateSecondaryAllocator(SegmentBase<TVirtualAlloc> *segment, bool committed,
                                          SecondaryAllocator **allocator) override;
#endif
};
} // namespace Memory
