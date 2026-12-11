#include "Allocator.h"

namespace Memory {

Allocator::Allocator(void (*outOfMemoryFunc)(), void (*recoverMemoryFunc)())
    : outOfMemoryFunc(outOfMemoryFunc), recoverMemoryFunc(recoverMemoryFunc) {}

Allocator::Allocator(Allocator &&other) noexcept
    : outOfMemoryFunc(other.outOfMemoryFunc), recoverMemoryFunc(other.recoverMemoryFunc) {}

Allocator &Allocator::operator=(Allocator &&other) noexcept {
    if (this == &other)
        return *this;
    outOfMemoryFunc = other.outOfMemoryFunc;
    other.outOfMemoryFunc = nullptr;

    recoverMemoryFunc = other.recoverMemoryFunc;
    other.recoverMemoryFunc = nullptr;

    return *this;
}
} // namespace Memory
