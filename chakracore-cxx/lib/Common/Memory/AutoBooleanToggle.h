#pragma once

namespace Memory {

class AutoBooleanToggle {
public:
    AutoBooleanToggle(bool *b, bool value = true, bool valueMayChange = false);
    ~AutoBooleanToggle();
    void Leave();

private:
    bool *b;
#if DBG
    bool value;
    bool valueMayChange;
#endif
};

} // namespace Memory
