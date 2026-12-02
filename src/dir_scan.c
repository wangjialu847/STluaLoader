/* dir_scan.c — shared recursive directory scanner (spec §二).
 * Used by every language host: scriptfs (.lua/.jit.lua), dll_loader (.so),
 * mod_manifest (manifest.lua/manifest.json discovery).
 *
 * - lstat only (symlinks NOT followed by default; depth guard against loops
 *   if a link does point back at an ancestor).
 * - depth cap 16, path cap 512 (longer paths skipped + sl_log).
 * - dynamic array (realloc-grown), no fixed MAX.
 * - each entry keeps its full relative path as the unique key, so same-basename
 *   files in different subdirectories never collide.
 */
#include "stlua.h"
#include <dirent.h>
#include <sys/stat.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define DS_MAX_DEPTH 16
#define DS_MAX_PATH  512

/* grow the dynamic array; *cap tracked by the caller */
static int grow(sl_ds_entry_t** arr, int* n, int* cap) {
    if (*n < *cap) return 0;
    int nc = *cap ? *cap * 2 : 16;
    sl_ds_entry_t* p = (sl_ds_entry_t*)realloc(*arr, (size_t)nc * sizeof(sl_ds_entry_t));
    if (!p) return -1;
    memset(p + *n, 0, (size_t)(nc - *n) * sizeof(sl_ds_entry_t));
    *arr = p;
    *cap = nc;
    return 0;
}

static void add(sl_ds_entry_t** out, int* n, int* cap, const char* key,
                const char* abspath, time_t mt, uint32_t sz, uint8_t depth, int* stopped) {
    if (grow(out, n, cap) < 0) { *stopped = 1; return; }
    sl_ds_entry_t* it = &((*out)[*n]);
    snprintf(it->key, sizeof it->key, "%s", key);
    snprintf(it->abspath, sizeof it->abspath, "%s", abspath);
    it->mtime = mt; it->size = sz; it->depth = depth;
    (*n)++;
}

/* recursive walk; `rel` is the relative prefix ("" at the layer root) */
static void walk(const char* abspath, const char* rel, uint8_t depth,
                 const char* only_ext, sl_ds_entry_t** out, int* n, int* cap, int* stopped) {
    if (*stopped) return;
    if (depth > DS_MAX_DEPTH) {
        sl_log("dir_scan: depth > %d at %s (skipped)", DS_MAX_DEPTH, abspath);
        *stopped = 1;
        return;
    }
    DIR* d = opendir(abspath);
    if (!d) return; /* missing dir is not an error for a layer scan */
    struct dirent* e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char child_ab[DS_MAX_PATH + 16], child_rel[DS_MAX_PATH + 16];
        snprintf(child_ab, sizeof child_ab, "%s/%s", abspath, e->d_name);
        snprintf(child_rel, sizeof child_rel, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        if (strlen(child_ab) >= DS_MAX_PATH || strlen(child_rel) >= DS_MAX_PATH) {
            sl_log("dir_scan: path too long (>%d), skipped: %s", DS_MAX_PATH - 8, child_rel);
            continue;
        }
        struct stat st;
        if (lstat(child_ab, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            /* record the link itself as a file entry; never follow */
            if (only_ext && !strstr(e->d_name, only_ext)) continue;
            add(out, n, cap, child_rel, child_ab, st.st_mtime, 0, depth, stopped);
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            walk(child_ab, child_rel, depth + 1, only_ext, out, n, cap, stopped);
            if (*stopped) break;
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        if (only_ext) {
            size_t bl = strlen(e->d_name), ol = strlen(only_ext);
            if (bl < ol || strcmp(e->d_name + bl - ol, only_ext) != 0) continue;
        }
        add(out, n, cap, child_rel, child_ab, st.st_mtime, (uint32_t)st.st_size, depth, stopped);
        if (*stopped) break;
    }
    closedir(d);
}

int sl_dir_scan(const char* root, const char* only_ext, sl_ds_entry_t** out, int* n_out) {
    sl_ds_entry_t* arr = 0;
    int n = 0, cap = 0, stopped = 0;
    walk(root, "", 0, only_ext, &arr, &n, &cap, &stopped);
    if (out)  *out = arr;
    if (n_out) *n_out = n;
    return stopped ? 1 : 0; /* 1 = aborted early (depth/OOM), entries up to n are valid */
}

int sl_dir_restat(const char* abspath, time_t* mtime, uint32_t* size) {
    struct stat st;
    if (stat(abspath, &st) != 0) return 1;
    if (mtime) *mtime = st.st_mtime;
    if (size)  *size = (uint32_t)st.st_size;
    return 0;
}
