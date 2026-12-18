# pixelart.exe (https://github.com/soltys/pixelart) turns the text sprite
# sheets in art/ into the PNG/ICO assets in art/png. mdv.exe does not depend
# on it: the images are committed, so a normal build never runs it.
#   cmake --build --preset release --target art
if(NOT (MDV_BUILD_TOOLS AND WIN32))
    return()
endif()

include(FetchContent)
FetchContent_Declare(pixelart
    GIT_REPOSITORY https://github.com/soltys/pixelart.git
    GIT_TAG        3112b9b7bc5c6bc111caadbb2d8666808ffaf95e # main, 2026-11-13
    SYSTEM)
FetchContent_MakeAvailable(pixelart)

file(GLOB MDV_ART_SHEETS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/art/*.txt")
add_custom_target(art
    COMMAND pixelart -o "${PROJECT_SOURCE_DIR}/art/png" ${MDV_ART_SHEETS}
    DEPENDS pixelart ${MDV_ART_SHEETS}
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Generating PNG assets from art/*.txt"
    VERBATIM)
