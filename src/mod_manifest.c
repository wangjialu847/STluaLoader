/* mod_manifest.c — optional per-mod manifest + load ordering (spec §四).
 *
 * A mod is a directory that contains manifest.lua or manifest.json; all
 * script/library files under it (recursive) belong to that mod. Files not
 * under any manifest directory are standalone mods (name = relative path,
 * load_order = 1000, language by extension).
 *
 * manifest.lua  — a Lua 5.4 file that RETURNS a table:
 *   { name="core-api", version="1.2", language="lua", entry="main.lua",
 *     deps={"json", "mathlib>=1.0"}, load_order=20,
 *     permissions={"file:rw", "network"} }
 * manifest.json — same fields, minimal JSON (objects/arrays/strings/numbers).
 *
 * Load order: topological sort of deps (Kahn). Cycle => the mods in the
 * cycle are SKIPPED (logged), not deadlocked. Then by load_order asc,
 * name asc. Within a mod: entry first, remaining files by path.
 * `permissions` is recorded + logged ONLY (spec §四: no enforcement).
 * Failure isolation: a bad manifest degrades that directory to standalone
 * files, never aborts the whole scan.
 */
#include "stlua.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

/* manifest.lua parsing needs the embedded Lua 5.4 (NOT the LuaJIT rename
 * layer — this file is only ever compiled in the host NDK build) */
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

/* ---------- minimal JSON (objects/arrays/strings/numbers/true/false/null) ---------- */
typedef struct jv {
    int  is_table;           /* 1 = object */
    int  is_array;
    int  is_num;
    int  is_str;
    int  is_bool;
    double num;
    char str[256];
    struct jv* key;          /* object key (string jv) */
    struct jv* val;          /* object value */
    struct jv* next;         /* sibling */
    char* raw;              /* arrays keep raw items? no: array => children via next-of-first */
    int  depth_guard;
} jv;

typedef struct jp { const char* p; const char* end; int err; } jp;

static jv* jvalue(jp* s, int depth);

static void jskip(jp* s) {
    while (s->p < s->end && (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r')) s->p++;
}

static jv* jvalue(jp* s, int depth) {
    if (depth > 8) { s->err = 1; return 0; }
    jskip(s);
    if (s->p >= s->end) { s->err = 1; return 0; }
    char c = *s->p;
    if (c == '{' || c == '[') {
        jv* o = (jv*)calloc(1, sizeof(jv));
        s->p++;
        o->is_table = (c == '{');
        o->is_array = (c == '[');
        jskip(s);
        if (s->p < s->end && *s->p == '}' && o->is_table) { s->p++; return o; }
        if (s->p < s->end && *s->p == ']' && o->is_array) { s->p++; return o; }
        jv* first = 0, *cur = 0;
        for (;;) {
            if (o->is_table) {
                /* key */
                jskip(s);
                if (s->p < s->end && *s->p == '"') {
                    s->p++;
                    char keybuf[256];
                    int k = 0;
                    while (s->p < s->end && *s->p != '"' && k < 255) {
                        if (*s->p == '\\' && s->p + 1 < s->end) s->p++;
                        keybuf[k++] = *s->p++;
                    }
                    keybuf[k] = 0;
                    if (s->p < s->end && *s->p == '"') s->p++; else { s->err = 1; }
                    jv* kj = (jv*)calloc(1, sizeof(jv));
                    kj->is_str = 1;
                    snprintf(kj->str, sizeof kj->str, "%s", keybuf);
                    jskip(s);
                    if (s->p < s->end && *s->p == ':') s->p++;
                    jv* v = jvalue(s, depth + 1);
                    if (!v) break;
                    kj->val = v;
                    kj->next = first;
                    first = kj;
                } else { s->err = 1; break; }
            } else {
                jv* v = jvalue(s, depth + 1);
                if (!v) break;
                v->next = first;
                first = v;
            }
            jskip(s);
            if (s->p < s->end && *s->p == ',') { s->p++; continue; }
            if (s->p < s->end && (*s->p == '}' || *s->p == ']')) { s->p++; break; }
            s->err = 1;
            break;
        }
        if (o->is_table) {
            /* flatten object entries onto `o` via key/val/next chain */
            jv* e = first;
            o->key = 0;
            o->val = 0;
            o->next = 0;
            o->raw = (char*)first; /* keep the entry chain reachable */
            (void)e;
        } else {
            o->raw = (char*)first;
        }
        return o;
    }
    if (c == '"') {
        jv* o = (jv*)calloc(1, sizeof(jv));
        s->p++;
        int k = 0;
        while (s->p < s->end && *s->p != '"' && k < 255) {
            if (*s->p == '\\' && s->p + 1 < s->end) {
                s->p++;
                switch (*s->p) {
                case 'n': o->str[k++] = '\n'; break;
                case 't': o->str[k++] = '\t'; break;
                case 'r': o->str[k++] = '\r'; break;
                case '"': o->str[k++] = '"'; break;
                case '\\': o->str[k++] = '\\'; break;
                case 'u': { /* \uXXXX: emit '?' (manifests don't need unicode keys) */
                    if (s->p + 4 < s->end) s->p += 4;
                    o->str[k++] = '?';
                    break;
                }
                default: o->str[k++] = *s->p;
                }
            } else o->str[k++] = *s->p;
            s->p++;
        }
        o->str[k] = 0;
        if (s->p < s->end && *s->p == '"') s->p++; else s->err = 1;
        o->is_str = 1;
        return o;
    }
    if (c == 't' || c == 'f') {
        jv* o = (jv*)calloc(1, sizeof(jv));
        if (strncmp(s->p, "true", 4) == 0) { s->p += 4; o->is_bool = 1; o->num = 1; }
        else if (strncmp(s->p, "false", 5) == 0) { s->p += 5; o->is_bool = 1; o->num = 0; }
        else { s->err = 1; free(o); return 0; }
        return o;
    }
    if (c == 'n') {
        jv* o = (jv*)calloc(1, sizeof(jv));
        if ((s->end - s->p < 4) || strncmp(s->p, "null", 4) != 0) { s->err = 1; free(o); return 0; }
        s->p += 4;
        return o; /* null: all flags 0 */
    }
    char* endd;
    double d = strtod(s->p, &endd);
    if (endd == s->p) { s->err = 1; return 0; }
    s->p = endd;
    jv* o = (jv*)calloc(1, sizeof(jv));
    o->is_num = 1;
    o->num = d;
    return o;
}

static void jfree(jv* v) {
    if (!v) return;
    if (v->raw) {
        jv* e = (jv*)v->raw;
        while (e) {
            jv* nx = e->next;
            if (e->key) jfree(e->key);
            if (e->val) jfree(e->val);
            free(e);
            e = nx;
        }
    }
    free(v);
}

static jv* j_get(jv* obj, const char* key) {
    if (!obj || !obj->raw) return 0;
    jv* e = (jv*)obj->raw;
    while (e) {
        if (e->key && e->key->is_str && strcmp(e->key->str, key) == 0) return e->val;
        e = e->next;
    }
    return 0;
}

/* ---------- manifest parse (lua or json) ---------- */

typedef struct {
    char name[64]; char version[32]; char lang[8]; char entry[256];
    char deps[8][96]; int ndeps; int order; char perms[8][32]; int nperms;
} mf_fields;

/* parse one manifest file (manifest.lua or manifest.json) into mf; 0 ok */
static int parse_manifest(const char* manpath, mf_fields* mf) {
    if (strstr(manpath, "manifest.lua")) {
        /* scratch base-only Lua 5.4 state; the file must RETURN a table.
         * Comfort libs only (no os/io/package/debug/coroutine). */
        lua_State* L = luaL_newstate();
        if (!L) { sl_log("manifest: %s scratch state oom", manpath); return -1; }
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
        int ok = 0;
        if (luaL_loadfile(L, manpath) == 0 && lua_pcall(L, 0, 1, 0) == 0 && lua_istable(L, -1)) {
            lua_getfield(L, -1, "name");     if (lua_isstring(L, -1)) snprintf(mf->name, 64, "%s", lua_tostring(L, -1)); lua_pop(L, 1);
            lua_getfield(L, -1, "version");  if (lua_isstring(L, -1)) snprintf(mf->version, 32, "%s", lua_tostring(L, -1)); lua_pop(L, 1);
            lua_getfield(L, -1, "language"); if (lua_isstring(L, -1)) snprintf(mf->lang, 8, "%s", lua_tostring(L, -1)); lua_pop(L, 1);
            lua_getfield(L, -1, "entry");    if (lua_isstring(L, -1)) snprintf(mf->entry, 256, "%s", lua_tostring(L, -1)); lua_pop(L, 1);
            lua_getfield(L, -1, "load_order"); if (lua_isnumber(L, -1)) mf->order = (int)lua_tointeger(L, -1); lua_pop(L, 1);
            lua_getfield(L, -1, "deps");
            if (lua_istable(L, -1)) {
                for (int i2 = 1; mf->ndeps < 8; i2++) {
                    lua_rawgeti(L, -1, i2);
                    if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
                    if (lua_isstring(L, -1)) snprintf(mf->deps[mf->ndeps++], 96, "%s", lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1); /* deps table or nil */
            lua_getfield(L, -1, "permissions");
            if (lua_istable(L, -1)) {
                for (int i2 = 1; mf->nperms < 8; i2++) {
                    lua_rawgeti(L, -1, i2);
                    if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
                    if (lua_isstring(L, -1)) snprintf(mf->perms[mf->nperms++], 32, "%s", lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
            ok = mf->name[0] != 0;
        } else {
            sl_log("manifest: %s unreadable/not-a-table: %s", manpath, lua_tostring(L, -1));
            lua_pop(L, 1);
        }
        lua_close(L);
        return ok ? 0 : -1;
    }
    /* manifest.json */
    FILE* f = fopen(manpath, "rb");
    if (!f) { sl_log("manifest: %s open failed", manpath); return -1; }
    char buf[8192];
    size_t bl = fread(buf, 1, sizeof buf - 1, f);
    buf[bl] = 0;
    fclose(f);
    jp s = { buf, buf + bl, 0 };
    jv* root = jvalue(&s, 0);
    int ok = 0;
    if (root && s.err == 0) {
        jv* v;
        if ((v = j_get(root, "name")))     snprintf(mf->name, 64, "%s", v->str);
        if ((v = j_get(root, "version")))  snprintf(mf->version, 32, "%s", v->str);
        if ((v = j_get(root, "language"))) snprintf(mf->lang, 8, "%s", v->str);
        if ((v = j_get(root, "entry")))    snprintf(mf->entry, 256, "%s", v->str);
        if ((v = j_get(root, "load_order")) && v->is_num) mf->order = (int)v->num;
        if ((v = j_get(root, "deps")) && v->is_array && v->raw) {
            jv* e = (jv*)v->raw;
            while (e && mf->ndeps < 8) {
                if (e->is_str) snprintf(mf->deps[mf->ndeps++], 96, "%s", e->str);
                e = e->next;
            }
        }
        if ((v = j_get(root, "permissions")) && v->is_array && v->raw) {
            jv* e = (jv*)v->raw;
            while (e && mf->nperms < 8) {
                if (e->is_str) snprintf(mf->perms[mf->nperms++], 32, "%s", e->str);
                e = e->next;
            }
        }
        ok = mf->name[0] != 0;
    }
    jfree(root);
    if (!ok) sl_log("manifest: %s bad JSON or missing name", manpath);
    return ok ? 0 : -1;
}

int sl_manifest_scan(const char* files_dir, sl_mod_t** mods_out, int* n_out) {
    /* 1) every manifest in the 4 layer roots -> one mod each */
    char roots[4][512];
    snprintf(roots[0], 512, "%s/stlua", files_dir);
    snprintf(roots[1], 512, "%s/metalua", files_dir);
    snprintf(roots[2], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/stlua");
    snprintf(roots[3], 512, "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/metalua");

    sl_mod_t* mods = 0;
    int n = 0, cap = 0;

    for (int r = 0; r < 4; r++) {
        sl_ds_entry_t* es = 0;
        int ne = 0;
        sl_dir_scan(roots[r], "manifest", &es, &ne); /* manifest.lua + manifest.json */
        for (int i = 0; i < ne; i++) {
            char manpath[560];
            snprintf(manpath, sizeof manpath, "%s", es[i].abspath);
            mf_fields mf;
            memset(&mf, 0, sizeof mf);
            mf.order = 1000;
            if (parse_manifest(manpath, &mf) != 0) { free(es); continue; } /* demote: files become standalone */
            if (n >= cap) {
                cap = cap ? cap * 2 : 8;
                sl_mod_t* p = (sl_mod_t*)realloc(mods, (size_t)cap * sizeof(sl_mod_t));
                if (!p) { sl_log("manifest: oom"); free(es); break; }
                mods = p;
            }
            memset(&mods[n], 0, sizeof mods[n]);
            snprintf(mods[n].name, 64, "%s", mf.name);
            snprintf(mods[n].version, 32, "%s", mf.version);
            snprintf(mods[n].language, 8, "%s", mf.lang);
            snprintf(mods[n].entry, 256, "%s", mf.entry);
            mods[n].n_deps = mf.ndeps;
            for (int d = 0; d < mf.ndeps; d++) snprintf(mods[n].deps[d], 96, "%s", mf.deps[d]);
            mods[n].load_order = mf.order;
            mods[n].n_permissions = mf.nperms;
            for (int p2 = 0; p2 < mf.nperms; p2++) snprintf(mods[n].permissions[p2], 32, "%s", mf.perms[p2]);
            char* rd = (char*)malloc(strlen(manpath) + 2);
            if (rd) {
                snprintf(rd, strlen(manpath) + 2, "%s", manpath);
                char* sl = strrchr(rd, '/');
                if (sl) *sl = 0; else snprintf(rd, 2, ".");
                snprintf(mods[n].root_dir, 512, "%s", rd);
                free(rd);
            }
            for (int p2 = 0; p2 < mf.nperms; p2++)
                sl_log("manifest: %s declares permission '%s' (recorded, NOT enforced)", mods[n].name, mods[n].permissions[p2]);
            n++;
        }
        free(es);
    }

    /* 2) standalone files (no manifest dir): each .lua/.so outside a
     *    manifest root is its own mod */
    for (int r = 0; r < 4; r++) {
        sl_ds_entry_t* es = 0;
        int ne = 0;
        sl_dir_scan(roots[r], ".lua", &es, &ne);
        for (int i = 0; i < ne; i++) {
            int under = 0;
            for (int m = 0; m < n; m++)
                if (mods[m].root_dir[0] &&
                    strncmp(es[i].abspath, mods[m].root_dir, strlen(mods[m].root_dir)) == 0) { under = 1; break; }
            if (under) continue;
            if (n >= cap) {
                cap = cap ? cap * 2 : 8;
                sl_mod_t* p = (sl_mod_t*)realloc(mods, (size_t)cap * sizeof(sl_mod_t));
                if (!p) { sl_log("manifest: oom"); free(es); break; }
                mods = p;
            }
            memset(&mods[n], 0, sizeof mods[n]);
            {
                char dircopy[560];
                snprintf(dircopy, sizeof dircopy, "%s", es[i].abspath);
                char* s2 = strrchr(dircopy, '/');
                if (s2) s2[1] = 0; else dircopy[0] = 0;
                snprintf(mods[n].root_dir, 512, "%s", dircopy);
            }
            snprintf(mods[n].name, 64, "%s", es[i].key);
            mods[n].load_order = 1000;
            n++;
        }
        free(es);
    }

    if (mods_out) *mods_out = mods;
    if (n_out) *n_out = n;
    return n;
}

/* ---------- topological sort (Kahn) with cycle-skip ---------- */

/* strip ">=x" / "==" suffix from a dep reference; writes depname */
static void dep_name_of(const char* s, char* depname, size_t cap) {
    const char* sp = strchr(s, '>');
    if (sp) { size_t len = (size_t)(sp - s); if (len >= cap) len = cap - 1; memcpy(depname, s, len); depname[len] = 0; return; }
    sp = strchr(s, '=');
    if (sp && sp[1] == '=') { size_t len = (size_t)(sp - s); if (len >= cap) len = cap - 1; memcpy(depname, s, len); depname[len] = 0; return; }
    snprintf(depname, cap, "%s", s);
}

int sl_manifest_plan(const sl_mod_t* mods, int n, char*** files_out, int* n_files_out) {
    *files_out = 0;
    *n_files_out = 0;
    if (n == 0) return 0;

    /* Kahn topological sort on deps; nodes left when the queue empties are
     * cycle members => skipped (logged), not deadlocked. */
    int* indeg = (int*)calloc((size_t)n, sizeof(int));
    int* used = (int*)calloc((size_t)n, sizeof(int));
    int* order = (int*)malloc((size_t)n * sizeof(int));
    if (!indeg || !used || !order) { free(indeg); free(used); free(order); return -1; }

    for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n_deps; d++) {
            char depname[96];
            dep_name_of(mods[i].deps[d], depname, sizeof depname);
            int found = -1;
            for (int j = 0; j < n; j++)
                if (strcmp(mods[j].name, depname) == 0) { found = j; break; }
            if (found < 0) { sl_log("manifest: dep '%s' (of %s) not found, ignored", depname, mods[i].name); continue; }
            indeg[i]++;
        }

    int placed = 0;
    for (;;) {
        /* pick an unused node with indeg 0; prefer smaller load_order, tie: name */
        int best = -1;
        for (int i = 0; i < n; i++) {
            if (used[i] || indeg[i] != 0) continue;
            if (best < 0 ||
                mods[i].load_order < mods[best].load_order ||
                (mods[i].load_order == mods[best].load_order &&
                 strcmp(mods[i].name, mods[best].name) < 0))
                best = i;
        }
        if (best < 0) break;
        used[best] = 1;
        order[placed++] = best;
        for (int i = 0; i < n; i++) {
            if (used[i]) continue;
            for (int d = 0; d < mods[i].n_deps; d++) {
                char depname[96];
                dep_name_of(mods[i].deps[d], depname, sizeof depname);
                if (strcmp(depname, mods[best].name) == 0) { indeg[i]--; break; }
            }
        }
    }
    int remaining = 0;
    for (int i = 0; i < n; i++)
        if (!used[i]) { remaining++; sl_log("manifest: cycle/skip: %s (not loaded)", mods[i].name); }
    if (remaining) sl_log("manifest: %d mod(s) skipped (dependency cycle)", remaining);
    free(indeg);

    /* build the file plan: placed mods in topological + load_order sequence.
     * Within a mod: entry first, then .lua by path order, then .so. */
    char** files = 0;
    int nf = 0, cf = 0;
    for (int p = 0; p < placed; p++) {
        const sl_mod_t* m = &mods[order[p]];
        sl_log("manifest: load [%d] %s v%s order=%d lang=%s deps=%d",
               p, m->name, m->version, m->load_order, m->language[0] ? m->language : "any", m->n_deps);
        sl_ds_entry_t* es = 0;
        int ne = 0;
        sl_dir_scan(m->root_dir, ".lua", &es, &ne);
        sl_ds_entry_t* esso = 0;
        int neso = 0;
        sl_dir_scan(m->root_dir, ".so", &esso, &neso);
        /* entry first */
        if (m->entry[0]) {
            char epath[560];
            snprintf(epath, sizeof epath, "%s/%s", m->root_dir, m->entry);
            if (nf >= cf) { cf = cf ? cf * 2 : 16; char** pf = (char**)realloc(files, (size_t)cf * sizeof(char*)); if (!pf) break; files = pf; }
            files[nf++] = strdup(epath);
            for (int i = 0; i < ne; i++)
                if (strcmp(es[i].key, m->entry) == 0) es[i].depth = 255; /* mark: skip in the loop below */
        }
        for (int i = 0; i < ne; i++) {
            if (es[i].depth == 255) continue;
            char fpath[560];
            snprintf(fpath, sizeof fpath, "%s/%s", m->root_dir, es[i].key);
            if (nf >= cf) { cf = cf ? cf * 2 : 16; char** pf = (char**)realloc(files, (size_t)cf * sizeof(char*)); if (!pf) break; files = pf; }
            files[nf++] = strdup(fpath);
        }
        for (int i = 0; i < neso; i++) {
            char fpath[560];
            snprintf(fpath, sizeof fpath, "%s/%s", m->root_dir, esso[i].key);
            if (nf >= cf) { cf = cf ? cf * 2 : 16; char** pf = (char**)realloc(files, (size_t)cf * sizeof(char*)); if (!pf) break; files = pf; }
            files[nf++] = strdup(fpath);
        }
        free(es);
        free(esso);
    }
    free(order);
    free(used);
    *files_out = files;
    *n_files_out = nf;
    return nf;
}
