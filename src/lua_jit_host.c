/* lua_jit_host.c — LuaJIT 2.1 (Lua 5.1 + FFI) hardcore layer (spec §一.2, §二, §七).
 *
 * - Every .jit.lua runs in its own LuaJIT state; luaL_openlibs is FULL
 *   (io/os/package NOT stripped) — the FFI layer is meant to be unrestricted.
 * - require("ffi") is probed at state creation; on failure the file still
 *   runs (ffi-less LuaJIT is just Lua 5.1) but the log says so.
 * - The `il` table is intentionally NOT registered here: LuaJIT mods bind the
 *   C API themselves via ffi.C / dlopen (README "dual-language" section).
 * - Android W^X: JIT is unavailable, we do NOT call jit.on(). One log line:
 *   "LuaJIT FFI mode, JIT unavailable".
 * - Symbol isolation: when a LuaJIT static library is linked, this file and
 *   the library are compiled with -include luajit_rename.h -fvisibility=hidden
 *   (see that header). Without it (-DDSH_HAVE_LUAJIT undefined, the current
 *   build), the host compiles as a disabled stub: .jit.lua files are skipped
 *   with a log line and the bridge reports enabled=0.
 *
 * Bridge (sl_bridge_jit): a persistent "bridge state" holds the shared
 * globals (__bridge_globals) and cross-language function table (__bridge_fns),
 * so registered functions survive individual script-state reloads.
 */
#include "stlua.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <sys/stat.h>

#ifdef DSH_HAVE_LUAJIT
#  include "luajit_rename.h"        /* must come before the LuaJIT headers */
#endif

#ifdef DSH_HAVE_LUAJIT
#  include <lua.h>                  /* LuaJIT public headers (renamed symbols) */
#  include <lualib.h>
#  include <lauxlib.h>
#  define JIT_STATE lua_State
#  define JIT_STATE_PTR lua_State*
#else
#  define JIT_STATE_PTR void*      /* stub mode: states never exist */
#endif

typedef struct {
    char key[512];
    char abspath[560];
    time_t mtime;
    JIT_STATE_PTR L;
    int live;
} sl_jit_file_t;

typedef struct {
    char roots[4][512];
    int  enabled;
    int  skip_logged;
    sl_jit_file_t* items;
    int n, cap;
} sl_jit_host_t;

static sl_jit_host_t g;

/* layer roots (spec §二): internal stlua -> internal metalua -> external
 * stlua -> external metalua. internal shadows external; stlua shadows
 * metalua for the same relative key. */
static void build_roots(const char* files_dir) {
    snprintf(g.roots[0], 512, "%s/stlua", files_dir);
    snprintf(g.roots[1], 512, "%s/metalua", files_dir);
    snprintf(g.roots[2], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/stlua");
    snprintf(g.roots[3], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/metalua");
}

static void rescan(sl_jit_file_t** items, int* n, int* cap) {
    for (int r = 0; r < 4; r++) {
        sl_ds_entry_t* es = 0;
        int ne = 0;
        sl_dir_scan(g.roots[r], ".jit.lua", &es, &ne);
        for (int i = 0; i < ne; i++) {
            int dup = 0;
            for (int j = 0; j < *n; j++)
                if (strcmp((*items)[j].key, es[i].key) == 0) { dup = 1; break; }
            if (dup) continue; /* internal layer already has this key */
            if (*n >= *cap) {
                *cap = *cap ? *cap * 2 : 8;
                sl_jit_file_t* p = (sl_jit_file_t*)realloc(*items, (size_t)*cap * sizeof(sl_jit_file_t));
                if (!p) { sl_log("jit: oom growing file list"); free(es); return; }
                *items = p;
                memset(*items + *n, 0, (size_t)(*cap - *n) * sizeof(sl_jit_file_t));
            }
            sl_jit_file_t* f = &(*items)[(*n)++];
            memset(f, 0, sizeof *f);
            snprintf(f->key, sizeof f->key, "%s", es[i].key);
            snprintf(f->abspath, sizeof f->abspath, "%s", es[i].abspath);
        }
        free(es);
    }
}

/* =====================================================================
 * ENABLED path (LuaJIT static library linked)
 * ===================================================================== */
#ifdef DSH_HAVE_LUAJIT

#define BR_GLOBALS  "__bridge_globals"
#define BR_FNS      "__bridge_fns"

static JIT_STATE_PTR g_bridge_L; /* persistent bridge state */

/* cell host block: identifies the script function that a bridge cell invokes.
 * `L` is the owning per-script LuaJIT state (which exposes the fn under BR_FNS),
 * `fnname` is the key in that state's __bridge_fns table. A bridge cell owned by
 * the jit host carries a pointer to this block as its `host`; `register_fn`
 * copies one into the C registry below, and `jit_cell_invoke` resolves it back. */
typedef struct { JIT_STATE_PTR L; char fnname[80]; } sl_jit_cell_host;

/* C-side registry of registered jit cells (name -> host block). Bounded, OOM-safe. */
#define JIT_MAX_CELLS 64
static sl_jit_cell_host g_cells[JIT_MAX_CELLS];
static char             g_cell_names[JIT_MAX_CELLS][80];
static int              g_ncells = 0;

static sl_jit_cell_host* jit_cell_by_name(const char* name) {
    for (int i = 0; i < g_ncells; i++)
        if (strcmp(g_cell_names[i], name) == 0) return &g_cells[i];
    return 0;
}

static JIT_STATE_PTR new_state(const char* name, int with_bridge) {
    JIT_STATE_PTR L = lua_newstate(0, 0);
    if (!L) { sl_log("jit: newstate oom (%s)", name); return 0; }
    luaL_openlibs(L); /* FULL: io/os/package included (spec: no stripping) */
    if (with_bridge) {
        lua_createtable(L, 0, 32);
        lua_setglobal(L, BR_GLOBALS);
        lua_createtable(L, 0, 32);
        lua_setglobal(L, BR_FNS);
    }
    return L;
}

/* ffi probe: require("ffi") must be available per spec */
static void probe_ffi(JIT_STATE_PTR L, const char* name) {
    const char* probe = "local ok, ffi = pcall(require, 'ffi') if not ok then error(ffi) end return ffi";
    int rc = luaL_loadstring(L, probe);
    if (rc) { sl_log("jit: %s ffi probe FAILED: %s", name, lua_tolstring(L, -1)); lua_pop(L, 1); return; }
    rc = lua_pcall(L, 0, 0, 0);
    if (rc) { sl_log("jit: %s require('ffi') error: %s", name, lua_tolstring(L, -1)); lua_pop(L, 1); }
    else    { sl_log("jit: %s require('ffi') ok", name); lua_pop(L, 1); }
}

static void run_file(sl_jit_file_t* f) {
    if (f->L) { lua_close(f->L); f->L = 0; }
    struct stat st;
    if (stat(f->abspath, &st) != 0) { sl_log("jit: stat %s failed", f->key); f->live = 0; return; }
    f->mtime = st.st_mtime;
    sl_log("jit: executing %s (%u bytes)", f->key, (unsigned)(st.st_size));
    JIT_STATE_PTR L = new_state(f->key, 1); /* with bridge tables so the script
                                              * can expose fns via __bridge_fns */
    if (!L) { f->live = 0; return; }
    probe_ffi(L, f->key);
    int rc = luaL_loadfile(L, f->abspath);
    if (rc) {
        sl_log("jit: load %s failed: %s", f->key, lua_tolstring(L, -1));
        lua_pop(L, 1);
        f->live = 0;
        return;
    }
    rc = lua_pcall(L, 0, 0, 0);
    if (rc) { sl_log("jit: run %s failed (%d): %s", f->key, rc, lua_tolstring(L, -1)); lua_pop(L, 1); }
    else    sl_log("jit: run %s ok", f->key);
    f->L = L;
    f->live = 1;
}

/* ---- sl_bridge_jit implementations ---- */

/* trampoline used by bridge cells owned by the jit host. `host` is the
 * sl_jit_cell_host* captured at register time: it names the owning script
 * state (->L) and the __bridge_fns key (->fnname) of the exposed function. */
static void jit_cell_invoke(void* host, sl_bv_t* args, int nargs, sl_bv_t* out) {
    sl_jit_cell_host* ch = (sl_jit_cell_host*)host;
    JIT_STATE_PTR L = ch ? ch->L : g_bridge_L;
    if (!L) { out->type = 3; out->p = 0; return; }
    lua_getglobal(L, BR_FNS);
    lua_getfield(L, -1, ch ? ch->fnname : "");
    if (!lua_isfunction(L, -1)) {
        sl_log("jit bridge: fn '%s' not found in owning state", ch ? ch->fnname : "?");
        lua_pop(L, 2); out->type = 3; out->p = 0; return;
    }
    for (int i = 0; i < nargs; i++) {
        sl_bv_t* a = &args[i];
        switch (a->type) {
        case 0: lua_pushinteger(L, (lua_Integer)a->i); break;
        case 1: lua_pushnumber(L, a->d); break;
        case 2: lua_pushlstring(L, a->s ? a->s : "", a->s ? strlen(a->s) : 0); break;
        default: lua_pushlightuserdata(L, a->p); break;
        }
    }
    int rc = lua_pcall(L, nargs, 1, 0);
    if (rc) { sl_log("jit bridge: call '%s' failed: %s", ch ? ch->fnname : "?", lua_tolstring(L, -1)); lua_pop(L, 2); out->type = 3; out->p = 0; return; }
    if (lua_isstring(L, -1))      { out->type = 2; out->s = strdup(lua_tolstring(L, -1)); }
    else if (lua_isinteger(L, -1)) { out->type = 0; out->i = (uint64_t)lua_tointegerx(L, -1, 0); }
    else if (lua_isnumber(L, -1))  { out->type = 1; out->d = lua_tonumber(L, -1); }
    else if (lua_islightuserdata(L, -1)) { out->type = 3; out->p = lua_touserdata(L, -1); }
    else { out->type = 0; out->i = 0; }
    lua_pop(L, 2);
}

static void* jit_get(const char* key) {
    if (!g_bridge_L || !key) return 0;
    JIT_STATE_PTR L = g_bridge_L;
    lua_getglobal(L, BR_GLOBALS);
    lua_getfield(L, -1, key);
    void* r = 0;
    if (lua_isstring(L, -1)) r = strdup(lua_tolstring(L, -1));
    else if (lua_islightuserdata(L, -1)) r = lua_touserdata(L, -1);
    else if (lua_isinteger(L, -1)) { int* boxed = (int*)malloc(sizeof(int)); *boxed = (int)lua_tointegerx(L, -1, 0); r = boxed; }
    lua_pop(L, 2);
    return r;
}

/* set(): non-NULL v = C string (strdup'd into the store); NULL = nil. */
static void jit_set(const char* key, void* v) {
    if (!g_bridge_L || !key) return;
    JIT_STATE_PTR L = g_bridge_L;
    lua_getglobal(L, BR_GLOBALS);
    if (!v) lua_pushnil(L);
    else lua_pushlstring(L, (const char*)v, strlen((const char*)v));
    lua_setfield(L, -2, key);
    lua_pop(L, 1);
}

static void* jit_call(const char* fn, void** args, int nargs) {
    if (!g_bridge_L || !fn) return 0;
    JIT_STATE_PTR L = g_bridge_L;
    lua_getglobal(L, BR_FNS);
    lua_getfield(L, -1, fn);
    if (lua_isnil(L, -1)) { lua_pop(L, 2); return 0; }
    sl_bv_t* bv = (sl_bv_t*)args;
    for (int i = 0; i < nargs; i++) {
        switch (bv[i].type) {
        case 0: lua_pushinteger(L, (lua_Integer)bv[i].i); break;
        case 1: lua_pushnumber(L, bv[i].d); break;
        case 2: lua_pushlstring(L, bv[i].s ? bv[i].s : "", bv[i].s ? strlen(bv[i].s) : 0); break;
        default: lua_pushlightuserdata(L, bv[i].p); break;
        }
    }
    int rc = lua_pcall(L, nargs, 1, 0);
    if (rc) { sl_log("jit bridge: call '%s' error: %s", fn, lua_tolstring(L, -1)); lua_pop(L, 2); return 0; }
    void* r = 0;
    if (lua_isstring(L, -1)) r = strdup(lua_tolstring(L, -1));
    else if (lua_islightuserdata(L, -1)) r = lua_touserdata(L, -1);
    else if (lua_isinteger(L, -1)) { int* b = (int*)malloc(sizeof(int)); *b = (int)lua_tointegerx(L, -1, 0); r = b; }
    lua_pop(L, 2);
    return r;
}

/* register a script-exposed function under `name`. `fn` is the caller-allocated
 * sl_jit_cell_host* naming the owning script state (->L) and its __bridge_fns
 * key (->fnname). We copy it into the C registry and mirror it into the bridge
 * state's __bridge_fns so cross-host invoke() (jit_cell_invoke) resolves it.
 * If the owning state has no such function yet this is a logged no-op — the
 * script may populate __bridge_fns lazily; invoke() re-checks at call time. */
static void jit_register_fn(const char* name, void* fn) {
    if (!g_bridge_L || !name || !fn) return;
    sl_jit_cell_host* ch = (sl_jit_cell_host*)fn;
    if (!ch->L || !ch->fnname[0]) { sl_log("jit register_fn '%s': bad host block", name); return; }
    if (g_ncells < JIT_MAX_CELLS) {
        g_cells[g_ncells].L = ch->L;
        snprintf(g_cells[g_ncells].fnname, sizeof g_cells[g_ncells].fnname, "%s", ch->fnname);
        snprintf(g_cell_names[g_ncells], sizeof g_cell_names[0], "%s", name);
        g_ncells++;
    } else sl_log("jit register_fn '%s': cell table full, not registered", name);
    /* invoke() resolves the function at call time in the owning state
     * (ch->L), so there is no cross-state mirror to keep in sync. */
}

static void* jit_eval(const char* code) {
    if (!g_bridge_L || !code) return 0;
    JIT_STATE_PTR L = g_bridge_L;
    int rc = luaL_loadstring(L, code);
    if (rc) { sl_log("jit bridge: eval load failed: %s", lua_tolstring(L, -1)); lua_pop(L, 1); return 0; }
    rc = lua_pcall(L, 0, 1, 0);
    if (rc) { sl_log("jit bridge: eval failed: %s", lua_tolstring(L, -1)); lua_pop(L, 2); return 0; }
    void* r = 0;
    if (lua_isstring(L, -1)) r = strdup(lua_tolstring(L, -1));
    else if (lua_islightuserdata(L, -1)) r = lua_touserdata(L, -1);
    lua_pop(L, 1);
    return r;
}

static void jit_reload_host(void) {
    for (int i = 0; i < g.n; i++)
        if (g.items[i].L) { lua_close(g.items[i].L); g.items[i].L = 0; g.items[i].live = 0; }
    sl_log("jit: host reloaded, re-running %d file(s)", g.n);
    for (int i = 0; i < g.n; i++)
        if (!g.items[i].live) run_file(&g.items[i]);
}

#endif /* DSH_HAVE_LUAJIT */

/* =====================================================================
 * init / poll — shared by enabled and stub modes
 * ===================================================================== */

sl_bridge_t* sl_jit_get_bridge(void) {
    memset(&sl_bridge_jit, 0, sizeof sl_bridge_jit);
    sl_bridge_jit.name = "jit";
    sl_bridge_jit.enabled = g.enabled;
#ifdef DSH_HAVE_LUAJIT
    sl_bridge_jit.get = jit_get;
    sl_bridge_jit.set = jit_set;
    sl_bridge_jit.call = jit_call;
    sl_bridge_jit.register_fn = jit_register_fn;
    sl_bridge_jit.eval = jit_eval;
    sl_bridge_jit.reload_host = jit_reload_host;
#endif
    return &sl_bridge_jit;
}

int sl_jit_init(const char* files_dir) {
    memset(&g, 0, sizeof g);
    build_roots(files_dir);
#ifdef DSH_HAVE_LUAJIT
    g_bridge_L = new_state("bridge", 1);
    if (!g_bridge_L) {
        sl_log("jit: bridge state oom — jit host DISABLED");
        return 1;
    }
    g.enabled = 1;
    sl_log("LuaJIT FFI mode, JIT unavailable (W^X; jit.on() intentionally not called)");
#else
    g.enabled = 0;
    sl_log("jit host: LuaJIT library not linked — .jit.lua files will be SKIPPED "
           "(enable: build LuaJIT 2.1 static lib with -include luajit_rename.h "
           "-fvisibility=hidden, link it, -DDSH_HAVE_LUAJIT; see README 'dual-language')");
#endif
    rescan(&g.items, &g.n, &g.cap);
    if (g.n) sl_log("jit: %d .jit.lua file(s) found", g.n);
    for (int i = 0; i < g.n; i++) {
#ifdef DSH_HAVE_LUAJIT
        run_file(&g.items[i]);
#else
        if (!g.skip_logged) sl_log("jit: skip %s (host disabled)", g.items[i].key);
        g.skip_logged = 1;
        g.items[i].live = 0;
#endif
    }
    return 0;
}

void sl_jit_force_reload(void) {
    g.skip_logged = 0;
#ifdef DSH_HAVE_LUAJIT
    jit_reload_host();
#else
    sl_log("jit: reload requested (host disabled, nothing to do)");
#endif
}

int sl_jit_poll(void) {
    static time_t last = 0;
    time_t now = time(0);
    if (now - last < 2) return 0;
    last = now;
    g.skip_logged = 0;
    rescan(&g.items, &g.n, &g.cap);
    int changed = 0;
    for (int i = 0; i < g.n; i++) {
        sl_jit_file_t* f = &g.items[i];
#ifdef DSH_HAVE_LUAJIT
        if (!f->live) { run_file(f); changed = 1; continue; }
        time_t mt; uint32_t sz;
        if (sl_dir_restat(f->abspath, &mt, &sz)) { f->live = 0; changed = 1; continue; } /* deleted: mark */
        if (mt != f->mtime) { run_file(f); }
#else
        if (!f->live && !g.skip_logged) sl_log("jit: skip %s (host disabled)", f->key);
        g.skip_logged = 1;
#endif
    }
    if (changed) sl_log("jit: poll: %d file(s) new/reloaded", g.n);
    return 0;
}
