/* self_modify.c — loader self-modification + hooking (spec §九).
 *
 * il.self.eval(lang, code)        cross-host code eval via the bridge
 * il.self.register_api(name, fn)  shared C fn, visible to BOTH languages
 * il.self.reload(lang)            scriptfs / jit host reload
 * il.self.patch(addr, bytes)      mprotect + copy + restore (code patching)
 * il.self.hook(symbol, fn)       4-byte `bl` inline hook, arm64:
 *
 *   target+0: bl tramp
 *   target+4: original inst2..4 (untouched)
 *   tramp : [orig inst1][ldr x16,=#repl][blr x16][b target+4]
 *           repl (8-byte pointer) stored at tramp+16
 *
 *   -> calling the target now runs: original inst1, then replacement with
 *   the live registers, then original inst2..4. The replacement receives
 *   the call arguments of the moment (after inst1 ran) — documented limit.
 *
 * Every operation logs to stlua.log (traceability requirement).
 */
#include "stlua.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <link.h>

/* ---------------- hot API table (both languages) ---------------- */
typedef struct {
    char name[64];
    void* fn;
    void* ctx;
    int  used;
} sl_api_t;

#define SL_API_MAX 64
static sl_api_t g_apis[SL_API_MAX];

int sl_self_register_api(const char* name, void* c_fn, void* ctx) {
    if (!name || !c_fn) return -1;
    for (int i = 0; i < SL_API_MAX; i++)
        if (g_apis[i].used && strcmp(g_apis[i].name, name) == 0) {
            g_apis[i].fn = c_fn;
            g_apis[i].ctx = ctx;
            sl_log("self: re-registered api '%s'", name);
            return 0;
        }
    for (int i = 0; i < SL_API_MAX; i++)
        if (!g_apis[i].used) {
            g_apis[i].used = 1;
            snprintf(g_apis[i].name, 64, "%s", name);
            g_apis[i].fn = c_fn;
            g_apis[i].ctx = ctx;
            sl_log("self: registered api '%s' (visible to lua + jit hosts)", name);
            return 0;
        }
    sl_log("self: api table full, rejected '%s'", name);
    return -1;
}

/* lookup helper for the il.self.api dispatcher (lua) and FFI cast (jit) */
void* sl_self_api_get(const char* name) {
    for (int i = 0; i < SL_API_MAX; i++)
        if (g_apis[i].used && strcmp(g_apis[i].name, name) == 0) return g_apis[i].fn;
    return 0;
}
void* sl_self_api_ctx(const char* name) {
    for (int i = 0; i < SL_API_MAX; i++)
        if (g_apis[i].used && strcmp(g_apis[i].name, name) == 0) return g_apis[i].ctx;
    return 0;
}

/* ---------------- cross-host eval ---------------- */
int sl_self_eval(const char* lang, const char* code, char* out, int cap) {
    if (!lang || !code || !out || cap <= 0) return -1;
    sl_bridge_t* b = sl_bridge_get(lang);
    if (!b || !b->enabled || !b->eval) {
        sl_log("self: eval('%s') host unavailable", lang);
        return -1;
    }
    void* r = b->eval(code);
    out[0] = 0;
    int n = 0;
    if (r) {
        const char* s = (const char*)r;
        n = snprintf(out, (size_t)cap, "%s", s);
        if (n < 0 || n >= cap) out[cap - 1] = 0;
    }
    sl_log("self: eval('%s') -> %d chars", lang, n);
    return n;
}

/* ---------------- host reload ---------------- */
int sl_self_reload_host(const char* lang) {
    if (!lang) return -1;
    if (strcmp(lang, "lua") == 0) {
        sl_scriptfs_force_reload();
        sl_log("self: lua host reloaded");
        return 0;
    }
    if (strcmp(lang, "jit") == 0) {
        sl_jit_force_reload();
        sl_log("self: jit host reloaded");
        return 0;
    }
    sl_log("self: unknown host '%s'", lang);
    return -1;
}

/* ---------------- code patching ---------------- */
int sl_self_patch(uintptr_t addr, const uint8_t* bytes, int len) {
    if (!bytes || len <= 0 || len > 4096) { sl_log("self: patch len %d rejected", len); return -1; }
    uintptr_t page = (uintptr_t)(void*)(addr & ~(uintptr_t)0xFFF);
    void* pp = (void*)page;
    int span = (int)((addr + (uintptr_t)len + 4095) & ~(uintptr_t)0xFFF) - (int)page;
    if (mprotect(pp, span, PROT_READ | PROT_WRITE) != 0) {
        sl_log("self: patch mprotect RW failed @0x%llx", (unsigned long long)addr);
        return -1;
    }
    uint8_t old[64];
    int ncopy = len > (int)sizeof old ? (int)sizeof old : len;
    memcpy(old, (void*)addr, ncopy);
    memcpy((void*)addr, bytes, len);
    mprotect(pp, span, PROT_READ | PROT_EXEC);
    sl_log("self: patch %d bytes @0x%llx (was %02x %02x...)", len,
           (unsigned long long)addr, old[0], ncopy > 1 ? old[1] : 0);
    return 0;
}

/* ---------------- 4-byte bl inline hook ---------------- */
#define HOOK_SLOTS 16
typedef struct {
    int used;
    void* target;
    void* tramp;
    void* replacement;
} hook_t;
static hook_t g_hooks[HOOK_SLOTS];

/* resolve a symbol across all loaded objects (dlsym RTLD_DEFAULT first,
 * then a brute-force walk of our own exported names) */
static void* resolve_symbol(const char* symbol) {
    void* p = dlsym(RTLD_DEFAULT, symbol);
    if (p) return p;
    /* our own exports live in libstlua.so; RTLD_DEFAULT usually sees them,
     * but on some bionic versions fall back to dlopen(NULL) */
    void* h = dlopen(0, RTLD_NOW | RTLD_NOLOAD);
    if (h) {
        p = dlsym(h, symbol);
        if (p) return p;
    }
    return 0;
}

int sl_self_hook(const char* symbol, void* replacement, void** orig_out) {
    if (!symbol || !replacement) { sl_log("self: hook args missing"); return -1; }
    void* target = resolve_symbol(symbol);
    if (!target) { sl_log("self: hook '%s' — symbol not found", symbol); return -1; }
    if (orig_out) *orig_out = target;
    for (int i = 0; i < HOOK_SLOTS; i++)
        if (g_hooks[i].used && g_hooks[i].target == target) {
            sl_log("self: '%s' already hooked @%p, skipping", symbol, target);
            return -1;
        }

    /* allocate the trampoline page within 128MB of the target (bl reach) */
    size_t TSIZE = 0x1000;
    void* tramp = 0;
    uintptr_t taddr = ((uintptr_t)target + 0x1000000) & ~0x1000000ULL; /* candidate 16MB up */
    for (int i = 0; i < 64 && !tramp; i++) {
        uintptr_t cand = (i & 1) ? (taddr + (uintptr_t)i * 0x1000000)
                                  : ((i ? taddr - (uintptr_t)i * 0x1000000 : taddr - 0x1000000));
        tramp = mmap((void*)cand, TSIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (tramp == (void*)-1) tramp = 0;
    }
    if (!tramp) {
        tramp = mmap(0, TSIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (tramp == (void*)-1) { sl_log("self: hook trampoline mmap failed"); return -1; }
        sl_log("self: hook trampoline outside 16MB window, using far map (bl may not reach)");
    }

    uint32_t* tgt = (uint32_t*)target;
    uint32_t inst1 = tgt[0];
    uint32_t* trampc = (uint32_t*)tramp;
    /* trampoline: [inst1][ldr x16,=repl @ tramp+16][blr x16][b target+4] */
    trampc[0] = inst1;
    /* LDR X16, #8 : imm19 = 8/4 = 2 ; 0x5AC00150 | (2 << 10) */
    trampc[1] = 0x5AC00150u | (2u << 10);
    /* BLR X16: 0xD63F0120 */
    trampc[2] = 0xD63F0120u;
    /* B target+4 */
    int64_t b_off = (int64_t)(target + 4) - (int64_t)(trampc + 4);
    trampc[3] = 0x14000000u | (uint32_t)(((b_off / 4) << 2) >> 2 & 0x3FFFFFFu) << 0;
    /* fix b encoding: imm26 = (off/4) & 0x3FFFFFF */
    trampc[3] = 0x14000000u | (uint32_t)((b_off >> 2) & 0x3FFFFFFu);
    *(void**)(trampc + 4) = replacement;

    /* bl tramp at target: imm26 */
    int64_t bl_off = (int64_t)tramp - (int64_t)target;
    uint32_t bl = 0x94000000u | (uint32_t)((bl_off >> 2) & 0x3FFFFFFu);
    if (bl_off < -0x8000000LL || bl_off > 0x7FFFFFFFLL) {
        sl_log("self: hook '%s' — trampoline %lld bytes away, beyond bl reach",
               symbol, (long long)bl_off);
        return -1;
    }

    /* make target writable, patch the first 4 bytes, restore */
    uintptr_t page = (uintptr_t)target & ~(uintptr_t)0xFFF;
    void* pp = (void*)page;
    if (mprotect(pp, 4096, PROT_READ | PROT_WRITE) != 0) {
        sl_log("self: hook '%s' mprotect failed", symbol);
        return -1;
    }
    tgt[0] = bl;
    mprotect(pp, 4096, PROT_READ | PROT_EXEC);

    for (int i = 0; i < HOOK_SLOTS; i++)
        if (!g_hooks[i].used) {
            g_hooks[i].used = 1;
            g_hooks[i].target = target;
            g_hooks[i].tramp = tramp;
            g_hooks[i].replacement = replacement;
            sl_log("self: hooked '%s' @%p (tramp=%p, repl=%p)",
                   symbol, target, tramp, replacement);
            return 0;
        }
    sl_log("self: hook table full");
    return -1;
}

/* ---------------- fully-free page protection ----------------
 * il.mprotect(addr, len, prot): 1=RW, 2=RX, 3=RWX, 4=none (PROT_NONE).
 * Aligns [addr, addr+len) to page boundaries and mprotects the whole span.
 * Lets a mod make ANY mapped region writable/executable — no self-restriction. */
int sl_mprotect(uintptr_t addr, uintptr_t len, int prot) {
    if (!addr) { sl_log("self: mprotect bad addr"); return -1; }
    int map = 0;
    switch (prot) {
    case 1: map = PROT_READ | PROT_WRITE; break;
    case 2: map = PROT_READ | PROT_EXEC;  break;
    case 3: map = PROT_READ | PROT_WRITE | PROT_EXEC; break;
    case 4: map = PROT_NONE; break;
    default: sl_log("self: mprotect prot %d invalid", prot); return -1;
    }
    uintptr_t lo = addr & ~(uintptr_t)0xFFF;
    uintptr_t hi = (addr + (len ? len : 1) + 0xFFF) & ~(uintptr_t)0xFFF;
    if (mprotect((void*)lo, hi - lo, map) != 0) {
        sl_log("self: mprotect failed @0x%llx len=0x%llx prot=%d",
               (unsigned long long)addr, (unsigned long long)len, prot);
        return -1;
    }
    sl_log("self: mprotect @0x%llx len=0x%llx -> prot=%d (%u pages)",
           (unsigned long long)addr, (unsigned long long)len, prot,
           (unsigned)((hi - lo) >> 12));
    return 0;
}
