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
    ArenaAllocator(const char16_t *name, PageAllocator *pageAllocator, void (*outOfMemoryFunc)(),
                   void (*recoverMemoryFunc)() = JsUtil::ExternalApi::RecoverUnusedMemory)
        : ArenaAllocatorBase<InPlaceFreeListPolicy>(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc) {}

    char *Alloc(size_t requestedBytes) { return AllocInternal(requestedBytes); }

    char *AllocZero(size_t nbytes) {
        char *buffer = Alloc(nbytes);
        memset(buffer, 0, nbytes);
#if DBG
        // Since we successfully allocated, we shouldn't have integer overflow here
        memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
        return buffer;
    }

    char *AllocLeaf(size_t requestedBytes) {
        // Leaf allocation is not meaningful here, but needed by Allocator-templatized classes that may call one of the
        // Leaf versions of AllocatorNew
        return Alloc(requestedBytes);
    }

    char *NoThrowAlloc(size_t requestedBytes) {
        void (*tempOutOfMemoryFunc)() = outOfMemoryFunc;
        outOfMemoryFunc = nullptr;
        char *buffer = AllocInternal(requestedBytes);
        outOfMemoryFunc = tempOutOfMemoryFunc;
        return buffer;
    }

    char *NoThrowAllocZero(size_t requestedBytes) {
        char *buffer = NoThrowAlloc(requestedBytes);
        if (buffer != nullptr) {
            memset(buffer, 0, requestedBytes);
        }
        return buffer;
    }

    char *NoThrowNoRecoveryAlloc(size_t requestedBytes) {
        void (*tempRecoverMemoryFunc)() = recoverMemoryFunc;
        recoverMemoryFunc = nullptr;
        char *buffer = NoThrowAlloc(requestedBytes);
        recoverMemoryFunc = tempRecoverMemoryFunc;
        return buffer;
    }

    char *NoThrowNoRecoveryAllocZero(size_t requestedBytes) {
        char *buffer = NoThrowNoRecoveryAlloc(requestedBytes);
        if (buffer != nullptr) {
            memset(buffer, 0, requestedBytes);
        }
        return buffer;
    }
};
} // namespace Memory
