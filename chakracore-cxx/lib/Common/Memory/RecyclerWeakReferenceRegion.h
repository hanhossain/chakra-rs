#pragma once
#include "Memory/RecyclerWeakReferenceRegionItem.h"
#include "Memory/RecyclerPointers.h"

namespace Memory {
class HeapBlock;

class RecyclerWeakReferenceRegion {
    friend class Recycler;

public:
    RecyclerWeakReferenceRegionItem<void *> *GetPtr() const { return ptr; }

    size_t GetCount() const { return count; }

    HeapBlock *GetHeapBlock() const { return arrayHeapBlock; }

private:
    typename WriteBarrierFieldTypeTraits<RecyclerWeakReferenceRegionItem<void *> *, _no_write_barrier_policy,
                                         _no_write_barrier_policy>::Type ptr;
    typename WriteBarrierFieldTypeTraits<size_t, _no_write_barrier_policy, _no_write_barrier_policy>::Type count;
    typename WriteBarrierFieldTypeTraits<HeapBlock *, _no_write_barrier_policy, _no_write_barrier_policy>::Type
        arrayHeapBlock;
};
} // namespace Memory
