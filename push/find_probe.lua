-- find probe: test gc_foreach_heap crash-safety on the unattached worker.
-- A returned count (even 0) means the full heap walk survived; "class not
-- found" means the name didn't resolve (walk did NOT run).
il.log("=== find probe ===")
local a = il.find("StickWar.Game.GameController_", 8)
if type(a) == "table" then
  il.log("find GameController -> n=" .. #a)
  for i = 1, #a do il.log("  inst[" .. i .. "] = 0x" .. string.format("%x", a[i])) end
else
  il.log("find GameController -> " .. tostring(a))
end
local b = il.find("System.String", 4)
if type(b) == "table" then
  il.log("find System.String -> n=" .. #b)
  for i = 1, #b do il.log("  str[" .. i .. "] = 0x" .. string.format("%x", b[i])) end
else
  il.log("find System.String -> " .. tostring(b))
end
il.log("find probe done (game alive = gc_foreach_heap safe)")
