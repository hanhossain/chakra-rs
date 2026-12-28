#pragma once
#include "Memory/Arena/ArenaAllocator.h"
namespace Memory {
// This allocator by default on OOM does not attempt to recover memory from Recycler, just throws OOM.
class NoRecoverMemoryArenaAllocator : public ArenaAllocator {
public:
    NoRecoverMemoryArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)())
        : ArenaAllocator(name, pageAllocator, outOfMemoryFunc, NULL) {}
};
} // namespace Memory
