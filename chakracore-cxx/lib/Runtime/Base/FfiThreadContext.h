#pragma once

#include "Base/ThreadContextFlags.h"
#include "Memory/AllocationPolicyManager.h"

#include <memory>

namespace Memory {
class Recycler;
class FfiRecycler;
} // namespace Memory

class ThreadContext;

class FfiThreadContext {
public:
    FfiThreadContext(std::unique_ptr<AllocationPolicyManager> policyManager, bool enableExperimentalFeatures);
    ~FfiThreadContext();
    // TODO (hanhossain): delete copy ctor

    static std::unique_ptr<FfiThreadContext> FfiNew(std::unique_ptr<AllocationPolicyManager> policyManager,
                                                    bool enableExperimentalFeatures);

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
