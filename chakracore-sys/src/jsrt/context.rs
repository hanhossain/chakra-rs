use crate::jsrt::ffi::bridge;
use crate::jsrt::{ChakraRt, JsError, JsRef};
pub(crate) use ffi::JsrtContext;

#[cxx::bridge]
mod ffi {
    unsafe extern "C++" {
        include!("JsrtContext.h");
        /// Each script context contains its own global object, distinct from the global object in other
        /// script contexts.
        ///
        /// A script context is managed by the Chakra garbage collector.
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

impl From<*mut JsrtContext> for JsRef {
    fn from(value: *mut JsrtContext) -> Self {
        JsRef(value.cast())
    }
}

/// A reference to a script context.
///
/// Each script context contains its own global object, distinct from the global object in other
/// script contexts.
///
/// Many Chakra hosting APIs require an 'active' script context, which can be set using
/// `JsSetCurrentContext`. Chakra hosting APIs that require a current context to be set will note
/// that explicitly in their documentation.
pub struct JsContext(pub(super) *mut JsrtContext);

impl JsContext {
    /// Sets the current script context on the thread.
    pub fn set_current(self) -> Result<JsContextGuard, JsError> {
        let previous = JsrtContext::GetCurrent();
        set_current_context(self.0)?;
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
