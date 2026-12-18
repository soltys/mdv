# Fonts embedded into mdv.exe. Everything is pinned by hash.
include(FetchContent)

# Open Sans (googlefonts/opensans, OFL): the UI font and the sans-serif body
# font (--sans, F7). Static instances from fonts/ttf, which keep the
# TrueType hints; pinned to a commit since the repository has no releases.
# Open Sans has no static Medium: SemiBold (600) stands in for it.
set(_os https://raw.githubusercontent.com/googlefonts/opensans/6cbc400d4855abee59d85c4ed871d510399bce7b/fonts/ttf)
set(_os_hash_Regular    c53aceea2dcf5b4098099c0c4d0a061d17e178a049317b42a422b1a9f7f8eb59)
set(_os_hash_Italic     93bc1bb6abf4e6b7c75d7131714061d5b57cc478abcabe4cb3519bb38fb917aa)
set(_os_hash_SemiBold   4a413711684a9dd564ef0f1c10cb62b5d9f7eb6df2cff962f5341a6ecd5f64ae)
set(_os_hash_Bold       27da758f4dcac9a65abe914c13b463b42982b9909bc65713424099f4810bd1e6)
set(_os_hash_BoldItalic d672a770037104b6af45e1336b3d3c1729c8aea940f81e010f5a8a7319c29a21)
set(_os_hash_Light      3472097ec4d9e57228cbfad3c9911e53923664d3df86568d0b05d674399e034e)
foreach(_s Regular Italic SemiBold Bold BoldItalic Light)
    string(TOLOWER "open_sans_${_s}" _name)
    FetchContent_Declare(${_name}
        URL      ${_os}/OpenSans-${_s}.ttf
        URL_HASH SHA256=${_os_hash_${_s}}
        DOWNLOAD_NO_EXTRACT TRUE
        SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(${_name})
endforeach()

# Roboto Mono Nerd Font (nerd-fonts v3.4.0), "Mono" variant: the icons are
# patched in at one cell wide, which is what Neovim's grid expects. Used for
# the editor pane and for code in the preview.
set(_rm https://raw.githubusercontent.com/ryanoasis/nerd-fonts/v3.4.0/patched-fonts/RobotoMono)
set(_rm_dir_Regular    Regular)
set(_rm_dir_Italic     Italic)
set(_rm_dir_Bold       Bold)
set(_rm_dir_BoldItalic Bold-Italic)
set(_rm_hash_Regular    b34b5b95d78fb5788d52af55339adb2e2ca91279c2043c60d0fb1208b88c7533)
set(_rm_hash_Italic     accf83db01798984f0995fd79d6f4c0687b0dcc065d3520ee5d1c7a8997cb9b6)
set(_rm_hash_Bold       6ee21e0e6fae4efa1cf6294fa1e53a021d6a21c98bab4c2022790d0156e83082)
set(_rm_hash_BoldItalic ac090631d31b05ac8f8862666b8ebbdf3f775b1e1c3785b1e9c4200730d0b8b9)
foreach(_s Regular Italic Bold BoldItalic)
    string(TOLOWER "roboto_mono_nf_${_s}" _name)
    FetchContent_Declare(${_name}
        URL      ${_rm}/${_rm_dir_${_s}}/RobotoMonoNerdFontMono-${_s}.ttf
        URL_HASH SHA256=${_rm_hash_${_s}}
        DOWNLOAD_NO_EXTRACT TRUE
        SOURCE_SUBDIR do-not-add)
    FetchContent_MakeAvailable(${_name})
endforeach()

set(_gf https://raw.githubusercontent.com/google/fonts/5bb28733cec313b63fbd415b574b5ae35c8aa8b8/ofl)

# Noto Color Emoji, Google Fonts build: scalable OT-SVG colour glyphs, which
# SDL_ttf renders through plutosvg at any size.
FetchContent_Declare(noto_emoji
    URL      ${_gf}/notocoloremoji/NotoColorEmoji-Regular.ttf
    URL_HASH SHA256=4d82a18d8d95f60ba883ce242bbadbf84a576e987745dd7ba38d71c67cff2d73
    DOWNLOAD_NAME NotoColorEmoji.ttf
    DOWNLOAD_NO_EXTRACT TRUE
    SOURCE_SUBDIR do-not-add)

# Symbol fallbacks for what the text fonts lack: arrows (→ ⇒ ⟶), math, check marks
# (✓ ✗), shapes, keyboard symbols (⌘ ⏎). Without them those show as boxes.
FetchContent_Declare(noto_math
    URL      ${_gf}/notosansmath/NotoSansMath-Regular.ttf
    URL_HASH SHA256=3f495fe933c06786e4d5f6d86b8ee70b6753a68ee3b9d87528726de0f6e2c47d
    DOWNLOAD_NAME NotoSansMath-Regular.ttf
    DOWNLOAD_NO_EXTRACT TRUE
    SOURCE_SUBDIR do-not-add)
FetchContent_Declare(noto_symbols2
    URL      ${_gf}/notosanssymbols2/NotoSansSymbols2-Regular.ttf
    URL_HASH SHA256=7d5fb73b7ca67a6798101741f5d280a3d016a56a197afcd4199dbb57b4b82a21
    DOWNLOAD_NAME NotoSansSymbols2-Regular.ttf
    DOWNLOAD_NO_EXTRACT TRUE
    SOURCE_SUBDIR do-not-add)

# Source Serif 4 (Adobe, OFL): the serif body font, the default (F7, --serif,
# the "Aa" button). Static TTFs of the "Text" optical size, the one made for
# body text, from the 4.005 desktop release; only the five faces a page uses
# are embedded. Source Serif 4 has no Medium: Semibold stands in for it.
FetchContent_Declare(source_serif
    URL      https://github.com/adobe-fonts/source-serif/releases/download/4.005R/source-serif-4.005_Desktop.zip
    URL_HASH SHA256=549fdb8f9a682bd06944298621404969f6de77c2e422ff3b8244a1dcd6a0c425
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add)

FetchContent_MakeAvailable(source_serif noto_emoji noto_math noto_symbols2)

set(MDV_FONT_SANS_REGULAR     "${open_sans_regular_SOURCE_DIR}/OpenSans-Regular.ttf")
set(MDV_FONT_SANS_ITALIC      "${open_sans_italic_SOURCE_DIR}/OpenSans-Italic.ttf")
set(MDV_FONT_SANS_MEDIUM      "${open_sans_semibold_SOURCE_DIR}/OpenSans-SemiBold.ttf")
set(MDV_FONT_SANS_BOLD        "${open_sans_bold_SOURCE_DIR}/OpenSans-Bold.ttf")
set(MDV_FONT_SANS_BOLD_ITALIC "${open_sans_bolditalic_SOURCE_DIR}/OpenSans-BoldItalic.ttf")
set(MDV_FONT_SANS_LIGHT       "${open_sans_light_SOURCE_DIR}/OpenSans-Light.ttf")
set(MDV_FONT_ROBOTO_MONO        "${roboto_mono_nf_regular_SOURCE_DIR}/RobotoMonoNerdFontMono-Regular.ttf")
set(MDV_FONT_ROBOTO_MONO_ITALIC "${roboto_mono_nf_italic_SOURCE_DIR}/RobotoMonoNerdFontMono-Italic.ttf")
set(MDV_FONT_ROBOTO_MONO_BOLD   "${roboto_mono_nf_bold_SOURCE_DIR}/RobotoMonoNerdFontMono-Bold.ttf")
set(MDV_FONT_ROBOTO_MONO_BOLD_ITALIC "${roboto_mono_nf_bolditalic_SOURCE_DIR}/RobotoMonoNerdFontMono-BoldItalic.ttf")
# The zip also holds a __MACOSX folder, so its top folder is not stripped.
set(_ss "${source_serif_SOURCE_DIR}/source-serif-4.005_Desktop/TTF")
set(MDV_FONT_SERIF_REGULAR     "${_ss}/SourceSerif4-Regular.ttf")
set(MDV_FONT_SERIF_ITALIC      "${_ss}/SourceSerif4-It.ttf")
set(MDV_FONT_SERIF_MEDIUM      "${_ss}/SourceSerif4-Semibold.ttf")
set(MDV_FONT_SERIF_BOLD        "${_ss}/SourceSerif4-Bold.ttf")
set(MDV_FONT_SERIF_BOLD_ITALIC "${_ss}/SourceSerif4-BoldIt.ttf")
set(MDV_FONT_NOTO_EMOJI         "${noto_emoji_SOURCE_DIR}/NotoColorEmoji.ttf")
set(MDV_FONT_NOTO_MATH          "${noto_math_SOURCE_DIR}/NotoSansMath-Regular.ttf")
set(MDV_FONT_NOTO_SYMBOLS2      "${noto_symbols2_SOURCE_DIR}/NotoSansSymbols2-Regular.ttf")

foreach(_f SANS_REGULAR SANS_ITALIC SANS_MEDIUM SANS_BOLD SANS_BOLD_ITALIC SANS_LIGHT
           ROBOTO_MONO ROBOTO_MONO_ITALIC ROBOTO_MONO_BOLD ROBOTO_MONO_BOLD_ITALIC)
    if(NOT EXISTS "${MDV_FONT_${_f}}")
        message(FATAL_ERROR "Missing font: ${MDV_FONT_${_f}}")
    endif()
endforeach()
foreach(_f EMOJI MATH SYMBOLS2)
    if(NOT EXISTS "${MDV_FONT_NOTO_${_f}}")
        message(FATAL_ERROR "Missing font: ${MDV_FONT_NOTO_${_f}}")
    endif()
endforeach()
foreach(_f REGULAR ITALIC MEDIUM BOLD BOLD_ITALIC)
    if(NOT EXISTS "${MDV_FONT_SERIF_${_f}}")
        message(FATAL_ERROR "Missing font: ${MDV_FONT_SERIF_${_f}}")
    endif()
endforeach()

# Store the fonts zstd-compressed (38 MB of TTF -> about 13 MB). A smaller
# mdv.exe is quicker for Windows to map and, above all, for antivirus to scan:
# Defender reads the whole file on the first run of every new build, and it
# looks inside embedded fonts. CMake compresses them itself, once, at
# configure time; src/render/assets.c unpacks each font on first use, on a
# background thread where possible (the emoji font only for documents that
# contain emoji). The original sizes go into generated/asset_sizes.h, since
# CMake's zstd frames do not record them.
option(MDV_COMPRESS_FONTS "Embed the fonts zstd-compressed (smaller mdv.exe)" ON)
set(_mdv_pack_dir "${CMAKE_CURRENT_BINARY_DIR}/packed-fonts")

# Fonts trimmed at build time by tools/font_trim.c, built here around
# HarfBuzz's subsetter (the tool is built first; its outputs carry their
# unpacked size in the zstd frame):
# - MDV_TRIM_MONO_ICONS: the Italic, Bold and Bold Italic mono faces lose
#   their ~10,000 Nerd Font icons (about 1.2 MB each, packed); every code
#   point outside the Private Use Areas stays. Only Regular keeps the icons,
#   and src/render/fonts.c makes it the first fallback of the other three faces,
#   so icons in bold or italic code still show.
# - Noto Color Emoji holds every emoji twice, as SVG and as COLRv1. With
#   MDV_EMOJI_COLRV1 (default) the SVG copy goes (6.6 -> ~2.4 MB packed) and
#   src/render/colr.c paints the COLRv1 glyphs with HarfBuzz's raster library;
#   without it, MDV_STRIP_EMOJI_COLRV1 drops the COLRv1 copy instead and
#   plutosvg draws the SVG one (4.1 MB packed).
option(MDV_TRIM_MONO_ICONS "Drop the Nerd Font icons from the non-Regular mono faces" ON)
option(MDV_EMOJI_COLRV1 "Keep only Noto Color Emoji's COLRv1 copy, painted by src/render/colr.c" ON)
option(MDV_STRIP_EMOJI_COLRV1 "Without MDV_EMOJI_COLRV1: drop the unused COLRv1 copy instead" ON)
set(MDV_TRIMMED_FONTS "")
set(_trims "")
if(MDV_TRIM_MONO_ICONS)
    list(APPEND _trims ROBOTO_MONO_ITALIC ROBOTO_MONO_BOLD ROBOTO_MONO_BOLD_ITALIC)
endif()
if(MDV_EMOJI_COLRV1 OR MDV_STRIP_EMOJI_COLRV1)
    list(APPEND _trims NOTO_EMOJI)
endif()
if(_trims)
    set(_hb "${sdl3_ttf_SOURCE_DIR}/external/harfbuzz/src")
    add_executable(mdv_font_trim tools/font_trim.c "${_hb}/harfbuzz-subset.cc")
    target_include_directories(mdv_font_trim PRIVATE "${_hb}")
    target_link_libraries(mdv_font_trim PRIVATE mdv_zstd_tools)
    if(MSVC)
        target_compile_options(mdv_font_trim PRIVATE /W0 /utf-8 /bigobj)
    else()
        target_compile_options(mdv_font_trim PRIVATE -w)
    endif()
    set(_trim_dir "${CMAKE_CURRENT_BINARY_DIR}/trimmed-fonts")
    foreach(_f ${_trims})
        set(_src "${MDV_FONT_${_f}}")
        get_filename_component(_name "${_src}" NAME)
        set(_dst "${_trim_dir}/${_name}")
        if(MDV_COMPRESS_FONTS)
            string(APPEND _dst ".zst")
        endif()
        if(_f STREQUAL "NOTO_EMOJI" AND MDV_EMOJI_COLRV1)
            set(_mode --keep-only-colrv1)
            set(_what "Keeping only the COLRv1 emoji in ${_name}")
        elseif(_f STREQUAL "NOTO_EMOJI")
            set(_mode --remove-colrv1)
            set(_what "Removing the unused COLRv1 emoji from ${_name}")
        else()
            set(_mode "")
            set(_what "Removing the Nerd Font icons from ${_name}")
        endif()
        add_custom_command(
            OUTPUT "${_dst}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_trim_dir}"
            COMMAND mdv_font_trim ${_mode} "${_src}" "${_dst}"
            DEPENDS mdv_font_trim "${_src}"
            COMMENT "${_what}"
            VERBATIM)
        list(APPEND MDV_TRIMMED_FONTS "${_dst}")
        set(MDV_FONT_${_f} "${_dst}")
    endforeach()
    add_custom_target(mdv_trimmed_fonts DEPENDS ${MDV_TRIMMED_FONTS})
endif()
set(_mdv_raw_sizes "")
foreach(_f SANS_REGULAR SANS_ITALIC SANS_MEDIUM SANS_BOLD SANS_BOLD_ITALIC
           SANS_LIGHT ROBOTO_MONO ROBOTO_MONO_ITALIC ROBOTO_MONO_BOLD
           ROBOTO_MONO_BOLD_ITALIC NOTO_EMOJI NOTO_MATH NOTO_SYMBOLS2
           SERIF_REGULAR SERIF_ITALIC SERIF_MEDIUM SERIF_BOLD SERIF_BOLD_ITALIC)
    if(NOT MDV_COMPRESS_FONTS)
        break()
    endif()
    set(_src "${MDV_FONT_${_f}}")
    if(_src IN_LIST MDV_TRIMMED_FONTS)
        continue() # packed by mdv_font_trim at build time
    endif()
    get_filename_component(_name "${_src}" NAME)
    set(_dst "${_mdv_pack_dir}/${_name}.zst")
    if(NOT EXISTS "${_dst}" OR "${_src}" IS_NEWER_THAN "${_dst}")
        file(MAKE_DIRECTORY "${_mdv_pack_dir}")
        message(STATUS "Compressing ${_name} (zstd level 19, once)")
        file(ARCHIVE_CREATE OUTPUT "${_dst}" PATHS "${_src}"
             FORMAT raw COMPRESSION Zstd COMPRESSION_LEVEL 19)
    endif()
    file(SIZE "${_src}" _size)
    string(APPEND _mdv_raw_sizes "    { ASSET_${_f}, ${_size}u },\n")
    set(MDV_FONT_${_f} "${_dst}")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/asset_sizes.h" CONTENT
"/* Generated by cmake/Fonts.cmake: unpacked size of each compressed asset. */
#include \"asset_ids.h\"
static const struct { int id; unsigned size; } asset_raw_sizes[] = {
@_mdv_raw_sizes@    { 0, 0u }
};
" @ONLY)
