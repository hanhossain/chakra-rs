#[cxx::bridge]
mod ffi {
    extern "C++" {
        include!("Types/RecyclableObject.h");
    }
}
