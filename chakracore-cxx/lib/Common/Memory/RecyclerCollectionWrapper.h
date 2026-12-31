#pragma once
#include "pal_mstypes.h"
#include <functional>

namespace Memory {
class RecyclerScanMemoryCallback;

class RecyclerCollectionWrapper {
public:
    RecyclerCollectionWrapper() : _isScriptContextCloseGCPending(FALSE) {}

    using CollectionFunction = std::function<BOOL(Recycler *, CollectionFlags flags)>;
    virtual void PreCollectionCallBack(CollectionFlags flags) = 0;
    virtual void PreSweepCallback() = 0;
    virtual void PreRescanMarkCallback() = 0;
    virtual size_t RootMarkCallback(RecyclerScanMemoryCallback &scanMemoryCallback, BOOL *stacksScannedByRuntime) = 0;
    virtual void RescanMarkTimeoutCallback() = 0;
    virtual void EndMarkCallback() = 0;
    virtual void ConcurrentCallback() = 0;
    virtual void WaitCollectionCallBack() = 0;
    virtual void PostCollectionCallBack() = 0;
    virtual BOOL ExecuteRecyclerCollectionFunction(Recycler *recycler, CollectionFunction function,
                                                   CollectionFlags flags) = 0;
    virtual uint GetRandomNumber() = 0;
    virtual bool DoSpecialMarkOnScanStack() = 0;
    virtual void OnScanStackCallback(void **stackTop, size_t byteCount, void **registers,
                                     size_t registersByteCount) = 0;
    virtual void PostSweepRedeferralCallBack() = 0;

    virtual void DisposeObjects(Recycler *recycler) = 0;
    virtual void PreDisposeObjectsCallBack() = 0;
#if DBG || defined(PROFILE_EXEC)
    virtual bool AsyncHostOperationStart(void *) = 0;
    virtual void AsyncHostOperationEnd(bool wasInAsync, void *) = 0;
#endif
#if DBG
    virtual void CheckJsReentrancyOnDispose() = 0;
#endif

    bool GetIsScriptContextCloseGCPending() const { return _isScriptContextCloseGCPending; }

    void ClearIsScriptContextCloseGCPending() { _isScriptContextCloseGCPending = false; }

    void SetIsScriptContextCloseGCPending() { _isScriptContextCloseGCPending = true; }

protected:
    bool _isScriptContextCloseGCPending;
};
} // namespace Memory
