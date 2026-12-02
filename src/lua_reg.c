/* lua_reg.c — Lua 5.4 binding layer: global `il` + `stlua` tables.
 *
 * il.fast(obj|nil, "Class$$Method", [nargs], args...)  — register-direct fast path
 * il.call(obj|nil, "Class$$Method", [nargs], args...)  — safe il2cpp C-API path
 *
 * arg conventions (v1):
 *   - obj: integer or lightuserdata = object pointer; nil = static call.
 *   - string values in int/ptr slots are auto-converted via il2cpp_string_new.
 *   - numbers: integer values → i32/i64 slots; per the method's declared kinds
 *     (from stlua.dat) fractional → float/double slots.
 *   - fast returns the managed value when the variant supports readback
 *     (i32/i64/f32/f64/ptr); safe path returns only success (v1).
 */
#include "stlua.h"
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <sys/mman.h>

#define MAXA 8

/* kind codes (must match generator) */
#define K_VOID 0
#define K_I32 1
#define K_I64 2
#define K_F32 3
#define K_F64 4
#define K_PTR 5

static void ret_to_lua(lua_State* L, int ret_kind, int32_t r32, int64_t r64, float rf, double rd, void* rp) {
    switch (ret_kind) {
    case K_I32: lua_pushinteger(L, r32); break;
    case K_I64: lua_pushinteger(L, r64); break;
    case K_F32: lua_pushnumber(L, rf); break;
    case K_F64: lua_pushnumber(L, rd); break;
    case K_PTR:
        if (rp) lua_pushlightuserdata(L, rp); else lua_pushnil(L);
        break;
    default: lua_pushnil(L); break;
    }
}

/* pack_args returns 0 ok, -1 if a user arg maps to a float/double register
 * (fast variants are int/ptr-only; the caller must fail the call loudly). */
static int pack_args(lua_State* L, const sl_method_t* m, int base, uint64_t* iargs, char* why, int whycap) {
    uint32_t kinds = m->kinds;
    for (int i = 0; i < m->nargs; i++) {
        int k = (kinds >> (i * 3)) & 7;
        int idx = base + i;
        if (k >= 3) {
            snprintf(why, whycap, "arg %d is float/double (kind %d): fast path is int/ptr only; use il.call", i + 1, k);
            return -1;
        }
        if (lua_isnil(L, idx)) { iargs[i] = 0; continue; }
        if (lua_isstring(L, idx))
            iargs[i] = (uint64_t)(uintptr_t)sl_string_new((const char*)lua_tostring(L, idx));
        else if (lua_islightuserdata(L, idx))
            iargs[i] = (uint64_t)(uintptr_t)lua_touserdata(L, idx);
        else
            iargs[i] = (uint64_t)(int64_t)lua_tointegerx(L, idx, 0);
    }
    return 0;
}

static int l_fast(lua_State* L) {
    void* obj = 0;
    if (lua_islightuserdata(L, 1)) obj = lua_touserdata(L, 1);
    else if (lua_isinteger(L, 1))  obj = (void*)(uintptr_t)lua_tointegerx(L, 1, 0);
    else if (!lua_isnil(L, 1)) { lua_pushstring(L, "arg1 must be obj ptr/integer or nil"); return 1; }

    const char* key = lua_tostring(L, 2);
    if (!key) { lua_pushstring(L, "usage: il.fast(obj|nil, \"Class$$Method\", [nargs], args...)"); return 1; }
    int32_t nargs = -1;
    int base = 3;
    if (lua_isinteger(L, 3)) { nargs = (int32_t)lua_tointegerx(L, 3, 0); base = 4; }

    const sl_method_t* m = sl_meth_find(key, nargs);
    if (!m) { sl_log("il.fast miss: %s", key); lua_pushfstring(L, "method not in dat: %s", key); return 1; }

    int ret_kind = m->ret_kind;
    int u = sl_pick_variant(m, ret_kind);
    if (u < 0 || !m->minfo_rva) { lua_pushstring(L, "safe-only: use il.call"); return 1; }
    uint8_t instance = (m->flags >> 1) & 1;

    int n = (int)(lua_gettop(L) - base + 1);
    if ((int)m->nargs != n) {
        sl_log("il.fast %s: got %d args want %d", key, n, m->nargs);
        lua_pushfstring(L, "argc: got %d want %d", n, m->nargs);
        return 1;
    }

    uint64_t iargs[MAXA] = {0};
    char why[128] = "";
    if (pack_args(L, m, base, iargs, why, (int)sizeof why) != 0) {
        sl_log("il.fast %s: %s", key, why);
        lua_pushstring(L, why);
        return 1;
    }

    uintptr_t minfo = sl_base.base + m->minfo_rva;
    uintptr_t fn = sl_base.base + m->code_rva;
    int32_t r32 = 0; int64_t r64 = 0; float rf = 0; double rd = 0; void* rp = 0;
    sl_fast_call(fn, obj, instance, minfo, ret_kind, (uint32_t)u, iargs,
                 &r32, &r64, &rf, &rd, &rp);
    ret_to_lua(L, ret_kind, r32, r64, rf, rd, rp);
    return 1;
}

/* il.fastx(obj|nil, "Class$$Method", userargs, args...)
 * Explicit-arg FAST path: caller states the REAL user-arg count (excluding
 * `this` and the trailing MethodInfo), bypassing the dat's inconsistent nargs
 * encoding (the "ABI quirk"). Method matched by key only. instance = (obj
 * != nil). No thread attach, no runtime class resolution. int/ptr args only. */
static int l_fastx(lua_State* L) {
    void* obj = 0;
    if (lua_islightuserdata(L, 1)) obj = lua_touserdata(L, 1);
    else if (lua_isinteger(L, 1))  obj = (void*)(uintptr_t)lua_tointegerx(L, 1, 0);
    else if (!lua_isnil(L, 1)) { lua_pushstring(L, "arg1 must be obj ptr/integer or nil"); return 1; }

    const char* key = lua_tostring(L, 2);
    if (!key) { lua_pushstring(L, "usage: il.fastx(obj|nil, \"Class$$Method\", userargs, args...)"); return 1; }

    uint32_t u = (uint32_t)lua_tointegerx(L, 3, 0);
    if (u > 6) { lua_pushstring(L, "too many user args (max 6)"); return 1; }

    const sl_method_t* m = sl_meth_find(key, -1); /* key-only; ignore dat nargs quirk */
    if (!m) { sl_log("il.fastx miss: %s", key); lua_pushfstring(L, "method not in dat: %s", key); return 1; }
    if (!m->minfo_rva) { sl_log("il.fastx no minfo: %s", key); lua_pushstring(L, "no minfo_rva in dat; use il.call"); return 1; }

    int ret_kind = m->ret_kind;
    uint8_t instance = obj ? 1 : 0;

    /* fastx variants are int/ptr only: reject when any user arg slot is float/double */
    uint32_t kinds = m->kinds;
    for (uint32_t i = 0; i < u; i++) {
        int k = (kinds >> (i * 3)) & 7;
        if (k >= 3) {
            char why[128];
            snprintf(why, sizeof why, "arg %u is float/double (kind %d): fastx is int/ptr only; use il.call", i + 1, k);
            sl_log("il.fastx %s: %s", key, why);
            lua_pushstring(L, why);
            return 1;
        }
    }

    uint64_t iargs[MAXA] = {0};
    for (uint32_t i = 0; i < u; i++) {
        int idx = (int)(4 + i);
        if (lua_isstring(L, idx))             iargs[i] = (uint64_t)(uintptr_t)sl_string_new((const char*)lua_tostring(L, idx));
        else if (lua_islightuserdata(L, idx)) iargs[i] = (uint64_t)(uintptr_t)lua_touserdata(L, idx);
        else                                   iargs[i] = (uint64_t)(int64_t)lua_tointegerx(L, idx, 0);
    }

    uintptr_t minfo = sl_base.base + m->minfo_rva;
    uintptr_t fn    = sl_base.base + m->code_rva;
    int32_t r32 = 0; int64_t r64 = 0; float rf = 0; double rd = 0; void* rp = 0;
    sl_log("il.fastx '%s' u=%u instance=%d fn=%#zx minfo=%#zx ret=%d",
           key, u, instance, (size_t)fn, (size_t)minfo, ret_kind);
    sl_fast_call(fn, obj, instance, minfo, ret_kind, u, iargs,
                 &r32, &r64, &rf, &rd, &rp);
    sl_log("il.fastx '%s' returned (ret_kind=%d)", key, ret_kind);
    ret_to_lua(L, ret_kind, r32, r64, rf, rd, rp);
    return 1;
}

static int l_call(lua_State* L) {
    void* obj = 0;
    if (lua_islightuserdata(L, 1)) obj = lua_touserdata(L, 1);
    else if (lua_isinteger(L, 1))  obj = (void*)(uintptr_t)lua_tointegerx(L, 1, 0);
    else if (!lua_isnil(L, 1)) { lua_pushstring(L, "arg1 must be obj ptr/integer or nil"); return 1; }

    const char* key = lua_tostring(L, 2);
    if (!key) { lua_pushstring(L, "usage: il.call(obj|nil, \"Class$$Method\", [nargs], args...)"); return 1; }

    /* want_params: explicit nargs (arg 3) if given, else the count of real
     * Lua args; 0 when no args are supplied (never -1: a no-arg call has
     * exactly 0 params, and -1 lets the resolver pick the wrong overload). */
    int32_t want_params;
    int base;
    if (lua_isinteger(L, 3)) {
        want_params = (int32_t)lua_tointegerx(L, 3, 0);
        base = 4;
    } else {
        int narg = (int)lua_gettop(L) - 2;            /* args after the key */
        want_params = (narg > 0) ? (int32_t)narg : 0;
        base = 3;
    }

    /* resolve the live MethodInfo* (independent of the dat); the C API needs it */
    sl_log("il.call: resolving '%s' (want_params=%d)...", key, want_params);
    Il2CppMethodInfo* mi = sl_methodinfo_find(key, want_params);
    if (!mi) { lua_pushfstring(L, "method not resolvable: %s", key); return 1; }
    sl_log("il.call: resolved minfo=%p", (void*)mi);

    uint32_t pc = sl_method_get_param_count(mi);
    sl_log("il.call: param_count=%u, staging...", pc ? pc : 0);
    void** params = 0;
    if (pc) {
        params = (void**)calloc(pc, sizeof(void*));
        if (!params) { lua_pushstring(L, "oom"); return 1; }
        void*   tmp_ptr[8];
        int64_t tmp_i64[8];
        for (uint32_t i = 0; i < pc && i < 8; i++) {
            int idx = base + (int)i;
            if (lua_isstring(L, idx)) {
                tmp_ptr[i] = sl_string_new((const char*)lua_tostring(L, idx));
                params[i] = &tmp_ptr[i];              /* raw value = managed ptr */
            } else if (lua_islightuserdata(L, idx)) {
                tmp_ptr[i] = lua_touserdata(L, idx);
                params[i] = &tmp_ptr[i];
            } else {
                tmp_i64[i] = (int64_t)lua_tointegerx(L, idx, 0);
                params[i] = &tmp_i64[i];              /* raw value = int/ptr by width */
            }
        }
    }

    sl_log("il.call: invoking runtime_invoke(minfo=%p)...", (void*)mi);
    Il2CppException* exc = 0;
    bool ok = sl_runtime_invoke_convert_args((Il2CppMethodPointer)mi, obj, params, &exc);
    sl_log("il.call: invoked ok=%d exc=%p", ok ? 1 : 0, (void*)exc);
    if (exc) {
        char* msg = sl_format_exception(exc);
        sl_log("il.call %s: managed exception: %s", key, msg ? msg : "(unknown)");
    }
    if (params) free(params);
    if (!ok && !exc) sl_log("il.call %s: invoke failed", key);
    lua_pushboolean(L, (ok && !exc) ? 1 : 0);
    return 1;
}

static int l_base(lua_State* L) { lua_pushinteger(L, (lua_Integer)sl_base.base); return 1; }

/* Render any Lua value to a string (strings as-is, numbers via %g, booleans,
 * nil) for use with a printf-style %s conversion. */
static const char* lua_val_tostring(lua_State* L, int idx, char* buf, int cap) {
    if (lua_isstring(L, idx)) return lua_tostring(L, idx);
    if (lua_isnumber(L, idx)) { snprintf(buf, cap, "%g", lua_tonumber(L, idx)); return buf; }
    if (lua_isboolean(L, idx)) return lua_toboolean(L, idx) ? "true" : "false";
    if (lua_isnil(L, idx)) return "nil";
    snprintf(buf, cap, "<%s>", luaL_typename(L, idx));
    return buf;
}

/* il.log(fmt, ...) — single arg is logged verbatim; multiple args apply
 * printf-style conversions, pulling each conversion's value from the
 * matching Lua argument. This is what mods use to build log lines. */
static int l_log(lua_State* L) {
    int n = lua_gettop(L);
    const char* fmt = lua_tostring(L, 1);
    if (!fmt) { sl_log("lua: (non-string arg)"); return 0; }
    if (n <= 1) { sl_log("lua: %s", fmt); return 0; }

    char out[2048];
    char num[64];
    int pos = 0, ai = 1;              /* ai = next Lua arg index to consume */
    const char* p = fmt;
    while (*p && pos < (int)sizeof out - 2) {
        if (*p != '%') { out[pos++] = *p++; continue; }
        p++;
        char c = *p;
        if (c == '%') { out[pos++] = '%'; p++; continue; }
        ai++;                        /* this conversion consumes one arg */
        if (ai > n) ai = n;           /* not enough args: stop consuming */
        switch (c) {
        case 's': {
            const char* v = lua_val_tostring(L, ai, num, sizeof num);
            int l = (int)strlen(v);
            if (pos + l + 1 < (int)sizeof out) { memcpy(out + pos, v, l); pos += l; }
            break;
        }
        case 'd': case 'i':
            pos += snprintf(out + pos, (size_t)((int)sizeof out - pos), "%d", (int)lua_tointeger(L, ai)); break;
        case 'u':
            pos += snprintf(out + pos, (size_t)((int)sizeof out - pos), "%u", (unsigned)lua_tointeger(L, ai)); break;
        case 'x': case 'X':
            pos += snprintf(out + pos, (size_t)((int)sizeof out - pos), c == 'x' ? "%x" : "%X", (unsigned)lua_tointeger(L, ai)); break;
        case 'f':
            pos += snprintf(out + pos, (size_t)((int)sizeof out - pos), "%g", lua_tonumber(L, ai)); break;
        case 'g': case 'e':
            pos += snprintf(out + pos, (size_t)((int)sizeof out - pos), "%g", lua_tonumber(L, ai)); break;
        case 'c':
            out[pos++] = (char)lua_tointeger(L, ai); break;
        default:
            out[pos++] = '%'; out[pos++] = c; break;
        }
        p++;
    }
    out[pos] = 0;
    sl_log("lua: %s", out);
    return 0;
}

static int l_cls(lua_State* L) {
    /* il.cls("Assembly-CSharp", "Ns.Name") */
    const char* img = lua_tostring(L, 1);
    const char* dot = lua_tostring(L, 2);
    if (!dot) { lua_pushstring(L, "usage: il.cls(image, \"Ns.Name\")"); return 1; }
    Il2CppClass* c = sl_cls_find(img ? img : "Assembly-CSharp", dot);
    if (!c) c = sl_cls_by_dot(dot);
    if (!c) { lua_pushstring(L, "class not found"); return 1; }
    lua_pushlightuserdata(L, c);
    return 1;
}

static int kind_from_str(const char* s) {
    if (!strcmp(s, "i32")) return 1;
    if (!strcmp(s, "i64")) return 2;
    if (!strcmp(s, "f32")) return 3;
    if (!strcmp(s, "f64")) return 4;
    if (!strcmp(s, "ptr")) return 5;
    return -1;
}

static int l_static_get(lua_State* L) {
    const char* cls = lua_tostring(L, 1);
    const char* fld = lua_tostring(L, 2);
    const char* kind = lua_tostring(L, 3);
    int k = kind ? kind_from_str(kind) : 1;
    if (k < 0) { lua_pushstring(L, "bad kind (i32|i64|f32|f64|ptr)"); return 1; }
    union { int32_t i32; int64_t i64; float f; double d; void* p; } u;
    int r = sl_static_get(cls, fld, k, &u);
    if (r) { lua_pushfstring(L, "err %d", r); return 1; }
    switch (k) {
    case 1: lua_pushinteger(L, u.i32); break;
    case 2: lua_pushinteger(L, u.i64); break;
    case 3: lua_pushnumber(L, u.f); break;
    case 4: lua_pushnumber(L, u.d); break;
    case 5: lua_pushlightuserdata(L, u.p); break;
    }
    return 1;
}

static int l_static_set(lua_State* L) {
    const char* cls = lua_tostring(L, 1);
    const char* fld = lua_tostring(L, 2);
    const char* kind = lua_tostring(L, 3);
    int k = kind ? kind_from_str(kind) : 1;
    if (k < 0) { lua_pushboolean(L, 0); return 1; }
    union { int32_t i32; int64_t i64; float f; double d; void* p; } u;
    switch (k) {
    case 1: u.i32 = (int32_t)lua_tointegerx(L, 4, 0); break;
    case 2: u.i64 = (int64_t)lua_tointegerx(L, 4, 0); break;
    case 3: u.f = (float)lua_tonumber(L, 4); break;
    case 4: u.d = lua_tonumber(L, 4); break;
    case 5:
        if (lua_islightuserdata(L, 4)) u.p = lua_touserdata(L, 4);
        else u.p = (void*)(uintptr_t)lua_tointegerx(L, 4, 0);
        break;
    }
    int r = sl_static_set(cls, fld, k, &u);
    lua_pushboolean(L, r == 0 ? 1 : 0);
    return 1;
}

/* __gc collector for the sl_instances handle block (frees the malloc'd
 * uint32_t* array; the stored handles are non-pinning, released by the GC). */
static int l_hnd_gc(lua_State* L) {
    uint32_t** up = (uint32_t**)lua_touserdata(L, 1);
    if (up && *up) { sl_instances_release(*up); *up = 0; }
    return 0;
}

static int l_find(lua_State* L) {
    /* il.find("Ns.Class", [limit]) -> {addr,...}, hnd
     * The handle is a GC-owned full userdata: freed via sl_instances_release
     * when the script drops its last reference (previously a raw lightuserdata
     * leaked the cap*4-byte array on every call). */
    const char* cls = lua_tostring(L, 1);
    uint32_t cap = (uint32_t)lua_tointegerx(L, 2, 0);
    if (!cap || cap > 512) cap = 32;
    uint64_t addrs[512];
    uint32_t* hnd = 0;
    int n = sl_instances(cls, addrs, cap, &hnd);
    if (n < 0) { lua_pushstring(L, "class not found"); return 1; }
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, (lua_Integer)addrs[i]);
        lua_seti(L, -2, i + 1);
    }
    if (hnd) {
        uint32_t** up = (uint32_t**)lua_newuserdata(L, sizeof(uint32_t*));
        *up = hnd;
        lua_newtable(L);
        lua_pushcfunction(L, l_hnd_gc);
        lua_setfield(L, -2, "__gc");
        lua_setmetatable(L, -2);
    } else {
        lua_pushlightuserdata(L, 0);
    }
    return 2;
}

static int l_heap(lua_State* L) {
    /* il.heap([cap]) -> visited; logs each visited object (obj, class ptr, dat name).
     * The gc walk here covers the static-variable region, surfuring live singletons. */
    uint32_t cap = (uint32_t)lua_tointegerx(L, 1, 0);
    int n = sl_heap_log(cap);
    lua_pushinteger(L, n);
    return 1;
}

static int l_scan(lua_State* L) {
    /* il.scan(value, [cap], [lo], [hi], [slot]) -> table of matching addresses.
     * cap default 512. lo/hi: optional range (0,0 = all). slot: 0/1/2 = none/A/B. */
    uint32_t value = (uint32_t)lua_tointeger(L, 1);
    uint32_t cap   = (uint32_t)lua_tointeger(L, 2);
    uint64_t lo    = (uint64_t)lua_tointeger(L, 3);
    uint64_t hi    = (uint64_t)lua_tointeger(L, 4);
    int slot       = (int)lua_tointeger(L, 5);
    if (cap == 0 || cap > 512) cap = 512;
    uint64_t buf[512];
    int n = sl_scan_u32(value, buf, cap, lo, hi, slot);
    if (n < 0) { lua_pushinteger(L, -1); return 1; }
    lua_newtable(L);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, (lua_Integer)buf[i]);
        lua_rawseti(L, -1, (lua_Integer)(i + 1));
    }
    return 1;
}

static int l_scan_intersect(lua_State* L) {
    /* il.scan_intersect() -> table of addresses in BOTH slot A and B (the cells
     * that changed from the first scan value to the second = the live target). */
    uint64_t buf[512];
    int n = sl_scan_intersect(buf, 512);
    lua_newtable(L);
    if (n > 0)
        for (int i = 0; i < n; i++) {
            lua_pushinteger(L, (lua_Integer)buf[i]);
            lua_rawseti(L, -1, (lua_Integer)(i + 1));
        }
    return 1;
}

static int l_scan_team(lua_State* L) {
    /* il.scan_team(value, [value_hi], [cap], [lo], [hi]) -> table of verified Team
     * gold cells. value_hi==0 (or omitted) = exact match; else match [value,value_hi].
     * Crash-safe: value match + Team mutual-layout verify in one C pass over the
     * >=8MB GC-heap regions, neighbour reads bounds-checked, time-capped + yielded. */
    uint32_t value    = (uint32_t)lua_tointeger(L, 1);
    uint32_t value_hi = (uint32_t)lua_tointeger(L, 2);
    uint32_t cap      = (uint32_t)lua_tointeger(L, 3);
    uint64_t lo       = (uint64_t)lua_tointeger(L, 4);
    uint64_t hi       = (uint64_t)lua_tointeger(L, 5);
    if (cap == 0 || cap > 64) cap = 16;
    uint64_t buf[64];
    int n = sl_scan_verify_team(value, value_hi, buf, cap, lo, hi);
    if (n < 0) { lua_pushinteger(L, -1); return 1; }
    lua_newtable(L);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, (lua_Integer)buf[i]);
        lua_rawseti(L, -1, (lua_Integer)(i + 1));
    }
    return 1;
}

static int l_scan_team_struct(lua_State* L) {
    /* il.scan_team_struct([cap], [min_region_mb]) -> table of Team gold cells
     * (B+0x58) found by the mutual enemyTeam link, value-independent.
     * Crash-safe + time-capped. Immune to gold accumulation during battle. */
    uint32_t cap   = (uint32_t)lua_tointeger(L, 1);
    uint32_t minmb = (uint32_t)lua_tointeger(L, 2);
    if (cap == 0 || cap > 64) cap = 8;
    if (minmb == 0) minmb = 8;
    uint64_t buf[64];
    int n = sl_scan_team_struct(buf, cap, minmb);
    if (n < 0) { lua_pushinteger(L, -1); return 1; }
    lua_newtable(L);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, (lua_Integer)buf[i]);
        lua_rawseti(L, -1, (lua_Integer)(i + 1));
    }
    return 1;
}

static int l_maps_anon(lua_State* L) {
    /* il.maps_anon([maxN]) -> log the largest private anon rw regions (GC heap). */
    uint32_t maxN = (uint32_t)lua_tointeger(L, 1);
    if (maxN == 0 || maxN > 64) maxN = 20;
    int n = sl_maps_anon_log(maxN);
    lua_pushinteger(L, n);
    return 1;
}

static int l_sleep(lua_State* L) {
    /* il.sleep(ms) -> block the worker thread; for time-narrowing value scans. */
    uint32_t ms = (uint32_t)lua_tointeger(L, 1);
    sl_sleep_ms(ms);
    lua_pushinteger(L, 1);
    return 1;
}

static int l_str(lua_State* L) {
    const char* s = lua_tostring(L, 1);
    if (!s) { lua_pushstring(L, "need string"); return 1; }
    lua_pushlightuserdata(L, sl_string_new(s));
    return 1;
}

static int l_ping(lua_State* L) { lua_pushinteger(L, 1); return 1; }

static int l_tail(lua_State* L) {
    int n = (int)lua_tointegerx(L, 1, 0);
    if (n <= 0 || n > 8) n = 8;
    char buf[2048];
    int p = sl_log_ring(buf, sizeof buf, n);
    buf[p] = 0;
    lua_pushstring(L, buf);
    return 1;
}

void sl_scriptfs_force_reload(void);

static int l_reload(lua_State* L) {
    sl_scriptfs_force_reload();
    return 0;
}

static int l_meth(lua_State* L) {
    /* il.meth("Class$$Method", [nargs]) -> table */
    const char* key = lua_tostring(L, 1);
    int32_t nargs = -1;
    if (!lua_isnil(L, 2)) nargs = (int32_t)lua_tointegerx(L, 2, 0);
    const sl_method_t* m = sl_meth_find(key, nargs);
    if (!m) { lua_pushstring(L, "not found"); return 1; }
    lua_createtable(L, 0, 6);
    lua_pushinteger(L, (lua_Integer)(sl_base.base + m->code_rva)); lua_setfield(L, -2, "code");
    lua_pushinteger(L, m->minfo_rva ? (lua_Integer)(sl_base.base + m->minfo_rva) : 0); lua_setfield(L, -2, "minfo");
    lua_pushinteger(L, m->nargs); lua_setfield(L, -2, "nargs");
    lua_pushinteger(L, m->kinds); lua_setfield(L, -2, "kinds");
    lua_pushinteger(L, m->ret_kind); lua_setfield(L, -2, "ret");
    const sl_dat_t* d = sl_dat();
    lua_pushlstring(L, (const char*)d->names + m->name_off, m->name_len); lua_setfield(L, -2, "name");
    return 1;
}

static int l_newarray(lua_State* L) {
    /* il.newarray("I4"|"I8"|"F32"|"F64"|"Object", n) -> lightuserdata */
    const char* etype = lua_tostring(L, 1);
    int32_t n = (int32_t)lua_tointegerx(L, 2, 0);
    if (!etype || n <= 0) { lua_pushstring(L, "usage: il.newarray(\"I4\", n)"); return 1; }
    const char* dot = "System.Object";
    if (!strcmp(etype, "I4")) dot = "System.Int32";
    else if (!strcmp(etype, "I8")) dot = "System.Int64";
    else if (!strcmp(etype, "F32")) dot = "System.Single";
    else if (!strcmp(etype, "F64")) dot = "System.Double";
    const sl_typeinfo_t* t = sl_type_find(dot);
    Il2CppClass* elem = (t && t->rva) ? (Il2CppClass*)(sl_base.base + t->rva) : 0;
    if (!elem) elem = sl_cls_find("mscorlib", dot);
    if (!elem) { lua_pushstring(L, "elem type not found"); return 1; }
    Il2CppArray* a = sl_array_new(elem, n);
    if (!a) { lua_pushstring(L, "alloc failed"); return 1; }
    lua_pushlightuserdata(L, a);
    return 1;
}

/* True if [a, a+len) lies in a private, writable mapping per /proc/self/maps.
 * Conservative: only "rw" or "rw-" perms and anonymous/file-backed PRIVATE regions
 * count. Used to precheck il.write before storing (crash avoidance). */
static int addr_writable(uintptr_t a, int len) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    int ok = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        unsigned long lo, hi;
        char perms[8];
        unsigned long off;
        int dev_major, dev_minor;
        unsigned long ino;
        if (sscanf(line, "%lx-%lx %7s %lx %*s:%*s %lu", &lo, &hi, perms, &off, &ino) < 5)
            continue;
        if ((unsigned long)a >= lo && (unsigned long)(a + len - 1) < hi) {
            if (perms[0] == 'w') ok = 1;
            break;
        }
    }
    fclose(f);
    return ok;
}

static int l_raw_read(lua_State* L) {
    /* il.read(addr, "i32"|"i64"|"f32"|"f64"|"ptr") */
    uintptr_t a = (uintptr_t)lua_tointegerx(L, 1, 0);
    const char* kind = lua_tostring(L, 2);
    int k = kind ? kind_from_str(kind) : 1;
    if (k < 0 || !a) { lua_pushstring(L, "bad read"); return 1; }
    union { int32_t i32; int64_t i64; float f; double d; void* p; } u;
    switch (k) {
    case 1: u.i32 = *(volatile int32_t*)a; break;
    case 2: u.i64 = *(volatile int64_t*)a; break;
    case 3: u.f = *(volatile float*)a; break;
    case 4: u.d = *(volatile double*)a; break;
    case 5: u.p = *(void**)a; break;
    }
    switch (k) {
    case 1: lua_pushinteger(L, u.i32); break;
    case 2: lua_pushinteger(L, u.i64); break;
    case 3: lua_pushnumber(L, u.f); break;
    case 4: lua_pushnumber(L, u.d); break;
    case 5: lua_pushlightuserdata(L, u.p); break;
    }
    return 1;
}

/* Fully-free write: instead of refusing a non-writable page, make it RWX and
 * write. A mod can therefore patch ANY mapped region (incl. game .text).
 * We mprotect the containing span and LEAVE it writable (no restore) so later
 * writes keep working. Returns 0 (nothing to do) or 1 (mprotected). */
static int ensure_writable(uintptr_t a, int len) {
    if (addr_writable(a, len)) return 0;
    uintptr_t lo = a & ~(uintptr_t)0xFFF;
    uintptr_t hi = (a + (len ? len : 1) + 0xFFF) & ~(uintptr_t)0xFFF;
    if (mprotect((void*)lo, hi - lo, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        sl_log("il.write mprotect RWX failed @%#zx", (size_t)a);
        return -1;
    }
    sl_log("il.write mprotected @%#zx (%u pages) -> RWX (fully-free)",
           (size_t)a, (unsigned)((hi - lo) >> 12));
    return 1;
}

static int l_mprotect(lua_State* L) {
    /* il.mprotect(addr, len, prot)  prot: 1=RW 2=RX 3=RWX 4=none */
    uintptr_t a = (uintptr_t)lua_tointegerx(L, 1, 0);
    uintptr_t len = (uintptr_t)lua_tointegerx(L, 2, 0);
    int prot = (int)lua_tointegerx(L, 3, 0);
    int r = sl_mprotect(a, len, prot);
    lua_pushboolean(L, r == 0);
    return 1;
}

static int l_raw_write(lua_State* L) {
    /* il.write(addr, value, "i32"|"i64"|"f32"|"f64"|"ptr") */
    uintptr_t a = (uintptr_t)lua_tointegerx(L, 1, 0);
    const char* kind = lua_tostring(L, 3);
    int k = kind ? kind_from_str(kind) : 1;
    if (k < 0 || !a) { lua_pushboolean(L, 0); return 1; }
    /* fully-free: make the page writable (mprotect RWX) if it isn't, then store. */
    int sz = (k == 2 || k == 4) ? 8 : 4;
    int mw = ensure_writable(a, sz);
    if (mw < 0) { lua_pushboolean(L, 0); return 1; }   /* mprotect itself failed */
    switch (k) {
    case 1: *(int32_t*)a = (int32_t)lua_tointegerx(L, 2, 0); break;
    case 2: *(int64_t*)a = (int64_t)lua_tointegerx(L, 2, 0); break;
    case 3: *(float*)a = (float)lua_tonumber(L, 2); break;
    case 4: *(double*)a = lua_tonumber(L, 2); break;
    case 5:
        *(void**)a = lua_islightuserdata(L, 2) ? lua_touserdata(L, 2) : (void*)(uintptr_t)lua_tointegerx(L, 2, 0);
        break;
    }
    lua_pushboolean(L, 1);
    return 1;
}

/* ================= dual-language platform wrappers (v33+) =================
 * These live under il.priv / il.su / il.open_as_root and the sub-tables
 * il.meta.* / il.self.* / il.bridge.* (attached to `il` in sl_register_lua). */

/* ---- privilege ---- */
static int l_priv(lua_State* L) {
    char desc[256] = "";
    sl_priv_describe(desc, sizeof desc);
    lua_newtable(L);
    lua_pushboolean(L, g_priv.root ? 1 : 0);      lua_setfield(L, -2, "root");
    lua_pushboolean(L, g_priv.shizuku ? 1 : 0);    lua_setfield(L, -2, "shizuku");
    lua_pushinteger(L, g_priv.uid);                lua_setfield(L, -2, "uid");
    lua_pushstring(L, g_priv.su_path);             lua_setfield(L, -2, "su_path");
    lua_pushstring(L, desc);                       lua_setfield(L, -2, "desc");
    return 1;
}

/* il.su(cmd) -> stdout string or error */
static int l_su(lua_State* L) {
    const char* cmd = lua_tostring(L, 1);
    char out[2048] = "";
    int n = sl_priv_su(cmd ? cmd : "id", out, sizeof out);
    if (n < 0) { lua_pushstring(L, "no root channel (su/shizuku unavailable)"); return 1; }
    lua_pushlstring(L, out, n > 0 ? (size_t)n : 0);
    return 1;
}

/* il.open_as_root(path) -> fd integer or error (SCM_RIGHTS root-fd channel) */
static int l_open_as_root(lua_State* L) {
    const char* path = lua_tostring(L, 1);
    int fd = -1;
    int r = sl_priv_open_as_root(path ? path : "", O_RDONLY, &fd);
    if (r != 0 || fd < 0) { lua_pushstring(L, "no root fd channel"); return 1; }
    lua_pushinteger(L, fd);
    return 1;
}

/* ---- meta.* (text-form exports; both languages can consume) ---- */
#define META_BUF 65536
static int l_meta_methods(lua_State* L) {
    const char* f = lua_tostring(L, 1);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_methods(f ? f : "", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_types(lua_State* L) {
    const char* f = lua_tostring(L, 1);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_types(f ? f : "", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_strings(lua_State* L) {
    const char* f = lua_tostring(L, 1);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_strings(f ? f : "", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_classes(lua_State* L) {
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_classes(b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_fields(lua_State* L) {
    const char* c = lua_tostring(L, 1);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_fields(c ? c : "", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_signature(lua_State* L) {
    const char* k = lua_tostring(L, 1);
    char* b = (char*)malloc(512);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_signature(k ? k : "", b, 512);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_maps(lua_State* L) {
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_maps(b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_symbols(lua_State* L) {
    const char* s = lua_tostring(L, 1);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_symbols(s ? s : "libstlua.so", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_exports(lua_State* L) {
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_exports(b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_doc(lua_State* L) {
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_doc(b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static int l_meta_skeleton(lua_State* L) {
    const char* c = lua_tostring(L, 1);
    const char* lg = lua_tostring(L, 2);
    char* b = (char*)malloc(META_BUF);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_meta_skeleton(c ? c : "", lg ? lg : "lua", b, META_BUF);
    lua_pushlstring(L, b, n > 0 ? (size_t)n : strlen(b));
    free(b);
    return 1;
}
static const luaL_Reg il_meta[] = {
    {"methods",    l_meta_methods},
    {"types",      l_meta_types},
    {"strings",    l_meta_strings},
    {"classes",    l_meta_classes},
    {"fields",     l_meta_fields},
    {"signature",  l_meta_signature},
    {"maps",       l_meta_maps},
    {"symbols",    l_meta_symbols},
    {"exports",    l_meta_exports},
    {"doc",        l_meta_doc},
    {"skeleton",   l_meta_skeleton},
    {NULL, NULL}
};

/* ---- self.* (loader self-modification + hooking) ---- */
static int l_self_eval(lua_State* L) {
    const char* lang = lua_tostring(L, 1);
    const char* code = lua_tostring(L, 2);
    char* b = (char*)malloc(8192);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    int n = sl_self_eval(lang ? lang : "", code ? code : "", b, 8192);
    if (n < 0) { lua_pushstring(L, "host unavailable or eval failed"); free(b); return 1; }
    lua_pushlstring(L, b, n > 0 ? (size_t)n : 0);
    free(b);
    return 1;
}
static int l_self_register_api(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    void* fn = lua_islightuserdata(L, 2) ? lua_touserdata(L, 2) : (void*)(uintptr_t)lua_tointegerx(L, 2, 0);
    void* ctx = lua_islightuserdata(L, 3) ? lua_touserdata(L, 3) : (void*)(uintptr_t)lua_tointegerx(L, 3, 0);
    int r = sl_self_register_api(name ? name : "", fn, ctx);
    lua_pushboolean(L, r == 0 ? 1 : 0);
    return 1;
}
static int l_self_api_get(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    void* fn = sl_self_api_get(name ? name : "");
    if (!fn) { lua_pushstring(L, "api not registered"); return 1; }
    lua_pushlightuserdata(L, fn);
    return 1;
}
static int l_self_reload(lua_State* L) {
    const char* lang = lua_tostring(L, 1);
    int r = sl_self_reload_host(lang ? lang : "");
    lua_pushboolean(L, r == 0 ? 1 : 0);
    return 1;
}
/* il.self.patch(addr, hexstr) -> bool ; hexstr = "4B 00 A1 53 ..." */
static int l_self_patch(lua_State* L) {
    uintptr_t a = (uintptr_t)lua_tointegerx(L, 1, 0);
    const char* hex = lua_tostring(L, 2);
    if (!a || !hex) { lua_pushstring(L, "usage: il.self.patch(addr, hexstr)"); return 1; }
    uint8_t bytes[4096];
    int n = 0;
    char tmp[8];
    const char* p = hex;
    while (*p && n < (int)sizeof bytes) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        int hi = (p[0] >= '0' && p[0] <= '9') ? p[0]-'0' : (p[0] >= 'a' ? p[0]-'a'+10 : (p[0] >= 'A' ? p[0]-'A'+10 : -1));
        int lo = (p[1] >= '0' && p[1] <= '9') ? p[1]-'0' : (p[1] >= 'a' ? p[1]-'a'+10 : (p[1] >= 'A' ? p[1]-'A'+10 : -1));
        if (hi < 0 || lo < 0) break;
        bytes[n++] = (uint8_t)((hi << 4) | lo);
        p += 2;
    }
    int r = sl_self_patch(a, bytes, n);
    lua_pushboolean(L, r == 0 ? 1 : 0);
    return 1;
}
static int l_self_hook(lua_State* L) {
    const char* sym = lua_tostring(L, 1);
    void* repl = lua_islightuserdata(L, 2) ? lua_touserdata(L, 2) : (void*)(uintptr_t)lua_tointegerx(L, 2, 0);
    void* orig = 0;
    int r = sl_self_hook(sym ? sym : "", repl, &orig);
    lua_pushboolean(L, r == 0 ? 1 : 0);
    if (orig) { lua_pushlightuserdata(L, orig); return 2; }
    return 1;
}
static const luaL_Reg il_self[] = {
    {"eval",          l_self_eval},
    {"register_api",  l_self_register_api},
    {"api_get",       l_self_api_get},
    {"reload",        l_self_reload},
    {"patch",         l_self_patch},
    {"hook",          l_self_hook},
    {NULL, NULL}
};

/* ---- bridge.* (cross-host shared C fn table) ---- */
static int l_bridge_list(lua_State* L) {
    char b[1024] = "";
    int n = sl_bridge_list(b, sizeof b);
    lua_pushlstring(L, b, n > 0 ? strlen(b) : 0);
    return 1;
}
/* build sl_bv_t from one Lua value */
static void lua_to_bv(lua_State* L, int idx, sl_bv_t* v) {
    memset(v, 0, sizeof *v);
    if (lua_isinteger(L, idx))            { v->type = 0; v->i = (uint64_t)(int64_t)lua_tointegerx(L, idx, 0); }
    else if (lua_isnumber(L, idx))       { v->type = 1; v->d = lua_tonumber(L, idx); }
    else if (lua_isstring(L, idx))       { v->type = 2; v->s = lua_tostring(L, idx); }
    else if (lua_islightuserdata(L, idx)){ v->type = 3; v->p = lua_touserdata(L, idx); }
    else                                  { v->type = 0; v->i = 0; }
}
/* push an sl_bv_t back to Lua */
static void bv_to_lua(lua_State* L, const sl_bv_t* v) {
    switch (v->type) {
    case 0: lua_pushinteger(L, (int64_t)v->i); break;
    case 1: lua_pushnumber(L, v->d); break;
    case 2: lua_pushstring(L, v->s ? v->s : ""); break;
    case 3: if (v->p) lua_pushlightuserdata(L, v->p); else lua_pushnil(L); break;
    default: lua_pushnil(L); break;
    }
}
/* il.bridge.invoke(name, args...) -> result value (nil if none/miss) */
static int l_bridge_invoke(lua_State* L) {
    const char* name = lua_tostring(L, 1);
    int nargs = (int)(lua_gettop(L) - 1);
    sl_bv_t args[16];
    for (int i = 0; i < nargs && i < 16; i++) lua_to_bv(L, i + 2, &args[i]);
    sl_br_cell* cell = sl_bridge_invoke(name ? name : "", nargs > 0 ? args : 0, nargs);
    if (!cell || !cell->has_result) { lua_pushnil(L); return 1; }
    bv_to_lua(L, &cell->result);
    return 1;
}
static const luaL_Reg il_bridge[] = {
    {"list",   l_bridge_list},
    {"invoke", l_bridge_invoke},
    {NULL, NULL}
};

/* register the sub-tables onto `il` after it is created */
static void attach_subtables(lua_State* L) {
    /* il.meta */
    luaL_newlib(L, il_meta);
    lua_setfield(L, -2, "meta");
    /* il.self */
    luaL_newlib(L, il_self);
    lua_setfield(L, -2, "self");
    /* il.bridge */
    luaL_newlib(L, il_bridge);
    lua_setfield(L, -2, "bridge");
}

static const luaL_Reg il_reg[] = {
    {"fast",       l_fast},
    {"fastx",      l_fastx},
    {"call",       l_call},
    {"base",       l_base},
    {"log",        l_log},
    {"cls",        l_cls},
    {"static_get", l_static_get},
    {"static_set", l_static_set},
    {"find",       l_find},
    {"heap",       l_heap},
    {"scan",       l_scan},
    {"scan_intersect", l_scan_intersect},
    {"scan_team",  l_scan_team},
    {"scan_team_struct", l_scan_team_struct},
    {"maps_anon",  l_maps_anon},
    {"sleep",      l_sleep},
    {"str",        l_str},
    {"ping",       l_ping},
    {"meth",       l_meth},
    {"newarray",   l_newarray},
    {"read",       l_raw_read},
    {"write",      l_raw_write},
    {"mprotect",   l_mprotect},
    {"priv",       l_priv},
    {"su",         l_su},
    {"open_as_root", l_open_as_root},
    {NULL, NULL}
};

static const luaL_Reg stlua_reg[] = {
    {"tail",   l_tail},
    {"reload", l_reload},
    {"ping",   l_ping},
    {NULL, NULL}
};

void sl_register_lua(lua_State* L) {
    luaL_newlib(L, il_reg);
    attach_subtables(L);          /* il.meta / il.self / il.bridge */
    lua_setglobal(L, "il");
    luaL_newlib(L, stlua_reg);
    lua_setglobal(L, "stlua");

    /* il.ping / stlua.ping are exposed as the NUMBER 1 (a host-alive marker),
     * not a function, so `tostring(il.ping)` reads "1". (v44: they were l_ping
     * C functions returning 1; templates called tostring(il.ping) and logged
     * "function: 0x..." instead of "1".) */
    lua_getglobal(L, "il");
    lua_pushinteger(L, 1);
    lua_setfield(L, -2, "ping");
    lua_pop(L, 1);
    lua_getglobal(L, "stlua");
    lua_pushinteger(L, 1);
    lua_setfield(L, -2, "ping");
    lua_pop(L, 1);
}
