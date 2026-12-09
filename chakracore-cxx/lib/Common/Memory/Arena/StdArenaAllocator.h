#pragma once
#include "Memory/Arena/ArenaAllocator.h"

namespace Memory {
template <typename T>
class StdArenaAllocator {
public:
    using value_type = T;
    ArenaAllocator *arena_;

    // TODO: does this need to be noexcept?
    explicit StdArenaAllocator(ArenaAllocator *arena) noexcept : arena_(arena) {}
    explicit StdArenaAllocator(ArenaAllocator &arena) noexcept : arena_(&arena) {}

    // TODO: does this need to be noexcept?
    template<typename U> StdArenaAllocator(const StdArenaAllocator<U> &other) noexcept : arena_(other.arena_) {}

    T *allocate(std::size_t n) {
        return (T*)arena_->Alloc(n);
    }

    void deallocate(T* ptr, std::size_t n) {
        arena_->Free(ptr, n);
    }

    template <typename U> bool operator==(const StdArenaAllocator<U> &other) const noexcept {
        return arena_ == other.arena_;
    }

    template <typename U> bool operator!=(const StdArenaAllocator<U> &other) const noexcept {
        return !(*this == other);
    }
};
}