-- diag.lua — probe how far the runtime metadata path gets now that TLS shows
-- our thread registered. One-shot; if it hangs, the log shows the last line.
local log = il.log
log("=== diag.lua ===")

-- 1) class resolution: sl_cls_find -> domain_get_assemblies + class_from_name
local c = il.cls("Assembly-CSharp", "UnityEngine.Time")
log("il.cls UnityEngine.Time -> " .. tostring(c))

-- 2) static field read: class_get_field_from_name + class_get_static_field_data
local id = il.static_get("UnityEngine.Application", "identifier", "ptr")
log("il.static_get Application.identifier -> " .. tostring(id))

-- 3) full managed call: runtime_invoke via live MethodInfo
local c1 = il.call(nil, "System.Environment$$get_TickCount")
log("il.call get_TickCount -> " .. tostring(c1))

log("=== diag done ===")
