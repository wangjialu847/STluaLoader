/* reflect.c — dat-driven lookup, static field access, heap instance scan, variant pick. */
#include "stlua.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <time.h>
#include <sched.h>

typedef struct {
    const sl_method_t* m;
} sl_meth_t;

/* FNV-1a 32 */
static uint32_t fnv(const char* s, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 0x01000193u; }
    return h;
}

static const uint8_t* pool(const sl_dat_t* d, uint32_t off) { return d->names + off; }

/* index = u64 pairs: (hash<<32)|orig_idx, sorted by hash (then idx).
 * Returns method index or -1. */
static int find_in_idx(const uint64_t* idx, uint32_t n, uint32_t h, uint32_t lo_hint) {
    uint32_t lo = lo_hint, hi = n;
    while (lo < hi) { uint32_t mid = lo + (hi - lo) / 2; if ((idx[mid] >> 32) < h) lo = mid + 1; else hi = mid; }
    return (int)lo; /* caller walks the run */
}

/* public: key may be full "Ns.Class$$Method" or short "Class$$Method";
 * want_nargs disambiguates overloads (-1 = first match). Returns NULL if absent. */
const sl_method_t* sl_meth_find(const char* key, int32_t want_nargs) {
    const sl_dat_t* d = sl_dat();
    if (!d) return 0;
    size_t len = strlen(key);
    uint32_t h = fnv(key, len);

    const uint64_t* idxA = (const uint64_t*)(d->base + d->hdr.idxA_off);
    const uint64_t* idxB = (const uint64_t*)(d->base + d->hdr.idxB_off);

    int pick = -1;
    /* try full index, then short index */
    for (int pass = 0; pass < 2 && pick < 0; pass++) {
        const uint64_t* idx = pass ? idxB : idxA;
        uint32_t i = (uint32_t)find_in_idx(idx, d->hdr.n_methods, h, 0);
        for (; i < d->hdr.n_methods; i++) {
            if ((idx[i] >> 32) != h) break;
            uint32_t mi = (uint32_t)(idx[i] & 0xffffffffu);
            const sl_method_t* m = &d->methods[mi];
            const uint8_t* nm = pass ? pool(d, m->short_off) : pool(d, m->name_off);
            uint16_t nl = pass ? m->short_len : m->name_len;
            if (pass && m->short_off == 0x7FFFu) continue; /* no short name -> skip in short pass */
            if (nl == (uint16_t)len && memcmp(nm, key, len) == 0) {
                if (want_nargs < 0) { pick = (int)mi; break; }
                if ((int32_t)m->nargs == want_nargs) { pick = (int)mi; break; }
            }
        }
    }
    return pick < 0 ? 0 : &d->methods[pick];
}

/* typeinfo by dotted "Ns.Type" (exact, full name) */
const sl_typeinfo_t* sl_type_find(const char* dotted) {
    const sl_dat_t* d = sl_dat();
    if (!d) return 0;
    uint32_t h = fnv(dotted, strlen(dotted));
    const uint64_t* idx = (const uint64_t*)(d->base + d->hdr.idxT_off);
    uint32_t lo = 0, hi = d->hdr.n_typeinfo;
    while (lo < hi) { uint32_t mid = lo + (hi - lo) / 2; if ((idx[mid] >> 32) < h) lo = mid + 1; else hi = mid; }
    for (uint32_t i = lo; i < d->hdr.n_typeinfo; i++) {
        if ((idx[i] >> 32) != h) break;
        uint32_t ti = (uint32_t)(idx[i] & 0xffffffffu);
        const sl_typeinfo_t* t = &d->typeinfo[ti];
        if (t->name_len == (uint16_t)strlen(dotted) &&
            memcmp(pool(d, t->name_off), dotted, t->name_len) == 0)
            return t;
    }
    return 0;
}

/* class pointer from dotted name (bss typeinfo). NULL if unknown. */
Il2CppClass* sl_cls_by_dot(const char* dotted) {
    const sl_typeinfo_t* t = sl_type_find(dotted);
    if (!t || !t->rva) return 0;
    Il2CppClass* c = (Il2CppClass*)(sl_base.base + t->rva);
    /* sanity: the live struct must carry the same name */
    if (sl_class_get_name(c) && t->name_len == strlen(dotted) &&
        strncmp(sl_class_get_name(c), (const char*)pool(sl_dat(), t->name_off), t->name_len) == 0)
        return c;
    /* names may diverge (nongeneric canonical form); trust the rva */
    return c;
}

/* class from named image (assembly without .dll) + explicit ns/name */
Il2CppClass* sl_cls_from_image(const char* image_name, const char* ns, const char* name) {
    uint32_t n = 0;
    Il2CppAssembly** asms = sl_domain_get_assemblies(&n);
    if (!asms) return 0;
    for (uint32_t i = 0; i < n; i++) {
        Il2CppImage* im = sl_assembly_get_image(asms[i]);
        if (im && sl_image_get_name(im) && strcmp(sl_image_get_name(im), image_name) == 0)
            return sl_class_from_name(im, ns ? ns : "", name);
    }
    return 0;
}

Il2CppClass* sl_cls_find(const char* image_name, const char* dotted) {
    uint32_t n = 0;
    Il2CppAssembly** asms = sl_domain_get_assemblies(&n);
    if (!asms) return 0;
    Il2CppImage* img = 0;
    for (uint32_t i = 0; i < n; i++) {
        Il2CppImage* im = sl_assembly_get_image(asms[i]);
        if (im && sl_image_get_name(im) && strcmp(sl_image_get_name(im), image_name) == 0) { img = im; break; }
    }
    if (!img) return 0;
    char buf[192];
    snprintf(buf, sizeof buf, "%s", dotted);
    char* dot = strrchr(buf, '.');
    const char* ns = 0, *nm;
    if (dot) { *dot = 0; ns = buf; nm = dot + 1; } else { nm = buf; }
    return sl_class_from_name(img, ns ? ns : "", nm);
}

/* static field get/set via il2cpp_class_get_static_field_data */
static int static_field(const char* cls_dot, const char* field, void** data_out, Il2CppClass** klass_out) {
    Il2CppClass* c = sl_cls_by_dot(cls_dot);
    if (!c) c = sl_cls_find("Assembly-CSharp", cls_dot);
    if (!c) { sl_log("static_field: class miss %s", cls_dot); return 1; }
    sl_log("static_field: class ok %s, querying field '%s'...", cls_dot, field);
    Il2CppFieldInfo* f = sl_class_get_field_from_name(c, field);
    if (!f) { sl_log("static_field: field miss '%s'", field); return 2; }
    sl_log("static_field: field ok, reading static data...");
    void* data = sl_class_get_static_field_data(c, f);
    if (!data) return 3;
    if (data_out) *data_out = data;
    if (klass_out) *klass_out = c;
    return 0;
}

int sl_static_get(const char* cls_dot, const char* field, int kind, void* out) {
    void* data;
    int r = static_field(cls_dot, field, &data, 0);
    if (r) return r;
    switch (kind) {
    case 1: *(int32_t*)out = *(int32_t*)data; break;
    case 2: *(int64_t*)out = *(int64_t*)data; break;
    case 3: *(float*)out = *(float*)data; break;
    case 4: *(double*)out = *(double*)data; break;
    case 5: *(void**)out = *(void**)data; break;
    default: return 9;
    }
    return 0;
}

int sl_static_set(const char* cls_dot, const char* field, int kind, const void* val) {
    void* data;
    int r = static_field(cls_dot, field, &data, 0);
    if (r) return r;
    switch (kind) {
    case 1: *(int32_t*)data = *(const int32_t*)val; break;
    case 2: *(int64_t*)data = *(const int64_t*)val; break;
    case 3: *(float*)data = *(const float*)val; break;
    case 4: *(double*)data = *(const double*)val; break;
    case 5: *(void**)data = (void*)(uintptr_t)*(const void**)val; break;
    default: return 9;
    }
    return 0;
}

/* heap scan for instances of a class.
 * il2cpp's gc_foreach_heap visitor is (obj, fields [, userData]) — arg 2 is the
 * object's field array, NOT the caller ctx. Passing ctx through the visitor
 * therefore depends on the exact ABI (2- vs 3-arg visitor). To be ABI-agnostic
 * the scan state lives in a global the callback reads, ignoring the visitor
 * arguments entirely. (v18 bug: a 2-arg scan_cb read `fields` as ctx → the
 * class compare hit garbage → every il.find returned n=0, even for
 * System.AppDomain which is guaranteed to have one live instance.) */
struct scan_ctx { Il2CppClass* want; uint64_t* out; uint32_t cap; uint32_t n; uint32_t* hnd; uint32_t pin; uint32_t visited; };
static struct scan_ctx g_scan;
static void scan_cb(void* o, void* fields, void* c) {
    (void)fields; (void)c;
    struct scan_ctx* s = &g_scan;
    s->visited++;
    if (sl_object_get_class((Il2CppObject*)o) != s->want) return;
    if (s->n >= s->cap) return;
    s->out[s->n] = (uint64_t)o;
    if (s->hnd && s->pin) s->hnd[s->n] = sl_gchandle_new((Il2CppObject*)o, false);
    s->n++;
}

int sl_instances(const char* cls_dot, uint64_t* out, uint32_t cap, uint32_t** hnd_out) {
    /* dat-only class resolution (typeinfo rva): a class absent from the dat is
     * reported as -1, NOT resolved through the runtime sl_cls_find, which hangs
     * the unattached worker thread (observed v17: a BCL name with no typeinfo
     * entry fell back to sl_cls_find and wedged the scan loop). */
    static int busy = 0;
    if (busy) { sl_log("sl_instances '%s': re-entry while a scan is running", cls_dot); return -1; }
    busy = 1;
    Il2CppClass* c = sl_cls_by_dot(cls_dot);
    if (!c) { sl_log("sl_instances '%s': not in dat typeinfo (runtime lookup disabled)", cls_dot); busy = 0; return -1; }
    uint32_t* hnd = cap ? (uint32_t*)malloc(cap * sizeof(uint32_t)) : 0;
    g_scan.want = c; g_scan.out = out; g_scan.cap = cap; g_scan.n = 0;
    g_scan.hnd = hnd; g_scan.pin = hnd ? 1 : 0; g_scan.visited = 0;
    sl_gc_foreach_heap(scan_cb, &g_scan);
    sl_log("sl_instances '%s': visited=%u found=%u cap=%u", cls_dot, g_scan.visited, g_scan.n, cap);
    if (hnd_out) *hnd_out = hnd;
    busy = 0;
    return (int)g_scan.n;
}

/* free the handle array from sl_instances. The stored handles were created
 * non-pinning (is_critical=false), so il2cpp releases them at the next GC —
 * only the malloc'd array needs our cleanup. Safe to call with NULL. */
void sl_instances_release(uint32_t* hnd) {
    free(hnd);
}

/* reverse-map a live class pointer to its dat typeinfo name (rva match).
 * Returns 1 and a NUL-terminated copy in buf on success, 0 if not found. */
int sl_class_rva_name(const Il2CppClass* k, char* buf, uint32_t bufsz) {
    if (!k || !buf || bufsz == 0) return 0;
    const sl_dat_t* d = sl_dat();
    if (!d) return 0;
    uint32_t rva = (uint32_t)((uintptr_t)k - sl_base.base);
    for (uint32_t i = 0; i < d->hdr.n_typeinfo; i++) {
        const sl_typeinfo_t* t = &d->typeinfo[i];
        if (t->rva == rva) {
            const uint8_t* p = pool(d, t->name_off);
            uint32_t n = t->name_len;
            if (n >= bufsz) n = bufsz - 1;
            memcpy(buf, p, n);
            buf[n] = 0;
            return 1;
        }
    }
    return 0;
}

/* walk gc_foreach_heap and log every visited object with its dat class name.
 * il2cpp's walk in this environment covers the static-variable region (a small
 * set of long-lived objects), so this surfaces live static singletons. */
struct dump_ctx { uint32_t cap; uint32_t n; uint32_t visited; };
static struct dump_ctx g_dump;
static void dump_cb(void* o, void* fields, void* c) {
    (void)fields; (void)c;
    g_dump.visited++;
    if (g_dump.n >= g_dump.cap) return;
    Il2CppClass* k = sl_object_get_class((Il2CppObject*)o);
    char nm[192];
    if (k && sl_class_rva_name(k, nm, sizeof nm))
        sl_log("heap[%u] obj=%p class=%p '%s'", g_dump.n, o, (void*)k, nm);
    else
        sl_log("heap[%u] obj=%p class=%p ?(not in dat)", g_dump.n, o, (void*)k);
    g_dump.n++;
}

int sl_heap_log(uint32_t cap) {
    if (cap == 0 || cap > 400) cap = 64;
    g_dump.cap = cap; g_dump.n = 0; g_dump.visited = 0;
    sl_gc_foreach_heap(dump_cb, &g_dump);
    sl_log("sl_heap_log: visited=%u retained=%u", g_dump.visited, g_dump.n);
    return (int)g_dump.visited;
}

/* Scan all writable private mappings for a 32-bit value (little-endian).
 * Parses /proc/self/maps, iterates rw- data regions, reads 4-byte aligned
 * words, collects up to `cap` matching addresses. Read-only; safe (no GC,
 * no locks). Returns match count (0..cap) or -1 on failure. */
/* Persistent scan slots (survive across Lua executions; the .so stays loaded).
 * Used for the gradual "scan → change data → scan → intersect" narrowing. */
#define SL_SCAN_SLOT 512
static uint64_t g_slotA[SL_SCAN_SLOT]; static uint32_t g_nA = 0;
static uint64_t g_slotB[SL_SCAN_SLOT]; static uint32_t g_nB = 0;

/* Scan writable PRIVATE data for a 32-bit value (little-endian).
 * lo/hi: optional range (0,0 = all). slot: 0=none,1=store A,2=store B.
 * Hard 3s wall-clock cap; event thread never wedges. */
int sl_scan_u32(uint32_t value, uint64_t* out, uint32_t cap, uint64_t lo, uint64_t hi, int slot) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    char pmap[8];
    uint32_t n = 0;
    const long MAX_MS = 3000;
    struct timespec t0, now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int timedout = 0;
    while (fgets(line, sizeof line, f)) {
        if (n >= cap || timedout) break;
        uint64_t s = 0, e = 0;
        if (sscanf(line, "%lx-%lx %4s", &s, &e, pmap) < 2) continue;
        if (pmap[0] != 'r' || pmap[1] != 'w') continue; /* writable data only */
        if (pmap[3] == 's') continue;                    /* skip shared (ION/GPU/dma-buf) */
        uint64_t rs = s, re = e;
        if (lo && rs < lo) rs = lo;
        if (hi && re > hi) re = hi;
        if (rs >= re) continue;
        uintptr_t p = (uintptr_t)rs, end = (uintptr_t)re;
        while (p < end && (p & 3)) p++;
        uint64_t chunk = 0;
        for (uintptr_t a = p; a + 4 <= end && n < cap; a += 4) {
            uint32_t v;
            memcpy(&v, (const void*)a, 4);
            if (v == value) out[n++] = (uint64_t)a;
            /* Enforce the wall-clock cap INSIDE the region too, so a huge
             * sparse region (GBs of heap/GPU) cannot wedge the thread. */
            if ((++chunk & 0x1FFFFF) == 0) { /* every 1 MiB */
                clock_gettime(CLOCK_MONOTONIC, &now);
                long el = (now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000;
                if (el > MAX_MS) { timedout = 1; break; }
            }
        }
    }
    fclose(f);
    if (timedout) sl_log("sl_scan_u32: time-capped at %ums", MAX_MS);
    sl_log("sl_scan_u32(0x%08x): %u addr(s)", value, n);
    for (uint32_t i = 0; i < n && i < 6; i++)
        sl_log("  scan[%u]=0x%llx", i, (unsigned long long)out[i]);
    if (n > 6)
        for (uint32_t i = n - 6; i < n; i++)
            sl_log("  scan[%u]=0x%llx", i, (unsigned long long)out[i]);
    if (slot == 1) {
        g_nA = n;
        for (uint32_t i = 0; i < n; i++) g_slotA[i] = out[i];
    } else if (slot == 2) {
        g_nB = n;
        for (uint32_t i = 0; i < n; i++) g_slotB[i] = out[i];
    }
    return (int)n;
}

/* Addresses present in BOTH slot A and slot B = the cells that changed from
 * the first value to the second. This isolates the live target (e.g. gold). */
int sl_scan_intersect(uint64_t* out, uint32_t cap) {
    /* A∩B: cells that held the first value AND the second = the narrowed
     * running set. Result is stored back into slot A (g_nA/g_slotA) so the
     * next round intersects from this running set. */
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_nA && n < cap; i++)
        for (uint32_t j = 0; j < g_nB; j++)
            if (g_slotA[i] == g_slotB[j]) { out[n++] = g_slotA[i]; break; }
    sl_log("sl_scan_intersect: %u common (A=%u B=%u)", n, g_nA, g_nB);
    for (uint32_t i = 0; i < n && i < 12; i++)
        sl_log("  inter[%u]=0x%llx", i, (unsigned long long)out[i]);
    g_nA = n; /* running set */
    for (uint32_t i = 0; i < n; i++) g_slotA[i] = out[i];
    return (int)n;
}

/* ---- crash-safe "value + layout" verifier for a live Team gold cell ----
 * Team il2cpp instance layout (Team base = c - 0x58 where c holds Team.gold):
 *   castle@0x18 population@0x40 militaryPopulation@0x44 direction@0x48
 *   enemyTeam@0x50 gold@0x58 GoldChanged(Action<int>)@0xD0
 * Definitive discriminator: MUTUAL enemyTeam link. If c is a Team gold cell,
 *   enemy = *(c-8) is the enemy Team base, and *(enemy+0x50) (the enemy Team's
 *   enemyTeam field) points back to c's Team base (c-0x58). False positives
 *   never satisfy this. Every deref is bounds-checked against the mapped rw
 *   regions parsed from /proc/self/maps, so nothing can SIGSEGV. */
#define TEAM_PAD 0x90            /* max |offset from c| we read: +0x78 */
#define MAXREGS 2048
static struct { uint64_t s, e; } g_regs[MAXREGS];
static uint32_t g_nregs = 0;
static int s_in_rw(uint64_t a) {
    for (uint32_t i = 0; i < g_nregs; i++)
        if (a >= g_regs[i].s && a < g_regs[i].e) return 1;
    return 0;
}

int sl_scan_verify_team(uint32_t value, uint32_t value_hi, uint64_t* out, uint32_t cap, uint64_t lo, uint64_t hi) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    /* pass 1: collect every private rw region (bounds for safe deref) */
    g_nregs = 0;
    while (g_nregs < MAXREGS && fgets(line, sizeof line, f)) {
        uint64_t s = 0, e = 0; char pmap[8];
        if (sscanf(line, "%lx-%lx %4s", &s, &e, pmap) < 2) continue;
        if (pmap[0] != 'r' || pmap[1] != 'w') continue;
        if (pmap[3] != 'p') continue;
        g_regs[g_nregs].s = s;
        g_regs[g_nregs].e = e;
        g_nregs++;
    }
    /* pass 2: value-range scan (>=8MB regions only) + mutual-pointer verify */
    uint32_t n = 0, ncand = 0, nmutual = 0;
    const long MAX_MS = 3000;
    const uint64_t MINREG = 0;                      /* scan ALL private rw regions (gold cell may be in a small one) */
    struct timespec t0, now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int timedout = 0;
    while (fgets(line, sizeof line, f)) {
        if (n >= cap || timedout) break;
        uint64_t s = 0, e = 0; char pmap[8];
        if (sscanf(line, "%lx-%lx %4s", &s, &e, pmap) < 2) continue;
        if (pmap[0] != 'r' || pmap[1] != 'w') continue;
        if (pmap[3] != 'p') continue;
        if (e - s < MINREG) continue;              /* skip small regions -> fast + GC-heap focused */
        uint64_t rs = s, re = e;
        if (lo && rs < lo) rs = lo;
        if (hi && re > hi) re = hi;
        if (re - rs < 2 * TEAM_PAD) continue;
        uintptr_t a0 = (uintptr_t)rs, a1 = (uintptr_t)re;
        uint64_t chunk = 0;
        for (uintptr_t a = a0; a + 4 <= a1; a += 4) {
            uint32_t v;
            memcpy(&v, (const void*)a, 4);
            int hit = (value_hi == 0) ? (v == value) : (v >= value && v <= value_hi);
            if (hit && (a & 7) == 0 &&
                ((uint64_t)a >= rs + TEAM_PAD) && ((uint64_t)a + TEAM_PAD <= re)) {
                ncand++;
                uint64_t c = (uint64_t)a;
                uint64_t enemy   = *(const uint64_t*)(c - 8);    /* enemyTeam */
                uint64_t goldchg = *(const uint64_t*)(c + 0x78);  /* GoldChanged */
                /* mutual link: enemy Team's enemyTeam field == c's Team base */
                int mutual = 0;
                uint64_t back = 0;
                if (enemy && s_in_rw(enemy + 0x58)) {             /* whole enemy Team mapped */
                    back = *(const uint64_t*)(enemy + 0x50);
                    if (back == c - 0x58) mutual = 1;
                }
                if (mutual) {
                    nmutual++;
                    uint32_t pop = *(const uint32_t*)(c - 0x18);
                    uint32_t mil = *(const uint32_t*)(c - 0x14);
                    uint32_t dir = *(const uint32_t*)(c - 0x10);
                    out[n++] = c;
                    sl_log("  teamCONFIRM[%u]=0x%llx pop=%u mil=%u dir=%u enemy=0x%llx back=0x%llx",
                           n - 1, (unsigned long long)c, pop, mil, dir,
                           (unsigned long long)enemy, (unsigned long long)back);
                    if (n >= cap) break;
                } else if (goldchg && s_in_rw(goldchg) && enemy && s_in_rw(enemy)) {
                    /* heuristic only: strong-ish but not mutually proven */
                    uint32_t pop = *(const uint32_t*)(c - 0x18);
                    uint32_t mil = *(const uint32_t*)(c - 0x14);
                    sl_log("  teamHEUR=0x%llx pop=%u mil=%u enemy=0x%llx gc=0x%llx (unconfirmed)",
                           (unsigned long long)c, pop, mil,
                           (unsigned long long)enemy, (unsigned long long)goldchg);
                }
            }
            if ((++chunk & 0x1FFFFF) == 0) {
                clock_gettime(CLOCK_MONOTONIC, &now);
                long el = (now.tv_sec - t0.tv_sec)*1000 + (now.tv_nsec - t0.tv_nsec)/1000000;
                sched_yield();                     /* let the GC / other threads progress */
                if (el > MAX_MS) { timedout = 1; break; }
            }
        }
        if (n >= cap || timedout) break;
    }
    fclose(f);
    if (timedout) sl_log("sl_scan_verify_team: time-capped at %ums", MAX_MS);
    sl_log("sl_scan_verify_team(%u..%u): cands=%u mutual=%u returned=%u timedout=%d",
           value, value_hi, ncand, nmutual, n, timedout);
    return (int)n;
}

/* ---- structural Team scan (value-INDEPENDENT) ----
 * Gold accumulates during battle, so a value-anchored scan misses. Instead find
 * Team bases B by their mutual enemyTeam link: B.enemyTeam==E and E.enemyTeam==B,
 * restricted to large private rw regions (the GC heap). All derefs are
 * bounds-checked; 3 s time cap. Returns each Team's gold cell (B+0x58).
 * Team layout: castle@0x18 population@0x40 military@0x44 direction@0x48
 *   enemyTeam@0x50 gold@0x58 GoldChanged@0xD0. */
#define ST_MAXREGS 1024
static struct { uint64_t s, e; } g_sr[ST_MAXREGS];
static uint32_t g_sr_n = 0;

static void s_sr_sort(void) {
    for (uint32_t i = 0; i < g_sr_n; i++)
        for (uint32_t j = i + 1; j < g_sr_n; j++)
            if (g_sr[j].s < g_sr[i].s) {
                uint64_t ts = g_sr[i].s, te = g_sr[i].e;
                g_sr[i].s = g_sr[j].s; g_sr[i].e = g_sr[j].e;
                g_sr[j].s = ts; g_sr[j].e = te;
            }
}
/* membership in sorted, non-overlapping intervals */
static int s_sr_in(uint64_t a) {
    uint32_t lo = 0, hi = g_sr_n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo + 1) / 2;
        if (g_sr[mid].s <= a) lo = mid; else hi = mid - 1;
    }
    if (lo >= g_sr_n) return 0;
    return (a >= g_sr[lo].s && a < g_sr[lo].e);
}

int sl_scan_team_struct(uint64_t* out, uint32_t cap, uint32_t min_region_mb) {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    g_sr_n = 0;
    uint64_t minbytes = (uint64_t)min_region_mb * 1024 * 1024;
    while (g_sr_n < ST_MAXREGS && fgets(line, sizeof line, f)) {
        uint64_t s = 0, e = 0; char pmap[8];
        if (sscanf(line, "%lx-%lx %4s", &s, &e, pmap) < 2) continue;
        if (pmap[0] != 'r' || pmap[1] != 'w') continue;
        if (pmap[3] != 'p') continue;
        if (e - s < minbytes) continue;
        g_sr[g_sr_n].s = s; g_sr[g_sr_n].e = e; g_sr_n++;
    }
    fclose(f);
    s_sr_sort();                       /* address order, for s_sr_in */

    /* scan the LARGEST regions first (GC heap holds the Team objects) */
    uint32_t order[ST_MAXREGS];
    for (uint32_t i = 0; i < g_sr_n; i++) order[i] = i;
    for (uint32_t i = 0; i < g_sr_n; i++)
        for (uint32_t j = i + 1; j < g_sr_n; j++)
            if ((g_sr[order[j]].e - g_sr[order[j]].s) > (g_sr[order[i]].e - g_sr[order[i]].s)) {
                uint32_t t = order[i]; order[i] = order[j]; order[j] = t;
            }

    uint32_t n = 0;
    const long MAX_MS = 3000;
    struct timespec t0, now;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int timedout = 0;
    uint64_t chunk = 0;
    for (uint32_t oi = 0; oi < g_sr_n; oi++) {
        uint32_t ri = order[oi];
        uint64_t rs = g_sr[ri].s, re = g_sr[ri].e;
        for (uintptr_t B = (uintptr_t)(rs & ~7ULL); B + 0xD8 <= (uintptr_t)re; B += 8) {
            uint64_t E = *(const uint64_t*)(B + 0x50);        /* enemyTeam */
            if (E == 0) continue;
            if (!s_sr_in(E + 0x58)) continue;                 /* enemy Team fully mapped */
            uint64_t back = *(const uint64_t*)(E + 0x50);     /* enemy's enemyTeam */
            if (back != B) continue;                           /* mutual link */
            if (E == B) continue;                               /* self-loop is not a distinct enemy Team */
            uint64_t castle  = *(const uint64_t*)(B + 0x18);
            uint64_t goldchg = *(const uint64_t*)(B + 0xD0);
            if (castle == 0 || goldchg == 0) continue;
            uint32_t pop  = *(const uint32_t*)(B + 0x40);
            uint32_t mil  = *(const uint32_t*)(B + 0x44);
            uint32_t dir  = *(const uint32_t*)(B + 0x48);
            uint32_t gold = *(const uint32_t*)(B + 0x58);
            /* sanity bounds: real Team fields are small; garbage has huge bit patterns */
            if (gold >= 5000000u || pop >= 100000u || mil >= 100000u) continue;
            out[n++] = B + 0x58;
            sl_log("  teamSTRUCT[%u] base=0x%llx goldcell=0x%llx gold=%u pop=%u mil=%u dir=%u enemy=0x%llx",
                   n - 1, (unsigned long long)B, (unsigned long long)(B + 0x58),
                   gold, pop, mil, dir, (unsigned long long)E);
            if (n >= cap) break;
            if ((++chunk & 0x1FFFFF) == 0) {
                clock_gettime(CLOCK_MONOTONIC, &now);
                long el = (now.tv_sec - t0.tv_sec)*1000 + (now.tv_nsec - t0.tv_nsec)/1000000;
                if (el > MAX_MS) { timedout = 1; break; }
            }
        }
        if (n >= cap || timedout) break;
    }
    if (timedout) sl_log("sl_scan_team_struct: time-capped at %ums", MAX_MS);
    sl_log("sl_scan_team_struct: found=%u (min_region=%uMB regions=%u) timedout=%d",
           n, min_region_mb, g_sr_n, timedout);
    return (int)n;
}

/* Log the largest private ANON rw regions (GC heap candidates). Read-only. */
int sl_maps_anon_log(uint32_t maxN) {
    /* Log the largest PRIVATE rw regions (GC heap = the biggest one(s)). */
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return -1;
    char line[512];
    struct { uint64_t s, e; } regs[512];
    uint32_t nr = 0;
    while (fgets(line, sizeof line, f) && nr < 512) {
        char pmap[8];
        uint64_t s = 0, e = 0;
        if (sscanf(line, "%lx-%lx %4s", &s, &e, pmap) < 2) continue;
        if (pmap[0] != 'r' || pmap[1] != 'w') continue;
        if (pmap[3] != 'p') continue; /* private only */
        regs[nr].s = s;
        regs[nr].e = e;
        nr++;
    }
    fclose(f);
    for (uint32_t i = 0; i < nr; i++)
        for (uint32_t j = i + 1; j < nr; j++)
            if ((regs[j].e - regs[j].s) > (regs[i].e - regs[i].s)) {
                uint64_t ts = regs[i].s, te = regs[i].e;
                regs[i].s = regs[j].s;
                regs[i].e = regs[j].e;
                regs[j].s = ts;
                regs[j].e = te;
            }
    uint32_t logged = 0;
    for (uint32_t i = 0; i < nr && logged < maxN; i++)
        sl_log("rwpriv[%u]=0x%llx-0x%llx (%llu MB)", i,
               (unsigned long long)regs[i].s, (unsigned long long)regs[i].e,
               (unsigned long long)((regs[i].e - regs[i].s) >> 20));
    sl_log("sl_maps_anon: %u private-rw regions, logged %u", nr, logged);
    return (int)nr;
}

/* Block the calling (worker) thread for ms milliseconds. Safe: no GC, no locks. */
int sl_sleep_ms(uint32_t ms) { usleep((useconds_t)ms * 1000u); return 0; }

/* ---- variant pick (see dispatch.c) ----
 * returns: number of int/ptr user args (0..6) if the method is fast-callable,
 *          -1 otherwise (float/double user args, too many args, or unknown layout
 *          → caller must use the safe il2cpp C-API path).
 */
int sl_pick_variant(const sl_method_t* m, int ret_kind) {
    (void)ret_kind;
    uint32_t kinds = m->kinds;
    int u = 0;
    for (int i = 0; i < m->nargs && i < 8; i++) {
        int k = (kinds >> (i * 3)) & 7;
        if (k == 3 || k == 4) return -1;   /* float/double user args → safe only */
        u++;
    }
    if (m->nargs > 8) return -1;
    int need = ((m->flags & 2) ? u + 2 : u + 1);
    if (need > 8) return -1;
    return u;
}

/* ---- live MethodInfo resolution (independent of the dat) ----
 * In this build the C API's Il2CppMethodPointer is a live Il2CppMethodInfo*:
 * the 24-byte il2cpp_runtime_invoke wrapper reads *(method+0x18) and
 * *(*(method+0x18)+0x12e), i.e. it treats `method` as a metadata struct,
 * NOT as a native body address. So the safe path must hand the runtime a
 * live MethodInfo* obtained from il2cpp_class_get_methods — not the dat's
 * native code_rva. Passing the code address made runtime_invoke spin. */

Il2CppClass* sl_cls_any(const char* cls_dot) {
    Il2CppClass* c = sl_cls_by_dot(cls_dot);
    if (c) { sl_log("cls_any: dat hit %s", cls_dot); return c; }
    sl_log("cls_any: dat miss %s, scanning images...", cls_dot);
    char buf[192];
    snprintf(buf, sizeof buf, "%s", cls_dot);
    char* dot = strrchr(buf, '.');
    const char* ns = 0, *nm;
    if (dot) { *dot = 0; ns = buf; nm = dot + 1; } else { nm = buf; ns = ""; }
    uint32_t n = 0;
    Il2CppAssembly** asms = sl_domain_get_assemblies(&n);
    if (!asms) return 0;
    for (uint32_t i = 0; i < n; i++) {
        Il2CppImage* im = sl_assembly_get_image(asms[i]);
        if (!im) continue;
        c = sl_class_from_name(im, ns, nm);
        if (c) { sl_log("cls_any: image hit %s (asm %u)", cls_dot, i); return c; }
    }
    sl_log("cls_any: not found in %u images: %s", n, cls_dot);
    return 0;
}

/* key = "Ns.Class$$Method" (or "Class$$Method"). want_params < 0 = first match. */
Il2CppMethodInfo* sl_methodinfo_find(const char* key, int32_t want_params) {
    const char* sep = strstr(key, "$$");
    if (!sep) return 0;
    char cls[192], mname[128];
    size_t cl = (size_t)(sep - key);
    if (cl == 0 || cl >= sizeof cls) return 0;
    memcpy(cls, key, cl); cls[cl] = 0;
    const char* mn = sep + 2;
    size_t ml = strlen(mn);
    if (ml == 0 || ml >= sizeof mname) return 0;
    memcpy(mname, mn, ml); mname[ml] = 0;

    Il2CppClass* c = sl_cls_any(cls);
    if (!c) { sl_log("methodinfo: class not found: %s", cls); return 0; }
    sl_log("methodinfo: getting methods of %s...", cls);
    uint32_t count = 0;
    Il2CppMethodInfo** ms = sl_class_get_methods(c, &count);
    sl_log("methodinfo: %s has %u methods", cls, count ? count : 0);
    if (!ms && !count) { sl_log("methodinfo: no method table for %s", cls); return 0; }
    for (uint32_t i = 0; i < count; i++) {
        const char* n = sl_method_get_name(ms[i]);
        if (!n || strcmp(n, mname) != 0) continue;
        if (want_params >= 0 && (int32_t)sl_method_get_param_count(ms[i]) != want_params) continue;
        sl_log("methodinfo: found %s.%s at %p", cls, mname, (void*)ms[i]);
        return ms[i];
    }
    sl_log("methodinfo: '%s' not in %s (%u methods)", mname, cls, count);
    return 0;
}
