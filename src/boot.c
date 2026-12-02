/* boot.c — JNI_OnLoad entry: spawn worker, wait for il2cpp, run all hosts.
 * Loaded from inside the game process via smali-injected System.loadLibrary.
 *
 * Hosts started here (spec §):
 *   sl_priv     root/shizuku detection (JavaVM captured at OnLoad)
 *   sl_meta     dat export / symbol docs
 *   sl_bridge   cross-host shared C fn table
 *   sl_jit      LuaJIT (FFI) host for .jit.lua
 *   sl_dll      external .so -> internal copy + dlopen
 *   sl_scriptfs Lua 5.4 host for .lua (4 roots, manifest-ordered)
 */
#include "stlua.h"
#include <pthread.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <ucontext.h>
#include <setjmp.h>

#define INT_FILES  "/data/data/" SL_PKG_DEFAULT "/files"
#define EXT_FILES  "/sdcard/Android/data/" SL_PKG_DEFAULT "/files"

static volatile int g_worker_up;

/* ------------------------------------------------------------------ *
 * Fault diagnostics + crash-proofing for the worker thread.
 *
 * The worker does raw managed-memory reads (fast path, scans). A
 * protection fault (SEGV_ACCERR) there must NOT take the whole game
 * down. We install a SIGSEGV/SIGBUS handler that:
 *   - in the worker thread, inside an armed checkpoint: logs the real
 *     (FP-walk) backtrace to stlua.log and siglongjmps back (recover);
 *   - anywhere else: logs once and CHAINS to the previous handler, so
 *     Unity/Bugly/crashsdk crash reporting is preserved for non-stlua
 *     faults.
 * All handler logging is async-signal-safe (raw write() only).
 * ------------------------------------------------------------------ */
static int                 g_fault_fd    = -1;
static sigjmp_buf          g_chk;
static volatile sig_atomic_t g_chk_armed = 0;
static pthread_t           g_worker_tid;
static struct sigaction    g_old_segv, g_old_bus;
static volatile int        g_fault_unarmed_logged = 0;

static void fs_write(const char* s) {
    if (g_fault_fd < 0) return;
    size_t n = 0; while (s[n]) n++;
    (void)!write(g_fault_fd, s, n);
}
static void fs_hex(uint64_t v) {
    char b[20]; char tmp[16]; int t = 16;
    b[0]='0'; b[1]='x';
    if (v == 0) tmp[--t]='0';
    while (v) { uint64_t d = v & 0xf; tmp[--t] = (char)((d<10)?('0'+d):('a'+(d-10))); v >>= 4; }
    int i = 2;
    while (t < 16) b[i++] = tmp[t++];
    b[i] = 0;
    fs_write(b);
}
static void fs_num(int v) {
    char b[16]; int i = 0;
    if (v == 0) b[i++] = '0';
    else { char tmp[12]; int n = 0; while (v) { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (n) b[i++] = tmp[--n]; }
    b[i] = 0;
    fs_write(b);
}

/* Log the fault registers from ucontext (NO memory dereference — the
 * ucontext is handed to us already populated, so this cannot double-fault).
 * pc/lr identify the faulting function; offsets are computed host-side. */
static void fault_regs(ucontext_t* uc, uint64_t addr) {
    uint64_t pc = uc ? uc->uc_mcontext.pc : 0;
    uint64_t lr = uc ? (uint64_t)uc->uc_mcontext.regs[30] : 0;
    uint64_t x0 = uc ? (uint64_t)uc->uc_mcontext.regs[0] : 0;
    uint64_t x1 = uc ? (uint64_t)uc->uc_mcontext.regs[1] : 0;
    fs_write(",addr="); fs_hex(addr);
    fs_write(",pc="); fs_hex(pc);
    fs_write(",lr="); fs_hex(lr);
    fs_write(",x0="); fs_hex(x0);
    fs_write(",x1="); fs_hex(x1);
}

static void stlua_fault(int sig, siginfo_t* si, void* ucv) {
    ucontext_t* uc = (ucontext_t*)ucv;
    uint64_t addr = (uint64_t)(uintptr_t)si->si_addr;

    if (pthread_equal(pthread_self(), g_worker_tid) && g_chk_armed) {
        /* worker inside a managed-read checkpoint → log + recover */
        fs_write("\nSTLUA-FAULT(worker,sig"); fs_num(sig);
        fault_regs(uc, addr);
        fs_write(" -> recovered, continuing\n");
        siglongjmp(g_chk, 1);
        return;
    }

    /* not the worker (or not armed) → log once, chain to previous handler
     * so Unity/Bugly crash reporting still fires for non-stlua faults. */
    if (!g_fault_unarmed_logged) {
        g_fault_unarmed_logged = 1;
        fs_write("\nSTLUA-FAULT(unarmed,sig"); fs_num(sig);
        fault_regs(uc, addr);
        fs_write(" -> chaining to previous handler\n");
    }
    struct sigaction* old = (sig == SIGBUS) ? &g_old_bus : &g_old_segv;
    if (old->sa_flags & SA_SIGINFO) old->sa_sigaction(sig, si, ucv);
    else if (old->sa_handler)        old->sa_handler(sig);
    else { signal(sig, SIG_DFL); raise(sig); }
}

static void sl_install_fault_guard(void) {
    /* fault log goes to the INT path (f2fs): the SEGV/SIGBUS handler must be
     * fast and must not block on /sdcard FUSE write-back. The mirror thread
     * (log.c) carries these lines to the user-readable EXT log. */
    g_fault_fd = open(INT_FILES "/stlua.log", O_WRONLY | O_APPEND | O_CREAT, 0644);
    g_worker_tid = pthread_self();
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = stlua_fault;
    sa.sa_flags = SA_SIGINFO;               /* auto-mask during handler: no re-entrant loop */
    sigemptyset(&sa.sa_mask);
    int rs = sigaction(SIGSEGV, &sa, &g_old_segv);
    int rb = sigaction(SIGBUS,  &sa, &g_old_bus);
    sl_log("fault guard installed (old segv=%s bus=%s, rs=%d rb=%d, fault_fd=%d)",
           (g_old_segv.sa_handler || g_old_segv.sa_sigaction) ? "custom" : "default",
           (g_old_bus.sa_handler  || g_old_bus.sa_sigaction)  ? "custom" : "default",
           rs, rb, g_fault_fd);
}

/* Enter a managed-read checkpoint on the worker; a caught fault returns 1. */
static int sl_chk_enter(void) {
    if (sigsetjmp(g_chk, 1) == 0) { g_chk_armed = 1; return 0; }
    g_chk_armed = 0;
    return 1;
}

static void* worker(void* arg) {
    JavaVM* vm = (JavaVM*)arg;
    /* Primary log -> INT (f2fs, fast, no FUSE): the worker's critical path
     * (poll, run_script, il.* calls) must never block on /sdcard write-back.
     * A background mirror thread carries it to the user-readable EXT log. */
    sl_log_set_dir(INT_FILES);
    sl_log_set_mirror(EXT_FILES "/stlua.log");
    sl_install_fault_guard();
    sl_log("=== stlua boot ===");

    /* 0) auto-layout: create the whole 4-root + lib dir tree and seed a
     *    template mod, so a fresh install is immediately usable (no mkdir). */
    sl_layout_ensure(INT_FILES, EXT_FILES);
    /* The fault-log fd may have failed to open at guard-install time (the
     * /sdcard/.../files dir did not exist yet). Now that layout created it,
     * retry so the SIGSEGV/SIGBUS handler's raw write() actually lands. */
    if (g_fault_fd < 0) {
        g_fault_fd = open(INT_FILES "/stlua.log", O_WRONLY | O_APPEND | O_CREAT, 0644);
        sl_log("fault log re-opened after layout, fd=%d", g_fault_fd);
    }

    /* 0b) privilege + meta + bridge (no blocking >~4s, no crash) */
    sl_priv_init(vm);
    sl_meta_init();
    sl_bridge_init();

    /* 1) wait for the il2cpp image to be mapped. Unity maps libil2cpp.so only
     * once its scene starts, and a system permission dialog / ad-SDK / slow load
     * can delay that by minutes. NEVER give up (v43): a fatal 300s timeout used
     * to kill the whole loader if Unity was slow to start. Poll at 2Hz; log a
     * reminder every 60s so the wait is visible without spamming the log. */
    {
        uint32_t waited = 0;
        while (sl_base_find() != 0) {
            usleep(500000);
            waited += 500;
            if (waited % 60000 == 0)
                sl_log("waiting for libil2cpp.so (Unity not up yet); +%us",
                       (unsigned)(waited / 1000));
        }
    }

    /* 2) attach + bind C API */
    if (sl_attach() != 0) { sl_log("attach failed; retrying in loop"); }

    /* 3) readiness: domain + corlib + bss TypeInfo probe */
    while (1) {
        if (sl_bind_api() == 0 && sl_wait_ready(120000) == 0) break;
        sl_log("waiting for il2cpp init...");
        usleep(2000000);
    }

    /* 4) parse embedded dat */
    if (!sl_dat()) { sl_log("no stlua.dat embedded — il.fast/call will fail"); }

    /* 5) SAFE-path thread attach — one-shot, opt-in.
     * Attaching the il2cpp runtime to the worker makes the SAFE C-API path
     * (il.call / il.cls / il.static_get, i.e. string & complex-arg managed
     * calls) usable. v17 observed a crash-loop from a DOUBLE attach probe, so
     * we ship it OFF by default (fast-path only) and unlock it with a single
     * marker file: touch  <ext>/stlua/enable_safe_attach  before boot and the
     * loader performs exactly one guarded attach. Log records the outcome. */
    {
        char m[560];
        snprintf(m, sizeof m, "%s/stlua/enable_safe_attach", EXT_FILES);
        if (access(m, F_OK) == 0) {
            if (sl_thread_attach())
                sl_log("SAFE attach ok — il.call/il.cls/il.static_get enabled (opt-in marker)");
            else
                sl_log("SAFE attach returned false — fast-path only (SAFE unavailable)");
        } else
            sl_log("SAFE attach skipped (no enable_safe_attach marker; fast-path only)");
    }

    /* 6) all script/dll hosts. One-shot init is safe (no managed reads);
     * the poll() calls do managed fast-path work → guard each with a
     * fault checkpoint so a SEGV recovers instead of killing the game. */
    sl_jit_init(INT_FILES);
    sl_dll_init(INT_FILES, EXT_FILES "/stlua/lib");
    sl_scriptfs_init(INT_FILES);
    if (sl_chk_enter()) sl_log("first poll recovered from SEGV");
    else { sl_scriptfs_poll(); sl_jit_poll(); sl_dll_poll(); }  /* force first load */
    g_worker_up = 1;

    for (;;) {
        if (sl_chk_enter()) sl_log("poll recovered from SEGV");
        else { sl_scriptfs_poll(); sl_jit_poll(); sl_dll_poll(); }
        usleep(2500000);
    }
    return 0;
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved) {
    (void)reserved;
    pthread_t tid;
    if (pthread_create(&tid, 0, worker, vm) == 0) {
        pthread_detach(tid);
        usleep(300000);
    }
    return JNI_VERSION_1_6;
}
