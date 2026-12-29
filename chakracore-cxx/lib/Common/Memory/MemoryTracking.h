//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Allows an external memory tracking utility (such as MemSpect) to track recycler allocations

// Routines called to allow tracking memory. These routines are empty for RET
// builds but allow external tools (such as Memspect) to track arena allocations individually
// for CHK and TEST builds. Requires the appropriate configuration flag, e.g. -MemspectEnabled.
#pragma once

namespace Memory
{
class Allocator;
class ArenaAllocator;
class VirtualAllocWrapper;
template <typename TVirtualAlloc>
class PageAllocatorBase;

class Recycler;
}
