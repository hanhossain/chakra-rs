#pragma once

#include "Base/ThreadContextFlags.h"

#include <memory>

namespace Memory {
class Recycler;
class FfiRecycler;
}

class AllocationPolicyManager;
class ThreadContext;

class FfiThreadContext {
public:
    FfiThreadContext(std::unique_ptr<AllocationPolicyManager> policyManager, bool enableExperimentalFeatures);
    explicit FfiThreadContext(ThreadContext *threadContext);
    ~FfiThreadContext();

    void SetJSRTRuntime(bool isJsrtRuntime);
    void SetCurrentThreadId(uint32_t threadId);
    void ResetCurrentThread();
    void SetThreadContextFlag(ThreadContextFlags threadContextFlag);
    void OptimizeForManyInstances(bool optimizeForManyInstances);
    std::unique_ptr<Memory::FfiRecycler> get_recycler() const;
    void MarkContextsForClose() const;

#if ENABLE_NATIVE_CODEGEN
    void EnableBgJit(bool enableBgJit);
#endif

    ThreadContext *get_thread_context() const;

private:
    ThreadContext *thread_context_;
};
