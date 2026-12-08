pub use ffi::RecyclableObject;

#[cxx::bridge]
mod ffi {
    #[namespace = "Js"]
    unsafe extern "C++" {
        include!("Types/RecyclableObject.h");
        type RecyclableObject;
        type ScriptContext = crate::runtime::base::script_context::ScriptContext;
        fn GetScriptContext(self: &RecyclableObject) -> *mut ScriptContext;
    }
}
