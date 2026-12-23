#pragma once
#include "Memory/RecyclerCollectionWrapper.h"

namespace Memory {
class DefaultRecyclerCollectionWrapper : public RecyclerCollectionWrapper {
public:
    void PreCollectionCallBack(CollectionFlags flags) override {}

    void PreSweepCallback() override {}

    void PreRescanMarkCallback() override {}

    void RescanMarkTimeoutCallback() override {}

    void EndMarkCallback() override {}

    size_t RootMarkCallback(RecyclerScanMemoryCallback &scanMemoryCallback,
                                    BOOL *stacksScannedByRuntime) override {
        *stacksScannedByRuntime = FALSE;
        return 0;
    }

    void ConcurrentCallback() override {}

    void WaitCollectionCallBack() override {}

    void PostCollectionCallBack() override {}

    BOOL ExecuteRecyclerCollectionFunction(Recycler *recycler, CollectionFunction function,
                                                   CollectionFlags flags) override;

    uint GetRandomNumber() override { return 0; }

    bool DoSpecialMarkOnScanStack() override { return false; }

    void OnScanStackCallback(void **stackTop, size_t byteCount, void **registers,
                                     size_t registersByteCount) override {}

    void PostSweepRedeferralCallBack() override {}

    void DisposeObjects(Recycler *recycler) override;
    void PreDisposeObjectsCallBack() override {}
#if DBG || defined(PROFILE_EXEC)
    bool AsyncHostOperationStart(void *) override { return false; }

    void AsyncHostOperationEnd(bool wasInAsync, void *) override {}
#endif
#if DBG
    void CheckJsReentrancyOnDispose() override {}
#endif
    static DefaultRecyclerCollectionWrapper Instance;

private:
    static bool IsCollectionDisabled(Recycler *recycler);
};
} // namespace Memory
