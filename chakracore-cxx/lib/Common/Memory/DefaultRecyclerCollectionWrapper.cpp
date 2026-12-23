#include "DefaultRecyclerCollectionWrapper.h"

#include "Recycler.h"

namespace Memory {
DefaultRecyclerCollectionWrapper DefaultRecyclerCollectionWrapper::Instance;

bool DefaultRecyclerCollectionWrapper::IsCollectionDisabled(Recycler *recycler) {
    // GC shouldn't be triggered during heap enum, unless we missed a case where it allocate memory (which
    // shouldn't happen during heap enum) or for the case we explicitly allow allocation
    // REVIEW: isHeapEnumInProgress should have been a collection state and checked before to avoid a check here.
    // Collection will be disabled in VarDispEx because it could be called from projection re-entrance as ASTA allows
    // QI/AddRef/Release to come back.
    bool collectionDisabled = recycler->IsCollectionDisabled();
#if DBG
    if (collectionDisabled) {
        // disabled collection should only happen if we allowed allocation during heap enum
        Assert(recycler->IsHeapEnumInProgress() && recycler->AllowAllocationDuringHeapEnum());
    }
#endif
    return collectionDisabled;
}

BOOL DefaultRecyclerCollectionWrapper::ExecuteRecyclerCollectionFunction(Recycler *recycler,
                                                                         CollectionFunction function,
                                                                         CollectionFlags flags) {
    if (IsCollectionDisabled(recycler)) {
        return FALSE;
    }
    BOOL ret = FALSE;
    BEGIN_NO_EXCEPTION { ret = function(recycler, flags); }
    END_NO_EXCEPTION;
    return ret;
}

void DefaultRecyclerCollectionWrapper::DisposeObjects(Recycler *recycler) {
    if (IsCollectionDisabled(recycler)) {
        return;
    }

    BEGIN_NO_EXCEPTION { recycler->DisposeObjects(); }
    END_NO_EXCEPTION;
}
}
