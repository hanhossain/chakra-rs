#pragma once
#include "Core/Assertions.h"
#include "Memory/RecyclerPointers.h"
#include "Memory/WriteBarrierPolicy.h"

#include <type_traits>

namespace Memory {
class HeapBlock;

template <typename T>
class RecyclerWeakReferenceRegionItem {
    static_assert(std::is_pointer_v<T>, "Weak references must be to pointer types");
    friend class Recycler;

public:
    RecyclerWeakReferenceRegionItem() : ptr(T()), heapBlock(nullptr) {};

    operator T() const { return ptr; };

    T operator=(T newPtr) {
        Assert(ptr ==
               nullptr); // For safety with concurrent marking, only allow setting the pointer to non-null from null
        heapBlock = nullptr;
        return ptr = newPtr;
    };

    void Clear() {
        heapBlock = nullptr;
        ptr = nullptr;
    };

private:
    RecyclerWeakReferenceRegionItem(RecyclerWeakReferenceRegionItem<T> &) = delete;

    typename WriteBarrierFieldTypeTraits<T, _no_write_barrier_policy, _no_write_barrier_policy>::Type ptr;
    typename WriteBarrierFieldTypeTraits<HeapBlock *, _no_write_barrier_policy, _no_write_barrier_policy>::Type
        heapBlock; // Note: the low bit of the heapBlock is used for background marking
};
} // namespace Memory
