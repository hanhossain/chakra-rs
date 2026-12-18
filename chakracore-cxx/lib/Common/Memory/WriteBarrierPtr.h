#pragma once
#include "Memory/RecyclerWriteBarrierManager.h"

#include <cstddef>

namespace Memory {
struct _no_write_barrier_tag;

template <typename T>
class WriteBarrierPtr {
public:
    WriteBarrierPtr() : ptr(nullptr) {}

    WriteBarrierPtr(const std::nullptr_t &) : ptr(nullptr) {}

    WriteBarrierPtr(T *ptr) {
        // WriteBarrier
        WriteBarrierSet(ptr);
    }

    WriteBarrierPtr(T *ptr, const _no_write_barrier_tag &) { NoWriteBarrierSet(ptr); }

    WriteBarrierPtr(WriteBarrierPtr<T> &other) { WriteBarrierSet(other.ptr); }

    WriteBarrierPtr(WriteBarrierPtr<T> &&other) { WriteBarrierSet(other.ptr); }

    // Getters
    T *operator->() const { return ptr; }

    operator T *const &() const { return ptr; }

    // Taking immutable address is ok
    //
    T *const *AddressOf() const { return &ptr; }

    // Taking mutable address is not allowed

    // Setters
    WriteBarrierPtr &operator=(T *ptr) {
        WriteBarrierSet(ptr);
        return *this;
    }

    WriteBarrierPtr &operator=(const std::nullptr_t &ptr) {
        NoWriteBarrierSet(ptr);
        return *this;
    }

    void NoWriteBarrierSet(T *ptr) { this->ptr = ptr; }

    void WriteBarrierSet(T *ptr) {
        NoWriteBarrierSet(ptr);

        // set the barrier bit after updating the reference to prevent a race issue that background thread is resetting
        // all the dirty pages
        RecyclerWriteBarrierManager::WriteBarrier(this);
    }

    WriteBarrierPtr &operator=(WriteBarrierPtr const &other) {
        WriteBarrierSet(other.ptr);
        return *this;
    }

    WriteBarrierPtr &operator++() // prefix ++
    {
        ++ptr;

        RecyclerWriteBarrierManager::WriteBarrier(this);
        return *this;
    }

    WriteBarrierPtr operator++(int) // postfix ++
    {
        WriteBarrierPtr result(*this);
        ++(*this);
        return result;
    }

    WriteBarrierPtr &operator--() // prefix --
    {
        --ptr;

        RecyclerWriteBarrierManager::WriteBarrier(this);
        return *this;
    }

    WriteBarrierPtr operator--(int) // postfix --
    {
        WriteBarrierPtr result(*this);
        --(*this);
        return result;
    }

private:
    T *ptr;
};
} // namespace Memory
