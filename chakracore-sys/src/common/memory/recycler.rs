pub use ffi::Recycler;

#[cxx::bridge]
mod ffi {
    #[namespace = "Memory"]
    unsafe extern "C++" {
        include!("Memory/Recycler.h");
        type Recycler;

        fn ClearObjectBeforeCollectCallbacks(self: Pin<&mut Recycler>);
    }
}
