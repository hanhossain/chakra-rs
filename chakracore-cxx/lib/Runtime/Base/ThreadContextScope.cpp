#include "ThreadContextScope.h"

#include "FfiThreadContext.h"
#include "ThreadContextTlsEntry.h"

ThreadContextScope::ThreadContextScope(ThreadContext *threadContext) {
    if (!threadContext->IsThreadBound()) {
        originalContext = ThreadContextTLSEntry::GetEntryForCurrentThread()
            ? ThreadContextTLSEntry::GetEntryForCurrentThread()->GetThreadContext()
            : NULL;
        wasInUse = threadContext == originalContext;
        isValid = ThreadContextTLSEntry::TrySetThreadContext(threadContext);
        doCleanup = !wasInUse && isValid;
    } else {
        Assert(ThreadContext::GetContextForCurrentThread() == threadContext);
        isValid = true;
        wasInUse = true;
        doCleanup = false;
    }
}
ThreadContextScope::ThreadContextScope(FfiThreadContext *threadContext)
    : ThreadContextScope(threadContext->get_thread_context()) {}
ThreadContextScope::~ThreadContextScope() {
    if (doCleanup) {
#if DBG
        bool cleared =
#endif
            ThreadContextTLSEntry::ClearThreadContext(this->isValid);
        Assert(cleared);

        if (originalContext) {
#if DBG
            bool canSetback =
#endif
                ThreadContextTLSEntry::TrySetThreadContext(originalContext);
            Assert(canSetback);
        }
    }
}
std::unique_ptr<ThreadContextScope> ThreadContextScope::FfiNew(FfiThreadContext *threadContext) {
    return std::make_unique<ThreadContextScope>(threadContext);
}
void ThreadContextScope::Invalidate() { this->isValid = false; }
bool ThreadContextScope::IsValid() const { return this->isValid; }
bool ThreadContextScope::WasInUse() const { return this->wasInUse; }