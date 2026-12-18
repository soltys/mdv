#ifndef MDV_VERSION_H
#define MDV_VERSION_H

/* The version is set in CMakeLists.txt: project(mdv VERSION x.y.z). */
const char *mdv_version_full(void); /* "0.2.0", or "0.2.0+51.gc9c4d40[.dirty]" between releases */
const char *mdv_git_commit(void);   /* "c9c4d40", "" when built without git */
int mdv_build_number(void);         /* commits on HEAD; 4th number of the file version */
int mdv_git_dirty(void);            /* built with uncommitted changes */

#endif
