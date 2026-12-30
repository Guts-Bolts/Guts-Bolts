# The Rust parts of the engine (rust/, docs/engine/rust.md).
#
# Builds rust/ with cargo into one static library and makes the target `gb_rust` for C++
# to link. Linking it also defines GB_HAS_RUST=1 and adds rust/include (gb_rust.h).
#
#   -DGB_RUST=AUTO  (default) use Rust when cargo and the Rust library for this platform
#                   are installed; otherwise build without it (the old C++ code is used)
#   -DGB_RUST=ON    Rust is required: stop with an error if it can't be built
#   -DGB_RUST=OFF   never use Rust
#
# The GB_RUST environment variable sets the default too (CI uses it, because the Android
# build runs CMake through Gradle). GB_HAVE_RUST says whether `gb_rust` exists.
#
# Every platform the engine builds for has a Rust target:
#   Linux / Windows (MinGW) / macOS   the computer's own (or CMAKE_OSX_ARCHITECTURES on a Mac)
#   Android                           aarch64-linux-android, armv7-linux-androideabi, x86_64-linux-android, i686-linux-android
#   iOS                               aarch64-apple-ios (phones), aarch64-apple-ios-sim / x86_64-apple-ios (simulator)
#   Web (Emscripten)                  wasm32-unknown-emscripten
# Install one with: rustup target add <name>

set(_gb_rust_default AUTO)
if(DEFINED ENV{GB_RUST} AND NOT "$ENV{GB_RUST}" STREQUAL "")
    set(_gb_rust_default "$ENV{GB_RUST}")
endif()
set(GB_RUST "${_gb_rust_default}" CACHE STRING "Build the Rust parts of the engine: AUTO, ON (required) or OFF")
set_property(CACHE GB_RUST PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${GB_RUST}" _gb_rust_mode)
if(_gb_rust_mode STREQUAL "TRUE" OR _gb_rust_mode STREQUAL "1" OR _gb_rust_mode STREQUAL "YES")
    set(_gb_rust_mode ON)
elseif(_gb_rust_mode STREQUAL "FALSE" OR _gb_rust_mode STREQUAL "0" OR _gb_rust_mode STREQUAL "NO")
    set(_gb_rust_mode OFF)
endif()

set(GB_HAVE_RUST OFF)
set(GB_RUST_DIR "${CMAKE_CURRENT_LIST_DIR}/../rust")
get_filename_component(GB_RUST_DIR "${GB_RUST_DIR}" ABSOLUTE)

# Says why Rust isn't used: an error when it's required, a note otherwise.
macro(_gb_rust_skip why)
    if(_gb_rust_mode STREQUAL "ON")
        message(FATAL_ERROR "GB_RUST=ON but the Rust parts can't be built: ${why}")
    endif()
    message(STATUS "Rust parts: off (${why}); the engine uses its C++ code instead")
endmacro()

function(_gb_rust_setup)
    if(_gb_rust_mode STREQUAL "OFF")
        message(STATUS "Rust parts: off (GB_RUST=OFF)")
        return()
    endif()
    if(TARGET gb_rust)
        set(GB_HAVE_RUST ON PARENT_SCOPE)
        return()
    endif()

    # The cargo on PATH first (on Windows that's MSYS2's, which makes MinGW libraries), then rustup's usual place.
    find_program(GB_CARGO cargo)
    if(NOT GB_CARGO)
        find_program(GB_CARGO cargo PATHS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")
    endif()
    if(NOT GB_CARGO)
        _gb_rust_skip("cargo isn't installed; get it from https://rustup.rs")
        return()
    endif()
    get_filename_component(_cargo_dir "${GB_CARGO}" DIRECTORY)
    find_program(GB_RUSTC rustc HINTS "${_cargo_dir}" NO_DEFAULT_PATH)
    find_program(GB_RUSTC rustc)
    if(NOT GB_RUSTC)
        _gb_rust_skip("cargo is installed but rustc isn't")
        return()
    endif()

    # Which Rust target matches what CMake is building for. "" = this computer's own.
    set(triple "")
    set(problem "")
    if(ANDROID)
        set(abi "${CMAKE_ANDROID_ARCH_ABI}")
        if(NOT abi)
            set(abi "${ANDROID_ABI}")
        endif()
        if(abi STREQUAL "arm64-v8a")
            set(triple aarch64-linux-android)
        elseif(abi STREQUAL "armeabi-v7a")
            set(triple armv7-linux-androideabi)
        elseif(abi STREQUAL "x86_64")
            set(triple x86_64-linux-android)
        elseif(abi STREQUAL "x86")
            set(triple i686-linux-android)
        else()
            set(problem "no Rust target for Android ABI '${abi}'")
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(archs "${CMAKE_OSX_ARCHITECTURES}")
        if(NOT archs)
            set(archs arm64)
        endif()
        list(LENGTH archs n)
        if(n GREATER 1)
            set(problem "building iOS for several CPUs at once (${archs}) isn't set up for Rust yet")
        elseif(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
            if(archs STREQUAL "arm64")
                set(triple aarch64-apple-ios-sim)
            elseif(archs STREQUAL "x86_64")
                set(triple x86_64-apple-ios)
            else()
                set(problem "no Rust target for the iOS simulator on '${archs}'")
            endif()
        else()
            if(archs STREQUAL "arm64")
                set(triple aarch64-apple-ios)
            else()
                set(problem "no Rust target for iOS on '${archs}'")
            endif()
        endif()
    elseif(EMSCRIPTEN)
        set(triple wasm32-unknown-emscripten)
    elseif(APPLE)
        set(archs "${CMAKE_OSX_ARCHITECTURES}")
        list(LENGTH archs n)
        if(n GREATER 1)
            set(problem "universal macOS builds (${archs}) aren't set up for Rust yet")
        elseif(archs STREQUAL "arm64")
            set(triple aarch64-apple-darwin)
        elseif(archs STREQUAL "x86_64")
            set(triple x86_64-apple-darwin)
        endif()
    elseif(WIN32)
        if(MSVC)
            set(triple x86_64-pc-windows-msvc)
        else()
            # MinGW / MSYS2 (what the Windows build uses). Named on purpose: a Rust set up
            # for Visual Studio would otherwise make a library the MinGW linker can't read.
            set(triple x86_64-pc-windows-gnu)
        endif()
    elseif(CMAKE_CROSSCOMPILING)
        set(problem "cross-compiling to ${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR} isn't set up for Rust yet")
    endif()
    if(problem)
        _gb_rust_skip("${problem}")
        return()
    endif()

    # Is Rust's standard library for that target installed? (rustup target add <triple>)
    set(target_args "")
    if(triple)
        set(target_args --target ${triple})
        execute_process(COMMAND "${GB_RUSTC}" --print target-libdir --target ${triple}
            OUTPUT_VARIABLE libdir OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc ERROR_QUIET)
        file(GLOB std_libs "${libdir}/libstd-*.rlib")
        if(NOT rc EQUAL 0 OR NOT std_libs)
            _gb_rust_skip("the Rust library for ${triple} isn't installed (rustup target add ${triple})")
            return()
        endif()
    endif()

    execute_process(COMMAND "${GB_RUSTC}" --version OUTPUT_VARIABLE rustc_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

    set(target_dir "${CMAKE_BINARY_DIR}/rust-target")
    if(triple)
        set(out_dir "${target_dir}/${triple}/release")
    else()
        set(out_dir "${target_dir}/release")
    endif()
    if(MSVC)
        set(lib "${out_dir}/gb_rust.lib")
    else()
        set(lib "${out_dir}/libgb_rust.a")
    endif()

    # The web build can't catch a Rust panic the way the others do, so there a bug stops
    # the page instead of falling back to C++ (docs/engine/rust.md).
    set(env_args "CARGO_TARGET_DIR=${target_dir}")
    if(EMSCRIPTEN)
        list(APPEND env_args "CARGO_TARGET_WASM32_UNKNOWN_EMSCRIPTEN_RUSTFLAGS=-Cpanic=abort")
    endif()

    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${GB_RUST_DIR}/src/*.rs")
    add_custom_command(
        OUTPUT "${lib}"
        COMMAND "${CMAKE_COMMAND}" -E env ${env_args}
                "${GB_CARGO}" build --release --locked --lib --manifest-path "${GB_RUST_DIR}/Cargo.toml" ${target_args}
        DEPENDS ${sources} "${GB_RUST_DIR}/Cargo.toml" "${GB_RUST_DIR}/Cargo.lock"
        WORKING_DIRECTORY "${GB_RUST_DIR}"
        COMMENT "Building the engine's Rust parts (${rustc_version}${triple})"
        USES_TERMINAL
        VERBATIM)
    add_custom_target(gb_rust_build DEPENDS "${lib}")

    add_library(gb_rust STATIC IMPORTED GLOBAL)
    set_target_properties(gb_rust PROPERTIES
        IMPORTED_LOCATION "${lib}"
        INTERFACE_INCLUDE_DIRECTORIES "${GB_RUST_DIR}/include"
        INTERFACE_COMPILE_DEFINITIONS "GB_HAS_RUST=1")
    add_dependencies(gb_rust gb_rust_build)

    # What Rust's standard library needs from the system (`cargo rustc -- --print native-static-libs`).
    set(native "")
    if(ANDROID)
        set(native log dl m)
    elseif(APPLE)
        set(native iconv System m)
    elseif(EMSCRIPTEN)
        set(native "")
    elseif(WIN32)
        set(native kernel32 advapi32 ntdll userenv ws2_32 bcrypt dbghelp synchronization)
    elseif(UNIX)
        find_package(Threads REQUIRED)
        set(native Threads::Threads ${CMAKE_DL_LIBS} m)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            list(APPEND native rt util)
        endif()
    endif()
    if(native)
        set_property(TARGET gb_rust APPEND PROPERTY INTERFACE_LINK_LIBRARIES ${native})
    endif()

    set(GB_HAVE_RUST ON PARENT_SCOPE)
    if(triple)
        message(STATUS "Rust parts: on (${rustc_version}, target ${triple})")
    else()
        message(STATUS "Rust parts: on (${rustc_version})")
    endif()
endfunction()

_gb_rust_setup()
