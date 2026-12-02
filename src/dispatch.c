/* dispatch.c — native method invocation.
 *
 * Two paths:
 *  1) FAST: register-direct call of the generated il2cpp body.
 *     This build uses direct-RVA codegen: native body address == il2cpp_base + ScriptMethod.Address,
 *     and every body takes its own const MethodInfo* as the final argument.
 *     C arg placement matches AAPCS64 (int/ptr in x0-x7, float/double in s/d registers).
 *  2) SAFE: il2cpp_runtime_invoke_convert_args(base+code_rva, obj, raw_params, &exc)
 *     — full capability for any method (boxing handled by the runtime).
 *
 * kind encoding (matches generator): 0=void 1=i32 2=i64 3=float 4=double 5=ptr
 */
#include "stlua.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define V_VOID 0
#define V_I32  1
#define V_I64  2
#define V_F32  3
#define V_F64  4
#define V_PTR  5

/* ---- FAST path: fill the register array, call via a single 8-arg pointer type ----
 *
 * In AAPCS64 int/ptr args live in x0-x7 and extra passed-but-unused registers are
 * ignored by the callee. So we build void* a[8] = [this?, user..., minfo, 0, 0...]
 * and call through a fixed 8-arg function pointer typed only by the return kind.
 *
 * instance = 1 → C param order: (this, u1..un, minfo)
 * instance = 0 → C param order: (u1..un, minfo)
 * u = number of int/ptr user args (0..6). float/double user args are NOT supported
 * on the fast path → caller picks the safe path (sl_pick_variant returns -1).
 */
typedef void    (*p8_v)(void*,void*,void*,void*,void*,void*,void*,void*);
typedef void*   (*p8_p)(void*,void*,void*,void*,void*,void*,void*,void*);
typedef int32_t (*p8_i)(void*,void*,void*,void*,void*,void*,void*,void*);
typedef int64_t (*p8_l)(void*,void*,void*,void*,void*,void*,void*,void*);
typedef float   (*p8_f)(void*,void*,void*,void*,void*,void*,void*,void*);
typedef double  (*p8_d)(void*,void*,void*,void*,void*,void*,void*,void*);

int sl_fast_call(uintptr_t fn, void* obj, uint8_t instance, uintptr_t minfo,
                 int ret_kind, uint32_t u,
                 uint64_t iargs[8],
                 int32_t* r32, int64_t* r64, float* rf, double* rd, void** rptr) {
    void* a[8] = {0,0,0,0,0,0,0,0};
    int k = 0;
    if (instance) { a[k++] = obj; }
    for (uint32_t i = 0; i < u && i < 6; i++) a[k++] = (void*)iargs[i];
    a[k++] = (void*)minfo;
    /* remaining a[] already zero */

    switch (ret_kind) {
    case V_I32:  if (r32)  *r32  = ((p8_i)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    case V_I64:  if (r64)  *r64  = ((p8_l)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    case V_F32:  if (rf)   *rf   = ((p8_f)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    case V_F64:  if (rd)   *rd   = ((p8_d)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    case V_PTR:  if (rptr) *rptr = ((p8_p)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    default:     ((p8_v)fn)(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]); break;
    }
    return 0;
}

/* ---- SAFE path: il2cpp C API with caller-staged raw parameters ---- */
int sl_safe_call(uintptr_t code_rva, void* obj,
                 uint64_t iargs[], uint32_t ni,
                 float fargs[], uint32_t nf,
                 double dargs[], uint32_t nd,
                 int32_t* r32, int64_t* r64, float* rf, double* rd, void** rptr,
                 const char* tag) {
    uint32_t total = ni + nf + nd;
    if (total > 48) { sl_log("safe_call: too many args (%u)", total); return 1; }

    /* stage raw values: the C API wants one pointer per parameter, each pointing at the raw value */
    void** params = (void**)calloc(total + 1, sizeof(void*));
    if (!params) return 1;
    void* s_p[48]; float s_f[48]; double s_d[48];
    uint32_t k = 0;
    for (uint32_t i = 0; i < ni; i++) { s_p[i] = (void*)iargs[i]; params[k++] = &s_p[i]; }
    for (uint32_t i = 0; i < nf; i++) { s_f[i] = fargs[i];  params[k++] = &s_f[i]; }
    for (uint32_t i = 0; i < nd; i++) { s_d[i] = dargs[i];  params[k++] = &s_d[i]; }

    Il2CppException* exc = 0;
    /* method entry pointer = base + code_rva (direct-RVA codegen era) */
    bool ok = sl_runtime_invoke_convert_args((Il2CppMethodPointer)(sl_base.base + code_rva), obj, params, &exc);
    if (exc) {
        char* msg = sl_format_exception(exc);
        sl_log("safe_call %s: managed exception: %s", tag ? tag : "?", msg ? msg : "(unknown)");
    }
    free(params);
    if (!ok && !exc) { sl_log("safe_call %s: invoke failed", tag ? tag : "?"); return 1; }

    /* NOTE: the C API does not hand the managed return value back through out-params —
     * v1 returns success only; readback happens via the FAST path. */
    (void)r32; (void)r64; (void)rf; (void)rd; (void)rptr;
    return exc ? 1 : 0;
}
