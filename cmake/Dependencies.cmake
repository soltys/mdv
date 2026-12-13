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

FetchContent_Declare(SDL3_ttf
    GIT_REPOSITORY https://github.com/libsdl-org/SDL_ttf.git
    GIT_TAG        release-3.2.2
    GIT_SHALLOW    TRUE
    GIT_SUBMODULES external/freetype external/harfbuzz external/plutosvg external/plutovg
    SYSTEM)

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

FetchContent_MakeAvailable(SDL3 SDL3_ttf SDL3_image)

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
add_library(mdv_ts_markdown STATIC
    "${_tsmd}/tree-sitter-markdown/src/parser.c"
    "${_tsmd}/tree-sitter-markdown/src/scanner.c")
target_include_directories(mdv_ts_markdown PRIVATE "${_tsmd}/tree-sitter-markdown/src")

add_library(mdv_ts_markdown_inline STATIC
    "${_tsmd}/tree-sitter-markdown-inline/src/parser.c"
    "${_tsmd}/tree-sitter-markdown-inline/src/scanner.c")
target_include_directories(mdv_ts_markdown_inline PRIVATE "${_tsmd}/tree-sitter-markdown-inline/src")

foreach(_t mdv_tree_sitter mdv_ts_markdown mdv_ts_markdown_inline)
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
# unpacked on background threads when first needed (src/assets.c).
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
