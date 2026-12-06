use crate::jsrt::ffi::bridge;
use crate::jsrt::{ChakraRt, JsContextRef, JsError};
pub use ffi::JsrtContext;

#[cxx::bridge]
mod ffi {
    unsafe extern "C++" {
        include!("JsrtContext.h");
        type JsrtContext;
        type JsrtRuntime = crate::jsrt::runtime::JsrtRuntime;
        #[Self = JsrtContext]
        unsafe fn New(runtime: *mut JsrtRuntime) -> *mut JsrtContext;
        #[Self = JsrtContext]
        fn GetCurrent() -> *mut JsrtContext;
        #[Self = JsrtContext]
        unsafe fn TrySetCurrent(context: *mut JsrtContext) -> bool;
    }
}

pub struct JsContext(pub(super) JsContextRef);

impl JsContext {
    /// Sets the current script context on the thread.
    pub fn set_current(self) -> Result<JsContextGuard, JsError> {
        let previous = JsrtContext::GetCurrent();
        set_current_context(self.0.jsrt_context())?;
        Ok(JsContextGuard { previous })
    }
}

pub struct JsContextGuard {
    previous: *mut JsrtContext,
}

impl Drop for JsContextGuard {
    fn drop(&mut self) {
        if let Err(err) = set_current_context(self.previous) {
            tracing::warn!(?err, "Failed to reset context");
        }
    }
}

fn set_current_context(context: *mut JsrtContext) -> Result<(), JsError> {
    bridge::VALIDATE_ENTER_CURRENT_THREAD();

    ChakraRt::global_api_wrapper(|| unsafe {
        if !JsrtContext::TrySetCurrent(context) {
            Err(JsError::JsErrorWrongThread)
        } else {
            Ok(())
        }
    })?;
    Ok(())
}
