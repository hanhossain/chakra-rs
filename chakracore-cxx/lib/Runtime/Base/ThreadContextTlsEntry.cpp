//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "Base/ThreadContextTlsEntry.h"

#include "FfiThreadContext.h"

// entry doesn't need a special initialization
#define ASSERT_ENTRY_INITIALIZED() Assert(true)
static thread_local ThreadContextTLSEntry *s_tlsSlot = nullptr;
#define TlsSetValue(a, b) a = b
// clang may not optimize the access to thread_local from a sub function
#define ENTRY_FOR_CURRENT_THREAD() s_tlsSlot

bool ThreadContextTLSEntry::InitializeProcess() { return true; }

void ThreadContextTLSEntry::CleanupProcess() {}

bool ThreadContextTLSEntry::IsProcessInitialized() { return true; }

void ThreadContextTLSEntry::InitializeThread() {}

void ThreadContextTLSEntry::CleanupThread() {
    ASSERT_ENTRY_INITIALIZED();
    ThreadContextTLSEntry *entry = ENTRY_FOR_CURRENT_THREAD();
    if (entry != NULL) {
        HeapDelete(entry);
        TlsSetValue(s_tlsSlot, NULL);
    }
}

bool ThreadContextTLSEntry::TrySetThreadContext(ThreadContext *threadContext) {
    Assert(threadContext != NULL);
    ASSERT_ENTRY_INITIALIZED();

    uint32_t threadContextThreadId = threadContext->GetCurrentThreadId();

    // If a thread context is current on another thread, then you cannot set it to current on this one.
    if (threadContextThreadId != ThreadContext::NoThread && threadContextThreadId != ::GetCurrentThreadId()) {
        // the thread doesn't support rental thread and try to set on a different thread???
        Assert(!threadContext->IsThreadBound());
        return false;
    }

    ThreadContextTLSEntry *entry = ENTRY_FOR_CURRENT_THREAD();

    if (entry == NULL) {
        Assert(!threadContext->IsThreadBound());
        if (!Memory::RecyclerWriteBarrierManager::OnThreadInit()) {
            return false;
        }
        entry = CreateEntryForCurrentThread();
        ENTRY_FOR_CURRENT_THREAD() = entry;
    } else if (entry->threadContext != NULL) {
        if (entry->threadContext == threadContext) {
            return true;
        } else {
            // If the thread has an active thread context and either that thread context is thread
            // bound (in which case it cannot be moved off this thread), or if the thread context
            // is running script, you cannot move it off this thread.
            if (entry->threadContext->IsThreadBound() || entry->threadContext->IsInScript()) {
                return false;
            }

            ClearThreadContext(entry, true);
        }
    }

    SetThreadContext(entry, threadContext);

    return true;
}

void ThreadContextTLSEntry::SetThreadContext(ThreadContextTLSEntry *entry, ThreadContext *threadContext) {
    entry->threadContext = threadContext;
    threadContext->SetStackProber(&entry->prober);
    threadContext->SetCurrentThreadId(::GetCurrentThreadId());
}

bool ThreadContextTLSEntry::ClearThreadContext(bool isValid) {
    return ClearThreadContext(ENTRY_FOR_CURRENT_THREAD(), isValid, false);
}

bool ThreadContextTLSEntry::ClearThreadContext(ThreadContextTLSEntry *entry, bool isThreadContextValid, bool force) {
    ASSERT_ENTRY_INITIALIZED();

    if (entry != NULL) {
        if (entry->threadContext != NULL && isThreadContextValid) {
            // If the thread has an active thread context and either that thread context is thread
            // bound (in which case it cannot be moved off this thread), or if the thread context
            // is running script, you cannot move it off this thread.
            if (!force && (entry->threadContext->IsThreadBound() || entry->threadContext->IsInScript())) {
                return false;
            }
            entry->threadContext->SetCurrentThreadId(ThreadContext::NoThread);
            entry->threadContext->SetStackProber(NULL);
        }

        entry->threadContext = NULL;
    }

    return true;
}

void ThreadContextTLSEntry::Delete(ThreadContextTLSEntry *entry) { HeapDelete(entry); }

ThreadContextTLSEntry *ThreadContextTLSEntry::GetEntryForCurrentThread() {
    ASSERT_ENTRY_INITIALIZED();
    return ENTRY_FOR_CURRENT_THREAD();
}

ThreadContextTLSEntry *ThreadContextTLSEntry::CreateEntryForCurrentThread() {
    ASSERT_ENTRY_INITIALIZED();
    ThreadContextTLSEntry *entry = HeapNewStructZ(ThreadContextTLSEntry);
#pragma prefast(suppress : 6001, "Memory from HeapNewStructZ are zero initialized")
    entry->prober.Initialize();
    TlsSetValue(s_tlsSlot, entry);

    return entry;
}

ThreadContext *ThreadContextTLSEntry::GetThreadContext() { return this->threadContext; }

ThreadContextId ThreadContextTLSEntry::GetCurrentThreadContextId() {
    ThreadContextTLSEntry *entry = ENTRY_FOR_CURRENT_THREAD();
    if (entry != NULL && entry->GetThreadContext() != NULL) {
        return reinterpret_cast<ThreadContextId>(entry->GetThreadContext());
    }

    return NoThreadContextId;
}

ThreadContextId ThreadContextTLSEntry::GetThreadContextId(ThreadContext *threadContext) { return threadContext; }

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
void ThreadContextScope::Invalidate() { this->isValid = false; }
bool ThreadContextScope::IsValid() const { return this->isValid; }
bool ThreadContextScope::WasInUse() const { return this->wasInUse; }
