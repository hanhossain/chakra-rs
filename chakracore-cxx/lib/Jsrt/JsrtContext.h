//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
#pragma once

#include "Core/FinalizableObject.h"
#include "JsrtRuntime.h"
#include "Common/vtinfo.h"

namespace Js {
class ScriptContext;
class JavascriptLibrary;
}

class JsrtContext : public FinalizableObject
{
public:
    static JsrtContext *New(JsrtRuntime * runtime);

    Js::ScriptContext * GetScriptContext() const;
    Js::JavascriptLibrary* GetJavascriptLibrary() const;
    JsrtRuntime * GetRuntime() const;
    void * GetExternalData() const;
    void SetExternalData(void * data);

    static JsrtContext * GetCurrent();
    static bool TrySetCurrent(JsrtContext * context);
    static bool Is(void * ref);

    virtual void Mark(Memory::Recycler * recycler) override;

    void DisposeNoUnlink();

protected:
    DEFINE_VTABLE_CTOR_NOBASE(JsrtContext);
    JsrtContext(JsrtRuntime * runtime);
    void Link();
    void Unlink();
    void SetJavascriptLibrary(Js::JavascriptLibrary * library);
private:
    Js::JavascriptLibrary *javascriptLibrary;
    JsrtRuntime *runtime;
    void *externalData = nullptr;
};

