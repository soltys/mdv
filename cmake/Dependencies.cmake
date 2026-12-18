# Third-party code, all fetched at configure time and linked statically.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)  # no download progress; output shown only on failure

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# ---------------------------------------------------------------- SDL3 ----
set(SDL_SHARED        OFF CACHE BOOL "" FORCE)
set(SDL_STATIC        ON  CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY  OFF CACHE BOOL "" FORCE)
set(SDL_TESTS         OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES      OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL       OFF CACHE BOOL "" FORCE)
# Subsystems a document viewer never touches: less code to load and relocate.
set(SDL_AUDIO         OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA        OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK      OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC        OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI        OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR        OFF CACHE BOOL "" FORCE)
set(SDL_POWER         OFF CACHE BOOL "" FORCE)
set(SDL_TRAY          OFF CACHE BOOL "" FORCE)
set(SDL_GPU           OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN        OFF CACHE BOOL "" FORCE)
set(SDL_RENDER_VULKAN OFF CACHE BOOL "" FORCE)

FetchContent_Declare(SDL3
    URL      https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    SYSTEM)

# ------------------------------------------------------------ SDL3_ttf ----
# Vendored FreeType + HarfBuzz (shaping, emoji sequences) + plutosvg (the
# OT-SVG colour glyphs in Noto Color Emoji). Upstream keeps those as git
# submodules of SDL_ttf and the release tarball does not include them, so
# this one dependency stays a (shallow) git clone.
set(SDLTTF_VENDORED  ON  CACHE BOOL "" FORCE)
set(SDLTTF_HARFBUZZ  ON  CACHE BOOL "" FORCE)
set(SDLTTF_PLUTOSVG  ON  CACHE BOOL "" FORCE)
set(SDLTTF_SAMPLES   OFF CACHE BOOL "" FORCE)
set(SDLTTF_INSTALL   OFF CACHE BOOL "" FORCE)

# HarfBuzz is not SDL_ttf's submodule (8.5) but 14.2, put where SDL_ttf
# expects it: 14.x has the raster library (libharfbuzz-raster) that paints
# the COLRv1 colour emoji (src/render/colr.c). SDL_ttf is therefore only fetched
# here and added below, once HarfBuzz is in place.
FetchContent_Declare(SDL3_ttf
    GIT_REPOSITORY https://github.com/libsdl-org/SDL_ttf.git
    GIT_TAG        release-3.2.2
    GIT_SHALLOW    TRUE
    GIT_SUBMODULES external/freetype external/plutosvg external/plutovg
    SOURCE_SUBDIR  do-not-add)

# ---------------------------------------------------------- SDL3_image ----
# Only formats with built-in decoders (stb_image, nanosvg, ...), so nothing
# else has to be fetched or linked.
set(SDLIMAGE_VENDORED     OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_BACKEND_STB  ON  CACHE BOOL "" FORCE)
set(SDLIMAGE_PNG_LIBPNG   OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_AVIF         OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_JXL          OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_TIF          OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_WEBP         OFF CACHE BOOL "" FORCE)
# Images come from documents (and the web): decoders nobody puts in a
# Markdown file are only attack surface. IMG_Load picks the decoder from
# the bytes, not the file name, so each one is reachable from any ![](x).
# Kept: PNG, JPEG, GIF, BMP, SVG, QOI.
foreach(_fmt ANI LBM PCX PNM TGA XCF XPM XV)
    set(SDLIMAGE_${_fmt} OFF CACHE BOOL "" FORCE)
endforeach()
set(SDLIMAGE_SAMPLES      OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_TESTS        OFF CACHE BOOL "" FORCE)
set(SDLIMAGE_INSTALL      OFF CACHE BOOL "" FORCE)

FetchContent_Declare(SDL3_image
    URL      https://github.com/libsdl-org/SDL_image/releases/download/release-3.4.8/SDL3_image-3.4.8.tar.gz
    URL_HASH SHA256=e8223b424bc7541cf84ffff5cf7e4f24ec3711c60462cb1bd6dc1d7bd7f25477
    SYSTEM)

FetchContent_MakeAvailable(SDL3 SDL3_ttf)

FetchContent_Declare(harfbuzz
    URL        https://github.com/harfbuzz/harfbuzz/releases/download/14.2.0/harfbuzz-14.2.0.tar.xz
    URL_HASH   SHA256=94017020f96d025bb66ae91574e4cf334bcad23e8175a8a40565b3721bc2eaff
    SOURCE_DIR "${sdl3_ttf_SOURCE_DIR}/external/harfbuzz"
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(harfbuzz)
set(HB_BUILD_RASTER ON  CACHE BOOL "" FORCE) # COLRv1 painting (src/render/colr.c)
set(HB_BUILD_VECTOR OFF CACHE BOOL "" FORCE)
set(HB_BUILD_GPU    OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_PNG ON) # hb-raster's PNG import/export is not used

# HarfBuzz is configured before SDL_ttf's vendored FreeType exists, so its
# FindFreetype check fails (or picks up a system FreeType). Do what SDL_ttf's
# own vendored copy does: link the Freetype::Freetype alias created later.
set(_hb_cm "${harfbuzz_SOURCE_DIR}/CMakeLists.txt")
file(READ "${_hb_cm}" _hb)
if(NOT _hb MATCHES "mdv: vendored FreeType")
    string(REPLACE [[
  include (FindFreetype)
  if (NOT FREETYPE_FOUND)
    message(FATAL_ERROR "HB_HAVE_FREETYPE was set, but we failed to find it. Maybe add a CMAKE_PREFIX_PATH= to your Freetype2 install prefix")
  endif ()

  list(APPEND THIRD_PARTY_LIBS ${FREETYPE_LIBRARIES})
  include_directories(AFTER ${FREETYPE_INCLUDE_DIRS})]] [[
  # mdv: vendored FreeType (SDL_ttf adds it after HarfBuzz)
  list(APPEND THIRD_PARTY_LIBS Freetype::Freetype)]] _hb "${_hb}")
    if(NOT _hb MATCHES "mdv: vendored FreeType")
        message(FATAL_ERROR "harfbuzz CMakeLists.txt: could not patch FreeType lookup")
    endif()
    file(WRITE "${_hb_cm}" "${_hb}")
endif()

# mdv paints COLRv1 glyphs itself: SDL_ttf installs mdv's FreeType SVG hooks
# (src/render/colr.c, which hands real SVG glyphs on to plutosvg's).
set(_ttf_c "${sdl3_ttf_SOURCE_DIR}/src/SDL_ttf.c")
file(READ "${_ttf_c}" _ttf)
if(NOT _ttf MATCHES "mdv_ft_svg_hooks")
    string(REPLACE "plutosvg_ft_svg_hooks())" "mdv_ft_svg_hooks())" _ttf "${_ttf}")
    string(REPLACE "#include <plutosvg.h>" "#include <plutosvg.h>\nconst void *mdv_ft_svg_hooks(void); /* mdv: src/render/colr.c */" _ttf "${_ttf}")
    if(NOT _ttf MATCHES "svg-hooks\", mdv_ft_svg_hooks")
        message(FATAL_ERROR "SDL_ttf.c: could not install mdv's SVG hooks")
    endif()
    file(WRITE "${_ttf_c}" "${_ttf}")
endif()
add_subdirectory("${sdl3_ttf_SOURCE_DIR}" "${sdl3_ttf_BINARY_DIR}" SYSTEM)

FetchContent_MakeAvailable(SDL3_image)

# --------------------------------------------------------- tree-sitter ----
# SOURCE_SUBDIR points at a directory without a CMakeLists.txt, so these are
# only downloaded; we compile the few C files we need ourselves.
# tree-sitter publishes no C source tarball on GitHub; the crates.io package
# of the same release is exactly its lib/ directory (include/ + src/).
FetchContent_Declare(tree_sitter
    URL      https://static.crates.io/crates/tree-sitter/tree-sitter-0.27.2.crate
    URL_HASH SHA256=37b2bed8f39a73439f3b0b7ed8f452be5d2911b5e9da69d352ef113bb7448fb8
    DOWNLOAD_NAME tree-sitter-0.27.2.tar.gz
    SOURCE_SUBDIR do-not-add)

FetchContent_Declare(tree_sitter_markdown
    URL      https://github.com/tree-sitter-grammars/tree-sitter-markdown/releases/download/v0.5.4/tree-sitter-markdown.tar.gz
    URL_HASH SHA256=3c71744d49d9fb850057d59d1eb27269873eb16beb9f71bd6f3d7f6fa901660c
    SOURCE_SUBDIR do-not-add)

FetchContent_MakeAvailable(tree_sitter tree_sitter_markdown)

add_library(mdv_tree_sitter STATIC "${tree_sitter_SOURCE_DIR}/src/lib.c")
target_include_directories(mdv_tree_sitter
    PUBLIC  "${tree_sitter_SOURCE_DIR}/include"
    PRIVATE "${tree_sitter_SOURCE_DIR}/src")

set(_tsmd "${tree_sitter_markdown_SOURCE_DIR}")
# mdv_ts_markdown and mdv_ts_markdown_inline are built in cmake/Grammars.cmake
# (parse tables packed like the highlighting grammars').

foreach(_t mdv_tree_sitter)
    if(MSVC)
        target_compile_options(${_t} PRIVATE /W0 /utf-8)
        target_compile_definitions(${_t} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${_t} PRIVATE -w)
    endif()
endforeach()

# ---------------------------------------------------------------- zstd ----
# Only the decoder: the embedded fonts are stored zstd-compressed (see
# cmake/Fonts.cmake, compressed by CMake itself at configure time) and
# unpacked on background threads when first needed (src/render/assets.c).
FetchContent_Declare(zstd
    URL      https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
    URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(zstd)

set(_zl "${zstd_SOURCE_DIR}/lib")
add_library(mdv_zstd STATIC
    "${_zl}/common/debug.c"
    "${_zl}/common/entropy_common.c"
    "${_zl}/common/error_private.c"
    "${_zl}/common/fse_decompress.c"
    "${_zl}/common/xxhash.c"
    "${_zl}/common/zstd_common.c"
    "${_zl}/decompress/huf_decompress.c"
    "${_zl}/decompress/zstd_ddict.c"
    "${_zl}/decompress/zstd_decompress.c"
    "${_zl}/decompress/zstd_decompress_block.c")
target_include_directories(mdv_zstd SYSTEM PUBLIC "${_zl}")
# No assembly (MSVC cannot build the .S file), no legacy formats, no threads.
target_compile_definitions(mdv_zstd PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0)
if(MSVC)
    target_compile_options(mdv_zstd PRIVATE /W0)
    # MSVC's link-time code generation (/GL + /LTCG) crashes on
    # huf_decompress.c (C1001 internal compiler error, VS 2026, 2026-12-09).
    # zstd is still built with /O2, just without whole-program optimisation.
    set_target_properties(mdv_zstd PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
else()
    target_compile_options(mdv_zstd PRIVATE -w)
endif()

# The full library (compressor too) for build-time tools only, see
# tools/ts_pack.c. Never linked into mdv.exe.
file(GLOB _zl_all "${_zl}/common/*.c" "${_zl}/compress/*.c" "${_zl}/decompress/*.c")
add_library(mdv_zstd_tools STATIC ${_zl_all})
target_include_directories(mdv_zstd_tools SYSTEM PUBLIC "${_zl}")
target_compile_definitions(mdv_zstd_tools PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0)
if(MSVC)
    target_compile_options(mdv_zstd_tools PRIVATE /W0)
    set_target_properties(mdv_zstd_tools PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
else()
    target_compile_options(mdv_zstd_tools PRIVATE -w)
endif()
