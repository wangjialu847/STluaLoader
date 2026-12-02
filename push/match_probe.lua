-- matching test: System.AppDomain_ is guaranteed to have exactly one live
-- instance (the current domain). n>=1 proves gc_foreach_heap class matching
-- works; n=0 would indicate a visitor-ABI/ctx bug.
il.log("=== matching test ===")
il.log("il.base=0x" .. string.format("%x", il.base()))
local a = il.find("System.AppDomain_", 4)
if type(a) == "table" then
  il.log("find System.AppDomain_ -> n=" .. #a)
  for i = 1, #a do il.log("  appdomain[" .. i .. "] = 0x" .. string.format("%x", a[i])) end
else
  il.log("find System.AppDomain_ -> " .. tostring(a))
end
for _, c in ipairs({ "UnityEngine.Camera_", "UnityEngine.SceneManagement.Scene_", "UnityEngine.Application_" }) do
  local r = il.find(c, 4)
  if type(r) == "table" then il.log("find " .. c .. " -> n=" .. #r)
  else il.log("find " .. c .. " -> " .. tostring(r)) end
end
il.log("=== matching test done ===")
