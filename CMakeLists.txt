cmake_minimum_required(VERSION 4.0)

# Static CRT everywhere (our code and every fetched dependency) so the result
# is a single self-contained mdv.exe. Must be set before project().
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(mdv VERSION 0.7.5 LANGUAGES C CXX) # CXX only for HarfBuzz; app code is C

if(NOT MSVC)
    message(WARNING "mdv targets the MSVC toolchain. Other compilers are only "
                    "supported for quick local sanity builds.")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Parallel builds. With Visual Studio, MSBuild already builds independent
# projects side by side (cmake --build --parallel, or the build presets, which
# set CMAKE_BUILD_PARALLEL_LEVEL); /MP also compiles the files of one project
# in parallel (our code and every fetched dependency). Ninja runs one cl per
# file anyway, so /MP is only added for the Visual Studio generators.
option(MDV_PARALLEL_COMPILE "Compile source files in parallel (MSVC /MP, Visual Studio generators)" ON)
if(MSVC AND MDV_PARALLEL_COMPILE AND CMAKE_GENERATOR MATCHES "^Visual Studio")
    add_compile_options($<$<COMPILE_LANG_AND_ID:C,MSVC>:/MP> $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/MP>)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Whole-program optimisation for Release builds (applies to dependencies too).
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)

# Keep the folder with mdv.exe clean: every other build output (libraries of
# the fetched dependencies, PDBs, import libraries, pixelart.exe, ...) goes to
# <build>/artifacts[/<Config>]. Only mdv.exe is redirected back, see below.
# Multi-config generators (Visual Studio) append the configuration name, so
# the result is build/vs2026/Release/mdv.exe and build/vs2026/artifacts/Release.
set(MDV_ARTIFACTS_DIR "${CMAKE_BINARY_DIR}/artifacts")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_PDB_OUTPUT_DIRECTORY     "${MDV_ARTIFACTS_DIR}")

# Sanitizers for the Linux test build (preset linux-asan): everything,
# dependencies included, is built with AddressSanitizer and UBSan.
option(MDV_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer (GCC / Clang)" OFF)
if(MDV_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=address,undefined)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Dependencies)
include(Fonts)
include(Grammars)

# Everything but main() is the mdv_core library, so the tests (tests/) can
# link the same code the app runs. mdv.exe is main.c plus mdv_core.
add_library(mdv_core STATIC
    # src/app
    src/app/actions.c
    src/app/actions.h
    src/app/app.c
    src/app/app.h
    src/app/autoscroll.c
    src/app/autoscroll.h
    src/app/cli.c
    src/app/cli.h
    src/app/editpane.c
    src/app/editpane.h
    src/app/export.c
    src/app/export.h
    src/app/help.c
    src/app/help.h
    src/app/input.c
    src/app/input.h
    src/app/keymap.c
    src/app/keymap.h
    src/app/loader.c
    src/app/loader.h
    src/app/navigate.c
    src/app/navigate.h
    src/app/overlays.c
    src/app/overlays.h
    src/app/paths.c
    src/app/paths.h
    src/app/search.c
    src/app/search.h
    src/app/settings.c
    src/app/settings.h
    src/app/tabs.c
    src/app/tabs.h
    # src/view
    src/view/chrome.c
    src/view/chrome.h
    src/view/outline.c
    src/view/outline.h
    src/view/tabbar.c
    src/view/tabbar.h
    src/view/theme.h
    src/view/view.c
    src/view/view.h
    src/view/view_copy.c
    src/view/view_draw.c
    src/view/view_internal.h
    src/view/view_select.c
    # src/document
    src/document/autolink.c
    src/document/autolink.h
    src/document/document.c
    src/document/document.h
    src/document/document_internal.h
    src/document/highlight.c
    src/document/highlight.h
    src/document/html.c
    src/document/html.h
    src/document/links.c
    src/document/links.h
    src/document/regex.c
    src/document/regex.h
    src/document/slug.c
    src/document/slug.h
    # src/diagrams
    src/diagrams/diagram.c
    src/diagrams/diagram.h
    src/diagrams/mermaid_layout.c
    src/diagrams/mermaid_layout.h
    src/diagrams/mermaid_model.h
    src/diagrams/mermaid_parse.c
    src/diagrams/mermaid_parse.h
    src/diagrams/mermaid_render.c
    src/diagrams/mermaid_render.h
    # src/render
    src/render/asset_ids.h
    src/render/assets.c
    src/render/assets.h
    src/render/colr.c
    src/render/colr.h
    src/render/emoji.c
    src/render/emoji.h
    src/render/fonts.c
    src/render/fonts.h
    src/render/grammar_pack.c
    src/render/grammar_pack.h
    src/render/images.c
    src/render/images.h
    src/render/texmath.c
    src/render/texmath.h
    src/render/text.c
    src/render/text.h
    # src/editor
    src/editor/editor.c
    src/editor/editor.h
    src/editor/msgpack.c
    src/editor/msgpack.h
    src/editor/notepad.c
    src/editor/notepad.h
    src/editor/nvim.c
    src/editor/nvim.h
    # src/platform
    src/platform/clipboard.c
    src/platform/clipboard.h
    src/platform/platform.h
    src/platform/timing.c
    src/platform/timing.h
    src/platform/userpath.c
    src/platform/userpath.h
    src/platform/version.c
    src/platform/version.h
    src/platform/watch.c
    src/platform/watch.h
    ${MDV_QUERIES_SOURCE}
)

# Console subsystem (no WIN32): shells wait for mdv --png / --help and see
# their exit code; the manifest keeps Explorer from opening a console
# window, and the viewer detaches itself (platform_detach_from_console).
add_executable(mdv src/app/main.c)
target_link_libraries(mdv PRIVATE mdv_core)

# Visual Studio shows the same folders as src/.
file(GLOB_RECURSE _mdv_src_files CONFIGURE_DEPENDS src/*.c src/*.h)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" FILES ${_mdv_src_files})

# The OS layer (platform.h): Win32 for the real app, POSIX for development
# and test builds.
if(WIN32)
    target_sources(mdv_core PRIVATE src/platform/platform_win32.c)
else()
    target_sources(mdv_core PRIVATE src/platform/platform_posix.c)
endif()

# Neovim config for the editor pane, embedded like the fonts.
set(MDV_NVIM_INIT "${CMAKE_CURRENT_SOURCE_DIR}/nvim/init.lua")
# App icon, generated by pixelart (soltys/pixelart) from art/sprites.txt and committed.
set(MDV_APP_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/art/png/mdv-icon.ico")

# mdv.exe alone lands in <build>/<Config> (or <build> for single-config
# generators); its PDB and any import library stay in the artifacts folder.
set_target_properties(mdv PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Headers are included by name ("view.h"), whatever folder they are in.
target_include_directories(mdv_core PUBLIC
    src/app
    src/view
    src/document
    src/diagrams
    src/render
    src/editor
    src/platform
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
# The version comes from project() above; mdv --version prints it and on
# Windows it is also in the file's properties (Details tab).
target_compile_definitions(mdv_core PUBLIC MDV_VERSION="${PROJECT_VERSION}")

# Git build number and commit (mdv --version, F1, file properties). The script
# runs on every build but only rewrites generated/version_info.h after a new
# commit, so an unchanged tree rebuilds nothing. The version number itself
# stays the one above: change it only in project(mdv VERSION ...).
# -DMDV_RELEASE=ON (CI, when it publishes a release) drops the build suffix.
option(MDV_RELEASE "Release build: report the plain version, without +build.gcommit" OFF)
add_custom_target(mdv_version_info
    COMMAND "${CMAKE_COMMAND}"
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h
        -DVERSION=${PROJECT_VERSION}
        -DMDV_RELEASE=${MDV_RELEASE}
        -P "${PROJECT_SOURCE_DIR}/cmake/VersionInfo.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h"
    COMMENT "Checking mdv version info"
    VERBATIM)
add_dependencies(mdv_core mdv_version_info)
if(TARGET mdv_trimmed_fonts)
    add_dependencies(mdv_core mdv_trimmed_fonts)
endif()
# The header must exist at configure time for the first build's dependency scan.
execute_process(COMMAND "${CMAKE_COMMAND}"
    -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h
    -DVERSION=${PROJECT_VERSION}
    -DMDV_RELEASE=${MDV_RELEASE}
    -P "${PROJECT_SOURCE_DIR}/cmake/VersionInfo.cmake")

# Startup timing log (src/platform/timing.h): every step from process start to the
# first full render, written to the debugger, the console and
# %TEMP%\mdv-timing.log. Always on in Debug; other configurations only with
# -DMDV_TIMING_LOG=ON. When off, the logging compiles out completely.
option(MDV_TIMING_LOG "Log startup timing in Release builds too (Debug always logs)" OFF)
target_compile_definitions(mdv_core PUBLIC
    $<IF:$<OR:$<CONFIG:Debug>,$<BOOL:${MDV_TIMING_LOG}>>,MDV_TIMING=1,MDV_TIMING=0>)
if(MDV_TIMING_LOG)
    message(STATUS "mdv startup timing log: ON in every configuration (MDV_TIMING_LOG=ON)")
else()
    message(STATUS "mdv startup timing log: Debug only (Release: -DMDV_TIMING_LOG=ON)")
endif()

target_link_libraries(mdv_core PUBLIC
    SDL3::SDL3-static
    SDL3_ttf::SDL3_ttf-static
    freetype  # mdv_text rasterises subpixel glyphs itself (SDL_ttf vendors it)
    harfbuzz-raster # colr.c paints COLRv1 emoji (HarfBuzz 14, cmake/Dependencies.cmake)
    harfbuzz  # texmath.c reads the OpenType MATH table (hb_ot_math, SDL_ttf vendors it)
    SDL3_image::SDL3_image-static
    mdv_tree_sitter
    mdv_ts_markdown
    mdv_ts_markdown_inline
    mdv_zstd
    ${MDV_GRAMMAR_LIBS}
)

if(WIN32)
    # Fonts are compiled into the executable as RCDATA resources. At runtime
    # they are reached through LockResource(), i.e. straight out of the mapped
    # image with no copy and no file I/O.
    configure_file(src/app/assets.rc.in "${CMAKE_CURRENT_BINARY_DIR}/generated/assets.rc" @ONLY)
    # rc.exe does not track RCDATA inputs; rebuild when any of them changes.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/generated/assets.rc" PROPERTIES
        OBJECT_DEPENDS "${MDV_FONT_SANS_REGULAR};${MDV_FONT_SANS_ITALIC};${MDV_FONT_SANS_MEDIUM};${MDV_FONT_SANS_BOLD};${MDV_FONT_SANS_BOLD_ITALIC};${MDV_FONT_SANS_LIGHT};${MDV_FONT_ROBOTO_MONO};${MDV_FONT_ROBOTO_MONO_ITALIC};${MDV_FONT_NOTO_EMOJI};${MDV_NVIM_INIT};${MDV_FONT_ROBOTO_MONO_BOLD};${MDV_FONT_ROBOTO_MONO_BOLD_ITALIC};${MDV_FONT_NOTO_MATH};${MDV_FONT_NOTO_SYMBOLS2};${MDV_FONT_SERIF_REGULAR};${MDV_FONT_SERIF_ITALIC};${MDV_FONT_SERIF_MEDIUM};${MDV_FONT_SERIF_BOLD};${MDV_FONT_SERIF_BOLD_ITALIC};${MDV_APP_ICON_FILE};${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h")
    target_sources(mdv PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/generated/assets.rc"
        src/app/mdv.manifest)
    # Remote images are downloaded with WinHTTP (delay-loaded below).
    target_link_libraries(mdv_core PUBLIC winhttp)
else()
    # Dev-only fallback: load the fonts from the download directory.
    target_compile_definitions(mdv_core PRIVATE
        MDV_ASSET_SANS_REGULAR="${MDV_FONT_SANS_REGULAR}"
        MDV_ASSET_SANS_ITALIC="${MDV_FONT_SANS_ITALIC}"
        MDV_ASSET_SANS_MEDIUM="${MDV_FONT_SANS_MEDIUM}"
        MDV_ASSET_SANS_BOLD="${MDV_FONT_SANS_BOLD}"
        MDV_ASSET_SANS_BOLD_ITALIC="${MDV_FONT_SANS_BOLD_ITALIC}"
        MDV_ASSET_SANS_LIGHT="${MDV_FONT_SANS_LIGHT}"
        MDV_ASSET_ROBOTO_MONO="${MDV_FONT_ROBOTO_MONO}"
        MDV_ASSET_ROBOTO_MONO_ITALIC="${MDV_FONT_ROBOTO_MONO_ITALIC}"
        MDV_ASSET_NOTO_EMOJI="${MDV_FONT_NOTO_EMOJI}"
        MDV_ASSET_NVIM_INIT="${MDV_NVIM_INIT}"
        MDV_ASSET_ROBOTO_MONO_BOLD="${MDV_FONT_ROBOTO_MONO_BOLD}"
        MDV_ASSET_ROBOTO_MONO_BOLD_ITALIC="${MDV_FONT_ROBOTO_MONO_BOLD_ITALIC}"
        MDV_ASSET_NOTO_MATH="${MDV_FONT_NOTO_MATH}"
        MDV_ASSET_NOTO_SYMBOLS2="${MDV_FONT_NOTO_SYMBOLS2}"
        MDV_ASSET_SERIF_REGULAR="${MDV_FONT_SERIF_REGULAR}"
        MDV_ASSET_SERIF_ITALIC="${MDV_FONT_SERIF_ITALIC}"
        MDV_ASSET_SERIF_MEDIUM="${MDV_FONT_SERIF_MEDIUM}"
        MDV_ASSET_SERIF_BOLD="${MDV_FONT_SERIF_BOLD}"
        MDV_ASSET_SERIF_BOLD_ITALIC="${MDV_FONT_SERIF_BOLD_ITALIC}")
endif()

if(MSVC)
    # Stack cookies (/GS, MSVC's default) stay on: mdv parses documents
    # from anyone, and a stack overflow should stop the program rather than
    # run an attacker's code. The cost is a compare on return from functions
    # with arrays on the stack.
    target_compile_options(mdv_core PUBLIC /W4 /utf-8 /permissive- /Gy /Gw /Oi)
    target_compile_definitions(mdv_core PUBLIC _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
    # /DEPENDENTLOADFLAG:0x800 (LOAD_LIBRARY_SEARCH_SYSTEM32): the DLLs
    # mdv imports are looked for in System32 only, never next to mdv.exe
    # (a portable copy in Downloads could sit next to a planted DLL).
    target_link_options(mdv PRIVATE /OPT:REF /OPT:ICF /INCREMENTAL:NO /DEPENDENTLOADFLAG:0x800)
    # Windows loads every DLL in mdv.exe's import table (and their imports)
    # before main() runs. These are not needed to put the first page on
    # screen, or only later on: load them when first called instead. The
    # startup log lists the DLLs that are still loaded before main().
    # /IGNORE:4199: no warning for a DLL that this build does not import.
    target_link_options(mdv PRIVATE
        /DELAYLOAD:shell32.dll /DELAYLOAD:ole32.dll /DELAYLOAD:oleaut32.dll
        /DELAYLOAD:setupapi.dll /DELAYLOAD:cfgmgr32.dll /DELAYLOAD:version.dll
        /DELAYLOAD:winmm.dll /DELAYLOAD:winhttp.dll /IGNORE:4199)
    target_link_libraries(mdv PRIVATE delayimp)
else()
    target_compile_options(mdv_core PUBLIC -Wall -Wextra -Wno-unused-parameter)
endif()

# Install: mdv.exe is self-contained (fonts and the Neovim config are
# embedded), so installing is copying one file. On Windows the default
# location (a folder meant to be on PATH) is the first of:
#   1. the PATH_APPS environment variable,
#   2. %USERPROFILE%\Documents\PathApps, if that folder exists,
#   3. %USERPROFILE%\PathApps.
# An explicit -DCMAKE_INSTALL_PREFIX or --prefix always wins.
#   cmake --build --preset install
#   cmake --install build/vs2026 --config Release [--prefix <dir>]
if(WIN32)
    set(_mdv_prefix "")
    if(DEFINED ENV{PATH_APPS} AND NOT "$ENV{PATH_APPS}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{PATH_APPS}" _mdv_prefix)
    elseif(DEFINED ENV{USERPROFILE})
        file(TO_CMAKE_PATH "$ENV{USERPROFILE}" _mdv_home)
        if(IS_DIRECTORY "${_mdv_home}/Documents/PathApps")
            set(_mdv_prefix "${_mdv_home}/Documents/PathApps")
        else()
            set(_mdv_prefix "${_mdv_home}/PathApps")
        endif()
    endif()

    set(_mdv_old_default "")
    if(DEFINED ENV{LOCALAPPDATA})
        file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/Programs/mdv" _mdv_old_default)
    endif()
    # Use the default unless the prefix was chosen by hand: replace CMake's
    # stock default (C:/Program Files/mdv, which needs admin), a value this
    # rule picked on an earlier configure (so changing PATH_APPS takes effect
    # in an existing build tree), and the defaults of older mdv versions.
    if(_mdv_prefix AND (
       CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT OR
       CMAKE_INSTALL_PREFIX STREQUAL "${MDV_AUTO_INSTALL_PREFIX}" OR
       CMAKE_INSTALL_PREFIX STREQUAL _mdv_old_default OR
       CMAKE_INSTALL_PREFIX MATCHES "/Documents/PathApps$" OR
       CMAKE_INSTALL_PREFIX MATCHES "/Program Files( \\(x86\\))?/mdv$"))
        set(CMAKE_INSTALL_PREFIX "${_mdv_prefix}" CACHE PATH "Install location" FORCE)
        set(MDV_AUTO_INSTALL_PREFIX "${_mdv_prefix}" CACHE INTERNAL "")
    endif()
    message(STATUS "mdv.exe installs to ${CMAKE_INSTALL_PREFIX}")
    install(TARGETS mdv RUNTIME DESTINATION . COMPONENT mdv)
else()
    install(TARGETS mdv RUNTIME DESTINATION bin COMPONENT mdv)
endif()

# Tests (tests/CMakeLists.txt): ctest --preset linux / ctest --preset default.
option(MDV_BUILD_TESTS "Build the tests (ctest)" ${PROJECT_IS_TOP_LEVEL})
if(MDV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Windows installer (NSIS through CPack): cmake --workflow --preset installer
include(Packaging)

# pixelart.exe (https://github.com/soltys/pixelart) turns the text sprite
# sheets in art/ into the PNG/ICO assets in art/png. mdv.exe does not depend
# on it: the images are committed, so a normal build never runs it.
option(MDV_BUILD_TOOLS "Fetch and build pixelart.exe for the 'art' target" ON)
if(MDV_BUILD_TOOLS AND WIN32)
    include(FetchContent)
    FetchContent_Declare(pixelart
        GIT_REPOSITORY https://github.com/soltys/pixelart.git
        GIT_TAG        3112b9b7bc5c6bc111caadbb2d8666808ffaf95e # main, 2026-11-13
        SYSTEM)
    FetchContent_MakeAvailable(pixelart)

    # `cmake --build --preset release --target art` regenerates art/png.
    file(GLOB MDV_ART_SHEETS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/art/*.txt")
    add_custom_target(art
        COMMAND pixelart -o "${PROJECT_SOURCE_DIR}/art/png" ${MDV_ART_SHEETS}
        DEPENDS pixelart ${MDV_ART_SHEETS}
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMENT "Generating PNG assets from art/*.txt"
        VERBATIM)
endif()
