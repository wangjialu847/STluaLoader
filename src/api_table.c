/* api_table.c — bind the il2cpp C API via dlsym on the already-mapped libil2cpp.so.
 * Every name below is verified present in the build's 229-export table.
 */
#include "stlua.h"
#include <dlfcn.h>
#include <string.h>
#include <pthread.h>

Il2CppDomain* (*_domain_get)(void);
Il2CppAssembly** (*_domain_get_assemblies)(uint32_t*);
Il2CppAssembly* (*_get_corlib)(void);
Il2CppImage* (*_assembly_get_image)(Il2CppAssembly*);
const char* (*_image_get_name)(Il2CppImage*);
uint32_t (*_image_get_class_count)(Il2CppImage*);
Il2CppClass* (*_image_get_class)(Il2CppImage*, uint32_t);
Il2CppClass* (*_class_from_name)(Il2CppImage*, const char*, const char*);
const char* (*_class_get_name)(Il2CppClass*);
const char* (*_class_get_namespace)(Il2CppClass*);
uint32_t (*_class_get_flags)(Il2CppClass*);
Il2CppMethodInfo** (*_class_get_methods)(Il2CppClass*, uint32_t*);
const char* (*_method_get_name)(Il2CppMethodInfo*);
uint32_t (*_method_get_param_count)(Il2CppMethodInfo*);
int (*_method_is_instance)(Il2CppMethodInfo*);
Il2CppClass* (*_method_get_class)(Il2CppMethodInfo*);
Il2CppFieldInfo* (*_class_get_field_from_name)(Il2CppClass*, const char*);
Il2CppFieldInfo** (*_class_get_fields)(Il2CppClass*, uint32_t*);
const char* (*_field_get_name)(Il2CppFieldInfo*);
uint32_t (*_field_get_flags)(Il2CppFieldInfo*);
void* (*_class_get_static_field_data)(Il2CppClass*, Il2CppFieldInfo*);
Il2CppClass* (*_object_get_class)(Il2CppObject*);
bool (*_runtime_invoke)(Il2CppMethodPointer, void*, void**, Il2CppException**);
bool (*_runtime_invoke_convert_args)(Il2CppMethodPointer, void*, void**, Il2CppException**);
char* (*_format_exception)(Il2CppException*);
Il2CppArray* (*_array_new)(Il2CppClass*, int32_t);
uint32_t (*_array_length)(Il2CppArray*);
uint32_t (*_array_element_size)(Il2CppClass*);
Il2CppClass* (*_array_class_get)(Il2CppClass*, int32_t);
uint32_t (*_array_object_header_size)(void);
uint32_t (*_offset_of_array_length_in_array_object_header)(void);
uint32_t (*_offset_of_array_bounds_in_array_object_header)(void);
Il2CppObject* (*_object_new)(Il2CppClass*);
Il2CppString* (*_string_new)(const char*);
Il2CppString* (*_string_new_len)(const char*, il2cpp_size_t);
const char* (*_string_chars)(Il2CppString*);
uint32_t (*_string_length)(Il2CppString*);
uint32_t (*_gchandle_new)(Il2CppObject*, bool);
Il2CppObject* (*_gchandle_get_target)(uint32_t);
bool (*_thread_attach)(void);
bool (*_thread_detach)(void);
void (*_gc_foreach_heap)(void (*)(void*, void*, void*), void*);
void (*_free)(void*);
Il2CppObject* (*_value_box)(Il2CppClass*, void*, void*);

static int rd(const char* nm, void** dst) {
    void* p = dlsym(sl_base.dl_handle, nm);
    if (!p) { sl_log("dlsym missing: %s", nm); return 1; }
    *dst = p;
    return 0;
}

int sl_bind_api(void) {
    if (rd("il2cpp_domain_get", (void**)&_domain_get)) return 1;
    if (rd("il2cpp_domain_get_assemblies", (void**)&_domain_get_assemblies)) return 1;
    if (rd("il2cpp_get_corlib", (void**)&_get_corlib)) return 1;
    if (rd("il2cpp_assembly_get_image", (void**)&_assembly_get_image)) return 1;
    if (rd("il2cpp_image_get_name", (void**)&_image_get_name)) return 1;
    if (rd("il2cpp_image_get_class_count", (void**)&_image_get_class_count)) return 1;
    if (rd("il2cpp_image_get_class", (void**)&_image_get_class)) return 1;
    if (rd("il2cpp_class_from_name", (void**)&_class_from_name)) return 1;
    if (rd("il2cpp_class_get_name", (void**)&_class_get_name)) return 1;
    if (rd("il2cpp_class_get_namespace", (void**)&_class_get_namespace)) return 1;
    if (rd("il2cpp_class_get_flags", (void**)&_class_get_flags)) return 1;
    if (rd("il2cpp_class_get_methods", (void**)&_class_get_methods)) return 1;
    if (rd("il2cpp_method_get_name", (void**)&_method_get_name)) return 1;
    if (rd("il2cpp_method_get_param_count", (void**)&_method_get_param_count)) return 1;
    if (rd("il2cpp_method_is_instance", (void**)&_method_is_instance)) return 1;
    if (rd("il2cpp_method_get_class", (void**)&_method_get_class)) return 1;
    if (rd("il2cpp_class_get_field_from_name", (void**)&_class_get_field_from_name)) return 1;
    if (rd("il2cpp_class_get_fields", (void**)&_class_get_fields)) return 1;
    if (rd("il2cpp_field_get_name", (void**)&_field_get_name)) return 1;
    if (rd("il2cpp_field_get_flags", (void**)&_field_get_flags)) return 1;
    if (rd("il2cpp_class_get_static_field_data", (void**)&_class_get_static_field_data)) return 1;
    if (rd("il2cpp_object_get_class", (void**)&_object_get_class)) return 1;
    if (rd("il2cpp_runtime_invoke", (void**)&_runtime_invoke)) return 1;
    if (rd("il2cpp_runtime_invoke_convert_args", (void**)&_runtime_invoke_convert_args)) return 1;
    if (rd("il2cpp_format_exception", (void**)&_format_exception)) return 1;
    if (rd("il2cpp_array_new", (void**)&_array_new)) return 1;
    if (rd("il2cpp_array_length", (void**)&_array_length)) return 1;
    if (rd("il2cpp_array_element_size", (void**)&_array_element_size)) return 1;
    if (rd("il2cpp_array_class_get", (void**)&_array_class_get)) return 1;
    if (rd("il2cpp_array_object_header_size", (void**)&_array_object_header_size)) return 1;
    if (rd("il2cpp_offset_of_array_length_in_array_object_header", (void**)&_offset_of_array_length_in_array_object_header)) return 1;
    if (rd("il2cpp_offset_of_array_bounds_in_array_object_header", (void**)&_offset_of_array_bounds_in_array_object_header)) return 1;
    if (rd("il2cpp_object_new", (void**)&_object_new)) return 1;
    if (rd("il2cpp_string_new", (void**)&_string_new)) return 1;
    if (rd("il2cpp_string_new_len", (void**)&_string_new_len)) return 1;
    if (rd("il2cpp_string_chars", (void**)&_string_chars)) return 1;
    if (rd("il2cpp_string_length", (void**)&_string_length)) return 1;
    if (rd("il2cpp_gchandle_new", (void**)&_gchandle_new)) return 1;
    if (rd("il2cpp_gchandle_get_target", (void**)&_gchandle_get_target)) return 1;
    if (rd("il2cpp_thread_attach", (void**)&_thread_attach)) return 1;
    if (rd("il2cpp_thread_detach", (void**)&_thread_detach)) return 1;
    if (rd("il2cpp_gc_foreach_heap", (void**)&_gc_foreach_heap)) return 1;
    if (rd("il2cpp_free", (void**)&_free)) return 1;
    if (rd("il2cpp_value_box", (void**)&_value_box)) return 1;
    sl_log("il2cpp C API bound: 46 functions resolved");
    return 0;
}

/* ---- thin wrappers the rest of the tree uses ---- */
Il2CppDomain* sl_domain_get(void){ return _domain_get(); }
Il2CppAssembly** sl_domain_get_assemblies(uint32_t* n){ return _domain_get_assemblies(n); }
Il2CppAssembly* sl_get_corlib(void){ return _get_corlib(); }
Il2CppImage* sl_assembly_get_image(Il2CppAssembly* a){ return _assembly_get_image(a); }
const char* sl_image_get_name(Il2CppImage* i){ return _image_get_name(i); }
uint32_t sl_image_get_class_count(Il2CppImage* i){ return _image_get_class_count(i); }
Il2CppClass* sl_image_get_class(Il2CppImage* i, uint32_t idx){ return _image_get_class(i, idx); }
Il2CppClass* sl_class_from_name(Il2CppImage* i, const char* ns, const char* nm){ return _class_from_name(i, ns, nm); }
const char* sl_class_get_name(Il2CppClass* c){ return _class_get_name(c); }
const char* sl_class_get_namespace(Il2CppClass* c){ return _class_get_namespace(c); }
uint32_t sl_class_get_flags(Il2CppClass* c){ return _class_get_flags(c); }
Il2CppMethodInfo** sl_class_get_methods(Il2CppClass* c, uint32_t* n){ return _class_get_methods(c, n); }
const char* sl_method_get_name(Il2CppMethodInfo* m){ return _method_get_name(m); }
uint32_t sl_method_get_param_count(Il2CppMethodInfo* m){ return _method_get_param_count(m); }
int sl_method_is_instance(Il2CppMethodInfo* m){ return _method_is_instance(m); }
Il2CppClass* sl_method_get_class(Il2CppMethodInfo* m){ return _method_get_class(m); }
Il2CppFieldInfo* sl_class_get_field_from_name(Il2CppClass* c, const char* nm){ return _class_get_field_from_name(c, nm); }
Il2CppFieldInfo** sl_class_get_fields(Il2CppClass* c, uint32_t* n){ return _class_get_fields(c, n); }
const char* sl_field_get_name(Il2CppFieldInfo* f){ return _field_get_name(f); }
uint32_t sl_field_get_flags(Il2CppFieldInfo* f){ return _field_get_flags(f); }
void* sl_class_get_static_field_data(Il2CppClass* c, Il2CppFieldInfo* f){ return _class_get_static_field_data(c, f); }
Il2CppClass* sl_object_get_class(Il2CppObject* o){ return _object_get_class(o); }
bool sl_runtime_invoke(Il2CppMethodPointer m, void* o, void** p, Il2CppException** e){ return _runtime_invoke(m, o, p, e); }
bool sl_runtime_invoke_convert_args(Il2CppMethodPointer m, void* o, void** p, Il2CppException** e){ return _runtime_invoke_convert_args(m, o, p, e); }
char* sl_format_exception(Il2CppException* e){ return _format_exception(e); }
Il2CppArray* sl_array_new(Il2CppClass* c, int32_t l){ return _array_new(c, l); }
uint32_t sl_array_length(Il2CppArray* a){ return _array_length(a); }
uint32_t sl_array_element_size(Il2CppClass* c){ return _array_element_size(c); }
Il2CppClass* sl_array_class_get(Il2CppClass* c, int32_t r){ return _array_class_get(c, r); }
uint32_t sl_array_object_header_size(void){ return _array_object_header_size(); }
uint32_t sl_offset_of_array_length_in_array_object_header(void){ return _offset_of_array_length_in_array_object_header(); }
uint32_t sl_offset_of_array_bounds_in_array_object_header(void){ return _offset_of_array_bounds_in_array_object_header(); }
Il2CppObject* sl_object_new(Il2CppClass* c){ return _object_new(c); }
Il2CppString* sl_string_new(const char* s){ return _string_new(s); }
Il2CppString* sl_string_new_len(const char* s, il2cpp_size_t l){ return _string_new_len(s, l); }
const char* sl_string_chars(Il2CppString* s){ return _string_chars(s); }
uint32_t sl_string_length(Il2CppString* s){ return _string_length(s); }
uint32_t sl_gchandle_new(Il2CppObject* o, bool crit){ return _gchandle_new(o, crit); }
Il2CppObject* sl_gchandle_get_target(uint32_t h){ return _gchandle_get_target(h); }
bool sl_thread_attach(void){ return _thread_attach(); }
bool sl_thread_detach(void){ return _thread_detach(); }
void sl_diag_attach_probe(void) {
    sl_log("diag: _thread_attach=%p _thread_detach=%p _runtime_invoke=%p _string_new=%p",
           (void*)_thread_attach, (void*)_thread_detach, (void*)_runtime_invoke, (void*)_string_new);
    if (_thread_attach) {
        bool r1 = _thread_attach();
        sl_log("diag: attach()#1 -> %d", r1);
        bool r2 = _thread_attach();
        sl_log("diag: attach()#2 -> %d", r2);
        /* TLS registration probe: key = **((base+0x1ceb1d0)) */
        if (sl_base.base) {
            uint64_t* pptr = (uint64_t*)(*(uint64_t*)(sl_base.base + 0x1ceb1d0));
            if (pptr) {
                uint32_t key = *(uint32_t*)pptr;
                void* reg = pthread_getspecific((pthread_key_t)key);
                sl_log("diag: tls P=%p key=0x%x registered=%p", (void*)pptr, key, reg);
            } else {
                sl_log("diag: tls P=NULL (global not yet set)");
            }
        }
        Il2CppString* s = _string_new ? _string_new("stlua_probe") : 0;
        sl_log("diag: string_new(%s) -> %p chars=%s", s ? "ok" : "NULL", (void*)s,
               (s && _string_chars) ? _string_chars(s) : "(none)");
    }
}
void sl_diag_runtime(void) {
    sl_log("diag[rt]: start");
    if (!_domain_get) { sl_log("diag[rt]: _domain_get unbound"); return; }
    Il2CppDomain* dom = _domain_get();
    sl_log("diag[rt]: domain_get -> %p", (void*)dom);
    if (!dom) return;

    uint32_t n = 0;
    Il2CppAssembly** asms = _domain_get_assemblies ? _domain_get_assemblies(&n) : 0;
    sl_log("diag[rt]: domain_get_assemblies -> %p count=%u", (void*)asms, n);
    if (!asms || n == 0) return;

    Il2CppImage* img = _assembly_get_image(asms[0]);
    sl_log("diag[rt]: assembly_get_image[0] -> %p", (void*)img);
    if (!img) return;
    const char* iname = _image_get_name(img);
    sl_log("diag[rt]: image_get_name[0] -> %s", iname ? iname : "(null)");

    Il2CppAssembly* cl = _get_corlib ? _get_corlib() : 0;
    sl_log("diag[rt]: get_corlib -> %p", (void*)cl);
    Il2CppImage* ci = (cl && _assembly_get_image) ? _assembly_get_image(cl) : 0;
    sl_log("diag[rt]: corlib image -> %p", (void*)ci);

    Il2CppClass* c = (ci && _class_from_name) ? _class_from_name(ci, "System", "Int32") : 0;
    sl_log("diag[rt]: class_from_name(System.Int32) -> %p", (void*)c);
    if (!c) return;

    const char* cn = _class_get_name(c);
    sl_log("diag[rt]: class_get_name -> %s", cn ? cn : "(null)");

    uint32_t mc = 0;
    Il2CppMethodInfo** ms = _class_get_methods(c, &mc);
    sl_log("diag[rt]: class_get_methods -> %p count=%u", (void*)ms, mc);

    sl_log("diag[rt]: RUNTIME CHAIN OK");
}
void sl_gc_foreach_heap(void (*cb)(void*, void*, void*), void* ctx){ _gc_foreach_heap(cb, ctx); }
void sl_free(void* p){ _free(p); }
Il2CppObject* sl_value_box(Il2CppClass* t, void* v, void* boxed){ return _value_box(t, v, boxed); }
