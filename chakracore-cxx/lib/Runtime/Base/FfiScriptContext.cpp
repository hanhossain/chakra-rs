#include "FfiScriptContext.h"

#include "Library/JavascriptLibrary.h"
#include "ScriptContext.h"

namespace Js {
FfiScriptContext::FfiScriptContext(ScriptContext *script_context) : script_context_(script_context) {}
std::unique_ptr<FfiScriptContext> FfiScriptContext::FfiNew(ScriptContext *script_context) {
    return std::make_unique<FfiScriptContext>(script_context);
}
JsrtContext *FfiScriptContext::GetJsrtContext() const {
    return (JsrtContext *)script_context_->GetLibrary()->GetJsrtContext();
}
} // namespace Js
