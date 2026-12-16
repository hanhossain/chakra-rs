pub use self::ffi::{RecyclableObject, VarIs_RecyclableObject, VarTo_RecyclableObject};

#[cxx::bridge]
mod ffi {
    #[namespace = "Js"]
    extern "C++" {
        include!("Types/RecyclableObject.h");
        type RecyclableObject;
    }

    #[namespace = "Js"]
    unsafe extern "C++" {
        include!("Types/FfiRecyclableObject.h");
        fn VarIs_RecyclableObject(object: &JsValueRef) -> bool;
        fn VarTo_RecyclableObject(object: &JsValueRef) -> &RecyclableObject;
    }

    extern "C++" {
        type JsValueRef = crate::jsrt::JsValueRef;
    }
}
