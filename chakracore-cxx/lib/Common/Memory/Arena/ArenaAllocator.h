#pragma once
#include "Memory/Allocator.h"
#include "Memory/Arena/ArenaAllocatorBase.h"
#include "Memory/Arena/InPlaceFreeListPolicy.h"

namespace Memory {
#define Anew(alloc, T, ...) AllocatorNew(ArenaAllocator, alloc, T, __VA_ARGS__)
#define AnewZ(alloc, T, ...) AllocatorNewZ(ArenaAllocator, alloc, T, __VA_ARGS__)
#define AnewPlus(alloc, size, T, ...) AllocatorNewPlus(ArenaAllocator, alloc, size, T, __VA_ARGS__)
#define AnewPlusZ(alloc, size, T, ...) AllocatorNewPlusZ(ArenaAllocator, alloc, size, T, __VA_ARGS__)
#define AnewStruct(alloc, T) AllocatorNewStruct(ArenaAllocator, alloc, T)
#define AnewStructZ(alloc, T) AllocatorNewStructZ(ArenaAllocator, alloc, T)
#define AnewStructPlus(alloc, size, T) AllocatorNewStructPlus(ArenaAllocator, alloc, size, T)
#define AnewArray(alloc, T, count) AllocatorNewArray(ArenaAllocator, alloc, T, count)
#define AnewArrayZ(alloc, T, count) AllocatorNewArrayZ(ArenaAllocator, alloc, T, count)
#define Adelete(alloc, obj) AllocatorDelete(ArenaAllocator, alloc, obj)
#define AdeletePlus(alloc, size, obj) AllocatorDeletePlus(ArenaAllocator, alloc, size, obj)
#define AdeleteArray(alloc, count, obj) AllocatorDeleteArray(ArenaAllocator, alloc, count, obj)
#define AdeleteUnlessNull(alloc, obj)                                                                                  \
    if (obj != nullptr) {                                                                                              \
        Adelete(alloc, obj);                                                                                           \
        obj = nullptr;                                                                                                 \
    }

#define AnewNoThrow(alloc, T, ...) AllocatorNewNoThrow(ArenaAllocator, alloc, T, __VA_ARGS__)
#define AnewNoThrowZ(alloc, T, ...) AllocatorNewNoThrowZ(ArenaAllocator, alloc, T, __VA_ARGS__)
#define AnewNoThrowPlus(alloc, size, T, ...) AllocatorNewNoThrowPlus(ArenaAllocator, alloc, size, T, __VA_ARGS__)
#define AnewNoThrowPlusZ(alloc, size, T, ...) AllocatorNewNoThrowPlusZ(ArenaAllocator, alloc, size, T, __VA_ARGS__)
#define AnewNoThrowStruct(alloc, T) AllocatorNewNoThrowStruct(ArenaAllocator, alloc, T)
#define AnewNoThrowStructZ(alloc, T) AllocatorNewNoThrowStructZ(ArenaAllocator, alloc, T)
#define AnewNoThrowArray(alloc, T, count) AllocatorNewNoThrowArray(ArenaAllocator, alloc, T, count)
#define AnewNoThrowArrayZ(alloc, T, count) AllocatorNewNoThrowArrayZ(ArenaAllocator, alloc, T, count)

// This allocator by default on OOM makes an attempt to recover memory from Recycler and further throws if that doesn't
// help the allocation.
class ArenaAllocator : public ArenaAllocatorBase<InPlaceFreeListPolicy> {
public:
    ArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                   void (*recoverMemoryFunc)());
    ArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)());
    char *Alloc(size_t requestedBytes);
    char *AllocZero(size_t nbytes);
    char *AllocLeaf(size_t requestedBytes);
    char *NoThrowAlloc(size_t requestedBytes);
    char *NoThrowAllocZero(size_t requestedBytes);
    char *NoThrowNoRecoveryAlloc(size_t requestedBytes);
    char *NoThrowNoRecoveryAllocZero(size_t requestedBytes);
};
} // namespace Memory
