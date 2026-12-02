/* base.c — find libil2cpp.so base in /proc/self/maps, dlopen NOLOAD, readiness gate,
 * and parse the embedded stlua.dat. */
#include "stlua.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

sl_base_t sl_base;
extern const uint8_t sl_dat_blob[];     /* the .incbin array itself (stlua.dat bytes) */
extern uint64_t    sl_dat_blob_len;  /* length, defined in stlua_dat_blob.S */
void* sl_dat_cache;

/* generated into build/stlua_dat_blob.h:
 *   const uint8_t sl_dat_blob[] = {...}; uint32_t sl_dat_blob_len = ...;
 *   uint32_t sl_probe_rva, sl_probe_min;  */

static const sl_dat_t* g_dat;

int sl_base_find(void) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return 1;
    char line[512];
    uint64_t base = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strstr(line, "libil2cpp.so")) continue;
        uint64_t lo, hi, off;
        char perm[8] = {0};
        if (sscanf(line, "%lx-%lx %7s %lx", &lo, &hi, perm, &off) == 4 && off == 0) {
            base = lo;
            break;
        }
    }
    fclose(f);
    if (!base) return 1;
    uint8_t* p = (uint8_t*)(uintptr_t)base;
    if ((uintptr_t)base < 0x400000 || p[0] != 0x7f || p[1] != 'E' || p[2] != 'L' || p[3] != 'F') {
        sl_log("libil2cpp.so @0x%llx failed ELF magic check", (unsigned long long)base);
        return 1;
    }
    sl_base.base = base;
    snprintf(sl_base.so_path, sizeof sl_base.so_path, "libil2cpp.so base=0x%llx", (unsigned long long)base);
    sl_log("libil2cpp.so mapped at 0x%llx", (unsigned long long)base);
    return 0;
}

int sl_bind_api(void); /* decl in stlua.h context */

int sl_attach(void) {
    void* h = dlopen("libil2cpp.so", RTLD_NOLOAD | RTLD_NOW);
    if (!h) {
        /* fallback: dlopen the exact mapped path (Bionic matches by inode) */
        char path[512] = {0};
        FILE* f = fopen("/proc/self/maps", "r");
        if (f) {
            char line[512];
            while (fgets(line, sizeof line, f)) {
                char* p = strstr(line, "libil2cpp.so");
                if (!p) continue;
                char* e = p; while (*e && *e != '\n') e++;
                *e = 0;
                /* p points at the start of the path token only if preceded by space */
                char* s = p;
                while (s > line && *(s-1) != ' ' && *(s-1) != '\n') s--;
                if (s[-1] == ' ') {
                    snprintf(path, sizeof path, "%s", s);
                    break;
                }
            }
            fclose(f);
        }
        if (path[0]) {
            sl_log("retry dlopen by mapped path: %s", path);
            h = dlopen(path, RTLD_NOLOAD | RTLD_NOW);
        }
    }
    if (!h) { sl_log("dlopen(libil2cpp.so, NOLOAD) failed: %s", dlerror()); return 1; }
    sl_base.dl_handle = h;
    return sl_bind_api();
}

int sl_wait_ready(uint32_t timeout_ms) {
    /* Gate on domain + corlib only. The BSS probe rva chosen at S3.5 proves
     * unreliable for this build (reads 0 in some sessions, a heap pointer in
     * others), so it is no longer part of the gate. A non-null domain plus
     * corlib is the standard "il2cpp runtime is up" signal and is enough to
     * call the C API safely. */
    uint32_t t0 = 0;
    Il2CppDomain* dom = 0;
    Il2CppAssembly* core = 0;
    while (t0 < timeout_ms) {
        dom = sl_domain_get();
        core = sl_get_corlib();
        if (dom && core) {
            sl_base.ready = 1;
            sl_log("il2cpp ready (domain=%p corlib=%p)", (void*)dom, (void*)core);
            return 0;
        }
        usleep(200000);
        t0 += 200;
    }
    sl_log("il2cpp NOT ready after %ums: dom=%p core=%p", timeout_ms,
           (void*)dom, (void*)core);
    return 1;
}

const sl_dat_t* sl_dat(void) {
    if (g_dat) return g_dat;
    const uint8_t* b = sl_dat_blob;   /* the array itself; base address of the bytes */
    sl_dat_hdr_t h;
    memcpy(&h, b, sizeof h);
    if (h.magic[0] != 0x53 || h.magic[1] != 0x4c || h.magic[2] != 0x55 || h.magic[3] != 0x01) {
        sl_log("stlua.dat bad magic");
        return 0;
    }
    uint8_t* buf = (uint8_t*)malloc(sizeof(sl_dat_t));
    memset(buf, 0, sizeof(sl_dat_t));
    sl_dat_t* d = (sl_dat_t*)buf;
    d->base = b;
    d->hdr = h;
    d->methods = (const sl_method_t*)(b + h.methods_off);
    d->typeinfo = (const sl_typeinfo_t*)(b + h.typeinfo_off);
    d->strings = (const sl_string_t*)(b + h.strings_off);
    d->names = b + h.namepool_off;
    g_dat = d;
    sl_log("stlua.dat parsed: %u methods, %u typeinfo, %u strings, %u namepool bytes",
           h.n_methods, h.n_typeinfo, h.n_strings, h.name_pool_len);
    sl_dat_cache = buf;
    return d;
}
