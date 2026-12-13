# Windows installer: NSIS through CPack, with mdv's own look.
#
#   cmake --workflow --preset installer      (configure, build Release, package)
#   cpack --preset nsis                      (package an existing Release build)
#
# Result: build/vs2026/mdv-<version>-setup.exe. Needs NSIS 3 (makensis) on
# PATH or in its default location (winget install NSIS.NSIS).
#
# The installer is per-user (no administrator rights, so it works on managed
# machines): default folder %LOCALAPPDATA%\soltys\mdv, optional PATH entry,
# Start menu / desktop shortcuts and an "Open with" entry for .md files. The
# UI is cmake/nsis/mdv_ui.nsh, the script around it cmake/nsis/NSIS.template.in
# (CPack picks the template up from CPACK_MODULE_PATH).
if(NOT WIN32)
    return()
endif()

# MDV_VERSION_FULL from the header VersionInfo.cmake wrote at configure time
# ("0.2.0" for a release, "0.2.0+51.gc9c4d40" in between).
set(_mdv_full "${PROJECT_VERSION}")
file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h" _mdv_line
     REGEX "^#define MDV_VERSION_FULL ")
if(_mdv_line MATCHES "\"([^\"]+)\"")
    set(_mdv_full "${CMAKE_MATCH_1}")
endif()

set(CPACK_GENERATOR "NSIS")
set(CPACK_PACKAGE_NAME "mdv")
set(CPACK_PACKAGE_VENDOR "soltys")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "mdv - Markdown viewer and editor")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/soltys/mdv")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "mdv")
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "mdv")
set(CPACK_PACKAGE_FILE_NAME "mdv-${_mdv_full}-setup")
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}")
# Only mdv's own files (component "mdv"): the fetched pixelart tool has an
# install rule of its own that must not end up in the installer.
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};mdv;mdv;/")
set(CPACK_MONOLITHIC_INSTALL ON)

set(CPACK_NSIS_PACKAGE_NAME "mdv")
set(CPACK_NSIS_DISPLAY_NAME "mdv")
set(CPACK_NSIS_UNINSTALL_NAME "Uninstall")
set(CPACK_NSIS_COMPRESSOR "/SOLID lzma")
set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/soltys/mdv")
set(CPACK_NSIS_HELP_LINK "https://github.com/soltys/mdv")
set(CPACK_NSIS_INSTALLED_ICON_NAME "mdv.exe")

# Read by cmake/nsis/NSIS.template.in (CPack substitutes every CPACK_ variable).
set(CPACK_MDV_VERSION_FULL "${_mdv_full}")
set(CPACK_MDV_VERSION_QUAD "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}.0")
set(CPACK_MDV_ICON "${MDV_APP_ICON_FILE}")
# The plain .ttf files (MDV_FONT_* point at the zstd-packed copies for mdv.exe).
set(CPACK_MDV_FONT_REGULAR "${open_sans_regular_SOURCE_DIR}/OpenSans-Regular.ttf")
set(CPACK_MDV_FONT_MEDIUM "${open_sans_semibold_SOURCE_DIR}/OpenSans-SemiBold.ttf")
set(CPACK_MDV_UI_NSH "${CMAKE_CURRENT_LIST_DIR}/nsis/mdv_ui.nsh")
set(CPACK_MDV_SKILL_FILE "${PROJECT_SOURCE_DIR}/skills/mdv/SKILL.md")

# makensis on Windows does not find files by paths that mix / and \:
# give it whole native paths.
foreach(_v ICON FONT_REGULAR FONT_MEDIUM UI_NSH SKILL_FILE)
    file(TO_NATIVE_PATH "${CPACK_MDV_${_v}}" _p)
    # CPackConfig.cmake stores the value as written: escape the backslashes.
    string(REPLACE "\\" "\\\\" CPACK_MDV_${_v} "${_p}")
endforeach()

list(PREPEND CPACK_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/nsis")
include(CPack)
