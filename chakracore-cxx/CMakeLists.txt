cmake_minimum_required(VERSION 3.28)
project(CHAKRACORE)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O3 -g")

option(DISABLE_JIT "Disable JIT compilation" OFF)
option(IN_DOCKER "Running in docker" OFF)

if (CC_USES_SYSTEM_ARCH OR NOT CHAKRACORE_BUILD)
    if (CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
        set(CC_TARGETS_AMD64 1)
    elseif (CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64")
        set(CC_TARGETS_ARM64 1)
    endif ()
endif ()

if (CC_TARGETS_AMD64)
    add_compile_definitions(STACK_BACK_TRACE ENABLE_DEBUG_STACK_BACK_TRACE=1)
elseif (CC_TARGETS_ARM64)
    add_compile_definitions(_ARM64_=1 __arm64__=1)
    set(CMAKE_SYSTEM_PROCESSOr "arm64")
else ()
    message(FATAL_ERROR "Unsupported target processor: ${CMAKE_SYSTEM_PROCESSOR}")
endif ()

add_compile_definitions(PROFILE_EXEC)

if (CMAKE_SYSTEM_NAME STREQUAL Linux)
    set(CC_TARGET_OS_LINUX 1)
elseif (CMAKE_SYSTEM_NAME STREQUAL Darwin)
    set(CC_TARGET_OS_OSX 1)
    if (NOT ICU_INCLUDE_PATH)
        set(ICU_INCLUDE_PATH "/opt/homebrew/opt/icu4c/include")
    endif()
    if (NOT DISABLE_JIT)
        set(DISABLE_JIT ON)
    endif()
endif ()

if (ICU_INCLUDE_PATH)
    set(ICU_LIBRARY_PATH "${ICU_INCLUDE_PATH}/../lib/")
    find_library(ICUUC icuuc PATHS ${ICU_LIBRARY_PATH} NO_DEFAULT_PATH)

    find_library(ICUIN icui18n PATHS ${ICU_LIBRARY_PATH} NO_DEFAULT_PATH)
    # In a default install, ICU header files are all in ICU_ROOT/include
    # However, for Node, the include/ folder is never generated, so we have to look
    # in NODE/deps/icu/source/{common|i18n} for headers
    set(ICU_INCLUDE_PATH
        "${ICU_INCLUDE_PATH}"
        "${ICU_INCLUDE_PATH}/../i18n/"
    )

    if (ICUUC)
        message("-- found ICU libs: ${ICU_LIBRARY_PATH}")
        set(ICU_LIBRARIES
            ${ICUUC}
            ${ICUIN}
        )
    endif ()
endif ()

if (SYSTEM_ICU OR (NOT ICU_INCLUDE_PATH))
    set(ICU_LIBRARIES "icuuc")
    set(ICU_LIBRARIES
        ${ICU_LIBRARIES}
        icui18n
    )
endif ()

if (CC_TARGETS_AMD64)
    add_compile_options(-msse4.2)

    if (NOT CMAKE_BUILD_TYPE STREQUAL Release)
        set(CAN_BUILD_WABT 1)
    endif ()
elseif (CC_TARGETS_ARM64)
    add_compile_definitions(__aarch64__ _M_ARM32_OR_ARM64)
    if (CC_TARGET_OS_OSX)
        add_compile_options(-arch arm64)
    endif ()
else ()
    message(FATAL_ERROR "Only AMD64, ARM, and ARM64 are supported")
endif ()

add_compile_definitions(TARGET_64 INT32VAR=1)

if (CAN_BUILD_WABT)
    add_compile_definitions(CAN_BUILD_WABT ENABLE_WABT)
endif ()

if (CMAKE_CXX_COMPILER_ID STREQUAL AppleClang
    OR CMAKE_CXX_COMPILER_ID STREQUAL Clang
    OR CMAKE_CXX_COMPILER_ID STREQUAL GNU)
endif ()

if (CC_TARGETS_AMD64)
    set(IS_64BIT_BUILD 1)
    add_compile_definitions(_M_X64 _M_AMD64 _AMD64_ VTUNE_PROFILING ASMJS_PLAT ENABLE_WASM ENABLE_WASM_THREADS ENABLE_WASM_SIMD)
elseif (CC_TARGETS_ARM64)
    set(IS_64BIT_BUILD 1)
    add_compile_definitions(_M_ARM64)
endif ()

add_compile_definitions(
    UNICODE
    _SAFECRT_USE_CPP_OVERLOADS=1
    __STDC_WANT_LIB_EXT1__=1
)

# todo: fix general visibility of the interface
# do not set to `fvisibility=hidden` as it is going to
# prevent the required interface is being exported
# clang by default sets fvisibility=default

# CXX WARNING FLAGS
add_compile_options(-Wall)
add_compile_options(-Wextra)
#add_compile_options(-Wold-style-cast)

# ignore in general
add_compile_options(-Wno-delayed-template-parsing-in-cxx20)
add_compile_options(-Wno-null-conversion)
add_compile_options(-Wno-pragmas)
add_compile_options(-Wno-int-to-void-pointer-cast)
add_compile_options(-Wno-switch)
add_compile_options(-Wno-return-type)
add_compile_options(-Wno-invalid-offsetof)
add_compile_options(-Wno-format)
add_compile_options(-Wno-tautological-constant-out-of-range-compare)
add_compile_options(-Wno-address-of-temporary)
add_compile_options(-Wno-null-arithmetic)
add_compile_options(-Wno-int-to-pointer-cast)
add_compile_options(-Wno-enum-compare-switch)
add_compile_options(-Wno-implicit-const-int-float-conversion)
add_compile_options(-Wno-nontrivial-memaccess)

# ignore for -Wall
add_compile_options(-Wno-reorder-ctor)
add_compile_options(-Wno-overloaded-virtual)
add_compile_options(-Wno-tautological-overlap-compare)
add_compile_options(-Wno-sometimes-uninitialized)

# ignore for -Wextra
add_compile_options(-Wno-sign-compare)
add_compile_options(-Wno-missing-field-initializers)
add_compile_options(-Wno-ignored-qualifiers)
add_compile_options(-Wno-cast-function-type-mismatch)
add_compile_options(-Wno-deprecated-copy-with-user-provided-copy)

# previously ignored by Warnings.h
add_compile_options(-Wno-unused-parameter)

# this keeps causing issues with the docker build even if paths are correct
add_compile_options(-Wno-nonportable-include-path)

# notes..
# -Wno-address-of-temporary  # vtinfo.h, VirtualTableInfo<T>::RegisterVirtualTable
# -Wno-null-conversion # Check shmemory.cpp and cs.cpp here...
# -Wno-return-type # switch unreachable code
# -Wno-switch # switch values not handled
# -W-enum-compare-switch # throws warning on enum1 == enum2 where both
# enums represent same value but do not share the type. ie. we use both AsmJsType
# and AsmJsRetType interchangably and filter things out by `default:` case.
# -W-tautological-constant-compare throws warning for checks known at compile time.
# Some of those checks are optimized out during compile / lto time, and others
# are platform / compiler dependent.
# -Wno-unknown-warning-option ... well, some of the new switches are not
# recognized by older compilers and they fail. So, put this one and not fail

add_compile_options(-fno-omit-frame-pointer)
add_compile_options(-fdelayed-template-parsing)

# CXX / CC COMPILER FLAGS
add_compile_options(
    -fasm-blocks
    -fms-extensions
    -fwrapv # Treat signed integer overflow as two's complement
)

# compile time profiling
option(CHAKRA_ENABLE_TIME_TRACE "Enable clang -ftime-trace" OFF)
if (CHAKRA_ENABLE_TIME_TRACE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-ftime-trace)
endif ()

# Only disable RTTI in release builds so that TrackAlloc works for debug and test builds
# Also disable RTTI when building a shared library
# TODO: why does the shared library break with rtti disabled?
if (CMAKE_BUILD_TYPE STREQUAL Release)
    add_compile_options(-fno-rtti)
endif ()

if (CMAKE_BUILD_TYPE STREQUAL Debug)
    add_compile_definitions(
        DBG=1
        DEBUG=1
        _DEBUG=1 # for PAL
        DBG_DUMP=1
        EXCEPTION_CHECK
        RECYCLER_STATS
        RECYCLER_STRESS
        # Flag to control availability of other flags to control regex debugging, tracing, profiling, etc.
        ENABLE_REGEX_CONFIG_OPTIONS=1
        BYTECODE_TESTING
        RECYCLER_NO_PAGE_REUSE
        VALIDATE_ARRAY
        ENABLE_ENTRYPOINT_CLEANUP_TRACE=1
        INLINE_CACHE_STATS
        FIELD_ACCESS_STATS
        MISSING_PROPERTY_STATS
        MEMSPECT_TRACKING
        RECYCLER_SLOW_CHECK_ENABLED
        RECYCLER_FINALIZE_CHECK
        RECYCLER_FREE_MEM_FILL
        RECYCLER_DUMP_OBJECT_GRAPH
        RECYCLER_MEMORY_VERIFY
        RECYCLER_ZERO_MEM_CHECK
        RECYCLER_TRACE
        RECYCLER_VERIFY_MARK
        PAGEALLOCATOR_PROTECT_FREEPAGE
        ARENA_MEMORY_VERIFY
        SEPARATE_ARENA
        ERROR_TRACE
        PROPERTY_RECORD_TRACE
    )
else ()
    add_compile_definitions(NDEBUG DBG_DUMP=0)
endif (CMAKE_BUILD_TYPE STREQUAL Debug)

if (IS_64BIT_BUILD)
    add_compile_definitions(
        BIT64=1
    )
endif (IS_64BIT_BUILD)

if (DISABLE_JIT)
    set(BuildJIT 0)
    add_compile_definitions(
        DISABLE_JIT=1
        ENABLE_NATIVE_CODEGEN=0
        ENABLE_PROFILE_INFO=0
        ENABLE_BACKGROUND_JOB_PROCESSOR=0
        ENABLE_BACKGROUND_PARSING=0
        DYNAMIC_INTERPRETER_THUNK=0
        DISABLE_DYNAMIC_PROFILE_DEFER_PARSE
        ENABLE_COPYONACCESS_ARRAY=0
    )
else ()
    set(BuildJIT 1)
    add_compile_definitions(
        ENABLE_NATIVE_CODEGEN=1
        ENABLE_PROFILE_INFO=1
        # Turn on fixed fields if JIT is enabled
        ENABLE_FIXED_FIELDS=1
        SUPPORT_FIXED_FIELDS_ON_PATH_TYPES
        ENABLE_BACKGROUND_JOB_PROCESSOR=1
        DYNAMIC_INTERPRETER_THUNK=1
        ENABLE_COPYONACCESS_ARRAY=1
        DYNAMIC_PROFILE_STORAGE
    )

    if (CMAKE_BUILD_TYPE STREQUAL Debug)
        add_compile_definitions(ENABLE_BACKGROUND_PARSING=1)
    endif ()
endif ()

enable_language(ASM)

if (CMAKE_SYSTEM_NAME STREQUAL Darwin)
    set(DYN_LIB_EXT "dylib")
else ()
    set(DYN_LIB_EXT "so")
endif ()

if (CC_TARGETS_ARM64)
    if (CC_TARGET_OS_LINUX)
        message(WARNING "ARM64 linux build has not yet been tested, this build is unsupported.")
    endif ()
    if (BuildJIT)
        message(WARNING "ARM64 Jit not yet functional on platforms other than windows.")
        message(WARNING "For use rather than development please build with Jit disabled --no-jit with ./build.sh or -DDISABLE_JIT=1 if using CMake directly")
    endif ()
endif ()

include_directories(${CMAKE_SOURCE_DIR}/target/cxxbridge)
include_directories(ffi/include)
include_directories(SYSTEM ${ICU_INCLUDE_PATH})

if (IN_DOCKER)
    include_directories(${CMAKE_SOURCE_DIR}/target/docker)
endif ()

# detect features
include_directories(SYSTEM /usr/local/include)

add_subdirectory(ffi)

add_subdirectory(pal)

add_subdirectory(lib)
