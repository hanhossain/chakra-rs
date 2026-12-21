#pragma once
#include "Recycler.h"

#include <cstddef>

namespace Memory {
template <typename T>
class StdRecyclerAllocator {
public:
    using value_type = T;
    Recycler *recycler_;

    StdRecyclerAllocator(Recycler *recycler) noexcept : recycler_(recycler) {}

    template <typename U>
    StdRecyclerAllocator(const StdRecyclerAllocator<U> &other) noexcept : recycler_(other.recycler_) {}

    T *allocate(std::size_t n) { return (T *)recycler_->Alloc(n); }

    void deallocate(T *ptr, std::size_t n) {}

    bool operator==(const StdRecyclerAllocator &) const = default;
};
} // namespace Memory
