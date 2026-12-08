pub(crate) use ffi::{FfiScriptContext, ScriptContext};

#[cxx::bridge]
mod ffi {
    #[namespace = "Js"]
    unsafe extern "C++" {
        include!("Base/FfiScriptContext.h");
        type FfiScriptContext;
        type ScriptContext;

        #[Self = FfiScriptContext]
        unsafe fn FfiNew(script_context: *mut ScriptContext) -> UniquePtr<FfiScriptContext>;
        fn GetJsrtContext(self: &FfiScriptContext) -> *mut JsrtContext;
    }

    extern "C++" {
        type JsrtContext = crate::jsrt::JsrtContext;
    }
}
