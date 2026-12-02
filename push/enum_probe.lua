-- enum probe: which game classes have live instances (v18 safe find)?
il.log("=== enum probe ===")
il.log("il.base=0x" .. string.format("%x", il.base()))
local classes = {
  "StickWar.Game.GameController_",
  "StickWar.Game.UserInterface_",
  "StickWar.Achievements.AchievementsData_",
  "StickWar.CloudSync.Distributed.DistributedByDeviceIdCounter_",
  "StickWar.Analytics.StickWarAnalytics_",
  "StickWar.UserInterface.LoadingScreen_",
  "StickWar.Advertisements.AdvertisementManager_",
}
for _, c in ipairs(classes) do
  local r = il.find(c, 8)
  if type(r) == "table" then
    local line = "find " .. c .. " -> n=" .. #r
    for i = 1, math.min(4, #r) do line = line .. " 0x" .. string.format("%x", r[i]) end
    il.log(line)
  else
    il.log("find " .. c .. " -> " .. tostring(r))
  end
end
il.log("=== enum probe done ===")
