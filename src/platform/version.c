/* Version strings. The number comes from project(mdv VERSION ...) in
 * CMakeLists.txt (MDV_VERSION); version_info.h adds the git build number and
 * commit and is regenerated on every build by cmake/VersionInfo.cmake. Only
 * this file includes it, so a new commit recompiles nothing else. */
#include "version.h"
#include "version_info.h"

#ifndef MDV_VERSION
#define MDV_VERSION "0.0.0"
#endif

const char *mdv_version_full(void) { return MDV_VERSION_FULL; }
const char *mdv_git_commit(void) { return MDV_GIT_COMMIT; }
int mdv_build_number(void) { return MDV_BUILD_NUMBER; }
int mdv_git_dirty(void) { return MDV_GIT_DIRTY; }
