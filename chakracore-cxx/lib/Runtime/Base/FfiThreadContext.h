#pragma once

#include "Base/ThreadContextFlags.h"

#include <memory>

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

#if ENABLE_NATIVE_CODEGEN
    void EnableBgJit(bool enableBgJit);
#endif

    ThreadContext *get_thread_context();

private:
    ThreadContext *thread_context_;
};
