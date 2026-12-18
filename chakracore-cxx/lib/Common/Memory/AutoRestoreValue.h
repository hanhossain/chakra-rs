#pragma once
#include "Core/Assertions.h"

namespace Memory {
template <class T>
class AutoRestoreValue {
public:
    AutoRestoreValue(T *var, const T &val) : variable(var) {
        Assert(var);
        oldValue = (*variable);
        (*variable) = val;
#ifdef DEBUG
        debugSetValue = val;
#endif
    }

    ~AutoRestoreValue() {
        Assert((*variable) == debugSetValue);
        (*variable) = oldValue;
    }

private:
#ifdef DEBUG
    T debugSetValue;
#endif

    T *variable;
    T oldValue;
};
} // namespace Memory
