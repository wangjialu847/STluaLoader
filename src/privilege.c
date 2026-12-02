/* privilege.c — Root / Shizuku detection and use (spec §三).
 *
 * Policy (per spec): NO automatic privilege escalation, no exploits.
 * We only detect an EXISTING root (su binary answering uid=0) or a running
 * Shizuku service, and make them usable from scripts. Failure is silent:
 * flags stay 0, il.su/il.open_as_root report errors, nothing blocks, no UI.
 *
 * Root channel: fork + exec "su -c id" (3 s deadline, output must contain
 * uid=0). The first working su path is remembered for later il.su runs.
 *
 * Shizuku channel (JNI):
 *   1) PackageManager.getPackageInfo("moe.shizuku.privileged.api") — installed
 *   2) ServiceManager.checkService("shizuku") != null — system_server binder live
 *   il.su via Shizuku: binder for "shizuku" + transact against
 *   moe.shizuku.api.IShizukuShell.runCommand (transaction code 1).
 *   The worker thread attaches its JNIEnv ONCE and stays attached (repeated
 *   attach/detach from a detached worker is exactly the instability this
 *   project observed before — the JNI attach is not the il2cpp thread-attach,
 *   but keeping the thread attached for life is the boring, safe choice).
 *
 * il.open_as_root: an in-process root fd needs a root daemon that passes the
 * fd back over a unix socket (SCM_RIGHTS; bionic supports it). We ship the
 * client: if /data/local/tmp/stlua-su.sock has a stlua root daemon listening
 * (a Magisk module service ships the ~30-line server), the open happens AS
 * ROOT and the fd is handed into this process. No daemon -> -1, logged,
 * never a crash. il.su remains the always-available fallback.
 */
#include "stlua.h"
#include <jni.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>

sl_priv_t g_priv;

static const char* SU_PATHS[] = {
    "/system/bin/su", "/system/xbin/su", "/sbin/su",
    "/data/adb/magisk", "/data/adb/ksu", "/data/adb/ap"
};

static JNIEnv* g_env = 0; /* attached-for-life worker JNIEnv (Shizuku channel) */

/* ---- root probe: fork+exec "su -c id", 3 s deadline, look for uid=0 ---- */
static int su_probe(const char* su) {
    if (access(su, X_OK) != 0) return 0;
    int fds[2];
    if (pipe(fds) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return 0; }
    if (pid == 0) {
        close(fds[0]);
        int d = open("/dev/null", O_WRONLY);
        if (d >= 0) { dup2(d, 2); close(d); }
        dup2(fds[1], 1);
        close(fds[1]);
        execlp(su, "su", "-c", "id", (char*)0);
        _exit(127);
    }
    close(fds[1]);
    char buf[512];
    ssize_t total = 0;
    int got = 0;
    time_t t0 = time(0);
    for (;;) {
        ssize_t r = read(fds[0], buf + total, sizeof buf - 1 - total);
        if (r > 0) total += r;
        buf[total] = 0;
        if (strstr(buf, "uid=0")) { got = 1; break; }
        if (r <= 0 || time(0) - t0 > 3) break;
    }
    close(fds[0]);
    int st = 0;
    while (waitpid(pid, &st, WNOHANG) == 0) usleep(50000);
    if (got) sl_log("priv: root available via %s (su -c id -> uid=0)", su);
    return got;
}

/* call a static method; returns local ref (0 on any failure); caller deletes */
static jobject jni_static(JNIEnv* env, const char* cls, const char* meth, const char* sig) {
    jclass c = (*env)->FindClass(env, cls);
    if (!c) { (*env)->ExceptionClear(env); return 0; }
    jmethodID m = (*env)->GetStaticMethodID(env, c, meth, sig);
    if (!m) { (*env)->ExceptionClear(env); (*env)->DeleteLocalRef(env, c); return 0; }
    jobject r = (*env)->CallStaticObjectMethod(env, c, m);
    if ((*env)->ExceptionOccurred(env)) { (*env)->ExceptionClear(env); r = 0; }
    (*env)->DeleteLocalRef(env, c);
    return r;
}

/* call a static method with one jstring arg; returns local ref (0 on any failure) */
static jobject jni_static_with(JNIEnv* env, const char* cls, const char* meth, const char* sig, jstring s) {
    jclass c = (*env)->FindClass(env, cls);
    if (!c) { (*env)->ExceptionClear(env); return 0; }
    jmethodID m = (*env)->GetStaticMethodID(env, c, meth, sig);
    if (!m) { (*env)->ExceptionClear(env); (*env)->DeleteLocalRef(env, c); return 0; }
    jobject r = (*env)->CallStaticObjectMethod(env, c, m, s);
    if ((*env)->ExceptionOccurred(env)) { (*env)->ExceptionClear(env); r = 0; }
    (*env)->DeleteLocalRef(env, c);
    return r;
}

static int shizuku_check(JNIEnv* env) {
    /* 1) installed? ActivityThread.currentApplication() -> Context ->
     * PackageManager.getPackageInfo("moe.shizuku.privileged.api") */
    jobject ctx = jni_static(env, "android/app/ActivityThread",
                             "currentApplication", "()Landroid/app/Application;");
    if (!ctx) return 0;
    int installed = 0;
    jclass ctxc = (*env)->GetObjectClass(env, ctx);
    jmethodID gp = ctxc ? (*env)->GetMethodID(env, ctxc, "getPackageManager",
                                              "()Landroid/content/PackageManager;") : 0;
    if (gp) {
        jobject pm = (*env)->CallObjectMethod(env, ctx, gp);
        if (pm) {
            jclass pmc = (*env)->GetObjectClass(env, pm);
            jmethodID gpi = pmc ? (*env)->GetMethodID(env, pmc, "getPackageInfo",
                "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;") : 0;
            if (gpi) {
                jstring pkg = (*env)->NewStringUTF(env, "moe.shizuku.privileged.api");
                jobject info = (*env)->CallObjectMethod(env, pm, gpi, pkg, 0);
                if ((*env)->ExceptionOccurred(env)) { (*env)->ExceptionClear(env); info = 0; }
                installed = info != 0;
                if (info) (*env)->DeleteLocalRef(env, info);
                (*env)->DeleteLocalRef(env, pkg);
            }
            if (pmc) (*env)->DeleteLocalRef(env, pmc);
            (*env)->DeleteLocalRef(env, pm);
        }
    }
    if (ctxc) (*env)->DeleteLocalRef(env, ctxc);
    (*env)->DeleteLocalRef(env, ctx);
    if (!installed) return 0;

    /* 2) service live? ServiceManager.checkService("shizuku") */
    jstring name = (*env)->NewStringUTF(env, "shizuku");
    jobject b = jni_static_with(env, "android/os/ServiceManager", "checkService",
                                "(Ljava/lang/String;)Landroid/os/IBinder;", name);
    int live = (b != 0);
    if (b) (*env)->DeleteLocalRef(env, b);
    (*env)->DeleteLocalRef(env, name);
    if (live) sl_log("priv: shizuku service 'shizuku' live (package installed)");
    return live;
}

int sl_priv_init(void* jvm) {
    memset(&g_priv, 0, sizeof g_priv);
    g_priv.uid = (int)getuid();
    g_priv.jvm = jvm;
    for (size_t i = 0; i < sizeof SU_PATHS / sizeof SU_PATHS[0]; i++)
        if (su_probe(SU_PATHS[i])) {
            g_priv.root = 1;
            snprintf(g_priv.su_path, sizeof g_priv.su_path, "%s", SU_PATHS[i]);
            break;
        }
    if (jvm) {
        if ((*((JavaVM*)jvm))->AttachCurrentThread((JavaVM*)jvm, (void**)&g_env, 0) == JNI_OK && g_env)
            g_priv.shizuku = shizuku_check(g_env);
        if (!g_env) sl_log("priv: JNIEnv attach failed (shizuku check skipped)");
    }
    sl_log("priv: root=%d shizuku=%d uid=%d su=%s",
           g_priv.root, g_priv.shizuku, g_priv.uid, g_priv.root ? g_priv.su_path : "-");
    return 0;
}

/* ---- su channel: fork+exec "su -c 'sh -c <cmd>'", capture stdout ---- */
static int su_exec(const char* su, const char* cmd, char* out, int cap) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]);
        int d = open("/dev/null", O_WRONLY);
        if (d >= 0) { dup2(d, 2); close(d); }
        dup2(fds[1], 1);
        close(fds[1]);
        char full[4096];
        snprintf(full, sizeof full, "sh -c '%s'", cmd);
        execlp(su, "su", "-c", full, (char*)0);
        _exit(127);
    }
    close(fds[1]);
    size_t total = 0;
    time_t t0 = time(0);
    for (;;) {
        char tmp[256];
        ssize_t r = read(fds[0], tmp, sizeof tmp);
        if (r <= 0) break;
        if (total + (size_t)r >= (size_t)cap) r = (ssize_t)cap - 1 - (int)total;
        if (r > 0) { memcpy(out + total, tmp, (size_t)r); total += (size_t)r; }
        if ((size_t)cap - 1 <= total || time(0) - t0 > 10) break;
    }
    close(fds[0]);
    out[total] = 0;
    int st = 0;
    time_t d0 = time(0);
    while (waitpid(pid, &st, WNOHANG) == 0) { usleep(50000); if (time(0) - d0 > 5) break; }
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 0;
    sl_log("su: exit=%d cmd=%s", st >> 8, cmd);
    return -2;
}

/* ---- shizuku channel: IShizukuShell.runCommand via raw binder transact ---- */
static int shizuku_exec(const char* cmd, char* out, int cap) {
    if (!g_env) return -1;
    JNIEnv* env = g_env;
    /* get the binder: ServiceManager.getService("shizuku"), fallback
     * Context.getSystemService("shizuku") */
    jstring name = (*env)->NewStringUTF(env, "shizuku");
    jobject b = jni_static_with(env, "android/os/ServiceManager", "getService",
                                "(Ljava/lang/String;)Landroid/os/IBinder;", name);
    if (!b) {
        jobject ctx = jni_static(env, "android/app/ActivityThread",
                                  "currentApplication", "()Landroid/app/Application;");
        if (ctx) {
            jclass ctxc = (*env)->GetObjectClass(env, ctx);
            jmethodID gp = ctxc ? (*env)->GetMethodID(env, ctxc, "getSystemService",
                "(Ljava/lang/String;)Ljava/lang/Object;") : 0;
            if (gp) b = (*env)->CallObjectMethod(env, ctx, gp, name);
            if ((*env)->ExceptionOccurred(env)) { (*env)->ExceptionClear(env); b = 0; }
            if (ctxc) (*env)->DeleteLocalRef(env, ctxc);
            (*env)->DeleteLocalRef(env, ctx);
        }
    }
    (*env)->DeleteLocalRef(env, name);
    if (!b) { sl_log("su(shizuku): no binder for service 'shizuku'"); return -1; }

    int ok = 0;
    jclass bclass = (*env)->GetObjectClass(env, b);
    jclass parcel = (*env)->FindClass(env, "android/os/Parcel");
    jmethodID tr   = bclass ? (*env)->GetMethodID(env, bclass, "transact",
                          "(I[Landroid/os/Parcel;Landroid/os/Parcel;I)Z") : 0;
    jmethodID obtain = parcel ? (*env)->GetStaticMethodID(env, parcel, "obtain", "()Landroid/os/Parcel;") : 0;
    jmethodID recycleM = parcel ? (*env)->GetMethodID(env, parcel, "recycle", "()V") : 0;
    jmethodID wTok = parcel ? (*env)->GetMethodID(env, parcel, "writeInterfaceToken", "(Ljava/lang/String;)V") : 0;
    jmethodID wStr = parcel ? (*env)->GetMethodID(env, parcel, "writeString", "(Ljava/lang/String;)V") : 0;
    jmethodID rStr = parcel ? (*env)->GetMethodID(env, parcel, "readString", "()Ljava/lang/String;") : 0;
    if (tr && obtain && wTok && wStr && rStr) {
        jobject data = (*env)->CallStaticObjectMethod(env, parcel, obtain);
        jobject reply = (*env)->CallStaticObjectMethod(env, parcel, obtain);
        jstring tok = (*env)->NewStringUTF(env, "moe.shizuku.api.IShizukuShell");
        jstring cstr = (*env)->NewStringUTF(env, cmd);
        (*env)->CallVoidMethod(env, data, wTok, tok);
        (*env)->CallVoidMethod(env, data, wStr, cstr);
        jboolean okb = (*env)->CallBooleanMethod(env, b, tr, 1, data, reply, 0);
        if ((*env)->ExceptionOccurred(env)) (*env)->ExceptionClear(env);
        if (okb) {
            jstring res = (*env)->CallObjectMethod(env, reply, rStr);
            if ((*env)->ExceptionOccurred(env)) { (*env)->ExceptionClear(env); res = 0; }
            if (res) {
                const char* utf = (*env)->GetStringUTFChars(env, res, 0);
                if (utf && cap > 1) snprintf(out, (size_t)cap, "%s", utf);
                if (utf) (*env)->ReleaseStringUTFChars(env, res, utf);
                (*env)->DeleteLocalRef(env, res);
                ok = 1;
            }
        } else
            sl_log("su(shizuku): transact(1) failed (IShizukuShell unavailable on this Shizuku build?)");
        if (tok) (*env)->DeleteLocalRef(env, tok);
        if (cstr) (*env)->DeleteLocalRef(env, cstr);
        if (data) (*env)->DeleteLocalRef(env, data);
        if (reply) (*env)->DeleteLocalRef(env, reply);
    }
    if (parcel) (*env)->DeleteLocalRef(env, parcel);
    if (bclass) (*env)->DeleteLocalRef(env, bclass);
    (*env)->DeleteLocalRef(env, b);
    return ok ? 0 : -3;
}

int sl_priv_su(const char* cmd, char* out, int cap) {
    if (!cmd || !out || cap <= 1) return -1;
    out[0] = 0;
    if (g_priv.root && su_exec(g_priv.su_path, cmd, out, cap) == 0) return 0;
    if (g_priv.shizuku && shizuku_exec(cmd, out, cap) == 0) return 0;
    sl_log("su: no usable channel (root=%d shizuku=%d)", g_priv.root, g_priv.shizuku);
    return -1;
}

/* ---- il.open_as_root: fd passing from a root daemon over unix socket ---- */
#define SU_DAEMON_SOCK "/data/local/tmp/stlua-su.sock"

int sl_priv_open_as_root(const char* path, int flags, int* fd) {
    if (!path || !fd) return -1;
    *fd = -1;
    /* Protocol: "OPEN\0<flags>\0<path>\0" -> "OK\0" + fd via SCM_RIGHTS.
     * The daemon (shipped with the Magisk module) does open() as uid 0. */
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) { sl_log("open_as_root: socket() failed (%s)", strerror(errno)); return -1; }
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", SU_DAEMON_SOCK);
    if (connect(s, (struct sockaddr*)&a, sizeof a) != 0) {
        close(s);
        sl_log("open_as_root: no root daemon at %s (use il.su instead)", SU_DAEMON_SOCK);
        return -1;
    }
    char hdr[560];
    int hl = snprintf(hdr, sizeof hdr, "OPEN\0%d\0%s\0", flags, path);
    if (write(s, hdr, (size_t)hl) != hl) { close(s); return -1; }
    char cbuf[64];
    struct msghdr mh;
    memset(&mh, 0, sizeof mh);
    struct iovec iov = { cbuf, sizeof cbuf };
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof cbuf;
    ssize_t r = recvmsg(s, &mh, 0);
    if (r <= 0) { close(s); sl_log("open_as_root: daemon hung up"); return -1; }
    cbuf[r < (ssize_t)sizeof cbuf - 1 ? r : (ssize_t)sizeof cbuf - 1] = 0;
    for (struct cmsghdr* cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm)) {
        if (cm->cmsg_type == SCM_RIGHTS && cm->cmsg_len >= CMSG_LEN(sizeof(int))) {
            *fd = *(int*)(CMSG_DATA(cm));
            close(s);
            sl_log("open_as_root: fd=%d for %s (root daemon)", *fd, path);
            return 0;
        }
    }
    close(s);
    sl_log("open_as_root: no fd in reply ('%s')", cbuf);
    return -1;
}

void sl_priv_describe(char* out, int cap) {
    snprintf(out, (size_t)cap, "root=%d shizuku=%d uid=%d su=%s",
             g_priv.root, g_priv.shizuku, g_priv.uid, g_priv.root ? g_priv.su_path : "-");
}
