#pragma once
#include <cstddef>
#include <cstdint>

namespace Memory {
/// Allocation done by the secondary allocator
struct SecondaryAllocation {
    uint8_t *address; // address of the allocation by the secondary allocator

    SecondaryAllocation() : address(nullptr) {}
};

/// For every page segment a page allocator can create a secondary allocator which can have a specified
/// number of pages reserved for secondary allocations. These pages are always reserved at the end of the
/// segment. The PageAllocator itself cannot allocate from the region demarcated for the secondary allocator.
/// Currently this is used for xdata allocations.
class SecondaryAllocator {
public:
    virtual bool Alloc(size_t functionStart, uint32_t functionSize, ushort pdataCount, ushort xdataSize,
                       SecondaryAllocation *xdata) = 0;
    virtual void Release(const SecondaryAllocation &allocation) = 0;
    virtual void Delete() = 0;
    virtual bool CanAllocate() = 0;
    virtual ~SecondaryAllocator() {};
};
} // namespace Memory
