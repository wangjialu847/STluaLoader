-- attempt: win the level via the game's own test helper.
il.log("=== winlevel probe: before ===")
il.log("il.ping=" .. tostring(il.ping))
local r = il.fastx(nil, "StickWar.GameLoopTesting.BasicGameLoopTest$$DoStuffToWinLevel", 1, 0)
il.log("DoStuffToWinLevel ret=" .. tostring(r) .. " (reached after-call)")
il.log("=== winlevel probe: after ===")
