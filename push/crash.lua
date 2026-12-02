-- crash.lua — load this and the game force-quits (闪退).
-- Pure Lua: il.read(1, "i32") dereferences unmapped address 0x1 -> SIGSEGV
-- in the stlua worker pthread -> the whole game process dies.
il.log("=== crash.lua ===")
il.log("intentional segfault: il.read(1,\"i32\") -> *(int32_t*)0x1")
il.read(1, "i32")
il.log("UNREACHABLE: this line never runs (we just segfaulted)")
