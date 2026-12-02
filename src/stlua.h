/* stlua.h — shared core for libstlua.so (stickwarlegacy / com.tencent.tmgp.hy.hcrzzyc)
 * C99. arm64-linux-android. All il2cpp native facts go through the dlsym-bound C API.
 * stlua.dat v1 binary index layout is defined here and produced by tooling/gen_stlua_dat.py.
 */
#ifndef STLUA_H
#define STLUA_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <time.h>

#define SL_PKG_DEFAULT "com.tencent.tmgp.hy.hcrzzyc"

#define SL_DAT_MAGIC 0x31554C53u /* 'S','L','U','T' little-endian: 53 4C 55 31 */
#define SL_DAT_VERSION 1u

/* ---- dat sections (all u32, little-endian) ---- */
typedef struct {
    uint32_t code_rva;  /* ScriptMethod.Address (== VA offset in il2cpp image) */
    uint32_t minfo_rva; /* ScriptMetadataMethod.Address of this method, 0 = unknown */
    uint32_t name_off;  /* full name offset in name pool */
    uint16_t name_len;
    uint8_t  nargs;     /* user args (excluding this & trailing MethodInfo), <=8 */
    uint8_t  pad0;
    uint32_t kinds;     /* 3 bits/arg up to 8 args: 0=void 1=i32 2=i64 3=float 4=double 5=ptr */
    uint8_t  ret_kind;  /* same encoding */
    uint8_t  flags;    /* bit0 FAST_OK(minfo present), bit1 INSTANCE */
    uint32_t short_off; /* short "Class$$Method" name in pool (0xFFFFFFFF = absent) */
    uint16_t short_len;
    uint16_t pad1;
} sl_method_t; /* sizeof == 32 (verified below) */
typedef char sl_method_sz_ok[(sizeof(sl_method_t) == 32) ? 1 : -1];

typedef struct {
    uint32_t rva;       /* TypeInfo address (bss), 0 = unknown */
    uint32_t name_off;
    uint16_t name_len;
    uint16_t flags;    /* bit0 static? (unused v1) */
} sl_typeinfo_t;

typedef struct {
    uint32_t rva;       /* string address (bss) */
    uint32_t name_off;
    uint16_t name_len;
    uint16_t reserved;
} sl_string_t;

typedef struct {
    uint8_t  magic[4];         /* 'S','L','U','1' */
    uint32_t version;
    uint32_t n_methods;
    uint32_t n_typeinfo;
    uint32_t n_strings;
    uint32_t name_pool_len;    /* bytes */
    uint32_t methods_off;      /* relative to dat base */
    uint32_t typeinfo_off;
    uint32_t strings_off;
    uint32_t namepool_off;
    uint32_t idxA_off;        /* n u64: (fnv(full_name)<<32)|method_idx, sorted */
    uint32_t idxB_off;        /* n u64: (fnv(short_name)<<32)|method_idx, sorted */
    uint32_t idxT_off;        /* n_typeinfo u64: (fnv(dotted)<<32)|typeinfo_idx, sorted */
    uint32_t tail_off;
    uint64_t il2cpp_sha256[8];/* of libil2cpp.so (informational; zero ok) */
    uint32_t probe_rva;       /* TypeInfo bss rva used as init probe */
    uint32_t probe_owner_len;
    uint32_t probe_owner_off; /* name pool offset */
} sl_dat_hdr_t;

typedef struct {
    const uint8_t *base;
    sl_dat_hdr_t hdr;
    const sl_method_t *methods;
    const sl_typeinfo_t *typeinfo;
    const sl_string_t *strings;
    const uint8_t *names;
} sl_dat_t;

/* ---- il2cpp C API (era-conservative set, all present in the 229-export table) ---- */
typedef struct _Il2CppDomain      *Il2CppDomain;
typedef struct _Il2CppAssembly    *Il2CppAssembly;
typedef struct _Il2CppImage       *Il2CppImage;
typedef struct _Il2CppClass        *Il2CppClass;
typedef struct _Il2CppObject      *Il2CppObject;
typedef struct _Il2CppMethodInfo    *Il2CppMethodInfo;
typedef struct _Il2CppFieldInfo   *Il2CppFieldInfo;
typedef struct _Il2CppException   *Il2CppException;
typedef struct _Il2CppArray       *Il2CppArray;
typedef struct _Il2CppString      *Il2CppString;
typedef void*  Il2CppMethodPointer;
typedef uint32_t il2cpp_size_t;

extern Il2CppDomain* sl_domain_get(void);
extern Il2CppAssembly** sl_domain_get_assemblies(uint32_t* n);
extern Il2CppAssembly*  sl_get_corlib(void);
extern Il2CppImage*    sl_assembly_get_image(Il2CppAssembly* a);
extern const char*      sl_image_get_name(Il2CppImage* i);
extern uint32_t         sl_image_get_class_count(Il2CppImage* i);
extern Il2CppClass*     sl_image_get_class(Il2CppImage* i, uint32_t idx);
extern Il2CppClass*     sl_class_from_name(Il2CppImage* i, const char* ns, const char* name);
extern const char*      sl_class_get_name(Il2CppClass* c);
extern const char*      sl_class_get_namespace(Il2CppClass* c);
extern uint32_t         sl_class_get_flags(Il2CppClass* c);
extern Il2CppMethodInfo** sl_class_get_methods(Il2CppClass* c, uint32_t* n);
extern const char*       sl_method_get_name(Il2CppMethodInfo* m);
extern uint32_t          sl_method_get_param_count(Il2CppMethodInfo* m);
extern int               sl_method_is_instance(Il2CppMethodInfo* m);
extern Il2CppClass*      sl_method_get_class(Il2CppMethodInfo* m);
extern Il2CppFieldInfo*  sl_class_get_field_from_name(Il2CppClass* c, const char* name);
extern Il2CppFieldInfo** sl_class_get_fields(Il2CppClass* c, uint32_t* n);
extern const char*       sl_field_get_name(Il2CppFieldInfo* f);
extern uint32_t          sl_field_get_flags(Il2CppFieldInfo* f);
extern void*             sl_class_get_static_field_data(Il2CppClass* c, Il2CppFieldInfo* f);
extern Il2CppClass*      sl_object_get_class(Il2CppObject* o);
extern bool               sl_runtime_invoke(Il2CppMethodPointer m, void* obj, void** params, Il2CppException** exc);
extern bool               sl_runtime_invoke_convert_args(Il2CppMethodPointer m, void* obj, void** params, Il2CppException** exc);
extern char*              sl_format_exception(Il2CppException* e);
extern Il2CppArray*       sl_array_new(Il2CppClass* element, int32_t length);
extern uint32_t           sl_array_length(Il2CppArray* a);
extern uint32_t           sl_array_element_size(Il2CppClass* c);
extern Il2CppClass*       sl_array_class_get(Il2CppClass* element, int32_t rank);
extern uint32_t           sl_array_object_header_size(void);
extern uint32_t           sl_offset_of_array_length_in_array_object_header(void);
extern uint32_t           sl_offset_of_array_bounds_in_array_object_header(void);
extern Il2CppObject*      sl_object_new(Il2CppClass* c);
extern Il2CppString*      sl_string_new(const char* s);
extern Il2CppString*      sl_string_new_len(const char* s, il2cpp_size_t len);
extern const char*        sl_string_chars(Il2CppString* s);
extern uint32_t           sl_string_length(Il2CppString* s);
extern uint32_t           sl_gchandle_new(Il2CppObject* o, bool is_critical);
extern Il2CppObject*      sl_gchandle_get_target(uint32_t h);
extern bool               sl_thread_attach(void);
extern bool               sl_thread_detach(void);
extern void               sl_diag_attach_probe(void);
extern void               sl_diag_runtime(void);
extern void               sl_gc_foreach_heap(void (*cb)(void* obj, void* fields, void* ctx), void* ctx);
extern void               sl_free(void* p);
extern Il2CppObject*      sl_value_box(Il2CppClass* t, void* value, void* boxed);

/* ---- runtime state (base.c) ---- */
extern uint64_t sl_probe_rva;   /* from stlua_dat_blob.S (.quad) */
extern uint64_t sl_probe_min;
typedef struct {
    uint64_t base;      /* il2cpp image base (VA) */
    void*    dl_handle;
    char     so_path[512];
    uint8_t  ready;
} sl_base_t;

extern sl_base_t sl_base;
extern const uint8_t sl_dat_blob[];  /* embedded stlua.dat (the .incbin byte array) */
extern uint64_t    sl_dat_blob_len;
extern void*       sl_dat_cache;     /* parsed copy owned by the loader */

/* ---- core api (base.c) ---- */
int  sl_base_find(void);             /* 0 ok */
int  sl_bind_api(void);              /* 0 ok */
int  sl_attach(void);                /* dlopen NOLOAD + sl_bind_api */
int  sl_wait_ready(uint32_t timeout_ms);
const sl_dat_t* sl_dat(void);        /* parsed embedded dat */
void sl_log(const char* fmt, ...);   /* file + ring */
void sl_log_set_dir(const char* dir);
/* start a background thread that mirrors the INT log (g_log_path) into a
 * user-readable EXT (/sdcard) log. Best-effort: only the mirror thread ever
 * touches FUSE, the worker's critical path writes INT only (never blocks on
 * /sdcard write-back). Call once after sl_log_set_dir. */
void sl_log_set_mirror(const char* ext_path);
int  sl_log_ring(char* out, int cap, int maxlines);

/* ---- dispatch (dispatch.c) ---- */
/* call the native method; obj may be NULL for statics; ret via out params.
 * variant: 0..7 all-int register patterns (nargs 0..5 user args + this + minfo).
 * returns 0 ok, <0 error. */
int sl_fast_call(uintptr_t fn, void* obj, uint8_t instance, uintptr_t minfo,
                 int ret_kind, uint32_t u_intptr_args,
                 uint64_t iargs[8],
                 int32_t* r32, int64_t* r64, float* rf, double* rd, void** rptr);

/* ---- reflect (reflect.c) ---- */
typedef struct lua_State lua_State;   /* opaque */
void sl_register_lua(lua_State* L);
int  sl_scriptfs_init(const char* dir);
int  sl_scriptfs_poll(void);
void sl_scriptfs_force_reload(void);
void sl_layout_ensure(const char* int_files, const char* ext_files); /* auto-mkdir all roots+lib, seed templates */
Il2CppClass* sl_cls_from_image(const char* image, const char* ns, const char* name);
Il2CppClass* sl_cls_by_dot(const char* dotted);            /* "Ns.Type" via dat */
Il2CppClass* sl_cls_find(const char* image, const char* dotted_name); /* ns.name or typeinfo scan */
const sl_method_t* sl_meth_find(const char* key, int32_t want_nargs); /* full or short "Class$$Method" */
Il2CppClass*       sl_cls_any(const char* cls_dot);                    /* dat typeinfo, else all images */
Il2CppMethodInfo*   sl_methodinfo_find(const char* key, int32_t want_params); /* live MethodInfo* */
const sl_typeinfo_t* sl_type_find(const char* dotted);
int  sl_static_get(const char* cls_dotted, const char* field, int kind, void* out);
int  sl_static_set(const char* cls_dotted, const char* field, int kind, const void* val);
int  sl_instances(const char* cls_dotted, uint64_t* out, uint32_t cap, uint32_t** hnd_out);
void sl_instances_release(uint32_t* hnd);
int  sl_class_rva_name(const Il2CppClass* k, char* buf, uint32_t bufsz);
int  sl_heap_log(uint32_t cap);
int  sl_scan_u32(uint32_t value, uint64_t* out, uint32_t cap, uint64_t lo, uint64_t hi, int slot);
int  sl_scan_intersect(uint64_t* out, uint32_t cap);
int  sl_scan_verify_team(uint32_t value, uint32_t value_hi, uint64_t* out, uint32_t cap, uint64_t lo, uint64_t hi);
int  sl_scan_team_struct(uint64_t* out, uint32_t cap, uint32_t min_region_mb);
int  sl_maps_anon_log(uint32_t maxN);
int  sl_sleep_ms(uint32_t ms);
int  sl_pick_variant(const sl_method_t* m, int ret_kind);

/* ============ dual-language platform additions (v33+) ============ */

/* ---- dir_scan.c : shared recursive directory scanner ---- */
typedef struct {
    char key[512];    /* relative path from the layer root, e.g. "mods/farm/main.lua" */
    char abspath[560];/* absolute filesystem path */
    time_t mtime;
    uint32_t size;
    uint8_t depth;
} sl_ds_entry_t;

/* recursive listing of `root` (opendir/readdir/lstat, depth cap 16, path cap 512,
 * symlink-safe: lstat, depth-guarded follow). Returns malloc'd dynamic array
 * (realloc-grown; caller frees) and *n_out. 0 = ok (n_out may be 0), -1 error.
 * only_ext: optional extension filter (".lua", ".so", ".jit.lua" or NULL = all files). */
int sl_dir_scan(const char* root, const char* only_ext, sl_ds_entry_t** out, int* n_out);
/* re-stat one known entry path; updates mtime/size; 0 = still there, 1 = gone. */
int sl_dir_restat(const char* abspath, time_t* mtime, uint32_t* size);

/* ---- bridge.c : cross-host shared C function-pointer table ----
 *
 * Ownership contract for the sl_bridge_t ops (hosts must honor these so the
 * other host / FFI.C consumer can release memory correctly):
 *   get(key)     : returns a heap value the CALLER owns and must free().
 *                  Strings come back strdup'd; integer values return a malloc'd
 *                  box (cast to the appropriate int type). NULL means "absent".
 *   set(key, v)  : the host strdup's the C string it stores (v may be a caller
 *                  buffer that is later reused); pass NULL to clear. The host
 *                  does NOT free v — v is just read, not taken.
 *   call(fn,args) : like get — the returned value is caller-owned heap memory.
 *   eval(code)    : same ownership as call.
 *   args to call() are sl_bv_t[] (typed values); the host reads them only. */
typedef struct {
    const char* name;                       /* "lua" or "jit" */
    int enabled;
    void* (*get)(const char* key);          /* read host global */
    void  (*set)(const char* key, void* v); /* write host global (void* or NULL) */
    void* (*call)(const char* fn, void** args, int nargs); /* call host-registered fn */
    void  (*register_fn)(const char* name, void* fn);      /* register shared fn */
    void* (*eval)(const char* code);        /* run code in host */
    void  (*reload_host)(void);             /* hot-reload this host's states */
} sl_bridge_t;

/* tagged bridge value (typed, not a bare void*): 0=int64 1=double 2=string 3=ptr */
typedef struct { uint8_t type; uint64_t i; double d; const char* s; void* p; } sl_bv_t;

/* one script-function registration shared across hosts: the host's trampoline
 * fills ->result (a sl_bv_t) on every invoke; valid until the next invoke. */
typedef struct {
    void* host;                       /* host state the trampoline needs */
    void (*invoke)(void* host, sl_bv_t* args, int nargs, sl_bv_t* out);
    int  has_result;
    sl_bv_t result;
} sl_br_cell;

void  sl_bridge_init(void);
int   sl_bridge_count(void);
sl_bridge_t* sl_bridge_get(const char* lang);          /* "lua"/"jit", NULL if unknown */
int   sl_bridge_register(const char* name, const char* owner, void* fn, void* ctx);
void* sl_bridge_invoke(const char* name, sl_bv_t* args, int nargs); /* returns sl_br_cell* (->result), NULL miss */
int   sl_bridge_list(char* out, int cap);               /* "name=owner ..." lines */
/* cell factory: hosts register script functions through a persistent cell */
sl_br_cell* sl_br_cell_new(void);
void  sl_br_cell_set(sl_br_cell* c, void* host,
                     void (*invoke)(void* host, sl_bv_t* args, int nargs, sl_bv_t* out));
void* sl_br_cell_thunk(void); /* the fn to pass to sl_bridge_register */
extern sl_bridge_t sl_bridge_lua;
extern sl_bridge_t sl_bridge_jit;

/* ---- privilege.c : root / shizuku detection (no auto-privilege, no exploits) ---- */
typedef struct {
    int  root;              /* su found & "su -c id" says uid=0 */
    int  shizuku;           /* moe.shizuku.privileged.api installed AND service "shizuku" live */
    int  uid;
    char su_path[128];
    void* jvm;              /* JavaVM* from JNI_OnLoad (Shizuku JNI needs it) */
} sl_priv_t;
extern sl_priv_t g_priv;
int  sl_priv_init(void* jvm);                 /* detect; never blocks >~4s, never crashes */
int  sl_priv_su(const char* cmd, char* out, int cap);          /* stdout of su/shizuku exec */
int  sl_priv_open_as_root(const char* path, int flags, int* fd);/* -1 when no root fd channel */
void sl_priv_describe(char* out, int cap);

/* ---- lua_jit_host.c : LuaJIT 2.1 (Lua 5.1 + FFI) hardcore layer ---- */
/* Full implementation builds with -DDSH_HAVE_LUAJIT and a static LuaJIT 2.1 lib
 * (rename layer luaJIT_* to avoid clashing with the embedded Lua 5.4 lua_*).
 * Without it the host stays compiled as a disabled stub and .jit.lua files are
 * skipped with a log line. JIT itself is never enabled (W^X) — FFI interpreter mode. */
int  sl_jit_init(const char* dir);
int  sl_jit_poll(void);
sl_bridge_t* sl_jit_get_bridge(void);
void sl_jit_force_reload(void);

/* ---- mod_manifest.c : optional per-mod manifest + load ordering ---- */
typedef struct {
    char name[64];
    char version[32];
    char language[8];      /* "lua" | "jit" | "" (any) */
    char entry[256];       /* optional; empty = scan dir */
    char deps[8][96];      /* "core-api>=1.0" */
    int  n_deps;
    int  load_order;       /* default 1000 */
    char permissions[8][32];
    int  n_permissions;
    char root_dir[512];    /* manifest directory (layer-relative key) */
} sl_mod_t;

int  sl_manifest_scan(const char* pkg_files_dir, sl_mod_t** mods_out, int* n_out);
/* plan: ordered file-load list (manifest mods topologically sorted; unmanifested
 * files by path order, load_order=1000). Returns malloc'd char** (free each + array). */
int  sl_manifest_plan(const sl_mod_t* mods, int n, char*** files_out, int* n_files_out);

/* ---- dll_loader.c : external .so -> internal copy + dlopen ----
 * targetSdk>=24 blocks direct dlopen of /sdcard paths; copy to
 * /data/data/<pkg>/files/stlua/lib/ first. ELF magic + EM_AARCH64 verified.
 * Optional stlua_module_init() entry called post-load. */
int  sl_dll_init(const char* internal_lib_dir, const char* external_lib_dir);
int  sl_dll_poll(void);
int  sl_dll_count(void);
int  sl_dll_list(char* out, int cap);

/* ---- meta.c : dat export / symbol tables / docs / skeletons (all two langs) ---- */
/* Text-form exports for FFI.C (LuaJIT side); Lua-side il.meta.* wraps these. */
int sl_meta_methods(const char* filter, char* out, int cap);   /* newline records */
int sl_meta_types(const char* filter, char* out, int cap);
int sl_meta_strings(const char* filter, char* out, int cap);
int sl_meta_classes(char* out, int cap);
int sl_meta_fields(const char* cls, char* out, int cap);
int sl_meta_signature(const char* key, char* out, int cap);
int sl_meta_maps(char* out, int cap);
int sl_meta_symbols(const char* so_path, char* out, int cap);
int sl_meta_exports(char* out, int cap);
int sl_meta_doc(char* out, int cap);
int sl_meta_skeleton(const char* cls, const char* lang, char* out, int cap);
void sl_meta_init(void);

/* ---- self_modify.c : loader self-modification + hooking ---- */
int sl_self_eval(const char* lang, const char* code, char* out, int cap);
int sl_self_register_api(const char* name, void* c_fn, void* ctx); /* shared + both il tables */
void* sl_self_api_get(const char* name);   /* fn or NULL */
void* sl_self_api_ctx(const char* name);   /* ctx or NULL */
int sl_self_reload_host(const char* lang);
int sl_self_patch(uintptr_t addr, const uint8_t* bytes, int len);  /* mprotect + copy + restore */
int sl_self_hook(const char* symbol, void* replacement, void** orig_out); /* inline PLT/tramp */
int sl_mprotect(uintptr_t addr, uintptr_t len, int prot); /* 1=RW 2=RX 3=RWX 4=none — fully-free page perms */

#endif /* STLUA_H */
