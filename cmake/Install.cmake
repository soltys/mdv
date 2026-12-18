# cmake --install: mdv.exe is self-contained (fonts and the Neovim config
# are embedded), so installing is copying one file. On Windows the default
# location (a folder meant to be on PATH) is the first of:
#   1. the PATH_APPS environment variable,
#   2. %USERPROFILE%\Documents\PathApps, if that folder exists,
#   3. %USERPROFILE%\PathApps.
# An explicit -DCMAKE_INSTALL_PREFIX or --prefix always wins.
#   cmake --build --preset install
#   cmake --install build/vs2026 --config Release [--prefix <dir>]

if(NOT WIN32)
    install(TARGETS mdv RUNTIME DESTINATION bin COMPONENT mdv)
    return()
endif()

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
