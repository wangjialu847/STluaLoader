/* bridge.c — cross-host shared function-pointer table (spec §七).
 *
 * Both language hosts implement one sl_bridge_t (defined in stlua.h). The
 * shared registry here maps "name -> owner + C thunk" so a Lua 5.4 mod can
 * call a function a LuaJIT mod registered (and vice versa) with no generic
 * void* soup: args/results are sl_bv_t (tagged values), thunks have one
 * fixed C signature.
 *
 *   void* thunk(void* ctx, sl_bv_t* args, int nargs) -> sl_br_cell*
 *   (the cell; its ->result is the return value, valid until the next
 *    invoke on the same cell)
 *
 * A host registers a SCRIPT function by capturing it in a persistent
 * host-level bridge state and wiring a cell:
 *     sl_br_cell* c = sl_br_cell_new();
 *     sl_br_cell_set(c, host_state, my_trampoline);
 *     sl_bridge_register("name", "lua", sl_br_cell_thunk(), c);
 * register_fn is fully wired (spec: reserved-but-usable).
 */
#include "stlua.h"
#include <string.h>
#include <stdlib.h>

sl_bridge_t sl_bridge_lua; /* impl in lua_reg.c */
sl_bridge_t sl_bridge_jit; /* impl in lua_jit_host.c */

typedef void* sl_br_thunk_t(void* ctx, sl_bv_t* args, int nargs);

typedef struct {
    char name[80];
    char owner[8];
    sl_br_thunk_t* fn;
    void* ctx;
} sl_br_entry_t;

#define BR_MAX 128
static sl_br_entry_t g_regs[BR_MAX];
static int g_nregs = 0;

void sl_bridge_init(void) {
    sl_bridge_lua.name = "lua";
    sl_bridge_jit.name = "jit";
    sl_bridge_jit.enabled = 0; /* set by sl_jit_init when a LuaJIT build links */
    sl_bridge_lua.enabled = 1;
}

int sl_bridge_count(void) { return 2; }

sl_bridge_t* sl_bridge_get(const char* lang) {
    if (!lang) return 0;
    if (strcmp(lang, "lua") == 0) return &sl_bridge_lua;
    if (strcmp(lang, "jit") == 0) return &sl_bridge_jit;
    return 0;
}

int sl_bridge_register(const char* name, const char* owner, void* fn, void* ctx) {
    if (!name || !fn) return -1;
    for (int i = 0; i < g_nregs; i++) {
        if (strcmp(g_regs[i].name, name) == 0) {
            if (owner) snprintf(g_regs[i].owner, sizeof g_regs[i].owner, "%s", owner);
            g_regs[i].fn = (sl_br_thunk_t*)fn;
            g_regs[i].ctx = ctx;
            sl_log("bridge: re-registered '%s' (owner=%s)", name, owner);
            return 0;
        }
    }
    if (g_nregs >= BR_MAX) { sl_log("bridge: registry full, rejected '%s'", name); return -1; }
    snprintf(g_regs[g_nregs].name, sizeof g_regs[0].name, "%s", name);
    snprintf(g_regs[g_nregs].owner, sizeof g_regs[0].owner, "%s", owner ? owner : "?");
    g_regs[g_nregs].fn = (sl_br_thunk_t*)fn;
    g_regs[g_nregs].ctx = ctx;
    sl_log("bridge: registered '%s' (owner=%s)", name, owner ? owner : "?");
    g_nregs++;
    return 0;
}

/* returns the cell (->result = value, ->has_result), NULL = name unknown */
void* sl_bridge_invoke(const char* name, sl_bv_t* args, int nargs) {
    if (!name) return 0;
    for (int i = 0; i < g_nregs; i++) {
        if (strcmp(g_regs[i].name, name) != 0) continue;
        sl_br_cell* c = (sl_br_cell*)g_regs[i].fn(g_regs[i].ctx, args, nargs);
        sl_log("bridge: invoke '%s' args=%d -> %s", name, nargs, (c && c->has_result) ? "ok" : "nil");
        return c;
    }
    sl_log("bridge: '%s' not registered", name);
    return 0;
}

int sl_bridge_list(char* out, int cap) {
    char* p = out;
    size_t left = cap > 0 ? (size_t)cap : 0;
    if (left) *p = 0;
    for (int i = 0; i < g_nregs && left > 1; i++) {
        int n = snprintf(p, left, "%s%s=%s", i ? " " : "", g_regs[i].name, g_regs[i].owner);
        if (n < 0) break;
        if ((size_t)n >= left) break;
        p += n; left -= (size_t)n;
    }
    return g_nregs;
}

/* ---- cell factory (both hosts use it to register script functions) ---- */
sl_br_cell* sl_br_cell_new(void) {
    sl_br_cell* c = (sl_br_cell*)calloc(1, sizeof(sl_br_cell));
    return c;
}

void sl_br_cell_set(sl_br_cell* c, void* host,
                    void (*invoke)(void* host, sl_bv_t* args, int nargs, sl_bv_t* out)) {
    if (!c) return;
    c->host = host;
    c->invoke = invoke;
    c->has_result = 0;
    c->result.type = 0;
    c->result.i = 0;
}

/* the shared thunk; cell->result holds the value afterwards */
static void* thunk(void* ctx, sl_bv_t* args, int nargs) {
    sl_br_cell* c = (sl_br_cell*)ctx;
    if (!c) return 0;
    c->has_result = 0;
    memset(&c->result, 0, sizeof c->result);
    if (c->invoke) c->invoke(c->host, args, nargs, &c->result);
    return c;
}

void* sl_br_cell_thunk(void) {
    return (void*)thunk;
}
