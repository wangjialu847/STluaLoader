-- time-narrowing: gold is live and increasing. changed = c0 \ c1 holds the gold cell.
local c0 = il.scan(700, 512)
il.log("t0 scan(700)=" .. tostring(#c0))
il.sleep(4000)
local c1 = il.scan(700, 512)
il.log("t1 scan(700)=" .. tostring(#c1))
local s1 = {} for i=1,#c1 do s1[c1[i]] = 1 end
local changed = {}
for i=1,#c0 do if not s1[c0[i]] then table.insert(changed, c0[i]) end end
il.log("changed(c0\\c1)=" .. tostring(#changed) .. " candidate(s) (gold is among these)")
local lim = #changed > 12 and 12 or #changed
for i=1,lim do
    local v = il.read(changed[i], 'i32')
    il.log(string.format("  ch[%d]=0x%x now=%d", i, changed[i], v))
end
il.log("gold probe done")
