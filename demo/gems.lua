-- gems.lua — S4 demo: hot-loaded from .../files/stlua/gems.lua
local log = stlua.log

-- safe path (il2cpp C-API): WelcomeToTheShopMessage$$GiveGems(amount) instance method, 0 user args
local ok = il.call(nil, "WelcomeToTheShopMessage$$GiveGems")
log("givegems safe ok=%s", tostring(ok))

-- fast path: register-direct (method must be in dat with minfo + int/ptr args)
local r = il.fast(nil, "WelcomeToTheShopMessage$$GiveGems")
log("givegems fast -> %s", tostring(r))

-- gems getter
local g = il.fast(nil, "GemController$$get_Gems")
log("gems = %s", tostring(g))
