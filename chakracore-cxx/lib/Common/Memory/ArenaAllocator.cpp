//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "Memory/ArenaAllocator.h"

#include "Memory/Arena/ArenaMemoryBlock.h"

#define ASSERT_THREAD() AssertMsg(this->pageAllocator->ValidThreadAccess(), "Arena allocation should only be used by a single thread")

// We need this function to be inlined for perf
template BVSparseNode<JitArenaAllocator> * BVSparse<JitArenaAllocator>::NodeFromIndex(BVIndex i, typename WriteBarrierFieldTypeTraits<BVSparseNode*, JitArenaAllocator>::Type** prevNextFieldOut, bool create);

#undef ASSERT_THREAD

namespace Memory
{
    bool IsAll(byte* buffer, size_t size, byte c)
    {
        return size == 0 || ((*buffer == c) && (size == 1 || memcmp(buffer, buffer + 1, size - 1) == 0));
    }
}
