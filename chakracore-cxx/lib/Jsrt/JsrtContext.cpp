//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#include "JsrtRuntime.h"
#include "Base/ThreadContextTlsEntry.h"

static thread_local JsrtContext* s_tlvSlot = nullptr;

JsrtContext::JsrtContext(JsrtRuntime * runtime) :
    runtime(runtime), javascriptLibrary(nullptr)
{
}

void JsrtContext::SetJavascriptLibrary(Js::JavascriptLibrary * library)
{
    this->javascriptLibrary = library;
    if (this->javascriptLibrary)
    {
        this->javascriptLibrary->SetJsrtContext(this);
    }
}

void JsrtContext::Link()
{
    // Link this new JsrtContext up in the JsrtRuntime's context list
    runtime->Link(this);
}

void JsrtContext::Unlink()
{
    // Unlink from JsrtRuntime JsrtContext list
    runtime->Unlink(this);
}

void JsrtContext::DisposeNoUnlink() {
    if (GetJavascriptLibrary())
    {
        SetJavascriptLibrary(nullptr);
    }
}

/* static */
JsrtContext * JsrtContext::GetCurrent()
{
    return s_tlvSlot;
}

/* static */
bool JsrtContext::TrySetCurrent(JsrtContext * context)
{
    ThreadContext * threadContext;

    //We are not pinning the context after SetCurrentContext, so if the context is not pinned
    //it might be reclaimed half way during execution. In jsrtshell the runtime was optimized out
    //at time of JsrtContext::Run by the compiler.
    //The change is to pin the context at setconcurrentcontext, and unpin the previous one. In
    //JsDisposeRuntime we'll reject if current context is active, so that will make sure all
    //contexts are unpinned at time of JsDisposeRuntime.
    if (context != nullptr)
    {
        threadContext = context->GetScriptContext()->GetThreadContext();

        if (!ThreadContextTLSEntry::TrySetThreadContext(threadContext))
        {
            return false;
        }
        // no need to rootAddRef and Release for the same context
        if (s_tlvSlot == context) return true;

        threadContext->GetRecycler()->RootAddRef((void *)context);
    }
    else
    {
        if (!ThreadContextTLSEntry::ClearThreadContext(true))
        {
            return false;
        }
    }

    JsrtContext* originalContext = s_tlvSlot;
    if (originalContext != nullptr)
    {
        originalContext->GetScriptContext()->GetRecycler()->RootRelease((void *) originalContext);
    }

    s_tlvSlot = context;
    return true;
}

void JsrtContext::Mark(Recycler * recycler)
{
    AssertMsg(false, "Mark called on object that isn't TrackableObject");
}

Js::ScriptContext *JsrtContext::GetScriptContext() const { return this->javascriptLibrary->scriptContext; }
Js::JavascriptLibrary *JsrtContext::GetJavascriptLibrary() const { return this->javascriptLibrary; }
JsrtRuntime *JsrtContext::GetRuntime() const { return this->runtime; }
void *JsrtContext::GetExternalData() const { return this->externalData; }
void JsrtContext::SetExternalData(void *data) { this->externalData = data; }
