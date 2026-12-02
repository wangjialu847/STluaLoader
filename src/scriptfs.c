/* scriptfs.c — hot-reloading Lua host (Lua 5.4 layer).
 *
 * Scans the 4 layer roots (spec §二 priority order) for .lua files, excluding
 * .jit.lua (those belong to the LuaJIT host) and .so (the dll loader):
 *
 *   root 0  <internal>/stlua      (highest priority)
 *   root 1  <internal>/metalua
 *   root 2  /sdcard/.../files/stlua
 *   root 3  /sdcard/.../files/metalua (lowest priority)
 *
 * Shadowing: a relative key present in an inner/higher-priority root hides the
 * same key in outer/lower roots (first occurrence wins). Load ordering comes
 * from the manifest plan (topological + load_order + entry-first) when a
 * manifest describes the file; otherwise by (root priority, key).
 *
 * Dynamic item array; deleted files are marked (live=0) and compacted, never
 * swap-removed (which would disturb manifest order). A live script's lua_State
 * is GC-closed on delete, which frees any il.find handle userdata via __gc.
 */
#include "stlua.h"
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char key[512];        /* relative path within its root */
    int  root;            /* 0..3 layer root index (priority) */
    char abspath[560];   /* absolute filesystem path */
    time_t mtime;
    lua_State* L;
    int live;
} sl_script_t;

typedef struct {
    char files_dir[256];   /* /data/data/<pkg>/files */
    char roots[4][512];
    sl_script_t* items;
    int n;
    int cap;
    int force_reload;
    int plan_dirty;       /* item set changed -> re-plan ordering */
} sl_scriptfs_t;

static sl_scriptfs_t g;

void sl_scriptfs_force_reload(void) { g.force_reload = 1; }

static void mkdirp(const char* p) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", p);
    for (char* c = tmp + 1; *c; c++) {
        if (*c == '/') { *c = 0; mkdir(tmp, 0777); *c = '/'; }
    }
    mkdir(tmp, 0777);
}

static int root_of(const char* abspath) {
    for (int r = 0; r < 4; r++)
        if (strncmp(abspath, g.roots[r], strlen(g.roots[r])) == 0) return r;
    return -1;
}

/* 1: ends with ".jit.lua" */
static int is_jit(const char* path) {
    size_t l = strlen(path);
    return l >= 8 && strcmp(path + l - 8, ".jit.lua") == 0;
}

int sl_scriptfs_init(const char* files_dir) {
    memset(&g, 0, sizeof g);
    g.items = 0; g.n = 0; g.cap = 0;
    snprintf(g.files_dir, sizeof g.files_dir, "%s", files_dir);
    snprintf(g.roots[0], 512, "%s/stlua",    files_dir);
    snprintf(g.roots[1], 512, "%s/metalua",  files_dir);
    snprintf(g.roots[2], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/stlua");
    snprintf(g.roots[3], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/metalua");
    /* create every root so the on-disk layout always exists (mods just work) */
    for (int r = 0; r < 4; r++) { mkdirp(g.roots[r]); }
    sl_log("scriptfs roots: %s / %s / %s / %s",
           g.roots[0], g.roots[1], g.roots[2], g.roots[3]);
    return 0;
}

/* ---- full auto-layout: create the entire 4-root + lib structure and seed a
 * template mod so a fresh install is immediately usable (spec: fully-free
 * loader, no manual mkdir needed). int = app-private (always writable),
 * ext = /sdcard (writable via adb without root). Templates are seeded only
 * when the target file is absent; user edits are never clobbered. */
static const char* const g_tpl_lua =
"-- stlua template mod (auto-seeded; edit freely).\n"
"-- entry layer = Lua 5.4; il.* reflection; this file re-runs on mtime change.\n"
"-- Fully-free loader:\n"
"--   il.write(addr, v, \"i32\")   reaches ANY mapped page (auto mprotect RWX)\n"
"--   il.mprotect(addr, len, prot) prot: 1=RW 2=RX 3=RWX 4=none\n"
"--   il.self.patch(addr, bytes) / il.self.hook(sym, fn) patch .text\n"
"-- KEEP IT LIGHT: this script and every other host run on ONE worker thread.\n"
"-- il.sleep() and unbounded heap scans (il.find/il.scan at boot, before the\n"
"-- scene objects exist) BLOCK hot-reload of the other mods. Do your one pass,\n"
"-- then RETURN; drive periodic re-runs by touching the file (or stlua.reload).\n"
"local log = il.log\n"
"log('template mod booted (stlua loader live; ping=%s)', tostring(il.ping))\n"
"-- example single read (uncomment + set a real address; NOT a scan):\n"
"-- log('heap@0xADDR i32 = %s', tostring(il.read(0xADDR, 'i32')))\n";

static const char* const g_tpl_jit =
"-- stlua hardcore-layer template (auto-seeded). Runs only when libstlua.so\n"
"-- is built with LuaJIT linked (-DDSH_HAVE_LUAJIT); otherwise SKIPPED+logged.\n"
"-- FFI gives raw memory access:\n"
"local ffi = require('ffi')\n"
"-- local p = ffi.cast('int32_t*', 0xADDRESS)\n"
"-- il.log(('mem=%d'):format(p[0]))\n"
"il.log('jit template ready')\n";

static int seed_file(const char* dir, const char* fname, const char* body) {
    char path[560];
    snprintf(path, sizeof path, "%s/%s", dir, fname);
    struct stat st;
    if (stat(path, &st) == 0) return 0;        /* exists -> user's, never clobber */
    FILE* f = fopen(path, "w");
    if (!f) { sl_log("layout: seed %s: no write access", path); return -1; }
    fwrite(body, 1, strlen(body), f);
    fclose(f);
    sl_log("layout: seeded %s", path);
    return 1;
}

void sl_layout_ensure(const char* int_files, const char* ext_files) {
    char p[560];
    /* the four layer roots (priority order: int/stlua > int/metalua > ext/stlua > ext/metalua) */
    snprintf(p, sizeof p, "%s/stlua",    int_files); mkdirp(p);
    snprintf(p, sizeof p, "%s/metalua",  int_files); mkdirp(p);
    snprintf(p, sizeof p, "%s/stlua",    ext_files); mkdirp(p);
    snprintf(p, sizeof p, "%s/metalua",  ext_files); mkdirp(p);
    /* the two external .so load dirs (dll loader copies ext -> int, dlopens int) */
    snprintf(p, sizeof p, "%s/stlua/lib",    int_files); mkdirp(p);
    snprintf(p, sizeof p, "%s/stlua/lib",    ext_files); mkdirp(p);
    /* seed templates into both writable roots (ext first = the one adb reaches) */
    snprintf(p, sizeof p, "%s/stlua", ext_files);
    seed_file(p, "_template.lua", g_tpl_lua);
    seed_file(p, "_template.jit.lua", g_tpl_jit);
    snprintf(p, sizeof p, "%s/stlua", int_files);
    seed_file(p, "_template.lua", g_tpl_lua);
    sl_log("layout: dirs + templates ensured (int=%s ext=%s)", int_files, ext_files);
}

static int ensure_cap(int need) {
    if (need <= g.cap) return 0;
    int ncap = g.cap ? g.cap : 16;
    while (ncap < need) ncap *= 2;
    sl_script_t* ni = (sl_script_t*)realloc(g.items, ncap * sizeof(sl_script_t));
    if (!ni) return -1;
    g.items = ni;
    g.cap = ncap;
    return 0;
}

/* run one script in a fresh Lua 5.4 state (isolated, no file/net/debug) */
static int run_script(sl_script_t* s) {
    if (s->L) { sl_log("run_script[%s]: closing old L", s->key); lua_close(s->L); s->L = 0; }
    char path[560];
    snprintf(path, sizeof path, "%s", s->abspath);
    sl_log("run_script[%s]: stat %s", s->key, path);
    struct stat st;
    if (stat(path, &st)) { sl_log("stat %s failed", path); return 1; }
    s->mtime = st.st_mtime;
    sl_log("executing %s (%d bytes)", s->key, (int)st.st_size);

    lua_State* L = luaL_newstate();
    if (!L) { sl_log("lua_newstate oom: %s", s->key); return 1; }
    {
        const luaL_Reg libs[] = {
            {LUA_GNAME,       luaopen_base},
            {LUA_TABLIBNAME,  luaopen_table},
            {LUA_STRLIBNAME,  luaopen_string},
            {LUA_MATHLIBNAME, luaopen_math},
            {NULL, NULL}
        };
        for (const luaL_Reg* l = libs; l->func; l++) {
            luaL_requiref(L, l->name, l->func, 1);
            lua_pop(L, 1);
        }
    }
    lua_pushnil(L); lua_setglobal(L, "dofile");
    lua_pushnil(L); lua_setglobal(L, "loadfile");
    sl_register_lua(L);
    int rc = luaL_loadfile(L, path);
    if (rc) {
        sl_log("load %s: %s", s->key, lua_tostring(L, -1));
        lua_close(L);
        s->live = 0;
        return 1;
    }
    rc = lua_pcall(L, 0, 0, 0);
    if (rc) { sl_log("run %s failed (%d): %s", s->key, rc, lua_tostring(L, -1)); lua_pop(L, 1); }
    else    { sl_log("run %s ok", s->key); }
    s->L = L;
    s->live = 1;
    return 0;
}

/* add a freshly-found file (dedup by key across roots, first occurrence wins).
 * returns the item index or -1 if shadowed/duplicate. */
static int add_script(const char* key, int root, const char* abspath) {
    /* Roots are always scanned in ascending order (0=int/stlua .. 3=ext/metalua),
     * so the innermost occurrence of a key is seen first and wins; later outer
     * duplicates of the same key are shadowed. This must hold regardless of
     * live state (v41: the old `live &&` condition let the first poll add both
     * the int and ext copy of a template, double-running it). If an inner file
     * is later deleted, compact() drops it and the next scan re-adds the outer
     * copy, giving clean inner->outer fallback. */
    for (int i = 0; i < g.n; i++)
        if (strcmp(g.items[i].key, key) == 0)
            return -1;   /* already present (inner or same root): shadow this one */
    if (ensure_cap(g.n + 1)) { sl_log("scriptfs oom"); return -1; }
    sl_script_t* s = &g.items[g.n++];
    memset(s, 0, sizeof *s);
    snprintf(s->key, sizeof s->key, "%s", key);
    s->root = root;
    snprintf(s->abspath, sizeof s->abspath, "%s", abspath);
    s->live = 0;
    g.plan_dirty = 1;
    return g.n - 1;
}

/* scan one root for .lua (recursive), adding new files in priority order */
static void scan_root(int r) {
    char path[560];
    snprintf(path, sizeof path, "%s", g.roots[r]);
    sl_ds_entry_t* es = 0; int ne = 0;
    if (sl_dir_scan(g.roots[r], ".lua", &es, &ne)) return;
    for (int i = 0; i < ne; i++) {
        if (is_jit(es[i].abspath)) continue;        /* LuaJIT host owns it */
        char* key = es[i].key;                       /* root-relative */
        add_script(key, r, es[i].abspath);
    }
    free(es);
}

/* manifest-aware order: rank = plan index when the file is plan-described,
 * else a large value so undetermined files run after all ordered ones,
 * tie-broken by (root, key). Returns a permutation of [0..n). */
static void order_items(int* rank, int n) {
    for (int i = 0; i < n; i++) rank[i] = 100000 + i;  /* default: stable */
    sl_mod_t* mods = 0; int nm = 0;
    if (sl_manifest_scan(g.files_dir, &mods, &nm) != 0 || nm == 0) { if (mods) free(mods); return; }
    char** files = 0; int nf = 0;
    int pr = sl_manifest_plan(mods, nm, &files, &nf);
    if (pr == 0 && nf > 0) {
        for (int i = 0; i < nf; i++) {
            for (int j = 0; j < n; j++) {
                if (g.items[j].live && strcmp(g.items[j].abspath, files[i]) == 0)
                    rank[j] = i;
            }
            free(files[i]);
        }
        free(files);
    }
    free(mods);
}

int sl_scriptfs_poll(void) {
    static time_t last = 0;
    static int calls = 0;
    int verbose = (++calls <= 3);          /* trace the first few polls only */
    time_t now = time(0);
    if (!g.force_reload && now - last < 2) return 0;
    g.force_reload = 0;
    last = now;

    if (verbose) sl_log("poll#%d: enter", calls);
    for (int r = 0; r < 4; r++) {
        if (verbose) sl_log("poll#%d: scan_root(%d)", calls, r);
        scan_root(r);
        if (verbose) sl_log("poll#%d: scan_root(%d) done, n=%d", calls, r, g.n);
    }

    /* deleted files: mark + compact (never swap-remove) */
    int w = 0;
    for (int i = 0; i < g.n; i++) {
        sl_script_t* s = &g.items[i];
        struct stat st;
        if (s->live && stat(s->abspath, &st)) {
            sl_log("deleted %s: dropping", s->key);
            if (s->L) { lua_close(s->L); s->L = 0; }
            s->live = 0;
            g.plan_dirty = 1;
            continue;
        }
        if (i != w) g.items[w] = *s;
        w++;
    }
    g.n = w;
    if (verbose) sl_log("poll#%d: compact done, n=%d", calls, g.n);

    /* order: manifest-aware when the item set changed, else stable path order.
     * rank[i] = priority for item i (lower runs first); order[] is the actual
     * permutation of item indices [0..n) sorted by rank. (v40: previously the
     * rank *values* were stored in order[] and then used as g.items[] subscripts
     * — with no manifest, rank=100000+i made &g.items[100000] a ~60MB
     * out-of-bounds read on the heap buffer.) */
    int rank[512], order[512];
    int ordered = 0;
    if (g.plan_dirty && g.n > 0 && g.n <= 512) {
        if (verbose) sl_log("poll#%d: ordering (manifest-aware)", calls);
        order_items(rank, g.n);
        for (int i = 0; i < g.n; i++) order[i] = i;   /* start: stable path order */
        for (int i = 1; i < g.n; i++) {                /* stable insertion sort by rank */
            int v = order[i], j = i - 1;
            while (j >= 0 && rank[order[j]] > rank[v]) { order[j + 1] = order[j]; j--; }
            order[j + 1] = v;
        }
        ordered = 1;
        g.plan_dirty = 0;
    }
    if (verbose) sl_log("poll#%d: running %d script(s)", calls, g.n);
    for (int q = 0; q < g.n; q++) {
        int idx = (ordered && q < 512) ? order[q] : q;
        sl_script_t* s = &g.items[idx];
        if (!s->live) {
            if (verbose) sl_log("poll#%d: pre-run[%s] path=%s", calls, s->key, s->abspath);
            run_script(s);
            continue;
        }
        struct stat st;
        if (stat(s->abspath, &st) == 0 && st.st_mtime != s->mtime) run_script(s);
    }
    sl_log("scriptfs: %d live script(s)", g.n);
    if (verbose) sl_log("poll#%d: done", calls);
    return 0;
}
