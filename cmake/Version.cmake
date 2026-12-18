# Version strings. The number comes from project(mdv VERSION ...) in
# CMakeLists.txt: change it only there. mdv --version prints it, and on
# Windows it is also in the file's properties (Details tab).
target_compile_definitions(mdv_core PUBLIC MDV_VERSION="${PROJECT_VERSION}")

# Git build number and commit (mdv --version, F1, file properties) go into
# generated/version_info.h. cmake/VersionInfo.cmake runs on every build but
# only rewrites the header after a new commit, so an unchanged tree rebuilds
# nothing. MDV_RELEASE (CI, when it publishes a release) drops the
# +build.gcommit suffix.
set(_mdv_version_args
    -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h
    -DVERSION=${PROJECT_VERSION}
    -DMDV_RELEASE=${MDV_RELEASE}
    -P "${PROJECT_SOURCE_DIR}/cmake/VersionInfo.cmake")
add_custom_target(mdv_version_info
    COMMAND "${CMAKE_COMMAND}" ${_mdv_version_args}
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/version_info.h"
    COMMENT "Checking mdv version info"
    VERBATIM)
add_dependencies(mdv_core mdv_version_info)
# The header must exist at configure time for the first build's dependency scan.
execute_process(COMMAND "${CMAKE_COMMAND}" ${_mdv_version_args})
