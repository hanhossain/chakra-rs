#pragma once

namespace Js {
enum class JavascriptHint {
    None, // no hint. use the default for that object
    HintString = 0x00000001, // 'string' hint in ToPrimitiveValue()
    HintNumber = 0x00000002, // 'number' hint
};
} // namespace Js
