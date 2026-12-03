/* The one list of custom level packages the project does not support, for the importer, the launcher and the runtime alike.
 * A name is matched whole, after its case, spaces and separators are normalised; no part of a package's files is ever read. */
#ifndef JPT_CONTENT_EXCLUSION_H
#define JPT_CONTENT_EXCLUSION_H

#ifdef __cplusplus
extern "C" {
#endif

/* The only text shown for an excluded package. */
#define JPT_CONTENT_NOT_SUPPORTED "Not Supported"

/* One identifier: a package id, a folder, an archive or a scene file name. */
int jpt_content_excluded_name(const char* name);
/* A package id: the same, also with the "-2" the launcher appends to an id that was taken. */
int jpt_content_excluded_id(const char* id);
/* Any component of a '/' or '\\' separated path. */
int jpt_content_excluded_path(const char* path);
/* A pattern that lists scene files ("data\*.scn", the game's Direct Load): its results never offer an excluded scene. */
int jpt_content_scene_pattern(const char* pattern);

#ifdef __cplusplus
}
#endif

#endif
