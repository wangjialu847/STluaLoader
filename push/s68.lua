-- S68: crash-safe Team-gold locator (v27). Scan value 68 + Team layout filter in one C pass.
-- Reports verified Team gold cells only. NO write here.
local b = il.base()
il.log("S68 base=0x"..string.lower(string.format("%x", b)).." ping="..tostring(il.ping()))
local c = il.scan_team(68)
if type(c) ~= 'table' then
  il.log("S68 scan_team ERR: "..tostring(c))
else
  il.log("S68 n="..#c)
  for i = 1, #c do
    il.log("S68 cell"..i.."=0x"..string.lower(string.format("%x", c[i])))
  end
end
il.log("S68 done")
