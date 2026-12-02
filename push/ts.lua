-- TS: structural Team locator (v29). Value-independent: finds Team by the
-- mutual enemyTeam link, then reads the live gold. No write here.
local b = il.base()
il.log("TS base=0x"..string.lower(string.format("%x", b)).." ping="..tostring(il.ping()))
local c = il.scan_team_struct()
if type(c) ~= 'table' then
  il.log("TS struct ERR: "..tostring(c))
else
  il.log("TS n="..#c)
  for i = 1, #c do
    il.log("TS goldcell"..i.."=0x"..string.lower(string.format("%x", c[i])))
  end
end
il.log("TS done")
