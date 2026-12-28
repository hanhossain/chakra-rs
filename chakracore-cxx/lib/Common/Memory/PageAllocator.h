//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "PageAllocatorDefines.h"
#include "Exceptions/ExceptionBase.h"
#include "Core/ConfigFlagsTable.h"
#include "Memory/AllocationPolicyManager.h"
#include "Memory/VirtualAllocWrapper.h"
#include "DataStructures/DList.h"
#include "DataStructures/BitVector.h"
#include "DataStructures/FixedBitVector.h"
#include "Core/SysInfo.h"

#include "Memory/PageSegmentBase.h"
#include "Memory/PageAllocation.h"
#include "Memory/PageAllocatorBase.h"
#include "Memory/HeapPageAllocator.h"
#include "Memory/SegmentBase.h"

namespace Memory
{
typedef void* FunctionTableHandle;
}
