#include "AutoBooleanToggle.h"

#include "Core/Assertions.h"

namespace Memory {
AutoBooleanToggle::AutoBooleanToggle(bool *b, bool value, bool valueMayChange) : b(b) {
    Assert(!(*b));
    *b = value;
#if DBG
    this->value = value;
    this->valueMayChange = valueMayChange;
#endif
}

AutoBooleanToggle::~AutoBooleanToggle() {
    if (b) {
        Assert(valueMayChange || *b == value);
        *b = false;
    }
}

void AutoBooleanToggle::Leave() {
    Assert(valueMayChange || *b == value);
    *b = false;
    b = nullptr;
}
} // namespace Memory
