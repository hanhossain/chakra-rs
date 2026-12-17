use crate::jsrt::JsError;
use crate::jsrt::ffi::bridge;
pub use ffi::JsrtContext;

#[cxx::bridge]
mod ffi {
    unsafe extern "C++" {
        include!("JsrtContext.h");
        /// Each script context contains its own global object, distinct from the global object in
        /// other script contexts.
        type JsrtContext;
        type JsrtRuntime = crate::jsrt::runtime::JsrtRuntime;
        #[Self = JsrtContext]
        unsafe fn New(runtime: *mut JsrtRuntime) -> *mut JsrtContext;
        #[Self = JsrtContext]
        fn GetCurrent() -> *mut JsrtContext;
    }
}

pub struct JsContext(pub(super) *mut JsrtContext);

impl JsContext {
    pub fn set_current(self) -> Result<JsContextGuard, JsError> {
        let previous = JsrtContext::GetCurrent();
        unsafe {
            bridge::JsSetCurrentContext(self.0).as_result()?;
        }

        Ok(JsContextGuard { previous })
    }
}

pub struct JsContextGuard {
    previous: *mut JsrtContext,
}

impl Drop for JsContextGuard {
    fn drop(&mut self) {
        unsafe {
            if let Err(err) = bridge::JsSetCurrentContext(self.previous).as_result() {
                tracing::warn!(?err, "Failed to reset context");
            }
        }
    }
}
