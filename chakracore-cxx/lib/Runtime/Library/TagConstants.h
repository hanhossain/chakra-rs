#pragma once
#include <cstdint>

namespace Js {
const uintptr_t AtomTag_Object    = 0x0;

#if INT32VAR
// The 49th bit is set in this representation
const int32_t VarTag_Shift          = 48;
const uintptr_t AtomTag_IntPtr    = (((uintptr_t)0x1i64) << VarTag_Shift);
const int32_t AtomTag_Int32         = 0x0;     // lower 32-bits of a tagged integer
const uintptr_t AtomTag           = 0x1;
const int32_t AtomTag_Multiply      = 1;
const int32_t AtomTag_Pair          = 0x00010001;  // Pair of tags
#else
const uintptr_t AtomTag_IntPtr    = 0x1;
const int32_t AtomTag_Int32         = 0x1;    // lower 32-bits of a tagged integer
const uintptr_t AtomTag           = 0x1;
const int32_t VarTag_Shift          = 1;
const int32_t AtomTag_Multiply      = 1 << VarTag_Shift;
#endif
}