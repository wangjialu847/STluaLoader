-- load_test.lua — minimal boot test: proves the loader executed our mod.
-- Expects a single log line "LOAD_TEST_OK ping=1" in stlua.log when the
-- il2cpp C API is bound and the fast path is live.
if not il then error('il not registered — reflection layer missing') end
il.log('LOAD_TEST_OK ping=%s', tostring(il.ping))
