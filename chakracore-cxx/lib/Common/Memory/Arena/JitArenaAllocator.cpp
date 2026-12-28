#include "JitArenaAllocator.h"

namespace Memory {
JitArenaAllocator::JitArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                                     void (*recoverMemoryFunc)())
    : bvFreeList(nullptr), ArenaAllocator(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc) {}
JitArenaAllocator::JitArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)())
    : JitArenaAllocator(name, pageAllocator, outOfMemoryFunc, JsUtil::ExternalApi::RecoverUnusedMemory) {}

char *JitArenaAllocator::Alloc(size_t requestedBytes) {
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
void JitArenaAllocator::Free(void *buffer, size_t byteSize) { return FreeInline(buffer, byteSize); }
void JitArenaAllocator::FreeInline(void *buffer, size_t byteSize) {
    if (sizeof(BVSparseNode) == byteSize) {
        // FastPath
        static_cast<BVSparseNode *>(buffer)->next = bvFreeList;
        bvFreeList = static_cast<BVSparseNode *>(buffer);
        return;
    }
    return ArenaAllocator::Free(buffer, byteSize);
}
char *JitArenaAllocator::AllocZero(size_t nbytes) { return ArenaAllocator::AllocZero(nbytes); }
char *JitArenaAllocator::AllocLeaf(size_t requestedBytes) { return ArenaAllocator::AllocLeaf(requestedBytes); }
char *JitArenaAllocator::NoThrowAlloc(size_t requestedBytes) { return ArenaAllocator::NoThrowAlloc(requestedBytes); }
char *JitArenaAllocator::NoThrowAllocZero(size_t requestedBytes) {
    return ArenaAllocator::NoThrowAllocZero(requestedBytes);
}
void JitArenaAllocator::Reset() {
    bvFreeList = nullptr;
    ArenaAllocator::Reset();
}
void JitArenaAllocator::Clear() {
    bvFreeList = nullptr;
    ArenaAllocator::Clear();
}

} // namespace Memory

// We need this function to be inlined for perf
template BVSparseNode<JitArenaAllocator> *BVSparse<JitArenaAllocator>::NodeFromIndex(
    BVIndex i, typename WriteBarrierFieldTypeTraits<BVSparseNode *, JitArenaAllocator>::Type **prevNextFieldOut,
    bool create);
