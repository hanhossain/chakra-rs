pub use ffi::AllocationPolicyManager;

#[cxx::bridge]
mod ffi {
    unsafe extern "C++" {
        include!("Memory/AllocationPolicyManager.h");
        type AllocationPolicyManager;
        #[Self = AllocationPolicyManager]
        fn FfiNew(needConcurrencySupport: bool) -> UniquePtr<AllocationPolicyManager>;
    }
}
