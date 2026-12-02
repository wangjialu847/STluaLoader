# build_stlua.ps1 — build D:\agens\stlua\out\libstlua.so (arm64, Lua 5.4.7 embedded + stlua.dat blob)
$ErrorActionPreference = 'Stop'
$root  = 'D:\agens\stlua'
$src   = "$root\src"
$out   = "$root\out"
$ndkDir = 'D:\agens\stlua\android-ndk-r26c\android-ndk-r26c'   # zip ships one nested top dir
if (-not (Test-Path "$ndkDir\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe")) {
    # fall back to the non-nested layout if someone re-unpacked it flat
    if (Test-Path 'D:\agens\stlua\android-ndk-r26c\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe') {
        $ndkDir = 'D:\agens\stlua\android-ndk-r26c'
    } else {
        throw "clang not found under $ndkDir — check the NDK unpack"
    }
}
$bin     = "$ndkDir\toolchains\llvm\prebuilt\windows-x86_64\bin"
$clang   = "$bin\clang"
# r26c: a single unified sysroot lives inside the host tools dir (all API levels share it)
$sysroot = "$ndkDir\toolchains\llvm\prebuilt\windows-x86_64\sysroot"
if (-not (Test-Path $sysroot)) {
    $alt = "$ndkDir\toolchains\llvm\prebuilt\android-26"
    if (Test-Path $alt) { $sysroot = $alt } else { throw "sysroot not found under $ndkDir" }
}

# ---- Lua 5.4.7 ----
$luaSrc = "$root\lua-5.4.7\src"
if (-not (Test-Path $luaSrc)) {
    Write-Host 'unpacking Lua 5.4.7...'
    tar -xzf "$root\lua-5.4.7.tar.gz" -C $root
}
# core Lua + comfort standard libs (base/string/table/math — pure, no file/net).
# os/io/package/debug/coroutine are intentionally NOT compiled in.
$luaFiles = @('lapi.c','lcode.c','lctype.c','ldebug.c','ldo.c','ldump.c','lundump.c','lfunc.c','lgc.c','llex.c','lmem.c','lobject.c','lopcodes.c','lparser.c','lstate.c','lstring.c','ltable.c','ltm.c','lvm.c','lzio.c','lauxlib.c','lbaselib.c','lstrlib.c','ltablib.c','lmathlib.c')

New-Item -ItemType Directory -Force -Path $out | Out-Null

$common = @(
    "--target=aarch64-linux-android23",
    "--sysroot=$sysroot",
    "-O2", "-fPIC", "-shared",
    "-I$src", "-I$root\lua-5.4.7\src"
)

$target = "$out\libstlua.so"
# LuaJIT hardcore layer: link a static aarch64 LuaJIT 2.1 (rename layer,
# -include luajit_rename.h -fvisibility=hidden) and add:
#   -DDSH_HAVE_LUAJIT  "$root\out\libluajit.a"
# Without it, lua_jit_host.c compiles as a disabled stub and .jit.lua files
# are skipped with a log line (FFI/JIT unavailable).
$luajitArgs = @()  # e.g. @('-DDSH_HAVE_LUAJIT', "$root\out\libluajit.a")
# -lm: pull the math functions we actually call (pow/exp/log/sqrt/sin/cos/floor)
# from the NDK's static libm.a. Modern bionic keeps math in a separate libm.so at
# runtime; without this our .so leaves `pow` undefined and dlopen fails.
# Archive semantics + --gc-sections keep only the referenced members, so the size
# delta is small.
$args_ = @($clang) + $common +
    @("$src\api_table.c","$src\base.c","$src\boot.c","$src\dispatch.c","$src\log.c","$src\lua_reg.c","$src\reflect.c","$src\scriptfs.c",
      "$src\dir_scan.c","$src\privilege.c","$src\bridge.c","$src\lua_jit_host.c","$src\mod_manifest.c","$src\dll_loader.c","$src\meta.c","$src\self_modify.c") +
    ($luaFiles | ForEach-Object { "$root\lua-5.4.7\src\$_" }) +
    $luajitArgs +
    @("$out\stlua_dat_blob.S", "-lm", "-o", $target, "-Wl,--gc-sections")

Write-Host 'clang: ' + ($args_.Length - 1) + ' inputs'
# .incbin in stlua_dat_blob.S uses a path relative to the repo root
# (out/stlua.dat), so run clang from $root.
$here = Get-Location
Push-Location $root
try { & $args_[0] @($args_[1..($args_.Length-1)]) } finally { Pop-Location }
Set-Location $here
if ($LASTEXITCODE -ne 0) { throw "clang failed (exit $LASTEXITCODE)" }

if (Test-Path $target) {
    $sz = (Get-Item $target).Length
    Write-Host "BUILD OK: $target  ($([math]::Round($sz/1MB,1)) MB)"
    & "$bin\llvm-nm" $target | Select-String 'JNI_OnLoad|sl_probe_rva|sl_dat_blob' | Select-Object -First 6
    & "$bin\llvm-readelf" -d $target | Select-String 'NEEDED|SONAME'
} else {
    throw 'build failed'
}
