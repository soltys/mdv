cmake_minimum_required(VERSION 4.0)

# Static CRT everywhere (our code and every fetched dependency) so the result
# is a single self-contained mdv.exe. Must be set before project().
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(mdv VERSION 0.7.5 LANGUAGES C CXX) # CXX only for HarfBuzz; app code is C

# Build steps, in order:
#   options                    this file
#   compiler, outputs          cmake/BuildSettings.cmake
#   libraries, fonts, grammars cmake/Dependencies.cmake, Fonts.cmake, Grammars.cmake
#   mdv_core + mdv.exe         this file
#   version, embedded assets   cmake/Version.cmake, cmake/Assets.cmake
#   warnings, linker flags     cmake/CompilerFlags.cmake
#   install, tests, installer  cmake/Install.cmake, tests/, cmake/Packaging.cmake
#   art tool (pixelart)        cmake/Tools.cmake

# ------------------------------------------------------------- options --

option(MDV_PARALLEL_COMPILE "Compile source files in parallel (MSVC /MP, Visual Studio generators)" ON)
option(MDV_TIMING_LOG "Log startup timing in Release builds too (Debug always logs)" OFF)
option(MDV_RELEASE "Release build: report the plain version, without +build.gcommit" OFF)
# What goes into mdv.exe (cmake/Fonts.cmake, cmake/Grammars.cmake explain each).
option(MDV_COMPRESS_FONTS "Embed the fonts zstd-compressed (smaller mdv.exe)" ON)
option(MDV_TRIM_MONO_ICONS "Drop the Nerd Font icons from the non-Regular mono faces" ON)
option(MDV_EMOJI_COLRV1 "Keep only Noto Color Emoji's COLRv1 copy, painted by src/render/colr.c" ON)
option(MDV_STRIP_EMOJI_COLRV1 "Without MDV_EMOJI_COLRV1: drop the unused COLRv1 copy instead" ON)
option(MDV_PACK_GRAMMARS "Store the tree-sitter grammars' tables compressed" ON)
# Development.
option(MDV_BUILD_TESTS "Build the tests (ctest)" ${PROJECT_IS_TOP_LEVEL})
option(MDV_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer (GCC / Clang)" OFF)
option(MDV_FUZZ "Build libFuzzer targets (Clang)" OFF)
option(MDV_BUILD_TOOLS "Fetch and build pixelart.exe for the 'art' target" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(BuildSettings)

# -------------------------------------------------------- dependencies --

include(Dependencies)  # SDL3, SDL_ttf, SDL_image, HarfBuzz, tree-sitter, zstd
include(Fonts)         # embedded fonts: download, trim, compress
include(Grammars)      # tree-sitter grammars and highlight queries

# ------------------------------------------------------------- targets --

# Everything but main() is the mdv_core library, so the tests link the
# same code the app runs. Each folder of src/ is one layer
# (docs/architecture.md); a new .c / .h file there is picked up on the
# next build.
set(MDV_SOURCE_DIRS app view document diagrams render editor platform)
set(MDV_CORE_SOURCES "")
foreach(_dir IN LISTS MDV_SOURCE_DIRS)
    file(GLOB _files CONFIGURE_DEPENDS src/${_dir}/*.c src/${_dir}/*.h)
    list(APPEND MDV_CORE_SOURCES ${_files})
endforeach()
# main.c is the exe; only one side of the platform layer is built.
list(FILTER MDV_CORE_SOURCES EXCLUDE REGEX "/src/app/main\\.c$|/platform_(win32|posix)\\.c$")
if(WIN32)
    list(APPEND MDV_CORE_SOURCES src/platform/platform_win32.c)
else()
    list(APPEND MDV_CORE_SOURCES src/platform/platform_posix.c)
endif()

add_library(mdv_core STATIC ${MDV_CORE_SOURCES} ${MDV_QUERIES_SOURCE})
# Headers are included by name ("view.h"), whatever folder they are in.
list(TRANSFORM MDV_SOURCE_DIRS PREPEND "src/" OUTPUT_VARIABLE _include_dirs)
target_include_directories(mdv_core PUBLIC ${_include_dirs} "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(mdv_core PUBLIC
    SDL3::SDL3-static
    SDL3_ttf::SDL3_ttf-static
    SDL3_image::SDL3_image-static
    freetype         # text.c rasterises subpixel glyphs itself (SDL_ttf vendors it)
    harfbuzz         # texmath.c reads the OpenType MATH table (hb_ot_math)
    harfbuzz-raster  # colr.c paints COLRv1 emoji (HarfBuzz 14)
    mdv_tree_sitter
    mdv_ts_markdown
    mdv_ts_markdown_inline
    mdv_zstd
    ${MDV_GRAMMAR_LIBS})
if(WIN32)
    target_link_libraries(mdv_core PUBLIC winhttp) # remote images (delay-loaded)
endif()

# Startup timing log (src/platform/timing.h): every step from process start
# to the first full render, written to the debugger, the console and
# %TEMP%\mdv-timing.log. Always on in Debug, elsewhere with MDV_TIMING_LOG;
# when off, the logging compiles out completely.
target_compile_definitions(mdv_core PUBLIC
    $<IF:$<OR:$<CONFIG:Debug>,$<BOOL:${MDV_TIMING_LOG}>>,MDV_TIMING=1,MDV_TIMING=0>)

# mdv.exe: a console program (no WIN32 flag), so shells wait for
# mdv --png / --help and see the exit code; the manifest keeps Explorer from
# opening a console window, and the viewer detaches itself
# (platform_detach_from_console). It alone lands in <build>/<Config>; its
# PDB stays in the artifacts folder.
add_executable(mdv src/app/main.c)
target_link_libraries(mdv PRIVATE mdv_core)
set_target_properties(mdv PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Visual Studio shows the same folders as src/.
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" FILES ${MDV_CORE_SOURCES} src/app/main.c)

include(Version)        # MDV_VERSION, generated/version_info.h
include(Assets)         # fonts, Neovim config, icon: resources or file paths
include(CompilerFlags)  # warnings, hardening, delay-loaded DLLs

# ------------------------------------------------- install, tests, tools --

include(Install)        # cmake --install, default prefix on PATH

if(MDV_BUILD_TESTS)     # ctest --preset linux / default (tests/CMakeLists.txt)
    enable_testing()
    add_subdirectory(tests)
endif()

include(Packaging)      # Windows installer: cmake --workflow --preset installer
include(Tools)          # pixelart.exe and the 'art' target
