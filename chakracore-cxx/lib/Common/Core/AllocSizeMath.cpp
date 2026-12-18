#include "AllocSizeMath.h"

#include "Common/MathUtil.h"

size_t AllocSizeMath::Add(size_t left, size_t right) {
    size_t allocSize = left + right;
    if (allocSize < left) {
        // Integer overflow in computation, allocate max memory which will fail with out of memory
        return MaxMemory;
    }
    return allocSize;
}

size_t AllocSizeMath::Mul(size_t left, size_t right) {
    size_t allocSize = left * right;
    if (left != (allocSize / right)) {
        // Integer overflow in computation, allocate max memory which will fail with out of memory
        return MaxMemory;
    }
    return allocSize;
}

size_t AllocSizeMath::Align(size_t size, size_t alignment) {
    if (size >= (MaxMemory & ~(alignment - 1))) {
        return MaxMemory & ~(alignment - 1);
    }
    return Math::Align(size, alignment);
}
