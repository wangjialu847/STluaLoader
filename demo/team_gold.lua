-- team_gold.lua — heap-scan instances + fast getter readback
local log = stlua.log

local addrs, hnd = il.find("Team", 16)
if type(addrs) ~= "table" or #addrs == 0 then
    log("Team: no live instances on heap (%s)", tostring(addrs))
    return
end
log("Team instances: %d (first = 0x%x)", #addrs, addrs[1])
for i = 1, math.min(3, #addrs) do
    local gold = il.fast(addrs[i], "Team$$get_Gold")
    log("Team[%d].Gold = %s", i, tostring(gold))
end
