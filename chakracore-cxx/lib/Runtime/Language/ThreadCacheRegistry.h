#pragma once
#include "rt/no_sal2.h"
#include "Language/ScriptCacheRegistry.h"

namespace Js {
template <typename T>
class ThreadCacheRegistry {
public:
    ThreadCacheRegistry(_In_ PageAllocatorBase<VirtualAllocWrapper> *pageAllocator);
    ScriptCacheRegistry<T> **Register(_In_ ScriptCacheRegistry<T> *cache);
    void Unregister(_In_ ScriptCacheRegistry<T> **cache);
    void Clear();
    void Reset();

private:
    ArenaAllocator arena;
    DListBase<ScriptCacheRegistry<T> *> scriptRegistrations;
};
} // namespace Js
