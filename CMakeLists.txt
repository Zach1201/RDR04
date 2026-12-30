cmake_minimum_required(VERSION 3.16)
project(red_dead_revolver_native LANGUAGES C)

include(CTest)

if(MSVC)
    message(FATAL_ERROR "Use the Android NDK clang or a host Clang/Zig C compiler; MSVC does not support this C11 source set's compiler builtins.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(RDR_CORE_SOURCES
    native/assets.c
    native/geometry.c
    native/grid.c
    native/inflate.c
    native/lifecycle.c
    native/pose.c
    native/runtime.c
    native/simulation.c
    native/update.c
    native/vector.c
)

add_library(rdr_core STATIC ${RDR_CORE_SOURCES})
set_target_properties(rdr_core PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
)
target_include_directories(rdr_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/native")
target_compile_options(rdr_core PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
if(UNIX)
    target_link_libraries(rdr_core PUBLIC m)
endif()

add_library(rdr_api STATIC native/android_api.c)
set_target_properties(rdr_api PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(rdr_api PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/native")
target_compile_options(rdr_api PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_api PUBLIC rdr_core)

# Android application-facing library. This is a C ABI; a Java/Kotlin app may
# load it with System.loadLibrary and call it from a thin JNI adapter.
add_library(rdr_android SHARED native/android_api.c)
target_include_directories(rdr_android PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/native")
target_compile_options(rdr_android PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_android PRIVATE rdr_core)
set_target_properties(rdr_android PROPERTIES
    OUTPUT_NAME rdr_android
    C_VISIBILITY_PRESET hidden
)

# Keep the shared-library ABI limited to the explicitly default-visible API.
# Linux and Android linkers support --no-undefined; Android additionally needs
# 16 KiB maximum ELF load-segment alignment for devices with 16 KiB pages.
if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(rdr_android PRIVATE "-Wl,--no-undefined")
endif()
if(ANDROID)
    target_link_options(rdr_android PRIVATE "-Wl,-z,max-page-size=16384")
endif()

add_executable(rdr_api_smoke tests/native_api_smoke.c)
target_compile_options(rdr_api_smoke PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_api_smoke PRIVATE rdr_api)

add_executable(rdr_api_shared_smoke tests/native_api_smoke.c)
target_compile_options(rdr_api_shared_smoke PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_api_shared_smoke PRIVATE rdr_android)

add_executable(rdr_api_contract tests/native_api_contract.c)
target_compile_options(rdr_api_contract PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_api_contract PRIVATE rdr_api)

if(BUILD_TESTING AND NOT ANDROID)
    add_test(NAME rdr_public_api_smoke COMMAND rdr_api_smoke)
    add_test(NAME rdr_public_api_shared_smoke COMMAND rdr_api_shared_smoke)
    add_test(NAME rdr_public_api_contract COMMAND rdr_api_contract)
endif()
