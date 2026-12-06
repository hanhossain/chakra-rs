//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Types/SideEffects.h"

namespace Js
{

class ScriptContextOptimizationOverrideInfo
{
public:
    ScriptContextOptimizationOverrideInfo();
    ~ScriptContextOptimizationOverrideInfo();

    static uint32_t GetSideEffectsOffset() { return offsetof(ScriptContextOptimizationOverrideInfo, sideEffects); }
    static uint32_t GetArraySetElementFastPathVtableOffset() { return offsetof(ScriptContextOptimizationOverrideInfo, arraySetElementFastPathVtable); }
    static uint32_t GetIntArraySetElementFastPathVtableOffset() { return offsetof(ScriptContextOptimizationOverrideInfo, intArraySetElementFastPathVtable); }
    static uint32_t GetFloatArraySetElementFastPathVtableOffset() { return offsetof(ScriptContextOptimizationOverrideInfo, floatArraySetElementFastPathVtable); }

    void SetSideEffects(SideEffects se);
    SideEffects GetSideEffects() { return sideEffects; }
    intptr_t GetAddressOfSideEffects() const { return (intptr_t)&sideEffects; }

    bool IsEnabledArraySetElementFastPath() const;
    void DisableArraySetElementFastPath();
    long GetArraySetElementFastPathVtable() const;
    long GetArraySetElementFastPathVtableAddr() const;
    long GetIntArraySetElementFastPathVtableAddr() const;
    long GetFloatArraySetElementFastPathVtableAddr() const;
    void * GetAddressOfArraySetElementFastPathVtable();
    void * GetAddressOfIntArraySetElementFastPathVtable();
    void * GetAddressOfFloatArraySetElementFastPathVtable();

    void Merge(ScriptContextOptimizationOverrideInfo * info);

    // Use a small integer so JIT'ed code can encode in a smaller instruction
    static const long InvalidVtable = (long)1;
private:
    // Optimization overrides
    SideEffects sideEffects;
    long arraySetElementFastPathVtable;
    long intArraySetElementFastPathVtable;
    long floatArraySetElementFastPathVtable;

    // Cross site tracking
    ScriptContextOptimizationOverrideInfo * crossSiteRoot;
    ScriptContextOptimizationOverrideInfo * crossSitePrev;
    ScriptContextOptimizationOverrideInfo * crossSiteNext;

    template <typename Fn>
    void ForEachCrossSiteInfo(Fn fn);
    template <typename Fn>
    void ForEachEditingCrossSiteInfo(Fn fn);
    void Update(ScriptContextOptimizationOverrideInfo * info);
    void CopyTo(ScriptContextOptimizationOverrideInfo * info);
    void Insert(ScriptContextOptimizationOverrideInfo * info);

#if DBG
    void Verify();
#endif
};

};
