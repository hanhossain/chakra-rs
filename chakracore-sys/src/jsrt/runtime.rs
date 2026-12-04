use crate::common::memory::allocation_policy_manager::AllocationPolicyManager;
use crate::jsrt::ffi::bridge;
use crate::jsrt::{ChakraRt, JsContext, JsContextRef, JsError, JsRuntimeAttributes, JsrtContext};
use crate::runtime::base::thread_context::{
    FfiThreadContext, ThreadContextFlags, ThreadContextScope,
};
use cxx::UniquePtr;
pub use ffi::JsrtRuntime;
use std::ffi::c_void;

#[cxx::bridge]
mod ffi {
    unsafe extern "C++" {
        include!("JsrtRuntime.h");
        type JsrtRuntime;
        type FfiThreadContext = super::FfiThreadContext;
        #[Self = JsrtRuntime]
        fn FfiNew(thread_context: &UniquePtr<FfiThreadContext>) -> UniquePtr<JsrtRuntime>;
    }
}

pub struct JsRuntime {
    thread_context: Option<UniquePtr<FfiThreadContext>>,
    inner_handle: Option<UniquePtr<ffi::JsrtRuntime>>,
}

impl JsRuntime {
    pub fn create(attributes: JsRuntimeAttributes) -> Result<Self, JsError> {
        bridge::VALIDATE_ENTER_CURRENT_THREAD();

        let disable_background_work =
            attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeDisableBackgroundWork);
        let policy_manager = AllocationPolicyManager::FfiNew(!disable_background_work);
        let enable_experimental_features =
            attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeEnableExperimentalFeatures);

        let thread_context =
            create_thread_context(attributes, policy_manager, enable_experimental_features)?;

        let handle = ffi::JsrtRuntime::FfiNew(&thread_context);
        Ok(Self {
            thread_context: Some(thread_context),
            inner_handle: Some(handle),
        })
    }

    /// Creates a script context for running scripts.
    ///
    /// Each script context has its own global object that is isolated from all other script
    /// contexts.
    pub fn create_context(&self) -> Result<JsContext, JsError> {
        let mut context: *mut JsrtContext = std::ptr::null_mut();
        ChakraRt::global_api_wrapper(|| {
            let thread_context = self.thread_context.as_ref().unwrap();
            let scope = ThreadContextScope::FfiNew(&thread_context);
            if !scope.IsValid() {
                return Err(JsError::JsErrorWrongThread);
            }

            let runtime = self.inner_handle.as_ref().unwrap().as_mut_ptr();
            unsafe { context = JsrtContext::New(runtime) };
            Ok(())
        })?;
        Ok(JsContext(JsContextRef(context as *mut c_void)))
    }
}

impl Drop for JsRuntime {
    fn drop(&mut self) {
        let thread_context = self.thread_context.take().unwrap();
        let mut scope = ThreadContextScope::FfiNew(&thread_context);

        // Invoke and clear the callbacks while the contexts and runtime are still available
        thread_context
            .get_recycler()
            .ClearObjectBeforeCollectCallbacks();

        thread_context.MarkContextsForClose();

        let _ = self.inner_handle.take();
        drop(thread_context);
        scope.pin_mut().Invalidate();
    }
}

fn create_thread_context(
    attributes: JsRuntimeAttributes,
    policy_manager: UniquePtr<AllocationPolicyManager>,
    enable_experimental_features: bool,
) -> Result<UniquePtr<FfiThreadContext>, JsError> {
    let mut thread_context = UniquePtr::null();
    ChakraRt::global_api_wrapper(|| {
        thread_context = FfiThreadContext::FfiNew(policy_manager, enable_experimental_features);
    })?;

    {
        let mut thread_context = thread_context.pin_mut();

        if attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeDisableBackgroundWork) {
            thread_context.as_mut().OptimizeForManyInstances(true);
            // TODO (hanhossain): this should follow ENABLE_NATIVE_CODEGEN
            #[cfg(target_arch = "x86_64")]
            thread_context.as_mut().EnableBgJit(false);
        }

        if attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeAllowScriptInterrupt) {
            thread_context
                .as_mut()
                .SetThreadContextFlag(ThreadContextFlags::ThreadContextFlagCanDisableExecution);
        }

        if attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeDisableEval) {
            thread_context
                .as_mut()
                .SetThreadContextFlag(ThreadContextFlags::ThreadContextFlagEvalDisabled);
        }

        if attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeDisableNativeCodeGeneration) {
            thread_context
                .as_mut()
                .SetThreadContextFlag(ThreadContextFlags::ThreadContextFlagNoJIT);
        }

        if attributes
            .contains(JsRuntimeAttributes::JsRuntimeAttributeDisableExecutablePageAllocation)
        {
            thread_context.as_mut().SetThreadContextFlag(
                ThreadContextFlags::ThreadContextFlagNoJIT
                    | ThreadContextFlags::ThreadContextFlagNoDynamicThunks,
            );
        }

        if attributes.contains(JsRuntimeAttributes::JsRuntimeAttributeDisableFatalOnOOM) {
            thread_context
                .as_mut()
                .SetThreadContextFlag(ThreadContextFlags::ThreadContextFlagDisableFatalOnOOM);
        }

        thread_context.as_mut().ResetCurrentThread();
        thread_context.as_mut().SetJSRTRuntime(true);
    }
    Ok(thread_context)
}
