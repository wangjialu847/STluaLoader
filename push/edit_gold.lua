-- REAL GAME DATA EDIT: find live 32-bit value 25 (user-set gold), write 999999.
-- v23: sl_scan_u32 is time-capped (1.5s) + private-only, so the event thread
-- never wedges. C side logs up to 12 candidate addresses.
local c = il.scan(25, 128)
il.log("scan(25) count=" .. tostring(#c))
-- write 999999 to every candidate (gold cell is among them).
local ok = 0
for i = 1, #c do
    if il.write(c[i], 999999, 'i32') then ok = ok + 1 end
end
il.log("wrote 999999 to " .. ok .. "/" .. tostring(#c) .. " candidate(s)")
il.log("gold edit probe done")
