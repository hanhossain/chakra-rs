#pragma once
#include "Memory/Arena/JitArenaAllocator.h"

namespace Memory {
// This allocator by default on OOM does not attempt to recover memory from Recycler, just throws OOM.
class NoRecoverMemoryJitArenaAllocator : public JitArenaAllocator {
public:
    NoRecoverMemoryJitArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)())
        : JitArenaAllocator(name, pageAllocator, outOfMemoryFunc, NULL) {}
};
} // namespace Memory
