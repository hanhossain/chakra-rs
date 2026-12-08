#pragma once

#include <cstdint>

namespace Js {
enum SideEffects : uint8_t {
    SideEffects_None     = 0,
    SideEffects_MathFunc = 0x1,
    SideEffects_ValueOf  = 0x2,
    SideEffects_ToString = 0x4,
    SideEffects_Accessor = 0x8,

    SideEffects_ToPrimitive = SideEffects_ValueOf | SideEffects_ToString,
    SideEffects_Any      = SideEffects_MathFunc | SideEffects_ValueOf | SideEffects_ToString | SideEffects_Accessor
};
}