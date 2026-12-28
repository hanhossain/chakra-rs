#include "ArenaAllocator.h"

namespace Memory {
ArenaAllocator::ArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)(),
                               void (*recoverMemoryFunc)())
    : ArenaAllocatorBase(name, pageAllocator, outOfMemoryFunc, recoverMemoryFunc) {}

ArenaAllocator::ArenaAllocator(const char16_t *name, PageAllocatorBase<VirtualAllocWrapper> *pageAllocator, void (*outOfMemoryFunc)())
    : ArenaAllocator(name, pageAllocator, outOfMemoryFunc, JsUtil::ExternalApi::RecoverUnusedMemory) {}

char *ArenaAllocator::Alloc(size_t requestedBytes) { return AllocInternal(requestedBytes); }

char *ArenaAllocator::AllocZero(size_t nbytes) {
    char *buffer = Alloc(nbytes);
    memset(buffer, 0, nbytes);
#if DBG
    // Since we successfully allocated, we shouldn't have integer overflow here
    memset(buffer + nbytes, 0, Math::Align(nbytes, ArenaAllocatorBase::ObjectAlignment) - nbytes);
#endif
    return buffer;
}

char *ArenaAllocator::AllocLeaf(size_t requestedBytes) {
    // Leaf allocation is not meaningful here, but needed by Allocator-templatized classes that may call one of the
    // Leaf versions of AllocatorNew
    return Alloc(requestedBytes);
}

char *ArenaAllocator::NoThrowAlloc(size_t requestedBytes) {
    void (*tempOutOfMemoryFunc)() = outOfMemoryFunc;
    outOfMemoryFunc = nullptr;
    char *buffer = AllocInternal(requestedBytes);
    outOfMemoryFunc = tempOutOfMemoryFunc;
    return buffer;
}

char *ArenaAllocator::NoThrowAllocZero(size_t requestedBytes) {
    char *buffer = NoThrowAlloc(requestedBytes);
    if (buffer != nullptr) {
        memset(buffer, 0, requestedBytes);
    }
    return buffer;
}

char *ArenaAllocator::NoThrowNoRecoveryAlloc(size_t requestedBytes) {
    void (*tempRecoverMemoryFunc)() = recoverMemoryFunc;
    recoverMemoryFunc = nullptr;
    char *buffer = NoThrowAlloc(requestedBytes);
    recoverMemoryFunc = tempRecoverMemoryFunc;
    return buffer;
}

char *ArenaAllocator::NoThrowNoRecoveryAllocZero(size_t requestedBytes) {
    char *buffer = NoThrowNoRecoveryAlloc(requestedBytes);
    if (buffer != nullptr) {
        memset(buffer, 0, requestedBytes);
    }
    return buffer;
}
} // namespace Memory
