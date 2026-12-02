/* log.c — worker-critical log goes to the INT path (/data/data, f2fs — fast,
 * no FUSE), so the stlua worker never blocks on /sdcard write-back. A
 * background mirror thread appends new INT content into the user-readable
 * EXT (/sdcard) log, best-effort: only that thread ever touches FUSE.
 * Also keeps an in-memory ring for stlua.tail().
 */
#include "stlua.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

static char g_log_path[512] = "/data/data/" SL_PKG_DEFAULT "/files/stlua.log";
static char g_mirror_path[512];           /* EXT mirror (user-readable); empty = off */
static off_t g_mirror_off;                /* bytes of g_log_path already mirrored */
static pthread_t g_mirror_thread;
static int g_mirror_started;

static char ring[8][256];
static int ring_i;

/* sl_log writes the INT primary path. Single-threaded by design: only the
 * stlua worker calls it (il.* Lua fns run on that thread) and the
 * SIGSEGV/SIGBUS handler logs via raw write() (fs_write), never sl_log.
 * No lock is taken, so a siglongjmp recovery can never latch a mutex and
 * wedge the next call. The INT path is f2fs — no FUSE, no write-back stall. */
void sl_log(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n >= (int)sizeof line) n = sizeof line - 1;

    FILE* f = fopen(g_log_path, "a");
    if (f) {
        time_t t = time(0);
        struct tm tm;
        localtime_r(&t, &tm);
        fprintf(f, "[%02d-%02d %02d:%02d:%02d] ", tm.tm_mon+1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        fwrite(line, 1, (size_t)n, f);
        fputc('\n', f);
        fclose(f);
    }
    int rn = n > 254 ? 254 : n;
    memcpy(ring[ring_i], line, rn);
    ring[ring_i][rn] = 0;
    ring_i = (ring_i + 1) & 7;
}

/* One INT->EXT mirror increment. Best-effort: if the FUSE (EXT) side is busy
 * (game loading /sdcard heavily), this round just skips and retries next
 * tick. Only the mirror thread blocks on FUSE — never the worker. */
static void mirror_once(void) {
    if (!g_mirror_path[0]) return;
    struct stat st;
    if (stat(g_log_path, &st)) return;
    long long sz = (long long)st.st_size;
    if (sz < (long long)g_mirror_off) g_mirror_off = 0;   /* INT truncated/rotated */
    if (sz == (long long)g_mirror_off) return;

    FILE* in = fopen(g_log_path, "rb");
    if (!in) return;
    if (fseeko(in, g_mirror_off, SEEK_SET) != 0) { fclose(in); return; }
    FILE* out = fopen(g_mirror_path, "a");
    if (!out) { fclose(in); return; }                     /* FUSE busy: retry next tick */
    char buf[8192];
    off_t wrote = 0;
    size_t rd;
    while ((rd = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, rd, out) != rd) break;         /* FUSE hiccup: stop, retry */
        wrote += (off_t)rd;
    }
    fclose(out);
    fclose(in);
    if (wrote > 0) g_mirror_off += wrote;
}

static void* mirror_thread(void* arg) {
    (void)arg;
    for (;;) {
        usleep(2000000);   /* 2s: EXT log lags INT by at most ~2s */
        mirror_once();
    }
    return 0;
}

/* Lua-visible */
void sl_log_set_dir(const char* dir) {
    snprintf(g_log_path, sizeof g_log_path, "%s/stlua.log", dir);
}

/* Start mirroring the INT log (g_log_path) into the EXT log (ext_path).
 * Begins at the current INT tail (so only this session's lines are mirrored,
 * not prior runs' history). Spawns one detached thread; idempotent. */
void sl_log_set_mirror(const char* ext_path) {
    if (!ext_path || !ext_path[0]) return;
    snprintf(g_mirror_path, sizeof g_mirror_path, "%s", ext_path);
    struct stat st;
    g_mirror_off = stat(g_log_path, &st) ? 0 : (off_t)st.st_size;
    if (!g_mirror_started) {
        if (pthread_create(&g_mirror_thread, 0, mirror_thread, 0) == 0) {
            pthread_detach(g_mirror_thread);
            g_mirror_started = 1;
        }
    }
}

int sl_log_ring(char* out, int cap, int maxlines) {
    /* newest last; out filled with '\n'-separated lines, no trailing NUL count */
    int pos = 0;
    int start = ring_i;
    for (int k = 0; k < 8 && k < maxlines; k++) {
        int idx = (start - 1 - k + 64) & 7;
        int len = (int)strlen(ring[idx]);
        if (len > 0 && pos + len + 1 < cap) {
            memcpy(out + pos, ring[idx], (size_t)len + 1);
            pos += len + 1;
        }
    }
    return pos;
}
