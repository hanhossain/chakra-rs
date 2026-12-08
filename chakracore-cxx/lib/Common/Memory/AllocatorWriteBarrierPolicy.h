#pragma once
#include "Memory/AllocatorInfo.h"
#include "Memory/AndWriteBarrierPolicy.h"
#include "Memory/AllocatorTypeWriteBarrierPolicy.h"
#include "Memory/TypeWriteBarrierPolicy.h"
#include "Memory/WriteBarrierPolicy.h"

namespace Memory {
class RecyclerNonLeafAllocator;

// Combine Allocator + Data => write barrier policy
// Specialize RecyclerNonLeafAllocator
//
template <class Allocator, class T>
struct AllocatorWriteBarrierPolicy
{
    typedef typename AllocatorInfo<Allocator, void>::AllocatorType AllocatorType;
    typedef typename _AndWriteBarrierPolicy<
        typename _AllocatorTypeWriteBarrierPolicy<AllocatorType>::Policy,
        typename TypeWriteBarrierPolicy<T>::Policy>::Policy Policy;
};
template <class T>
struct AllocatorWriteBarrierPolicy<RecyclerNonLeafAllocator, T> { typedef _write_barrier_policy Policy; };
template <>
struct AllocatorWriteBarrierPolicy<RecyclerNonLeafAllocator, int> { typedef _no_write_barrier_policy Policy; };
}