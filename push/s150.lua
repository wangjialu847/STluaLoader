-- S150: range scan [150,230] + Team mutual verify (v31, GC-heap-only, yielded, no freeze).
local c = il.scan_team(150, 230)
if type(c) ~= 'table' then
  il.log("S150 ERR: "..tostring(c))
else
  il.log("S150 n="..#c)
  for i = 1, #c do
    local a = c[i]
    local g = il.read(a, 'i32')
    il.log("S150 cell"..i.."=0x"..string.lower(string.format("%x", a)).." gold_now="..tostring(g))
  end
end
il.log("S150 done")
