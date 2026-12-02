-- SAFE static game-code call: Interpolate.Identity (no args, void).
-- Proves Lua -> fastx -> static game method (not just BCL).
il.log("=== static game call test (safe) ===")
local r1 = il.fastx(nil, "StickWar.Game.Animation.Interpolate$$Identity", 0)
il.log("Interpolate.Identity ret=" .. tostring(r1))
il.log("il.ping=" .. tostring(il.ping))
il.log("=== safe static call done; game should be alive ===")
