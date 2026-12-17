#pragma once
#include "rt/no_sal2.h"

namespace Js {
template <typename T>
class ThreadCacheRegistry;
class ScriptContext;

template <typename T>
class ScriptCacheRegistry {
public:
    ScriptCacheRegistry(_In_ ScriptContext *scriptContext, _In_ ThreadCacheRegistry<T> *threadRegistry);
    void Register();
    void Clear(bool isThreadClear);
    void AssignCache(_In_ T *cache);

    ScriptContext *GetScriptContext() const { return scriptContext; }

private:
    T *cache;
    ScriptCacheRegistry<T> **registration;
    ThreadCacheRegistry<T> *threadRegistry;
    ScriptContext *scriptContext;
};
} // namespace Js
