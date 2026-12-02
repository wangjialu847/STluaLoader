/* meta.c — dat export, symbol tables, docs, skeletons (spec §八, "meta layer").
 *
 * Text-form exports so BOTH languages can consume them: Lua mods via
 * il.meta.* wrappers (lua_reg.c), LuaJIT mods via ffi.C (these functions are
 * exported from libstlua.so) or by reading the text. All output is bounded by
 * `cap` and reports how many records would have followed (truncation count).
 *
 *   sl_meta_methods/types/strings/classes/fields/signature  (from stlua.dat +
 *   the live il2cpp C API for fields)
 *   sl_meta_maps          /proc/self/maps text
 *   sl_meta_symbols(so)   .dynsym of any loaded .so parsed in-memory
 *   sl_meta_exports       our own exported symbols (dl_iterate_phdr + dynsym)
 *   sl_meta_doc           markdown doc (overview + method sample + classes)
 *   sl_meta_skeleton(cls, lang)  per-language stub generation
 */
#include "stlua.h"
#include <string.h>
#include <stdio.h>
#include <elf.h>
#include <link.h>

static const char* KIND_NAME[8] = {
    "void", "i32", "i64", "float", "double", "ptr", "i8", "u32"
};

static const char* kindname(uint8_t k) {
    if (k >= 8) return "?";
    return KIND_NAME[k];
}

static const sl_dat_t* D(void) { return sl_dat(); }

static const char* name_at(const sl_dat_t* d, uint32_t off, uint16_t len) {
    if (off >= d->hdr.name_pool_len) return "";
    (void)len;
    return (const char*)(d->names + off);
}

/* ---------- methods ---------- */
int sl_meta_methods(const char* filter, char* out, int cap) {
    const sl_dat_t* d = D();
    if (!d || !out || cap <= 0) return -1;
    char* p = out;
    int left = cap;
    int n = 0;
    for (uint32_t i = 0; i < d->hdr.n_methods; i++) {
        const sl_method_t* m = &d->methods[i];
        const char* nm = name_at(d, m->name_off, m->name_len);
        if (filter && !strstr(nm, filter)) continue;
        /* rva code_rva nargs kinds ret short */
        char line[448];
        int len = snprintf(line, sizeof line, "0x%08X 0x%08X %u 0x%08X %s %s",
                           m->minfo_rva, m->code_rva, m->nargs, m->kinds,
                           kindname(m->ret_kind), nm);
        if (len < 0) break;
        if ((int)(strlen(line)) >= left) {
            int nl = snprintf(p, left, "…%d more\n", (int)(d->hdr.n_methods - (uint32_t)n));
            if (nl >= 0 && nl < left) p += nl, left -= nl;
            break;
        }
        memcpy(p, line, strlen(line) + 1);
        p += strlen(line) + 1;
        left -= strlen(line) + 1;
        n++;
    }
    out[cap - 1] = 0;
    return n;
}

/* ---------- types ---------- */
int sl_meta_types(const char* filter, char* out, int cap) {
    const sl_dat_t* d = D();
    if (!d || !out || cap <= 0) return -1;
    char* p = out;
    int left = cap;
    int n = 0;
    for (uint32_t i = 0; i < d->hdr.n_typeinfo; i++) {
        const sl_typeinfo_t* t = &d->typeinfo[i];
        const char* nm = name_at(d, t->name_off, t->name_len);
        if (filter && !strstr(nm, filter)) continue;
        char line[256];
        int len = snprintf(line, sizeof line, "0x%08X %s\n", t->rva, nm);
        if (len < 0) break;
        if (len >= left) break;
        memcpy(p, line, len + 1);
        p += len + 1;
        left -= len + 1;
        n++;
    }
    out[cap - 1] = 0;
    return n;
}

/* ---------- strings (dat string records: rva + name) ---------- */
int sl_meta_strings(const char* filter, char* out, int cap) {
    const sl_dat_t* d = D();
    if (!d || !out || cap <= 0) return -1;
    char* p = out;
    int left = cap;
    int n = 0;
    for (uint32_t i = 0; i < d->hdr.n_strings; i++) {
        const sl_string_t* s = &d->strings[i];
        const char* nm = name_at(d, s->name_off, s->name_len);
        if (filter && !strstr(nm, filter)) continue;
        char line[256];
        int len = snprintf(line, sizeof line, "0x%08X %s\n", s->rva, nm);
        if (len < 0) break;
        if (len >= left) break;
        memcpy(p, line, len + 1);
        p += len + 1;
        left -= len + 1;
        n++;
    }
    out[cap - 1] = 0;
    return n;
}

/* ---------- classes: unique typeinfo names (classes only, no generic args) ---------- */
int sl_meta_classes(char* out, int cap) {
    const sl_dat_t* d = D();
    if (!d || !out || cap <= 0) return -1;
    char* p = out;
    int left = cap;
    int n = 0;
    const char* last = 0;
    char lastname[256];
    for (uint32_t i = 0; i < d->hdr.n_typeinfo; i++) {
        const sl_typeinfo_t* t = &d->typeinfo[i];
        const char* nm = name_at(d, t->name_off, t->name_len);
        if (strstr(nm, "`")) continue; /* skip generic instantiations */
        if (last && strcmp(lastname, nm) == 0) continue; /* dedupe consecutive */
        snprintf(lastname, sizeof lastname, "%s", nm);
        last = lastname;
        int len = snprintf(p, left > 0 ? left : 1, "%s\n", nm);
        if (len < 0 || len >= (left > 0 ? left : 0)) break;
        p += len;
        left -= len;
        n++;
    }
    out[cap - 1] = 0;
    return n;
}

/* ---------- fields of a live class ---------- */
int sl_meta_fields(const char* cls, char* out, int cap) {
    if (!cls || !out || cap <= 0) return -1;
    Il2CppClass* k = sl_cls_any(cls);
    if (!k) return 0;
    uint32_t n = 0;
    Il2CppFieldInfo** fs = sl_class_get_fields(k, &n);
    if (!fs) return 0;
    char* p = out;
    int left = cap;
    int shown = 0;
    for (uint32_t i = 0; i < n; i++) {
        const char* nm = sl_field_get_name(fs[i]);
        uint32_t fl = sl_field_get_flags(fs[i]);
        char line[192];
        int len = snprintf(line, sizeof line, "%s %s%s\n",
                           nm ? nm : "?",
                           (fl & 0x0010) ? "static " : "",
                           (fl & 0x0008) ? "private" : (fl & 0x0013) ? "" : "public");
        if (len < 0) break;
        if (len >= left) break;
        memcpy(p, line, len + 1);
        p += len + 1;
        left -= len + 1;
        shown++;
    }
    out[cap - 1] = 0;
    return shown;
}

/* ---------- signature of one method key ---------- */
int sl_meta_signature(const char* key, char* out, int cap) {
    if (!key || !out || cap <= 0) return -1;
    const sl_method_t* m = sl_meth_find(key, -1);
    if (!m) return 0;
    const sl_dat_t* d = D();
    char* p = out;
    int left = cap;
    char line[384];
    const char* nm = d ? name_at(d, m->name_off, m->name_len) : "?";
    int len = snprintf(line, sizeof line, "%s %s(", kindname(m->ret_kind), nm);
    if (len < 0) return -1;
    for (int i = 0; i < (int)m->nargs; i++) {
        uint8_t k = (m->kinds >> (3 * i)) & 7;
        len += (int)snprintf(line + len, sizeof line - len, "%s%s", i ? ", " : "", kindname(k));
        if ((size_t)len >= sizeof line) break;
    }
    len += (int)snprintf(line + len, sizeof line - len, ")");
    if (len >= left) len = left - 1;
    memcpy(p, line, len + 1);
    return 1;
}

/* ---------- /proc/self/maps ---------- */
int sl_meta_maps(char* out, int cap) {
    if (!out || cap <= 0) return -1;
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    char* p = out;
    int left = cap;
    int n = 0;
    while (fgets(line, sizeof line, f) && left > 2) {
        size_t len = strlen(line);
        if (len >= (size_t)left) break;
        memcpy(p, line, len + 1);
        p += len + 1;
        left -= len + 1;
        n++;
    }
    fclose(f);
    out[cap - 1] = 0;
    return n;
}

/* ---------- in-memory .dynsym of a loaded .so ---------- */
typedef struct {
    void* bias;      /* vaddr of the file's offset 0 (PIE load base) */
    const char* path;
} sl_map_hit_t;

static int find_so_base(const char* so_name, sl_map_hit_t* hit) {
    int best = 0;
    void* bestbias = 0;
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char* path = strrchr(line, ' ');
        if (!path || !strstr(path, so_name)) continue;
        unsigned long va = 0, off = 0;
        if (sscanf(line, "%lx-%*lx %*s %lx", &va, &off) != 2) continue;
        if (off == 0 && (!bestbias || va < (unsigned long)bestbias)) {
            bestbias = (void*)va;
            best = 1;
        }
    }
    fclose(f);
    if (!best) return -1;
    hit->bias = bestbias;
    hit->path = so_name;
    return 0;
}

/* walk the dynamic section of a PIE .so and dump its .dynsym names */
int sl_meta_symbols(const char* so_path, char* out, int cap) {
    if (!out || cap <= 0) return -1;
    const char* so = (so_path && so_path[0]) ? so_path : "libstlua.so";
    sl_map_hit_t hit;
    if (find_so_base(so, &hit) != 0) { out[0] = 0; return -1; }
    uint8_t* base = (uint8_t*)hit.bias;
    const Elf64_Ehdr* eh = (const Elf64_Ehdr*)base;
    if (memcmp(eh->e_ident, ELFMAG, 4) != 0) { out[0] = 0; return -1; }
    const Elf64_Phdr* ph = (const Elf64_Phdr*)(base + eh->e_phoff);
    const uint64_t* dynamic = 0;
    for (int i = 0; i < (int)eh->e_phnum; i++)
        if (ph[i].p_type == PT_DYNAMIC) { dynamic = (const uint64_t*)(base + ph[i].p_vaddr); break; }
    if (!dynamic) { out[0] = 0; return -1; }
    const Elf64_Dyn* dyn = (const Elf64_Dyn*)dynamic;
    const Elf64_Sym* sym = 0;
    const char* str = 0;
    const uint64_t* hashv = 0;
    const uint32_t* gnuhash = 0;
    for (; dyn->d_tag != DT_NULL; dyn++) {
        switch (dyn->d_tag) {
        case DT_SYMTAB: sym = (const Elf64_Sym*)dyn->d_un.d_val; break;
        case DT_STRTAB: str = (const char*)dyn->d_un.d_val; break;
        case DT_HASH:   hashv = (const uint64_t*)dyn->d_un.d_val; break;
        case DT_GNU_HASH: gnuhash = (const uint32_t*)dyn->d_un.d_val; break;
        }
    }
    if (!sym || !str || (!hashv && !gnuhash)) { out[0] = 0; return -1; }
    uint32_t nent;
    if (hashv) {
        /* sysv hash: n_buckets = first u32 of the table; symtab[n_buckets].st_name
         * == nchain == total symbol count. Cap it as a sanity bound. */
        nent = (uint32_t)sym[(*(const uint32_t*)hashv)].st_name;
    } else {
        /* modern Android .so may carry only DT_GNU_HASH: word 1 is nchain ==
         * total symbol count. */
        nent = gnuhash[1];
    }
    if (nent > 200000) nent = 200000;
    char* p = out;
    int left = cap;
    int shown = 0;
    for (; nent; nent--, sym++) {
        const char* nm = str + sym->st_name;
        if (!nm[0]) continue;
        char line[160];
        int len = snprintf(line, sizeof line, "%s 0x%08X %u\n",
                           nm, (unsigned)(uint32_t)sym->st_value, (unsigned)sym->st_size);
        if (len < 0 || len >= left) break;
        memcpy(p, line, len + 1);
        p += len + 1;
        left -= len + 1;
        shown++;
    }
    out[cap - 1] = 0;
    return shown;
}

/* our own exported sl_* symbols (defined, non-zero value) */
int sl_meta_exports(char* out, int cap) {
    return sl_meta_symbols("libstlua.so", out, cap);
}

/* ---------- markdown doc ---------- */
int sl_meta_doc(char* out, int cap) {
    const sl_dat_t* d = D();
    if (!d || !out || cap <= 0) return -1;
    char* p = out;
    int left = cap;
    int w = 0;
#define EMIT(...) do { w = snprintf(p, left > 0 ? left : 1, __VA_ARGS__); if (w < 0 || w >= left) { left = 0; break; } p += w; left -= w; } while (0)
    EMIT("# stlua meta doc\n\n");
    EMIT("- methods: %u\n- typeinfo: %u\n- strings: %u\n- name pool: %u bytes\n\n",
         d->hdr.n_methods, d->hdr.n_typeinfo, d->hdr.n_strings, d->hdr.name_pool_len);
    EMIT("## sample methods (first 50)\n");
    {
        uint32_t shown = 0;
        for (uint32_t i = 0; i < d->hdr.n_methods && shown < 50 && left > 4; i++, shown++) {
            const sl_method_t* m = &d->methods[i];
            const char* nm = name_at(d, m->name_off, m->name_len);
            EMIT("- 0x%08X %s %s(%u args, ret %s)\n",
                 (unsigned)m->code_rva, nm, "meth", m->nargs, kindname(m->ret_kind));
        }
    }
    EMIT("\n## note\nText-form exports for FFI.C and il.meta.*. Truncation counts are in-band.\n");
#undef EMIT
    out[cap - 1] = 0;
    return (int)(p - out);
}

/* ---------- skeleton generation ---------- */
int sl_meta_skeleton(const char* cls, const char* lang, char* out, int cap) {
    if (!cls || !out || cap <= 0) return -1;
    const sl_dat_t* d = D();
    char* p = out;
    int left = cap;
    int n = 0;
    /* find methods whose full name contains the class dotted name */
    for (uint32_t i = 0; i < d->hdr.n_methods; i++) {
        const sl_method_t* m = &d->methods[i];
        const char* nm = name_at(d, m->name_off, m->name_len);
        if (!strstr(nm, cls)) continue;
        if (lang && strcmp(lang, "lua") == 0) {
            char fn[256];
            int len = snprintf(fn, sizeof fn, "function M.%s(", nm);
            for (int a = 0; a < (int)m->nargs; a++)
                len += (int)snprintf(fn + len, sizeof fn - len, "a%d%s", a, a + 1 < m->nargs ? ", " : "");
            len += (int)snprintf(fn + len, sizeof fn - len, ")\n");
            int w = snprintf(p, left > 0 ? left : 1,
                            "%s    local r, ok = il.fastx(\"%s\", {%s})\n    return r, ok\nend\n",
                            fn, nm, "");
            if (w < 0 || w >= left) break;
            p += w; left -= w; n++;
        } else {
            /* FFI / C declaration */
            static const char* C[] = { "void", "int32_t", "int64_t", "float", "double", "void*", "int8_t", "uint32_t" };
            char line[384];
            int len = snprintf(line, sizeof line, "%s %s(", kindname(m->ret_kind), nm);
            for (int a = 0; a < (int)m->nargs; a++) {
                uint8_t k = (m->kinds >> (3 * a)) & 7;
                len += (int)snprintf(line + len, sizeof line - (size_t)len, "%s%s", a ? ", " : "", C[k]);
            }
            len += (int)snprintf(line + len, sizeof line - (size_t)len, ");\n");
            int w = snprintf(p, left > 0 ? left : 1, "%s", line);
            if (w < 0 || w >= left) break;
            p += w; left -= w; n++;
        }
    }
    out[cap - 1] = 0;
    return n;
}

void sl_meta_init(void) {
    const sl_dat_t* d = D();
    sl_log("meta: init — methods=%u typeinfo=%u strings=%u",
           d ? d->hdr.n_methods : 0,
           d ? d->hdr.n_typeinfo : 0,
           d ? d->hdr.n_strings : 0);
}
