use std::path::{Path, PathBuf};

fn main() {
    let bridges = [
        "src/common/memory/allocation_policy_manager.rs",
        "src/common/memory/recycler.rs",
        "src/common/util.rs",
        "src/config.rs",
        "src/helpers.rs",
        "src/jsrt/context.rs",
        "src/jsrt/ffi.rs",
        "src/jsrt/runtime.rs",
        "src/logger.rs",
        "src/pal.rs",
        "src/runtime/base/thread_context.rs",
        "src/runtime/platform_agnostic.rs",
        "src/str_helper.rs",
        "src/runtime/types/recyclable_object.rs",
    ];
    let mut cxx_bridge = cxx_build::bridges(bridges);

    if !cxx_bridge.get_compiler().is_like_clang() {
        println!("cargo::error=Must use a clang compiler");
        return;
    }

    let c_compiler = cxx_bridge.clone();

    let icu_path = Path::new("/opt/homebrew/opt/icu4c@78");

    let target_os = std::env::var("CARGO_CFG_TARGET_OS").unwrap();
    let target_arch = std::env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let debug: bool = std::env::var("DEBUG").unwrap().parse::<bool>().unwrap();
    let optimized = std::env::var("CARGO_FEATURE_OPTIMIZED_TESTS").is_ok();
    let build_type = match (optimized, debug) {
        (false, true) => "Debug",
        (true, true) => "RelWithDebInfo",
        (_, false) => "Release",
    };

    cxx_bridge
        .std("c++23")
        .flag("-fcolor-diagnostics")
        // disable c++ warnings until regular cmake build no longer has warnings
        .warnings(false)
        .flag("-fms-extensions")
        .define("PAL_STDCPP_COMPAT", None)
        .define("PROFILE_EXEC", None)
        .define("TARGET_64", None)
        .define("UNICODE", None)
        .define("RECYCLER_STATS", None)
        .define("RECYCLER_STRESS", None)
        .define("BIT64", Some("1"))
        .define("INT32VAR", Some("1"));

    if target_arch == "x86_64" {
        cxx_bridge.define("ENABLE_NATIVE_CODEGEN", Some("1"));
        cxx_bridge.define("ENABLE_PROFILE_INFO", Some("1"));
        cxx_bridge.define("ENABLE_BACKGROUND_JOB_PROCESSOR", Some("1"));
        cxx_bridge.define("DYNAMIC_INTERPRETER_THUNK", Some("1"));
        cxx_bridge.define("STACK_BACK_TRACE", None);
        cxx_bridge.define("ENABLE_DEBUG_STACK_BACK_TRACE", Some("1"));
        cxx_bridge.define("ENABLE_FIXED_FIELDS", Some("1"));
        cxx_bridge.define("ENABLE_COPYONACCESS_ARRAY", Some("1"));
        cxx_bridge.define("SUPPORT_FIXED_FIELDS_ON_PATH_TYPES", None);
        cxx_bridge.define("DYNAMIC_PROFILE_STORAGE", None);
        cxx_bridge.define("_M_X64", None);
        cxx_bridge.define("_M_AMD64", None);
        cxx_bridge.define("_AMD64_", None);
        cxx_bridge.define("VTUNE_PROFILING", None);
        cxx_bridge.define("ASMJS_PLAT", None);
        cxx_bridge.define("ENABLE_WASM", None);
        cxx_bridge.define("ENABLE_WASM_THREADS", None);
        cxx_bridge.define("ENABLE_WASM_SIMD", None);

        if build_type != "Release" {
            cxx_bridge.define("CAN_BUILD_WABT", None);
            cxx_bridge.define("ENABLE_WABT", None);
        }

        if build_type == "Debug" {
            cxx_bridge.define("ENABLE_BACKGROUND_PARSING", Some("1"));
        }
    } else {
        cxx_bridge.define("ENABLE_NATIVE_CODEGEN", Some("0"));
        cxx_bridge.define("ENABLE_PROFILE_INFO", Some("0"));
        cxx_bridge.define("ENABLE_BACKGROUND_PARSING", Some("0"));
        cxx_bridge.define("ENABLE_BACKGROUND_JOB_PROCESSOR", Some("0"));
        cxx_bridge.define("DYNAMIC_INTERPRETER_THUNK", Some("0"));
        cxx_bridge.define("ENABLE_COPYONACCESS_ARRAY", Some("0"));
        cxx_bridge.define("DISABLE_JIT", Some("1"));
        cxx_bridge.define("_ARM64_", Some("1"));
        cxx_bridge.define("__arm64__", Some("1"));
        cxx_bridge.define("__aarch64__", None);
        cxx_bridge.define("_M_ARM32_OR_ARM64", None);
        cxx_bridge.define("_M_ARM64", None);
        cxx_bridge.define("DISABLE_DYNAMIC_PROFILE_DEFER_PARSE", None);
    }

    if build_type == "Debug" {
        cxx_bridge.define("DBG", Some("1"));
        cxx_bridge.define("DEBUG", Some("1"));
        cxx_bridge.define("_DEBUG", Some("1"));
        cxx_bridge.define("DBG_DUMP", Some("1"));
        // Flag to control availability of other flags to control regex debugging, tracing, profiling, etc.
        cxx_bridge.define("ENABLE_REGEX_CONFIG_OPTIONS", Some("1"));
        cxx_bridge.define("EXCEPTION_CHECK", None);
        cxx_bridge.define("BYTECODE_TESTING", None);
        cxx_bridge.define("RECYCLER_NO_PAGE_REUSE", None);
        cxx_bridge.define("VALIDATE_ARRAY", None);
        cxx_bridge.define("ENABLE_ENTRYPOINT_CLEANUP_TRACE", Some("1"));
        cxx_bridge.define("INLINE_CACHE_STATS", None);
        cxx_bridge.define("FIELD_ACCESS_STATS", None);
        cxx_bridge.define("MISSING_PROPERTY_STATS", None);
        cxx_bridge.define("MEMSPECT_TRACKING", None);
        cxx_bridge.define("RECYCLER_SLOW_CHECK_ENABLED", None);
        cxx_bridge.define("RECYCLER_FINALIZE_CHECK", None);
        cxx_bridge.define("RECYCLER_FREE_MEM_FILL", None);
        cxx_bridge.define("RECYCLER_DUMP_OBJECT_GRAPH", None);
        cxx_bridge.define("RECYCLER_MEMORY_VERIFY", None);
        cxx_bridge.define("RECYCLER_ZERO_MEM_CHECK", None);
        cxx_bridge.define("RECYCLER_TRACE", None);
        cxx_bridge.define("RECYCLER_VERIFY_MARK", None);
        cxx_bridge.define("PAGEALLOCATOR_PROTECT_FREEPAGE", None);
        cxx_bridge.define("ARENA_MEMORY_VERIFY", None);
        cxx_bridge.define("SEPARATE_ARENA", None);
        cxx_bridge.define("ERROR_TRACE", None);
        cxx_bridge.define("PROPERTY_RECORD_TRACE", None);
    } else {
        cxx_bridge.define("DBG_DUMP", Some("0"));
    }

    cxx_bridge
        .include("../chakracore-cxx/ffi/include")
        .include("../chakracore-cxx/lib/Common")
        .include("../chakracore-cxx/lib/Common/Interface/include")
        .include("../chakracore-cxx/lib/Common/PlatformAgnostic/include")
        .include("../chakracore-cxx/lib/Jsrt")
        .include("../chakracore-cxx/lib/Runtime")
        .include("../chakracore-cxx/pal/inc")
        .include("../chakracore-cxx/pal/inc/rt");

    if target_os == "macos" {
        cxx_bridge.include(icu_path.join("include"));
    }

    cxx_bridge.compile("binding");

    let out_dir = std::env::var("OUT_DIR").unwrap();
    let target = std::env::var("TARGET").unwrap();
    if !out_dir.contains(&target) && std::env::var("RUSTC_WRAPPER").is_err() {
        let cxx_header = format!("{out_dir}/cxxbridge/include/rust/cxx.h");
        let docker_cxx_header = PathBuf::from("../target/docker/rust/cxx.h");
        dbg!(&cxx_header, &docker_cxx_header);
        let cxx_header_content = std::fs::read(&cxx_header).unwrap();
        let docker_header_content = std::fs::read(&docker_cxx_header)
            .inspect_err(|err| eprintln!("Failed to read file: {err}"))
            .unwrap_or_default();
        if cxx_header_content != docker_header_content {
            std::fs::create_dir_all(docker_cxx_header.parent().unwrap()).unwrap();
            std::fs::copy(cxx_header, docker_cxx_header).unwrap();
        }
    }

    if std::env::var("CARGO_FEATURE_COMPILE_CPP").is_ok() {
        if let Ok(chakra_build) = std::env::var("CHAKRA_BUILD") {
            update_local_link_search(&chakra_build, "chakracore-cxx/lib");
            println!("cargo::rerun-if-changed={chakra_build}/chakracore-cxx/lib");

            update_local_link_search(&chakra_build, "chakracore-cxx/ffi");
            println!("cargo::rerun-if-changed={chakra_build}/chakracore-cxx/ffi");
        } else {
            let mut config = cmake::Config::new("..");
            config
                .init_c_cfg(c_compiler.clone())
                .init_cxx_cfg(c_compiler)
                .generator("Ninja")
                .define("CMAKE_COLOR_DIAGNOSTICS", "ON")
                .env("CLICOLOR_FORCE", "1")
                .profile(build_type)
                .build_target("ChakraCoreStatic");

            if target_os == "macos" {
                config
                    .define("DISABLE_JIT", "ON")
                    .define("ICU_INCLUDE_PATH", icu_path.join("include"));
            }

            config.always_configure(false);
            let mut dst = config.build();
            dst.push("build");
            let chakra_build = dst.to_str().unwrap();
            update_local_link_search(chakra_build, "chakracore-cxx/lib");
            update_local_link_search(chakra_build, "chakracore-cxx/ffi");
        }

        println!("cargo::rustc-link-lib=ChakraCoreStatic");
        println!("cargo::rustc-link-lib=Chakra.Ffi");

        if target_os == "macos" {
            println!("cargo::rustc-link-search=native={}/lib", icu_path.display());

            println!("cargo::rustc-link-lib=framework=CoreFoundation");
        }

        println!("cargo::rustc-link-lib=icuuc");
        println!("cargo::rustc-link-lib=icui18n");
    }

    println!("cargo::rerun-if-changed=../chakracore-cxx/ffi/");
    println!("cargo::rerun-if-changed=../chakracore-cxx/lib/");
    println!("cargo::rerun-if-changed=../chakracore-cxx/pal/");
    println!("cargo::rerun-if-changed=../chakracore-cxx/CMakeLists.txt");
    println!("cargo::rerun-if-changed=../CMakeLists.txt");
    println!("cargo::rerun-if-env-changed=CHAKRA_BUILD");
}

fn update_local_link_search(chakra_build: &str, path: &str) {
    println!("cargo::rustc-link-search=native={chakra_build}/{path}");
}
