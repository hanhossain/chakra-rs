#pragma once

#include <memory>

class JsrtContext;

namespace Js {
class ScriptContext;

class FfiScriptContext {
public:
    explicit FfiScriptContext(ScriptContext *script_context);

    static std::unique_ptr<FfiScriptContext> FfiNew(ScriptContext *script_context);
    JsrtContext *GetJsrtContext() const;
private:
    ScriptContext *script_context_;
};
} // namespace Js
