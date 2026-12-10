#pragma once
#include <cstddef>
#include <cstdint>

namespace Memory {
#define InlineCacheAuxSlotTypeTag 4
#define MinPropertyStringInlineCacheSize 1
#define MinPolymorphicInlineCacheSize 4

class InlineCacheAllocatorInfo {
public:
    struct CacheLayout {
        intptr_t weakRefs[3];
        intptr_t strongRef;
    };

    struct FreeObject {
        intptr_t blankSlots[3];
        FreeObject *next;
    };

    static_assert(sizeof(CacheLayout) == sizeof(FreeObject));
    static_assert(offsetof(CacheLayout, strongRef) == offsetof(FreeObject, next));
    static_assert(sizeof(CacheLayout) == 32);
    static constexpr std::size_t ObjectAlignmentBitShift = 5;
    static constexpr std::size_t ObjectAlignment = 1 << ObjectAlignmentBitShift;
    static constexpr std::size_t MaxPolymorphicInlineCacheSize = 32;
    static constexpr std::size_t MaxObjectSize = MaxPolymorphicInlineCacheSize * sizeof(CacheLayout);
};
} // namespace Memory
