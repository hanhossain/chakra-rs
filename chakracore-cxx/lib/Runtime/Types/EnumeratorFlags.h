#pragma once

#include "Interface/EnumClassHelp.h"

#include <cstdint>

namespace Js {
enum class EnumeratorFlags : uint8_t {
    None = 0x0,
    EnumNonEnumerable = 0x1,
    EnumSymbols = 0x2,
    SnapShotSemantics = 0x4,
    UseCache = 0x8,
    EphemeralReference = 0x10
};
ENUM_CLASS_HELPERS(EnumeratorFlags, byte);
} // namespace Js
