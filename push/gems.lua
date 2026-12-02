-- gems.lua v6 — CLEAN demo. Uses only non-blocking il2cpp C API calls from the
-- detached worker thread. string_new (managed string allocation) is proven to
-- work without a domain thread; full runtime_invoke is blocked (see stlua.log
-- granular lines from the diagnostic build).
local log = il.log
log("=== gems.lua v6 ===")
log("il.ping=" .. tostring(il.ping()))
log(string.format("il.base=0x%x", il.base()))

-- real managed-runtime interaction from our thread: allocate a System.String.
local s1 = il.str("stickwar-stlua hello")
log("il.str #1 -> managed string ptr=" .. tostring(s1))
local s2 = il.str("run gems.lua ok")
log("il.str #2 -> managed string ptr=" .. tostring(s2))

log("run gems.lua ok")
