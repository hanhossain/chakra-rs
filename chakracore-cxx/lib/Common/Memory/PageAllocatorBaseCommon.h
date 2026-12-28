#pragma once

namespace Memory {
class PageAllocatorBaseCommon {
protected:
    // Disable create instance of PageAllocatorBaseCommon directly
    PageAllocatorBaseCommon() : virtualAllocator(nullptr), allocatorType(AllocatorType::VirtualAlloc) {}

    ~PageAllocatorBaseCommon() {}

public:
    enum class AllocatorType {
        VirtualAlloc,
#if ENABLE_NATIVE_CODEGEN
        PreReservedVirtualAlloc,
#endif
    };

    template <typename TVirtualAlloc>
    static AllocatorType GetAllocatorType();

    AllocatorType GetAllocatorType() const { return this->allocatorType; }

protected:
    void *virtualAllocator;
    AllocatorType allocatorType;
};
} // namespace Memory
