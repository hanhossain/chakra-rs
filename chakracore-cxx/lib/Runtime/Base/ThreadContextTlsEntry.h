//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

class FfiThreadContext;

class ThreadContextTLSEntry {
public:
    static bool InitializeProcess();
    static void CleanupProcess();
    static bool IsProcessInitialized();
    static void InitializeThread();
    static void CleanupThread();
    static void Delete(ThreadContextTLSEntry *entry);
    static bool TrySetThreadContext(ThreadContext *threadContext);
    static void SetThreadContext(ThreadContextTLSEntry *entry, ThreadContext *threadContext);
    static bool ClearThreadContext(bool isValid);
    static bool ClearThreadContext(ThreadContextTLSEntry *entry, bool isThreadContextValid, bool force = true);
    static ThreadContextTLSEntry *GetEntryForCurrentThread();
    static ThreadContextTLSEntry *CreateEntryForCurrentThread();
    static ThreadContextId GetThreadContextId(ThreadContext *threadContext);
    ThreadContext *GetThreadContext();

private:
    friend JsUtil::ExternalApi;
    static ThreadContextId GetCurrentThreadContextId();

private:
    ThreadContext *threadContext;
    StackProber prober;
};

class ThreadContextScope {
public:
    ThreadContextScope(ThreadContext *threadContext);
    explicit ThreadContextScope(FfiThreadContext *threadContext);
    ~ThreadContextScope();

    void Invalidate();
    bool IsValid() const;
    bool WasInUse() const;

private:
    bool doCleanup;
    bool isValid;
    bool wasInUse;
    ThreadContext *originalContext;
};
