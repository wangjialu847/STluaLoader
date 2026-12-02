-- READ-ONLY: find live 32-bit value 500 (current gold) in game memory.
-- C side logs up to 48 addresses + total count. No per-address reads (safe).
local addrs = il.scan(500, 64)
il.log("scan(500) lua-table count=" .. tostring(#addrs))
il.log("scan(500) done (read-only, safe)")
