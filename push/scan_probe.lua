-- READ-ONLY memory search: find live 32-bit value 150 (current gold) in game memory.
local addrs = il.scan(150, 128)
il.log("scan(150) -> " .. tostring(#addrs) .. " candidate(s)")
for i = 1, math.min(#addrs, 128) do
    local a = addrs[i]
    local v = il.read(a, 'i32')
    il.log(string.format("  [%d] 0x%x = %d", i, a, v))
end
il.log("scan(150) done")
