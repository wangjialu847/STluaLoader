/* luajit_rename.h — symbol-isolation layer for linking LuaJIT next to Lua 5.4
 * in one .so (spec §一.2).
 *
 * Both runtimes export the standard `lua_*` public C symbols. If both static
 * libraries land in libstlua.so, the linker resolves each lua_* to ONE
 * archive member and the other runtime is silently wrong. The spec-mandated
 * fix: build the LuaJIT 2.1 static library with
 *     -include luajit_rename.h -fvisibility=hidden
 * so every public entry point the LuaJIT build references is renamed to
 * luaJIT_* / luaJITL_* / luaJITopen_* at the same time (the defines apply to
 * the LuaJIT internals too, keeping them self-consistent), and it exports
 * nothing else (hidden visibility).
 *
 * Our host code includes this header before the LuaJIT headers; all our
 * calls go through the plain names and map onto the renamed symbols.
 */
#ifndef LUAJIT_RENAME_H
#define LUAJIT_RENAME_H

/* ---- core C API (lua.h) ---- */
#define lua_newstate          luaJIT_newstate
#define lua_close             luaJIT_close
#define lua_pcall             luaJIT_pcall
#define lua_pcallk            luaJIT_pcallk
#define lua_resume            luaJIT_resume
#define lua_load              luaJIT_load
#define lua_dump              luaJIT_dump
#define lua_getstack          luaJIT_getstack
#define lua_getinfo           luaJIT_getinfo
#define lua_sethook           luaJIT_sethook
#define lua_gethook           luaJIT_gethook
#define lua_gethookmask       luaJIT_gethookmask
#define lua_gethookcount      luaJIT_gethookcount
#define lua_setjmp            luaJIT_setjmp
#define lua_getthread         luaJIT_getthread
#define lua_arith             luaJIT_arith
#define lua_objlen            luaJIT_objlen
#define lua_rawequal          luaJIT_rawequal
#define lua_lessthan          luaJIT_lessthan
#define lua_toboolean         luaJIT_toboolean
#define lua_tonumber          luaJIT_tonumber
#define lua_tointeger         luaJIT_tointeger
#define lua_tointegerx        luaJIT_tointegerx
#define lua_tonumberx         luaJIT_tonumberx
#define lua_tolstring         luaJIT_tolstring
#define lua_tocfunction       luaJIT_tocfunction
#define lua_touserdata        luaJIT_touserdata
#define lua_tothread          luaJIT_tothread
#define lua_rawgeti           luaJIT_rawgeti
#define lua_rawseti           luaJIT_rawseti
#define lua_rawget            luaJIT_rawget
#define lua_rawset            luaJIT_rawset
#define lua_rawlen            luaJIT_rawlen
#define lua_newtable          luaJIT_newtable
#define lua_next              luaJIT_next
#define lua_getmetatable      luaJIT_getmetatable
#define lua_setmetatable      luaJIT_setmetatable
#define lua_gettable          luaJIT_gettable
#define lua_settable          luaJIT_settable
#define lua_getfield          luaJIT_getfield
#define lua_setfield          luaJIT_setfield
#define lua_geti              luaJIT_geti
#define lua_seti              luaJIT_seti
#define lua_getuservalue      luaJIT_getuservalue
#define lua_createtable      luaJIT_createtable
#define lua_pushnil           luaJIT_pushnil
#define lua_pushboolean       luaJIT_pushboolean
#define lua_pushnumber        luaJIT_pushnumber
#define lua_pushinteger       luaJIT_pushinteger
#define lua_pushlstring       luaJIT_pushlstring
#define lua_pushstring        luaJIT_pushstring
#define lua_pushvfstring      luaJIT_pushvfstring
#define lua_pushfstring       luaJIT_pushfstring
#define lua_pushvalue         luaJIT_pushvalue
#define lua_pushcclosure      luaJIT_pushcclosure
#define lua_pushlightuserdata luaJIT_pushlightuserdata
#define lua_newuserdata       luaJIT_newuserdata
#define lua_getglobal         luaJIT_getglobal
#define lua_setglobal         luaJIT_setglobal
#define lua_settop            luaJIT_settop
#define lua_insert            luaJIT_insert
#define lua_remove            luaJIT_remove
#define lua_rotate            luaJIT_rotate
#define lua_copy              luaJIT_copy
#define lua_checkstack        luaJIT_checkstack
#define lua_xmove             luaJIT_xmove
#define lua_newthread         luaJIT_newthread
#define lua_atpanic           luaJIT_atpanic
#define lua_version           luaJIT_version
#define lua_gc                luaJIT_gc

/* ---- auxiliary library (lauxlib.h) ---- */
#define luaL_checkversion     luaJITL_checkversion
#define luaL_getmetafield     luaJITL_getmetafield
#define luaL_callmeta         luaJITL_callmeta
#define luaL_argcheck         luaJITL_argcheck
#define luaL_checkany         luaJITL_checkany
#define luaL_checknumber      luaJITL_checknumber
#define luaL_checkinteger     luaJITL_checkinteger
#define luaL_checkstack       luaJITL_checkstack
#define luaL_checktype        luaJITL_checktype
#define luaL_checkstring      luaJITL_checkstring
#define luaL_checkoption      luaJITL_checkoption
#define luaL_checklstring     luaJITL_checklstring
#define luaL_checkudata       luaJITL_checkudata
#define luaL_newmetatable     luaJITL_newmetatable
#define luaL_setmetatable     luaJITL_setmetatable
#define luaL_testudata        luaJITL_testudata
#define luaL_ref              luaJITL_ref
#define luaL_unref            luaJITL_unref
#define luaL_loadstring       luaJITL_loadstring
#define luaL_loadbuffer       luaJITL_loadbuffer
#define luaL_loadfile         luaJITL_loadfile
#define luaL_openlib          luaJITL_openlib
#define luaL_openlibs         luaJITL_openlibs
#define luaL_register         luaJITL_register
#define luaL_error            luaJITL_error
#define luaL_newstate         luaJITL_newstate
#define luaL_open             luaJITL_open
#define luaL_dofile           luaJITL_dofile
#define luaL_dostring         luaJITL_dostring
#define luaL_traceback        luaJITL_traceback

/* ---- standard-library openers (lualib.h) ---- */
#define luaopen_base          luaJITopen_base
#define luaopen_table         luaJITopen_table
#define luaopen_io            luaJITopen_io
#define luaopen_os            luaJITopen_os
#define luaopen_string        luaJITopen_string
#define luaopen_math          luaJITopen_math
#define luaopen_debug         luaJITopen_debug
#define luaopen_package       luaJITopen_package
#define luaopen_coroutine     luaJITopen_coroutine
#define luaopen_bit           luaJITopen_bit        /* LuaJIT bit library */
#define luaopen_ffi           luaJITopen_ffi        /* LuaJIT FFI library */
#define luaopen_jit           luaJITopen_jit        /* LuaJIT jit library (never .on()'d) */

#endif /* LUAJIT_RENAME_H */
