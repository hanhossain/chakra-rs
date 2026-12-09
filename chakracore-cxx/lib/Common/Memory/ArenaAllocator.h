//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Memory/PageAllocator.h"
#include "Memory/MemoryTracking.h"
#include "DataStructures/SparseBitVector.h"

#include "Memory/Arena/ArenaAllocator.h"
#include "Memory/Arena/JitArenaAllocator.h"
#include "Memory/Arena/ArenaMemoryBlock.h"
#include "Memory/Arena/ArenaData.h"
#include "Memory/Arena/ArenaAllocatorBase.h"
#include "Memory/Arena/InPlaceFreeListPolicy.h"
#include "Memory/Arena/StandAloneFreeListPolicy.h"
#include "Memory/Arena/StdArenaAllocator.h"
#include "Memory/Arena/NoRecoverMemoryJitArenaAllocator.h"
#include "Memory/Arena/NoRecoverMemoryArenaAllocator.h"
#include "Memory/Arena/InlineCacheAllocatorInfo.h"
#include "Memory/Arena/InlineCacheFreeListPolicy.h"
#include "Memory/Arena/InlineCacheAllocator.h"
#include "Memory/Arena/CacheAllocator.h"

namespace Memory
{
bool IsAll(byte* buffer, size_t size, byte c);
}
