#pragma once
#include "Memory/Allocator.h"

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
    JitArenaAllocator(const char16_t *name, PageAllocator *pageAllocator, void (*outOfMemoryFunc)(),
                      void (*recoverMemoryFunc)() = JsUtil::ExternalApi::RecoverUnusedMemory)
        : bvFreeList(nullptr), ArenaAllocator(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc) {}

    char *Alloc(size_t requestedBytes) {
        // Fast path
        if (sizeof(BVSparseNode) == requestedBytes) {
            // Fast path for BVSparseNode allocation
            if (bvFreeList) {
                BVSparseNode *node = bvFreeList;
                bvFreeList = bvFreeList->next;
                return reinterpret_cast<char *>(node);
            }

            // If the free list is empty, then do the allocation right away for the BVSparseNode size.
            // You could call ArenaAllocator::Alloc here, but direct RealAlloc avoids unnecessary checks.
            return ArenaAllocatorBase::RealAllocInlined(requestedBytes);
        }
        return ArenaAllocator::Alloc(requestedBytes);
    }

    void Free(void *buffer, size_t byteSize) { return FreeInline(buffer, byteSize); }

    void FreeInline(void *buffer, size_t byteSize) {
        if (sizeof(BVSparseNode) == byteSize) {
            // FastPath
            static_cast<BVSparseNode *>(buffer)->next = bvFreeList;
            bvFreeList = static_cast<BVSparseNode *>(buffer);
            return;
        }
        return ArenaAllocator::Free(buffer, byteSize);
    }

    char *AllocZero(size_t nbytes) { return ArenaAllocator::AllocZero(nbytes); }

    char *AllocLeaf(size_t requestedBytes) { return ArenaAllocator::AllocLeaf(requestedBytes); }

    char *NoThrowAlloc(size_t requestedBytes) { return ArenaAllocator::NoThrowAlloc(requestedBytes); }

    char *NoThrowAllocZero(size_t requestedBytes) { return ArenaAllocator::NoThrowAllocZero(requestedBytes); }

    void Reset() {
        bvFreeList = nullptr;
        ArenaAllocator::Reset();
    }

    void Clear() {
        bvFreeList = nullptr;
        ArenaAllocator::Clear();
    }
};
} // namespace Memory
