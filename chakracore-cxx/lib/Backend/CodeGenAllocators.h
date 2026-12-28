//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once
#include "Memory/Arena/NoRecoverMemoryArenaAllocator.h"

template <typename TAlloc, typename TPreReservedAlloc>
class CodeGenAllocators {
    // emitBufferManager depends on allocator which in turn depends on pageAllocator, make sure the sequence is right
private:
    PageAllocatorBase<VirtualAllocWrapper> pageAllocator;
    NoRecoverMemoryArenaAllocator allocator;

public:
    EmitBufferManager<TAlloc, TPreReservedAlloc, std::recursive_mutex> emitBufferManager;

    CodeGenAllocators(AllocationPolicyManager *policyManager, Js::ScriptContext *scriptContext,
                      ThreadContextInfo *threadContext,
                      CustomHeap::CodePageAllocators<TAlloc, TPreReservedAlloc> *codePageAllocators);
    ~CodeGenAllocators();

#if DBG
    void ClearConcurrentThreadId();
#endif
};

typedef CodeGenAllocators<VirtualAllocWrapper, PreReservedVirtualAllocWrapper> InProcCodeGenAllocators;
