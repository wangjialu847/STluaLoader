-- WIN1: one-shot structural Team hunt, read v1 of every candidate gold cell.
local c = il.scan_team_struct(16, 8)
if type(c) ~= 'table' or #c == 0 then
  il.log("WIN1: no team candidates (battle not active?)")
else
  il.log("WIN1 n="..#c)
  for i = 1, #c do
    local v = il.read(c[i], 'i32')
    il.log(string.format("WIN1 cand%d=0x%x v1=%s", i, c[i], tostring(v)))
  end
end
il.log("WIN1 done")
