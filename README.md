# stlua — 双语言脚本化 MOD 平台（Unity IL2CPP / Android arm64）

目标游戏：Stick War Legacy（`com.tencent.tmgp.hy.hcrzzyc`，Unity 2019.4.35f1 IL2CPP）。
同一套 `libstlua.so` 适用于任何 IL2CPP + arm64 的 Android 游戏，只需重新生成
`stlua.dat`（方法/TypeInfo 表）并重签。

零 Frida / 零 Xposed / 零 ptrace。`libstlua.so` 由 smali 注入的
`System.loadLibrary("stlua")`（`com.dyjs.DdApp.<init>`）在游戏进程内加载，
`JNI_OnLoad` 起独立 worker 线程：扫 `/proc/self/maps` 找 `libil2cpp.so` base，
`dlopen(RTLD_NOLOAD)` 解析 46 个 il2cpp C API，等 domain+corlib+TypeInfo
probe 就绪后挂解释器，轮询 4 个根目录热加载 `.lua` / `.jit.lua`。
环境变量扫描（`/proc/self/maps`、`/proc/net/tcp`）自然通过。

## 设计原则

- **fully-free**：任何系统允许的内存修改都开放。`il.read`/`il.scan*` 不限制读
  哪些地址；`il.write`/`il.self.patch` 自动对目标页 `mprotect RWX`（maps 预检
  后执行，记日志），不可写的页返回 false 而不是崩溃——**不限制，但不崩**。
- **best-effort 特权**：root / Shizuku 只探测（`sl_priv_init` 纯检测、恒返回 0、
  永不阻塞游戏）。没有 root 时 `il.su` 返回 "no root channel"，游戏与全部
  fast-path API 照常工作。
- **注入失败不影响启动**：smali 注入点带 try/catch；so 缺失或 boot 异常时
  游戏正常启动（回滚 = 删 so 还原包即可）。

## 双语言分层

- **入门层 Lua 5.4.7**（内嵌编译，符号无冲突）：无标准库沙箱（仅
  base+table+string+math），`*.lua` 走这一层，`il.*` 反射 API 可用。
- **硬核层 LuaJIT 2.1 + FFI**：完整标准库（io/os/package 不裁剪），
  `*.jit.lua` 走这一层，可用 `ffi` 直接读写托管内存。未链接 LuaJIT 时该层
  为 disabled stub，`.jit.lua` 被跳过并记日志（见「启用 LuaJIT」）。

## Boot 链（worker，`pthread_detach`）

```
JNI_OnLoad → worker:
  sl_log_set_dir(INT) + sl_log_set_mirror(EXT)   日志双路径（见「日志」）
  fault guard 安装（SIGSEGV/SIGBUS 链式 sigaction，见「Fault guard」）
  sl_layout_ensure(INT, EXT)                     自动建 4 根 + lib/ + 种子模板
  sl_priv_init / sl_meta_init / sl_bridge_init   特权检测 / 元数据 / 跨宿主桥
  sl_base_find（无限 2Hz 轮询，60s 提醒一次；libil2cpp 未映射=Unity 未起，
  权限弹窗/广告 SDK 会拖慢，永不放弃）
  sl_attach + sl_bind_api(46) + sl_wait_ready    dlopen RTLD_NOLOAD 解析 C API
  sl_dat（内嵌 dat 解析）
  SAFE attach —— 默认 fast-path only；opt-in：boot 前 touch
      /sdcard/Android/data/<pkg>/files/stlua/enable_safe_attach
  否则 il.call/il.cls/il.static_get（字符串/复杂参数 SAFE 路径）不可用
  jit_init + dll_init + scriptfs_init
  sl_scriptfs_poll（首个 poll 在 sl_chk_enter fault checkpoint 内）
  2.5s 轮询循环（mtime 变化/新增/删除 → 重跑/摘除）
```

### 自动布局

首启自动创建全部目录树（用户无需手工 mkdir），并在文件缺失时种子模板
（用户编辑过的永不覆盖）：
- `<int>/stlua/_template.lua`、`<int>/stlua/_template.jit.lua`
- `<ext>/stlua/_template.lua`、`<ext>/stlua/_template.jit.lua`、`<ext>/stlua/lib/`

### Fault guard

进程级 `SIGSEGV/SIGBUS` `sigaction`（`SA_SIGINFO`），**链式**挂到旧 handler：
- async-signal-safe `fs_write()` 原始日志（`STLUA-FAULT` 行，直接写 INT 日志
  fd，不走 FUSE、不走 stdio）。
- worker 线程在 fault checkpoint（`sl_chk_enter/leave`，如首个 poll、SAFE
  调用）内 siglongjmp 恢复；非 checkpoint 路径走旧 handler（默认终止，
  不吞掉游戏自身的崩溃）。
- 恢复后重新 arm，2.5s 循环继续。

## 4 目录结构

按 index 顺序 = 优先级，**内层遮蔽外层**（同名 key 内层胜出，首 poll 即
生效；内层文件被删则自动 fallback 外层）：
```
0  <internal>/stlua     /data/data/<pkg>/files/stlua
1  <internal>/metalua   /data/data/<pkg>/files/metalua
2  <ext>/stlua          /sdcard/Android/data/<pkg>/files/stlua
3  <ext>/metalua        /sdcard/Android/data/<pkg>/files/metalua
```
`<ext>` 是 adb 直接可写（无需 root）；`<internal>` 需 root/shizuku 通道
（`il.open_as_root` 经 unix socket SCM_RIGHTS）。递归扫描，`.lua` 归入门层、
`.jit.lua` 归入硬核层，子目录相对路径为 key。

## 日志（双路径 + FUSE 说明）

- **主路径 INT**：`/data/data/<pkg>/files/stlua.log`（f2fs，快速）。worker
  关键路径（poll/run_script/il.* 调用）**只写 INT，永不触碰 /sdcard**。
- **镜像 EXT**：后台独立线程每 2s 把 INT 增量追加到
  `/sdcard/Android/data/<pkg>/files/stlua.log`（用户 adb 可读；INT 路径
  shell uid 2000 读不到，这就是镜像存在的原因）。best-effort：/sdcard
  FUSE 忙（游戏重度读写外存时）则跳过本轮、2s 后重试，偏移量跟踪 INT
  大小、INT 截断时重置。EXT 日志最多滞后 ~2s（FUSE 忙时更久，会追平）。
- **FUSE 注意**：`/sdcard`（emulated）是 FUSE（`lazytime`）挂在 ext4 上；
  游戏重度读写外存时，对 /sdcard 的 `fopen/fclose` 写回 flush 可能阻塞。
  早期版本把日志主路径放 EXT 导致 worker 卡死在轮询里——所以 v40 起
  worker 关键路径全部走 INT，只有镜像线程碰 FUSE。
- 故障日志（`STLUA-FAULT`）也写 INT fd（handler 里绝不能碰 FUSE）。

## Manifest 格式

每个根目录下可放 `manifest.lua` 或 `manifest.json`，声明模组清单与加载顺序。
字段（lua 表 / json 对象同名）：
```lua
return {
  name      = "auto-farm",        -- 模组名
  version   = "1.0.0",
  language  = "lua",              -- "lua" | "jit"（该目录主语言）
  entry     = "main.lua",         -- 入口
  deps      = { "common", "core" },-- 依赖模组名（环依赖成员跳过并记日志）
  load_order = 100,               -- 数字越小越先加载
  permissions = { "root" },       -- 声明所需权限（仅记录+日志，不强制）
}
```
无 manifest 时退化为稳定文件序扫描；manifest 损坏时该目录降级为独立文件、
**绝不中断**整个扫描。`permissions` 只做记录与日志。

## stlua.dat v1

- 方法表 32B：`code_rva, minfo_rva, name_off, name_len, nargs, pad0, kinds,
  ret_kind, flags, short_off(0x7FFF=无短名), short_len, pad1`
- kind: 0=void 1=i32 2=i64 3=f32 4=f64 5=ptr
- 索引：`(fnv1a32(name)<<32 | row)` u64 排序 + hash run 遍历 + 全量 memcmp
- probe_rva = 0x1d08b68（MonoBehaviour TypeInfo bss），IL2CPP 初始化后非零
- Stick War 包统计：methods=61998，typeinfo=4801，namepool=5287008 字节
  （换游戏需重新 dump：见 `tooling/gen_stlua_dat.py`）

## Lua API

```lua
-- 反射 / 调用
il.fast(obj|nil, "Class$$Method", [nargs], args...)  -- 寄存器直调；全 int/ptr 参数
il.fastx(obj|nil, "Class$$Method", kinds, [nargs], args...) -- 带类型码；拒绝 float/double
il.call(obj|nil, "Class$$Method", [nargs], args...)  -- SAFE 路径（需 enable_safe_attach）
il.meth("Class$$Method", [nargs]) -> {code, minfo, nargs, kinds, ret, name}
il.newarray("I4"|"I8"|"F32"|"F64"|"Object", n)
il.str("x") -> Il2CppString* (lightuserdata)
il.base()   -> libil2cpp.so base (每次重读，ASLR 安全)
il.ping     -- 数字 1（宿主存活标记；非函数）
il.log(fmt, ...)    -- printf 风格：单参原样；多参按 %s/%d/%u/%x/%f 取对应参
il.sleep(n)

-- 堆 / 内存
il.find("Ns.Class", [cap])        -> {addr,...}, handles（堆扫描 + GC pin）
il.heap(kind, n)                  -> 新托管对象
il.read(addr, "I4"|"I8"|"F32"|"F64"|"P")
il.write(addr, kind, v)          -- fully-free：自动 mprotect RWX，不可写返回 false
il.mprotect(addr, len, prot)     -- 1=RW 2=RX 3=RWX 4=none
il.scan(pat) / il.scan_intersect(a,b) / il.scan_team() / il.scan_team_struct()
il.maps_anon()                   -> 匿名映射段

-- 自省（il.meta.*，dl_iterate_phdr 读已加载 .so）
il.meta.methods(types) / types / strings / classes / fields / signature
il.meta.maps() / symbols() / exports() / doc() / skeleton()

-- 自修改（il.self.*，全部记日志）
il.self.eval(lang, code)          -- 在指定宿主(lua/jit)跑代码
il.self.register_api(name, fn)   -- 注册共享 C 函数
il.self.api_get(name)
il.self.reload(lang)             -- 热重载宿主状态
il.self.patch(addr, bytes)       -- 运行时写字节（自动 RWX，maps 预检）
il.self.hook(target, repl)       -- bl 内联 hook（4B + trampoline）

-- 跨宿主桥（il.bridge.*）
il.bridge.list()                 -> "name=owner ..."
il.bridge.invoke(name, args...)  -> 结果（owner 宿主 trampoline 填 cell）

-- 特权（best-effort：没有 root/shizuku 时游戏照常运行）
il.priv()                        -> {root, shizuku, uid, su_path}
il.su(cmd)                       -> 有通道时 su/shizuku 执行 stdout；无则 "no root channel"
il.open_as_root(path, flags)     -> fd（无 root 通道时 -1）

-- 框架
stlua.tail(n)  stlua.reload()  stlua.ping
```

## 文件

```
src/stlua.h        核心 ABI + dat v1 布局（sl_method_t = 32 字节）
src/base.c         base 扫描 / dlopen / 就绪门 / 内嵌 dat 解析
src/api_table.c    46 个 dlsym 绑定
src/dispatch.c     FAST（寄存器直调）+ SAFE（runtime_invoke_convert_args）
src/reflect.c      FNV-1a32 索引 bsearch / 类解析 / 静态字段 / 堆扫描 / 变体选择
src/lua_reg.c      il.* + 子表 il.meta / il.self / il.bridge（printf 风格 il.log）
src/scriptfs.c     4-root mtime 轮询热加载 + manifest 排序 + 独立 lua_State
                   + 自动布局/种子 + rank/排列双数组排序（内层遮蔽外层）
src/dll_loader.c   外部 .so dlopen（内部复制 + ELF 校验 + memfd fallback）
src/lua_jit_host.c LuaJIT 2.1 硬核层（FFI；stub 模式）
src/mod_manifest.c manifest.lua / manifest.json 解析 + load plan
src/meta.c         运行时符号/导出/加载图/文档 自省（dl_iterate_phdr）
src/bridge.c       跨宿主共享 C 函数指针表（lua <-> jit）
src/self_modify.c  运行时补丁 / bl 内联 hook（trampoline + maps 预检 + RWX）
src/privilege.c    root / shizuku 检测（只检测，不自动提权、不做利用）
src/log.c          INT 主写 + 后台 EXT 镜像线程（2s，best-effort，截断重置）
src/dir_scan.c     递归目录扫描（4 根，按根序）
src/boot.c         JNI_OnLoad + worker + fault guard + SAFE opt-in
tooling/gen_stlua_dat.py   script.json -> stlua.dat + stlua_dat_blob.S
data/stlua-stickwar.dat    Stick War 目标 dat（换游戏重新生成）
data/stlua_dat_blob.S      blob 模板（相对 .incbin，clang 在 repo 根目录）
demo/load_test.lua 最小启动测试（日志输出 LOAD_TEST_OK）
demo/gems.lua  demo/team_gold.lua
out/libstlua.so    最终产物（含内嵌 dat；build 生成，不入库）
```

## 特权模型

`sl_priv_init` 探测 root（`su -c id`）与 Shizuku（JNI + service 探活），
**只检测、不自动提权、不做任何利用**，永不阻塞 boot。检测结果供
`il.priv` 查询。`permissions` 声明仅记录 + 日志，不做强制。

## 启用 LuaJIT（双语言硬核层）

1. 用 NDK 编 LuaJIT 2.1 静态库：
   ```
   clang --target=aarch64-linux-android23
   -include luajit_rename.h -fvisibility=hidden  -> libluajit.a
   ```
   `luajit_rename.h`（src/ 内）把 `luaJIT_*`/公开 `lua_*` 重命名，避免与
   内嵌 Lua 5.4 的 `lua_*` 符号冲突；`-fvisibility=hidden` 隐藏多余导出。
2. 在 `build_stlua.ps1` 里把空注释 `$luajitArgs = @()` 替换为：
   ```
   $luajitArgs = @('-DDSH_HAVE_LUAJIT', "$root\out\libluajit.a")
   ```
3. 重编。arm64 上 LuaJIT 为**纯解释模式**（JIT 目标仅 2.2+，W^X 下
   `jit.on()` 永不调用，仅 FFI 可用）。

## 构建

前置（clone 后一次性）：
```powershell
mkdir out; copy data\stlua-stickwar.dat out\stlua.dat   # Stick War 目标
# 换游戏：tooling\gen_stlua_dat.py 重新生成 dat + out\stlua_dat_blob.S
.\build_stlua.ps1    # 需要 ndk-r26c（仓库外下载）+ lua-5.4.7
```
`stlua_dat_blob.S` 用**相对路径** `.incbin "out/stlua.dat"`（build 脚本在
repo 根目录跑 clang，跨机可移植）；`data/` 附带 Stick War 的 dat（8.2MB）
+ blob 模板。
目标：aarch64-linux-android23，`-shared -fPIC -O2`。编译列表含 15 个
lua-5.4.7 源 + 17 个 stlua 源 + `stlua_dat_blob.S` + `-lm`。

## 重打包流程（替换 so）

```
java ReplaceSo.java <unsigned.apk> out\libstlua.so out\v<N+1>-unsigned.apk
build-tools\android-14\zipalign.exe -f 4 out\v<N+1>-unsigned.apk out\v<N+1>-aligned.apk
apksigner sign --ks <your.keystore> --ks-pass pass:<pass> --out out\game-vN+1.apk out\v<N+1>-aligned.apk
adb install -r -t out\game-vN+1.apk
```
S5 注入点（一次性，已打进包）：
1. `com.dyjs.DdApp.<init>`（classes3.dex）：smali 静态 `loadLibrary("stlua")`
   + try/catch 兜底（so 缺失不影响启动）
2. verifySign（classes2 / classes10）force-true
3. `lib/arm64-v8a/libstlua.so` 放入包内

每次声称"某版本已装到设备"前，**先核 `adb shell pm path <pkg>` 与
APK 文件大小/`lib/arm64-v8a/libstlua.so` 大小**（v44 = soBytes≈8.75MB）。

## 冒烟测试

```
adb shell am start -n com.tencent.tmgp.hy.hcrzzyc/com.dyjs.AAKActivity
# 隐私同意弹窗后 ~50-70s（系统权限弹窗要"允许"，否则 Unity 不映射 libil2cpp）
adb shell cat /sdcard/Android/data/com.tencent.tmgp.hy.hcrzzyc/files/stlua.log
```
期望（v44 已验证）：
```
libil2cpp.so mapped at 0x...
il2cpp C API bound: 46 functions resolved
executing _template.lua → template mod booted ... ping=1 → run ok
executing load_test.lua → LOAD_TEST_OK ping=1 → run ok
scriptfs: 2 live script(s)   （之后每 2.5s 一行，轮询正常）
```
热加载：`adb push x.lua /sdcard/Android/data/<pkg>/files/stlua/`，≤2.5s 被
拾取执行；改 mtime（`touch`）即重跑；删文件即摘除。

## 已知边界

- Ad-SDK（AnyThink）崩溃与 stlua 无关，独立复发；`am force-stop` 可恢复。
- `/sdcard` 读（readdir/stat）在 FUSE 忙时正常，**写回 flush（close）可能
  阻塞**——这就是日志主路径放 INT 的原因。
- `il.call`/`il.cls`/`il.static_get`（SAFE 路径，字符串参数）需
  `enable_safe_attach` marker；默认 fast-path（`il.fast`/`il.fastx`，
  全 int/ptr 参数）始终可用。
- MuMu 模拟器无 root：`/proc/<pid>/maps` 等需同 uid，adb shell（uid 2000）
  读游戏进程（uid 10054）的 maps/fd 会 Permission denied——调试游戏进程
  内部状态主要靠 stlua 自身的日志。

## 开源说明

- 签名用你自己的 keystore（仓库里不应提交 `.keystore`）。
- `build-tools/`（zipalign/apksigner）、`apktool/*.jar` 与 NDK 是专有
  工具链，不入仓库；从 Android SDK / NDK 官网 / apktool 官网自行下载放置。
- `stlua.dat` 与 dat blob 是**每游戏一份**的：换游戏用
  `tooling/gen_stlua_dat.py` 重新生成（需该游戏的 script.json / dump）。
- Lua 5.4.7（MIT）内嵌编译；LuaJIT 2.1（MIT）可选链接。
- 免责声明：仅供学习研究；用于未经授权的游戏修改可能违反目标游戏的
  服务条款，使用者自负风险。
