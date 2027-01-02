# Reuse the same fixtures as the command-line validator, with private entry
# points. Both call the packaged shared library through its public API.
foreach(suite IN ITEMS smoke contract)
    add_library(diag_${suite} OBJECT ../../tests/native_api_${suite}.c)
    target_compile_definitions(diag_${suite} PRIVATE main=rdr_check_${suite})
    target_compile_options(diag_${suite} PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
    target_link_libraries(diag_${suite} PRIVATE rdr_android)
    set_target_properties(diag_${suite} PROPERTIES
        POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
endforeach()

add_library(diag_scene OBJECT ../../tests/runtime_scene.c)
target_compile_definitions(diag_scene PRIVATE main=rdr_check_scene)
target_compile_options(diag_scene PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
target_link_libraries(diag_scene PRIVATE rdr_core)
set_target_properties(diag_scene PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

add_library(rdr_diagnostics SHARED bridge.c disc_check.c ../posix_disc.c)
# Archive helpers are private to the diagnostic bridge. The versioned runtime
# exports are still resolved by the dynamic linker from librdr_android.so.
target_link_libraries(rdr_diagnostics PRIVATE diag_smoke diag_contract diag_scene rdr_android rdr_core log)
target_compile_options(rdr_diagnostics PRIVATE -Wall -Wextra -Werror)
target_link_options(rdr_diagnostics PRIVATE "-Wl,--no-undefined" "-Wl,-z,max-page-size=16384")
set_target_properties(rdr_diagnostics PROPERTIES C_VISIBILITY_PRESET hidden)
