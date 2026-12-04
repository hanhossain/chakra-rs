#[cxx::bridge]
pub mod ffi {
    unsafe extern "C++" {
        include!("Memory/FfiRecycler.h");
        #[namespace = "Memory"]
        type FfiRecycler;

        fn ClearObjectBeforeCollectCallbacks(self: &FfiRecycler);
    }

    impl UniquePtr<FfiRecycler> {}
}
