/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/* skeuse_mtlcd: arm64 Metal shader compile helper (GPU Milestone 2).
 * iOS 10's Metal compiler (MTLCompiler.framework -> AGXCompilerCore.framework) only exists as arm64. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <dlfcn.h>
#include <pthread.h>
#include <limits.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

/* mobile-owned dir, not sticky world-writable /private/var/tmp: no pre-created socket can block or hijack the
 * daemon (r19b P1), and a root-owned socket left by older builds can't make the mobile daemon's unlink fail */
#define SOCK_PATH   "/private/var/mobile/Library/Caches/skeuse_mtlcd.sock"
#define MTLC_LIB    "/System/Library/PrivateFrameworks/MTLCompiler.framework/MTLCompiler"
#define MAGIC_REQ   0x514c544du   /* 'MTLQ' */
#define MAGIC_RSP   0x524c544du   /* 'MTLR' */
#define MAX_PATH_LEN  1024u
/* The only compiler plugin this helper will load (r19 B: the path came from the client unchecked, so any
 * local process could make it dlopen arbitrary code). Compared after realpath(), so ../ and symlinks
 * cannot reach anything else. shortcut: one plugin; add paths here if another GPU family's plugin appears. */
#define PLUGIN_OK     "/System/Library/PrivateFrameworks/AGXCompilerCore.framework/AGXCompilerCore"
#define MAX_BLOB      (64u << 20) /* 64 MB per field */

typedef void (^mtlc_reply_t)(uint32_t err, const void *data, size_t len, const char *msg);
static void *(*svc_create)(void);
static int   (*svc_set_plugin)(void *ctx, const char *path, const void *td, size_t tdlen);
static void  (*svc_build)(void *ctx, int plugin, int type, const void *data, size_t len, mtlc_reply_t cb);
static void *svc_ctx;
static pthread_mutex_t svc_lock = PTHREAD_MUTEX_INITIALIZER;

#define LOG(...) do { fprintf(stderr, "skeuse_mtlcd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

static int read_full(int fd, void *buf, size_t n) {
    uint8_t *p = buf;
    while (n) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; }
        p += r; n -= (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = buf;
    while (n) {
        ssize_t r = write(fd, p, n);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; }
        p += r; n -= (size_t)r;
    }
    return 0;
}

static int send_reply(int fd, uint32_t err, const char *msg, const void *data, uint32_t len) {
    uint32_t mlen = msg ? (uint32_t)strlen(msg) + 1 : 0;
    uint32_t hdr[4] = { MAGIC_RSP, err, mlen, len };
    if (write_full(fd, hdr, sizeof hdr)) return -1;
    if (mlen && write_full(fd, msg, mlen)) return -1;
    if (len && write_full(fd, data, len)) return -1;
    return 0;
}

/* Compile one request (serialized like MTLCompilerService's queue) and send the response. */
static int compile_and_reply(int fd, const char *path, const void *td, uint32_t tdlen,
                             uint32_t type, const void *data, uint32_t len) {
    __block uint32_t r_err = 1;
    __block char *r_msg = NULL;
    __block void *r_data = NULL;
    __block uint32_t r_len = 0;
    __block int called = 0;

    char real[PATH_MAX];
    if (!realpath(path, real) || strcmp(real, PLUGIN_OK)) {
        LOG("refused compiler plugin path %s", path);
        return send_reply(fd, 2, "- Could not load compiler plugin (not allowed)", NULL, 0);
    }
    pthread_mutex_lock(&svc_lock);
    int plugin = svc_set_plugin(svc_ctx, real, td, tdlen);
    if (plugin == -1) {
        asprintf(&r_msg, "- Could not load compiler plugin at %s", path);
        r_err = 2;   /* what MTLCompilerService reports for this case */
    } else {
        svc_build(svc_ctx, plugin, (int)type, data, len, ^(uint32_t err, const void *d, size_t n, const char *msg) {
            called = 1;
            r_err = err;
            if (msg) r_msg = strdup(msg);
            if (!err && n) {
                if (d && n <= MAX_BLOB && (r_data = malloc(n))) {
                    memcpy(r_data, d, n);
                    r_len = (uint32_t)n;
                } else {
                    r_err = 1;
                    if (!r_msg) r_msg = strdup("skeuse_mtlcd: reply too large or out of memory");
                }
            }
        });
        if (!called) { r_err = 1; if (!r_msg) r_msg = strdup("skeuse_mtlcd: compiler returned no reply"); }
    }
    pthread_mutex_unlock(&svc_lock);

    if (r_err) LOG("request type %u failed: %u %s", type, r_err, r_msg ? r_msg : "");
    int rc = send_reply(fd, r_err, r_msg, r_err ? NULL : r_data, r_err ? 0 : r_len);
    free(r_msg); free(r_data);
    return rc;
}

/* One request; returns -1 when the connection should be dropped. */
static int serve_one(int fd) {
    uint32_t h[6];
    if (read_full(fd, h, sizeof h)) return -1;
    if (h[0] != MAGIC_REQ || h[3] == 0 || h[3] > MAX_PATH_LEN || h[4] > MAX_BLOB || h[5] > MAX_BLOB) {
        LOG("bad request header (magic %#x, path %u, target %u, data %u)", h[0], h[3], h[4], h[5]);
        return -1;
    }
    char *path = malloc(h[3]);
    uint8_t *td = h[4] ? malloc(h[4]) : NULL, *data = h[5] ? malloc(h[5]) : NULL;
    int rc = -1;
    if (path && (!h[4] || td) && (!h[5] || data) &&
        !read_full(fd, path, h[3]) && (!h[4] || !read_full(fd, td, h[4])) && (!h[5] || !read_full(fd, data, h[5]))) {
        path[h[3] - 1] = 0;
        rc = compile_and_reply(fd, path, td, h[4], h[1], data, h[5]);
    }
    free(path); free(td); free(data);
    return rc;
}

static void *conn_main(void *arg) {
    int fd = (int)(intptr_t)arg;
    while (serve_one(fd) == 0) {}
    close(fd);
    return NULL;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IOLBF, 0);

    void *lib = dlopen(MTLC_LIB, RTLD_NOW);
    if (!lib) { LOG("dlopen %s: %s", MTLC_LIB, dlerror()); return 1; }
    svc_create = (void *(*)(void))dlsym(lib, "MTLCodeGenServiceCreate");
    svc_set_plugin = (int (*)(void *, const char *, const void *, size_t))dlsym(lib, "MTLCodeGenServiceSetPluginPath");
    svc_build = (void (*)(void *, int, int, const void *, size_t, mtlc_reply_t))dlsym(lib, "MTLCodeGenServiceBuildRequest");
    if (!svc_create || !svc_set_plugin || !svc_build) { LOG("MTLCodeGenService* symbols missing"); return 1; }
    svc_ctx = svc_create();
    if (!svc_ctx) { LOG("MTLCodeGenServiceCreate returned NULL"); return 1; }

    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    strncpy(sa.sun_path, SOCK_PATH, sizeof sa.sun_path - 1);
    unlink(SOCK_PATH);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) || chmod(SOCK_PATH, 0600) || listen(s, 16)) {
        LOG("socket %s: %s", SOCK_PATH, strerror(errno));
        return 1;
    }
    LOG("ready on %s (MTLCompiler loaded, ctx %p)", SOCK_PATH, svc_ctx);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) { if (errno == EINTR) continue; LOG("accept: %s", strerror(errno)); sleep(1); continue; }
        uid_t pu; gid_t pg;
        if (getpeereid(c, &pu, &pg) || (pu != 0 && pu != 501)) { close(c); continue; }   /* root or mobile only */
        pthread_t t;
        if (pthread_create(&t, NULL, conn_main, (void *)(intptr_t)c)) { close(c); continue; }
        pthread_detach(t);
    }
}
