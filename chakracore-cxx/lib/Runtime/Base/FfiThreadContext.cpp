#include "FfiThreadContext.h"

#include "Memory/FfiRecycler.h"
#include "ThreadContext.h"

FfiThreadContext::FfiThreadContext(std::unique_ptr<AllocationPolicyManager> policyManager,
                                   bool enableExperimentalFeatures)
    : thread_context_(new ThreadContext(std::move(policyManager), enableExperimentalFeatures)) {}
FfiThreadContext::~FfiThreadContext() { delete thread_context_; }

std::unique_ptr<FfiThreadContext> FfiThreadContext::FfiNew(std::unique_ptr<AllocationPolicyManager> policyManager,
                                                           bool enableExperimentalFeatures) {
    return std::make_unique<FfiThreadContext>(std::move(policyManager), enableExperimentalFeatures);
}

void FfiThreadContext::SetJSRTRuntime(bool isJsrtRuntime) { thread_context_->SetJSRTRuntime(isJsrtRuntime); }
void FfiThreadContext::SetCurrentThreadId(uint32_t threadId) { thread_context_->SetCurrentThreadId(threadId); }
void FfiThreadContext::ResetCurrentThread() { thread_context_->SetCurrentThreadId(ThreadContext::NoThread); }
void FfiThreadContext::SetThreadContextFlag(ThreadContextFlags threadContextFlag) {
    thread_context_->SetThreadContextFlag(threadContextFlag);
}
void FfiThreadContext::OptimizeForManyInstances(bool optimizeForManyInstances) {
    thread_context_->OptimizeForManyInstances(optimizeForManyInstances);
}
std::unique_ptr<Memory::FfiRecycler> FfiThreadContext::get_recycler() const {
    return std::make_unique<Memory::FfiRecycler>(thread_context_->GetRecycler());
}
void FfiThreadContext::MarkContextsForClose() const { thread_context_->MarkContextsForClose(); }

#if ENABLE_NATIVE_CODEGEN
void FfiThreadContext::EnableBgJit(bool enableBgJit) { thread_context_->EnableBgJit(enableBgJit); }
#endif

ThreadContext *FfiThreadContext::get_thread_context() const { return thread_context_; }
