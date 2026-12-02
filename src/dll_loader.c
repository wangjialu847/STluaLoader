/* dll_loader.c — dlopen external .so modules (spec §六).
 *
 * External storage cannot be dlopen'd directly on Android (and our process
 * is the game, not a sandboxed app): every external .so is COPIED into the
 * internal lib dir (<files>/stlua/lib/) and dlopen'd from there. Before
 * dlopen the ELF header is checked: magic \x7fELF and
 * e_machine == EM_AARCH64 (183) — anything else is refused and logged.
 *
 * Optional constructor: if the module exports `stlua_module_init` it is
 * called exactly once after dlopen succeeds. Modules without it are still
 * usable (FFI consumers can dlsym any of its symbols themselves).
 *
 * Poll: new/changed external .so -> copy + dlopen + init; a removed external
 * .so -> dlclose + marked-deleted (spec §五.5: no swap-remove).
 * Fallback: if dlopen of the copied path fails, retry through memfd_create
 * (write module bytes, dlopen /proc/self/fd/N).
 */
#include "stlua.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <elf.h>

/* memfd_create: kernel 3.17+; on aarch64 the syscall number is 319. The
 * SYS_memfd_create constant only appears in API 28+ headers, so pin it. */
#ifndef SYS_memfd_create
#define SYS_memfd_create 319
#endif

typedef struct {
    char key[512];
    char extpath[560];
    char intpath[560];
    time_t mtime;
    uint32_t size;
    void* handle;
    int live;
} sl_dll_t;

typedef struct {
    char ext_dir[512];
    char int_dir[512];
    sl_dll_t* mods;
    int n, cap;
    int inited_lib;
} sl_dll_host_t;

static sl_dll_host_t g;

/* EM_AARCH64 = 183; use the host ELF header only for the machine check —
 * don't trust <elf.h> constants drifting between toolchains. */
#define EM_AARCH64_CHECK 183

/* recursive mkdir -p (parent chain), so the int lib dir always exists even
 * before the layout ensure ran. */
static int mkdirp(const char* p) {
    char tmp[560];
    snprintf(tmp, sizeof tmp, "%s", p);
    for (char* c = tmp + 1; *c; c++)
        if (*c == '/') { *c = 0; if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1; *c = '/'; }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int copy_file(const char* from, const char* to, time_t mtime, uint32_t size) {
    FILE* f = fopen(from, "rb");
    if (!f) return -1;
    if (mkdirp(g.int_dir) != 0) { fclose(f); return -1; }
    FILE* o = fopen(to, "wb");
    if (!o) { fclose(f); return -1; }
    char buf[65536];
    size_t got = 0;
    for (;;) {
        size_t r = fread(buf, 1, sizeof buf, f);
        if (r == 0) break;
        if (fwrite(buf, 1, r, o) != r) { fclose(f); fclose(o); return -1; }
        got += r;
    }
    fclose(f);
    fclose(o);
    if (got != (size_t)size) { remove(to); sl_log("dll: %s size mismatch %zu != %u", to, got, size); return -1; }
    struct timeval tvs[2] = { { mtime, 0 }, { mtime, 0 } };
    utimes(to, tvs);
    return 0;
}

static int check_elf_arm64(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char h[20];
    size_t r = fread(h, 1, sizeof h, f);
    fclose(f);
    if (r < 20) return -1;
    if (h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') {
        sl_log("dll: %s is not an ELF (magic %02x %c%c%c), refused", path, h[0], h[1], h[2], h[3]);
        return -1;
    }
    unsigned char ei_class = h[4]; /* 1 = 32bit, 2 = 64bit */
    if (ei_class != 2) { sl_log("dll: %s is 32-bit ELF, refused (need 64-bit)", path); return -1; }
    if (h[5] != 1) { sl_log("dll: %s is big-endian ELF (EI_DATA=%u), refused", path, h[5]); return -1; }
    /* e_machine is a u16 LE at byte 18 for both classes */
    unsigned short em = (unsigned short)h[18] | ((unsigned short)h[19] << 8);
    if (em != EM_AARCH64_CHECK) {
        sl_log("dll: %s e_machine=%u != %d (EM_AARCH64), refused", path, em, EM_AARCH64_CHECK);
        return -1;
    }
    return 0;
}

typedef int (*sl_mod_init_t)(void);

static void* memfd_dlopen_fallback(const char* path, const char* key) {
    int fd = (int)syscall(SYS_memfd_create, "stlua-mod", 0);
    if (fd < 0) { sl_log("dll: %s memfd_create failed (%s)", key, strerror(errno)); return 0; }
    FILE* f = fopen(path, "rb");
    if (!f) { close(fd); return 0; }
    char buf[65536];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0)
        if (write(fd, buf, r) != (ssize_t)r) { fclose(f); close(fd); sl_log("dll: %s memfd write short", key); return 0; }
    fclose(f);
    char fpath[80];
    snprintf(fpath, sizeof fpath, "/proc/self/fd/%d", fd);
    void* h = dlopen(fpath, RTLD_NOW | RTLD_LOCAL);
    close(fd);
    if (!h) sl_log("dll: %s memfd dlopen failed: %s", key, dlerror());
    return h;
}

static void load_one(sl_dll_t* m) {
    if (copy_file(m->extpath, m->intpath, m->mtime, m->size) != 0) {
        sl_log("dll: copy %s -> %s failed", m->key, m->intpath);
        m->live = 0;
        return;
    }
    if (check_elf_arm64(m->intpath) != 0) { m->live = 0; return; }
    void* h = dlopen(m->intpath, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        sl_log("dll: dlopen %s failed: %s — trying memfd fallback", m->intpath, dlerror());
        h = memfd_dlopen_fallback(m->intpath, m->key);
    }
    if (!h) { m->live = 0; return; }
    m->handle = h;
    m->live = 1;
    sl_log("dll: %s loaded (%s)", m->key, m->intpath);
    sl_mod_init_t init = (sl_mod_init_t)dlsym(h, "stlua_module_init");
    if (init) {
        int rc = init();
        sl_log("dll: %s stlua_module_init -> %d", m->key, rc);
    }
}

int sl_dll_init(const char* internal_dir, const char* external_dir) {
    memset(&g, 0, sizeof g);
    snprintf(g.int_dir, sizeof g.int_dir, "%s/stlua/lib", internal_dir);
    snprintf(g.ext_dir, sizeof g.ext_dir, "%s", external_dir ? external_dir : "/sdcard/Android/data/" SL_PKG_DEFAULT "/files/stlua/lib");
    if (mkdirp(g.int_dir) != 0) sl_log("dll: mkdir %s failed", g.int_dir);
    g.inited_lib = 1;
    sl_dll_poll(); /* first pass loads what's already there */
    sl_log("dll loader: int=%s ext=%s", g.int_dir, g.ext_dir);
    return 0;
}

int sl_dll_poll(void) {
    static time_t last = 0;
    time_t now = time(0);
    if (now - last < 3) return 0;
    last = now;

    /* enumerate external modules */
    sl_ds_entry_t* es = 0;
    int ne = 0;
    sl_dir_scan(g.ext_dir, ".so", &es, &ne);
    int oom = 0;
    for (int i = 0; i < ne; i++) {
        int found = -1;
        for (int j = 0; j < g.n; j++)
            if (strcmp(g.mods[j].key, es[i].key) == 0) { found = j; break; }
        if (found >= 0) {
            sl_dll_t* m = &g.mods[found];
            if (m->mtime != es[i].mtime || m->size != es[i].size) {
                if (m->handle) { dlclose(m->handle); m->handle = 0; m->live = 0; }
                sl_log("dll: %s changed, reloading", m->key);
                m->mtime = es[i].mtime;
                m->size = es[i].size;
                snprintf(m->extpath, sizeof m->extpath, "%s", es[i].abspath);
                snprintf(m->intpath, sizeof m->intpath, "%s/%s", g.int_dir, es[i].key);
                load_one(m);
            }
        } else {
            if (g.n >= g.cap) {
                g.cap = g.cap ? g.cap * 2 : 4;
                sl_dll_t* p = (sl_dll_t*)realloc(g.mods, (size_t)g.cap * sizeof(sl_dll_t));
                if (!p) { oom = 1; free(es); es = 0; break; }
                g.mods = p;
                memset(g.mods + g.n, 0, (size_t)(g.cap - g.n) * sizeof(sl_dll_t));
            }
            sl_dll_t* m = &g.mods[g.n++];
            memset(m, 0, sizeof *m);
            snprintf(m->key, sizeof m->key, "%s", es[i].key);
            snprintf(m->extpath, sizeof m->extpath, "%s", es[i].abspath);
            snprintf(m->intpath, sizeof m->intpath, "%s/%s", g.int_dir, es[i].key);
            m->mtime = es[i].mtime;
            m->size = es[i].size;
            sl_log("dll: new module %s, loading", m->key);
            load_one(m);
        }
    }
    if (oom) { sl_log("dll: poll oom — removed-module pass skipped this cycle"); return g.n; }
    /* removed modules: mark (no swap-remove) */
    for (int j = 0; j < g.n; j++) {
        int ext = 0;
        for (int i = 0; i < ne; i++)
            if (strcmp(g.mods[j].key, es[i].key) == 0) { ext = 1; break; }
        if (!ext && g.mods[j].handle) {
            dlclose(g.mods[j].handle);
            sl_log("dll: %s removed, dlclose", g.mods[j].key);
            g.mods[j].handle = 0;
        }
        if (!ext) g.mods[j].live = 0;
    }
    /* compact marked-dead (stable order) */
    int w = 0;
    for (int i = 0; i < g.n; i++)
        if (g.mods[i].live || g.mods[i].handle) g.mods[w++] = g.mods[i];
    g.n = w;
    free(es);
    return g.n;
}

int sl_dll_count(void) { return g.n; }

int sl_dll_list(char* out, int cap) {
    char* p = out;
    size_t left = cap > 0 ? (size_t)cap : 0;
    if (left) *p = 0;
    for (int i = 0; i < g.n && left > 1; i++) {
        int n = snprintf(p, left, "%s%s[%s]", i ? " " : "", g.mods[i].key, g.mods[i].handle ? "live" : "dead");
        if (n < 0 || (size_t)n >= left) break;
        p += n; left -= (size_t)n;
    }
    return g.n;
}
