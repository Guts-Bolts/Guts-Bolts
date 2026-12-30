# A tiny project that only builds the engine's Rust library (cmake/GbRust.cmake) and the
# bridge test (tests/RustBridgeTests.cpp) with each platform's own compilers: Linux,
# Windows (MinGW), macOS, iOS, Android and the web. The full engine takes a long time to
# build, and most platforms only build on main, so .github/workflows/rust.yml runs this on
# every pull request that touches the Rust parts, to catch a platform that won't link first.
#
#   cmake -S tests/rust-link-check -B build-rust-check -DGB_RUST=ON && cmake --build build-rust-check
cmake_minimum_required(VERSION 3.20)
project(GbRustLinkCheck LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/GbRust.cmake)
if(NOT GB_HAVE_RUST)
    message(FATAL_ERROR "This check needs Rust (configure with -DGB_RUST=ON to see why it's missing)")
endif()

if(ANDROID)
    # Android apps are shared libraries that the Java side loads.
    add_library(RustBridgeTests SHARED ${CMAKE_CURRENT_LIST_DIR}/../RustBridgeTests.cpp)
    target_link_options(RustBridgeTests PRIVATE -Wl,--no-undefined)
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_executable(RustBridgeTests MACOSX_BUNDLE ${CMAKE_CURRENT_LIST_DIR}/../RustBridgeTests.cpp)
    set_target_properties(RustBridgeTests PROPERTIES
        MACOSX_BUNDLE_GUI_IDENTIFIER net.gutsandbolts.rustcheck
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER net.gutsandbolts.rustcheck)
else()
    add_executable(RustBridgeTests ${CMAKE_CURRENT_LIST_DIR}/../RustBridgeTests.cpp)
endif()
if(EMSCRIPTEN)
    # The same exception setting as the web Player (CMakeLists.txt).
    target_compile_options(RustBridgeTests PRIVATE -fwasm-exceptions)
    target_link_options(RustBridgeTests PRIVATE -fwasm-exceptions)
endif()
target_link_libraries(RustBridgeTests PRIVATE gb_rust)

enable_testing()
if(NOT CMAKE_CROSSCOMPILING OR EMSCRIPTEN)
    if(EMSCRIPTEN)
        add_test(NAME RustBridgeTests COMMAND node $<TARGET_FILE:RustBridgeTests>)
    else()
        add_test(NAME RustBridgeTests COMMAND RustBridgeTests)
    endif()
endif()
