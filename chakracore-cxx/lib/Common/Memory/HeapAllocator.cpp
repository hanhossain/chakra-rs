//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "HeapAllocator.h"

#include <string>

constinit HeapAllocator HeapAllocator::Instance{};
constinit NoThrowHeapAllocator NoThrowHeapAllocator::Instance{};
constinit NoCheckHeapAllocator NoCheckHeapAllocator::Instance{};

template <bool noThrow>
char * HeapAllocator::AllocT(size_t byteSize)
{
    char * buffer;
    {
        buffer = static_cast<char*>(malloc(byteSize));
    }

    if (!noThrow && buffer == nullptr)
    {
        Js::Throw::OutOfMemory();
    }
    return buffer;
}

template char * HeapAllocator::AllocT<true>(size_t byteSize);
template char * HeapAllocator::AllocT<false>(size_t byteSize);


void HeapAllocator::Free(void * buffer, size_t byteSize)
{
    free(buffer);
}

char * NoThrowHeapAllocator::AllocZero(size_t byteSize)
{
    return HeapAllocator::Instance.NoThrowAllocZero(byteSize);
}

char * NoThrowHeapAllocator::Alloc(size_t byteSize)
{
    return HeapAllocator::Instance.NoThrowAlloc(byteSize);
}

void NoThrowHeapAllocator::Free(void * buffer, size_t byteSize)
{
    HeapAllocator::Instance.Free(buffer, byteSize);
}

HeapAllocator * HeapAllocator::GetNoMemProtectInstance()
{
    return &Instance;
}
