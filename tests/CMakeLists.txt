# mdv's tests, run with CTest:
#   ctest --preset linux          (or: cmake --workflow --preset linux)
#   ctest --preset default        (Windows, Visual Studio, Release)
#   ctest --preset linux -R parse (only the parse tests)
# MDV_UPDATE_GOLDEN=1 makes the golden tests (parse.*, render.*) write their
# expected output instead of comparing; review the result with git diff.
#
# Suites (test names start with the suite):
#   unit.*    small C tests of self-contained modules (tests/unit)
#   parse.*   tests/parse/cases/X.md parsed and dumped as text, compared
#             with X.txt next to it (tests/parse/parse_test.c)
#   render.*  mdv --png of tests/render/cases/*.md compared with the
#             pictures in tests/render/golden, with a small tolerance
#   app.*     the whole app in a hidden window, driven by synthetic input
#   fuzz.*    the fuzz targets replaying the parse cases and tests/fuzz/corpus

# ---------------------------------------------------------------- unit --
# One function test_NAME() in unit/test_NAME.c per entry.
set(MDV_UNIT_TESTS slug regex links msgpack text mermaid cli keymap html)

set(_list "")
set(_sources "")
foreach(_t ${MDV_UNIT_TESTS})
    string(APPEND _list " X(${_t})")
    list(APPEND _sources unit/test_${_t}.c)
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/unit_tests.h"
     CONTENT "#define MDV_UNIT_TEST_LIST${_list}\n")

add_executable(mdv_unit unit/unit_main.c ${_sources})
target_include_directories(mdv_unit PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(mdv_unit PRIVATE mdv_core)
foreach(_t ${MDV_UNIT_TESTS})
    add_test(NAME unit.${_t} COMMAND mdv_unit ${_t})
    set_tests_properties(unit.${_t} PROPERTIES LABELS unit)
endforeach()

# --------------------------------------------------------------- parse --
add_executable(mdv_parse_test parse/parse_test.c)
target_link_libraries(mdv_parse_test PRIVATE mdv_core)
file(GLOB _parse_cases CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/parse/cases/*.md")
foreach(_md ${_parse_cases})
    get_filename_component(_name "${_md}" NAME_WE)
    string(REGEX REPLACE "\\.md$" ".txt" _txt "${_md}")
    add_test(NAME parse.${_name} COMMAND mdv_parse_test "${_md}" "${_txt}")
    set_tests_properties(parse.${_name} PROPERTIES LABELS parse)
endforeach()

# -------------------------------------------------------------- render --
# Each case: NAME and the mdv options it is rendered with. The options are
# given in full so the saved settings (theme, font) never matter.
set(MDV_RENDER_CASES
    "page-light|page.md|--light --sans"
    "page-dark|page.md|--dark --serif"
    "code-dark|code.md|--dark --sans")
add_executable(mdv_png_compare render/png_compare.c)
target_link_libraries(mdv_png_compare PRIVATE SDL3::SDL3-static SDL3_image::SDL3_image-static)
set(_out "${CMAKE_CURRENT_BINARY_DIR}/render")
file(MAKE_DIRECTORY "${_out}")
foreach(_case ${MDV_RENDER_CASES})
    string(REPLACE "|" ";" _parts "${_case}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _md)
    list(GET _parts 2 _opts)
    separate_arguments(_opts)
    add_test(NAME render.${_name}.png
             COMMAND mdv --png "${CMAKE_CURRENT_SOURCE_DIR}/render/cases/${_md}" -o "${_out}/${_name}.png" ${_opts})
    add_test(NAME render.${_name}
             COMMAND mdv_png_compare "${_out}/${_name}.png" "${CMAKE_CURRENT_SOURCE_DIR}/render/golden/${_name}.png")
    set_tests_properties(render.${_name}.png PROPERTIES FIXTURES_SETUP render.${_name} LABELS render)
    set_tests_properties(render.${_name} PROPERTIES FIXTURES_REQUIRED render.${_name} LABELS render)
endforeach()

# ---------------------------------------------------------------- fuzz --
# Replay (every compiler): the targets run each corpus file once.
file(GLOB _fuzz_corpus CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/*")
foreach(_target document mermaid)
    string(TOUPPER "${_target}" _up)
    add_executable(mdv_fuzz_${_target}_replay fuzz/fuzz_targets.c)
    target_compile_definitions(mdv_fuzz_${_target}_replay PRIVATE MDV_FUZZ_${_up})
    target_link_libraries(mdv_fuzz_${_target}_replay PRIVATE mdv_core)
    add_test(NAME fuzz.${_target} COMMAND mdv_fuzz_${_target}_replay ${_parse_cases} ${_fuzz_corpus})
    set_tests_properties(fuzz.${_target} PROPERTIES LABELS fuzz)
endforeach()

# libFuzzer binaries (Clang only): -DMDV_FUZZ=ON. Best with the linux-asan
# preset, so a bad read stops the run at once.
if(MDV_FUZZ)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "MDV_FUZZ needs Clang (CC=clang CXX=clang++)")
    endif()
    foreach(_target document mermaid)
        string(TOUPPER "${_target}" _up)
        add_executable(mdv_fuzz_${_target} fuzz/fuzz_targets.c)
        target_compile_definitions(mdv_fuzz_${_target} PRIVATE MDV_FUZZ_${_up} MDV_LIBFUZZER)
        target_compile_options(mdv_fuzz_${_target} PRIVATE -fsanitize=fuzzer)
        target_link_options(mdv_fuzz_${_target} PRIVATE -fsanitize=fuzzer)
        target_link_libraries(mdv_fuzz_${_target} PRIVATE mdv_core)
    endforeach()
endif()

# ----------------------------------------------------------------- app --
# The real app in an offscreen window (SDL's offscreen video driver and the
# software renderer), so it runs without a display. Not on Windows yet:
# the title bar code (chrome.c) and the Notepad pane need a real window.
if(NOT WIN32)
    add_executable(mdv_app_test app/app_test.c)
    target_include_directories(mdv_app_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(mdv_app_test PRIVATE mdv_core)
    add_test(NAME app.smoke
             COMMAND mdv_app_test "${CMAKE_CURRENT_SOURCE_DIR}/render/cases/page.md"
                                  "${CMAKE_CURRENT_SOURCE_DIR}/render/cases/code.md")
    # settings.ini goes to the build folder, not the user's.
    set_tests_properties(app.smoke PROPERTIES LABELS app TIMEOUT 120
        ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/app-home;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/app-home/config;HOME=${CMAKE_CURRENT_BINARY_DIR}/app-home")
endif()
