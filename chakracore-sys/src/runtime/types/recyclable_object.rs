pub use ffi::{RecyclableObject, ScriptContext};

#[cxx::bridge]
mod ffi {
    #[namespace = "Js"]
    unsafe extern "C++" {
        include!("Types/RecyclableObject.h");
        type RecyclableObject;
        type ScriptContext;
        fn GetScriptContext(self: &RecyclableObject) -> *mut ScriptContext;
    }
}
