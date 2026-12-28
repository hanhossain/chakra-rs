#pragma once
#include "Memory/Allocator.h"
#include "Memory/Arena/ArenaAllocator.h"

namespace Memory {
#define JitAnew(alloc, T, ...) AllocatorNew(JitArenaAllocator, alloc, T, __VA_ARGS__)
#define JitAnewZ(alloc, T, ...) AllocatorNewZ(JitArenaAllocator, alloc, T, __VA_ARGS__)
#define JitAnewPlus(alloc, size, T, ...) AllocatorNewPlus(JitArenaAllocator, alloc, size, T, __VA_ARGS__)
#define JitAnewPlusZ(alloc, size, T, ...) AllocatorNewPlusZ(JitArenaAllocator, alloc, size, T, __VA_ARGS__)
#define JitAnewStruct(alloc, T) AllocatorNewStruct(JitArenaAllocator, alloc, T)
#define JitAnewStructZ(alloc, T) AllocatorNewStructZ(JitArenaAllocator, alloc, T)
#define JitAnewStructPlus(alloc, size, T) AllocatorNewStructPlus(JitArenaAllocator, alloc, size, T)
#define JitAnewArray(alloc, T, count) AllocatorNewArray(JitArenaAllocator, alloc, T, count)
#define JitAnewArrayZ(alloc, T, count) AllocatorNewArrayZ(JitArenaAllocator, alloc, T, count)
#define JitAdelete(alloc, obj) AllocatorDelete(JitArenaAllocator, alloc, obj)
#define JitAdeletePlus(alloc, size, obj) AllocatorDeletePlus(JitArenaAllocator, alloc, size, obj)
#define JitAdeleteArray(alloc, count, obj) AllocatorDeleteArray(JitArenaAllocator, alloc, count, obj)

#define JitAnewNoThrow(alloc, T, ...) AllocatorNewNoThrow(JitArenaAllocator, alloc, T, __VA_ARGS__)
#define JitAnewNoThrowZ(alloc, T, ...) AllocatorNewNoThrowZ(JitArenaAllocator, alloc, T, __VA_ARGS__)
#define JitAnewNoThrowPlus(alloc, size, T, ...) AllocatorNewNoThrowPlus(JitArenaAllocator, alloc, size, T, __VA_ARGS__)
#define JitAnewNoThrowPlusZ(alloc, size, T, ...)                                                                       \
    AllocatorNewNoThrowPlusZ(JitArenaAllocator, alloc, size, T, __VA_ARGS__)
#define JitAnewNoThrowStruct(alloc, T) AllocatorNewNoThrowStruct(JitArenaAllocator, alloc, T)
#define JitAnewNoThrowArray(alloc, T, count) AllocatorNewNoThrowArray(JitArenaAllocator, alloc, T, count)
#define JitAnewNoThrowArrayZ(alloc, T, count) AllocatorNewNoThrowArrayZ(JitArenaAllocator, alloc, T, count)

class JitArenaAllocator : public ArenaAllocator {
    // The only difference between ArenaAllocator and the JitArenaAllocator is it has fast path of anything of size
    // BVSparseNode (16 bytes) Throughput improvement in the backend is substantial with this freeList.

private:
    typedef BVSparseNode<JitArenaAllocator> BVSparseNode;
    BVSparseNode *bvFreeList;

public:
    JitArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                      void (*recoverMemoryFunc)());
    JitArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)());
    char *Alloc(size_t requestedBytes);
    void Free(void *buffer, size_t byteSize);
    void FreeInline(void *buffer, size_t byteSize);
    char *AllocZero(size_t nbytes);
    char *AllocLeaf(size_t requestedBytes);
    char *NoThrowAlloc(size_t requestedBytes);
    char *NoThrowAllocZero(size_t requestedBytes);
    void Reset();
    void Clear();
};
} // namespace Memory
