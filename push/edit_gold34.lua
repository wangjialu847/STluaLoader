-- REAL GAME DATA EDIT: find live 32-bit value 34 (current gold), write 999999.
local c = il.scan(34, 128)
il.log("scan(34) count=" .. tostring(#c))
local ok = 0
for i = 1, #c do
    if il.write(c[i], 999999, 'i32') then ok = ok + 1 end
end
il.log("wrote 999999 to " .. ok .. "/" .. tostring(#c) .. " candidate(s)")
il.log("gold edit probe done")
