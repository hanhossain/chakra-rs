#[cxx::bridge]
pub mod ffi {
    unsafe extern "C++" {
        include!("Base/FfiThreadContext.h");
        type FfiThreadContext;
        type AllocationPolicyManager =
            crate::common::memory::allocation_policy_manager::ffi::AllocationPolicyManager;
        #[namespace = "Memory"]
        type FfiRecycler = crate::common::memory::recycler::ffi::FfiRecycler;
        #[Self = FfiThreadContext]
        fn FfiNew(
            policyManager: UniquePtr<AllocationPolicyManager>,
            enableExperimentalFeatures: bool,
        ) -> UniquePtr<FfiThreadContext>;
        fn SetThreadContextFlag(
            self: Pin<&mut FfiThreadContext>,
            threadContextFlag: ThreadContextFlags,
        );
        fn OptimizeForManyInstances(
            self: Pin<&mut FfiThreadContext>,
            optimizeForManyInstances: bool,
        );
        // TODO (hanhossain): this should follow ENABLE_NATIVE_CODEGEN
        #[cfg(target_arch = "x86_64")]
        fn EnableBgJit(self: Pin<&mut FfiThreadContext>, enableBgJit: bool);
        fn ResetCurrentThread(self: Pin<&mut FfiThreadContext>);
        fn SetJSRTRuntime(self: Pin<&mut FfiThreadContext>, isJsrtRuntime: bool);
        fn get_recycler(self: &FfiThreadContext) -> UniquePtr<FfiRecycler>;
        fn MarkContextsForClose(self: &FfiThreadContext);
        type ThreadContextFlags;
    }

    #[repr(i32)]
    #[derive(BitOr)]
    enum ThreadContextFlags {
        ThreadContextFlagNoFlag = 0x00000000,
        ThreadContextFlagCanDisableExecution = 0x00000001,
        ThreadContextFlagEvalDisabled = 0x00000002,
        ThreadContextFlagNoJIT = 0x00000004,
        ThreadContextFlagDisableFatalOnOOM = 0x00000008,
        ThreadContextFlagNoDynamicThunks = 0x00000010,
    }
}
