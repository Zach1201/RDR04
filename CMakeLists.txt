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
    native/ee_memory.c
    native/ee_cpu.c
    native/inflate.c
    native/lifecycle.c
    native/loader.c
    native/pose.c
    native/runtime.c
    native/scene.c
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
    # Built only when the diagnostic APK requests its separate JNI bridge.
    add_subdirectory(android/diagnostics EXCLUDE_FROM_ALL)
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

add_executable(rdr_grid_safety_test tools/grid_safety_test.c)
target_compile_options(rdr_grid_safety_test PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_grid_safety_test PRIVATE rdr_core)

add_executable(rdr_runtime_scene_test tests/runtime_scene.c)
target_compile_options(rdr_runtime_scene_test PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(rdr_runtime_scene_test PRIVATE rdr_core)

if(ANDROID OR (BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    add_executable(rdr_posix_disc_test tests/posix_disc_test.c android/posix_disc.c)
    target_include_directories(rdr_posix_disc_test PRIVATE android native)
    target_compile_options(rdr_posix_disc_test PRIVATE -Wall -Wextra -Werror)
    if(NOT ANDROID)
        add_test(NAME rdr_posix_disc COMMAND rdr_posix_disc_test)
        set_tests_properties(rdr_posix_disc PROPERTIES LABELS "headless;iso-free" TIMEOUT 30)
    endif()
endif()

if(BUILD_TESTING AND NOT ANDROID)
    foreach(fixture IN ITEMS physics_schedule impact_response)
        add_executable(rdr_${fixture}_test tests/${fixture}.c)
        target_compile_options(rdr_${fixture}_test PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
        target_link_libraries(rdr_${fixture}_test PRIVATE rdr_core)
        add_test(NAME rdr_${fixture} COMMAND rdr_${fixture}_test)
        set_tests_properties(rdr_${fixture} PROPERTIES LABELS "headless;iso-free" TIMEOUT 30)
    endforeach()
    option(ZAI_EE_STRICT "Test alternative EE expectations; known differences currently fail" OFF)
    foreach(fixture IN ITEMS zai_ee_integer zai_ee_control_flow zai_ee_memory_contract zai_ee_services)
        add_executable(rdr_${fixture} tests/${fixture}.c)
        target_compile_options(rdr_${fixture} PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
        target_link_libraries(rdr_${fixture} PRIVATE rdr_core)
        if(ZAI_EE_STRICT)
            target_compile_definitions(rdr_${fixture} PRIVATE ZAI_EE_STRICT=1)
        endif()
        add_test(NAME rdr_${fixture} COMMAND rdr_${fixture})
        set_tests_properties(rdr_${fixture} PROPERTIES LABELS "headless;iso-free" TIMEOUT 120)
    endforeach()
    add_test(NAME rdr_public_api_smoke COMMAND rdr_api_smoke)
    add_test(NAME rdr_public_api_shared_smoke COMMAND rdr_api_shared_smoke)
    add_test(NAME rdr_public_api_contract COMMAND rdr_api_contract)
    add_test(NAME rdr_grid_safety COMMAND rdr_grid_safety_test)
    add_test(NAME rdr_runtime_scene COMMAND rdr_runtime_scene_test)
    add_executable(rdr_ee_memory_test tests/ee_memory.c)
    target_compile_options(rdr_ee_memory_test PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
    target_link_libraries(rdr_ee_memory_test PRIVATE rdr_core)
    add_test(NAME rdr_ee_memory COMMAND rdr_ee_memory_test)
    add_executable(rdr_ee_cpu_test tests/ee_cpu.c)
    target_compile_options(rdr_ee_cpu_test PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
    target_link_libraries(rdr_ee_cpu_test PRIVATE rdr_core)
    add_test(NAME rdr_ee_cpu COMMAND rdr_ee_cpu_test)
    set_tests_properties(
        rdr_public_api_smoke
        rdr_public_api_shared_smoke
        rdr_public_api_contract
        rdr_grid_safety
        rdr_runtime_scene
        rdr_ee_memory
        rdr_ee_cpu
        PROPERTIES LABELS "headless;iso-free" TIMEOUT 120
    )
endif()
