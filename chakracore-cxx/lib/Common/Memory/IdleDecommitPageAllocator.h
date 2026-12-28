//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Memory/PageAllocator.h"
#include "Memory/PageAllocatorBase.h"

namespace Memory
{
#if ENABLE_NATIVE_CODEGEN
class PreReservedVirtualAllocWrapper;
#endif

enum IdleDecommitSignal
{
    IdleDecommitSignal_None,
    IdleDecommitSignal_NeedTimer,
    IdleDecommitSignal_NeedSignal
};

class IdleDecommitPageAllocator : public PageAllocatorBase<VirtualAllocWrapper>
{
public:
    IdleDecommitPageAllocator(AllocationPolicyManager * policyManager, PageAllocatorType type,
        Js::ConfigFlagsTable& flagTable,
        uint maxFreePageCount = 0,
        uint maxIdleFreePageCount = DefaultMaxFreePageCount,
        bool zeroPages = false,
        BackgroundPageQueue * backgroundPageQueue = nullptr,
        uint maxAllocPageCount = PageAllocatorBase<VirtualAllocWrapper>::DefaultMaxAllocPageCount,
        bool enableWriteBarrier = false);

    void EnterIdleDecommit();
    IdleDecommitSignal LeaveIdleDecommit(bool allowTimer);
    void Prime(uint primePageCount);

    uint32_t IdleDecommit();
    void DecommitNow(bool all = true);

#if DBG
    virtual bool IsIdleDecommitPageAllocator() const override { return true; }
    virtual bool HasMultiThreadAccess() const override;
    void ShutdownIdleDecommit();
#endif

private:
    class AutoResetWaitingToEnterIdleDecommitFlag
    {
    public:
        AutoResetWaitingToEnterIdleDecommitFlag(IdleDecommitPageAllocator * pageAllocator)
        {
            this->pageAllocator = pageAllocator;
            pageAllocator->waitingToEnterIdleDecommit = true;
        }

        ~AutoResetWaitingToEnterIdleDecommitFlag()
        {
            pageAllocator->waitingToEnterIdleDecommit = false;
        }

    private:
        IdleDecommitPageAllocator * pageAllocator;
    };

#if DBG_DUMP
    virtual void DumpStats() const override;
    size_t idleDecommitCount;
#endif
    uint maxIdleDecommitFreePageCount;
    uint maxNonIdleDecommitFreePageCount;
    bool hasDecommitTimer;
    bool hadDecommitTimer;
    uint32_t decommitTime;
    uint idleDecommitTryEnterWaitFactor;
    std::recursive_mutex cs;
    static const uint IdleDecommitTimeout = 1000;

    friend class PageAllocatorBase<VirtualAllocWrapper>;
#if ENABLE_NATIVE_CODEGEN
    friend class PageAllocatorBase<PreReservedVirtualAllocWrapper>;
#endif

#if DBG
public:
    virtual void UpdateThreadContextHandle(ThreadContextId threadContextHandle) override
    {
        PageAllocatorBase<VirtualAllocWrapper>::UpdateThreadContextHandle(threadContextHandle);
    }

    virtual void SetDisableThreadAccessCheck() override
    {
        PageAllocatorBase<VirtualAllocWrapper>::SetDisableThreadAccessCheck();
    }

    virtual void SetEnableThreadAccessCheck() override
    {
        // Can't re-enable thread access check for idle decommit page allocator
        Assert(false);
    }
#endif
};
}
