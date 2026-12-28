#include "PageAllocatorBaseCommon.h"

namespace Memory {

template <>
PageAllocatorBaseCommon::AllocatorType PageAllocatorBaseCommon::GetAllocatorType<VirtualAllocWrapper>() {
    return AllocatorType::VirtualAlloc;
}

#if ENABLE_NATIVE_CODEGEN
template <>
PageAllocatorBaseCommon::AllocatorType PageAllocatorBaseCommon::GetAllocatorType<PreReservedVirtualAllocWrapper>() {
    return AllocatorType::PreReservedVirtualAlloc;
}
#endif
} // namespace Memory
