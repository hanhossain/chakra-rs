#[cxx::bridge]
pub mod ffi {
    unsafe extern "C++" {
        include!("Memory/AllocationPolicyManager.h");
        type AllocationPolicyManager;
        #[Self = AllocationPolicyManager]
        fn FfiNew(needConcurrencySupport: bool) -> UniquePtr<AllocationPolicyManager>;
    }
}
