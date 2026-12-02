-- fastx probe: validate the explicit-arg FAST path plumbing on an unattached worker.
-- GC.SuppressFinalize(null) is a safe managed no-op; a clean return proves
--   lookup (sl_meth_find key-only) + minfo (base+rva) + sl_fast_call + return.
il.log("=== fastx probe ===")
il.log("il.base=0x" .. string.format("%x", il.base()))
local r1 = il.fastx(nil, "System.GC$$SuppressFinalize", 1, 0)
il.log("fastx GC.SuppressFinalize(null) -> " .. type(r1) .. " " .. tostring(r1))
local r2 = il.fastx(nil, "System.GC$$SuppressFinalize", 1, 0)
il.log("fastx GC.SuppressFinalize #2   -> " .. type(r2) .. " " .. tostring(r2))
il.log("fastx probe done (game alive = plumbing ok)")
