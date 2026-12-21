# Build settings for mdv and every fetched dependency: C standard,
# optimisation, parallel compiles, where outputs go, sanitizers. Included
# before any target is created.

# Windows builds use MSVC; GCC and Clang are for Linux (and macOS
# development builds).
if(WIN32 AND NOT MSVC)
    message(FATAL_ERROR "mdv for Windows is built with MSVC (Visual Studio). "
                        "Other Windows compilers are not supported.")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Whole-program optimisation for Release builds (dependencies too).
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)

# Parallel builds. With Visual Studio, MSBuild already builds independent
# projects side by side (cmake --build --parallel, or the build presets, which
# set CMAKE_BUILD_PARALLEL_LEVEL); /MP also compiles the files of one project
# in parallel. Ninja runs one cl per file anyway, so /MP is only added for
# the Visual Studio generators.
if(MSVC AND MDV_PARALLEL_COMPILE AND CMAKE_GENERATOR MATCHES "^Visual Studio")
    add_compile_options($<$<COMPILE_LANG_AND_ID:C,MSVC>:/MP> $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/MP>)
endif()

# Keep the folder with mdv.exe clean: every other build output (libraries of
# the fetched dependencies, PDBs, import libraries, pixelart.exe, ...) goes to
# <build>/artifacts[/<Config>]. Only mdv.exe is redirected back (see the mdv
# target). Multi-config generators (Visual Studio) append the configuration
# name: build/vs2026/Release/mdv.exe and build/vs2026/artifacts/Release.
set(MDV_ARTIFACTS_DIR "${CMAKE_BINARY_DIR}/artifacts")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${MDV_ARTIFACTS_DIR}")
set(CMAKE_PDB_OUTPUT_DIRECTORY     "${MDV_ARTIFACTS_DIR}")

# Sanitizers for the Linux test build (preset linux-asan): everything,
# dependencies included, is built with AddressSanitizer and UBSan.
if(MDV_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=address,undefined)
endif()
