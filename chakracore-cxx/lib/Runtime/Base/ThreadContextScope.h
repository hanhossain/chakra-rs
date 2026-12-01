#pragma once

#include <memory>

class FfiThreadContext;
class ThreadContext;

class ThreadContextScope {
public:
    ThreadContextScope(ThreadContext *threadContext);
    ~ThreadContextScope();

    static std::unique_ptr<ThreadContextScope> FfiNew(const FfiThreadContext &threadContext);

    void Invalidate();
    bool IsValid() const;
    bool WasInUse() const;

private:
    bool doCleanup;
    bool isValid;
    bool wasInUse;
    ThreadContext *originalContext;
};