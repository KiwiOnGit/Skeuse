/* skeuse_glcd: arm64 OpenGL ES shader compile helper for the A7 (iPhone 5s).
 * iOS 10's AGXGLDriver sends shaders to AGXCompilerService.xpc, which iOS 6 cannot host. This does the same job
 * (GLCompiler* in AGXCompilerCore) over a unix socket; libSkeuSEGLC.dylib is the client. Modelled on skeuse_mtlcd. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#define SOCK_PATH "/private/var/mobile/Library/Caches/skeuse_glcd.sock"
#define CORE "/System/Library/PrivateFrameworks/AGXCompilerCore.framework/AGXCompilerCore"
#define MAGIC_REQ 0x514c4c47u
#define MAGIC_RSP 0x524c4c47u
#define MAX_BLOB (64u << 20)
#define LOG(...) do { fprintf(stderr, "skeuse_glcd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* signatures read from AGXCompilerService (14D27, iPhone6,1) */
static void *(*glc_create)(const void *opts, size_t optlen, uint32_t arch);
static int (*glc_build)(void *ctx, const void *state, size_t statelen, const void *bc, size_t bclen, uint32_t arch, void **reply, size_t *replylen);
static void (*glc_release)(void *ctx);
static void *ctx; static uint32_t ctx_arch;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int rd(int fd, void *b, size_t n) { uint8_t *p = b; while (n) { ssize_t r = read(fd, p, n); if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; } p += r; n -= (size_t)r; } return 0; }
static int wr(int fd, const void *b, size_t n) { const uint8_t *p = b; while (n) { ssize_t r = write(fd, p, n); if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; } p += r; n -= (size_t)r; } return 0; }

static int serve(int fd) {   /* request: magic, arch, state len, bitcode len; reply: magic, success, len */
    uint32_t h[4];
    if (rd(fd, h, sizeof h)) return -1;
    if (h[0] != MAGIC_REQ || h[2] > MAX_BLOB || h[3] > MAX_BLOB) { LOG("bad request"); return -1; }
    void *st = malloc(h[2] + 1), *bc = malloc(h[3] + 1), *out = NULL; size_t n = 0; int rc = -1;
    if (st && bc && !rd(fd, st, h[2]) && !rd(fd, bc, h[3])) {
        pthread_mutex_lock(&lock);
        if (!ctx) { ctx = glc_create(NULL, 0, h[1]); ctx_arch = h[1]; LOG("context %p for architecture %#x", ctx, h[1]); }
        int good = 0;   /* sent under the XPC key "error", which is true on success */
        if (ctx && ctx_arch == h[1]) good = glc_build(ctx, st, h[2], bc, h[3], h[1], &out, &n) & 0xff;
        if (n > MAX_BLOB || (n && !out)) { n = 0; good = 0; }
        if (!good) LOG("compile failed: state %u bitcode %u reply %zu", h[2], h[3], n);
        uint32_t r[3] = { MAGIC_RSP, (uint32_t)good, (uint32_t)n };
        rc = wr(fd, r, sizeof r) || (n && wr(fd, out, n)) ? -1 : 0;
        if (ctx) glc_release(ctx);
        pthread_mutex_unlock(&lock);
    }
    free(st); free(bc);
    return rc;
}
static void *conn(void *a) { int fd = (int)(intptr_t)a; while (!serve(fd)) {} close(fd); return NULL; }

int main(void) {
    signal(SIGPIPE, SIG_IGN); setvbuf(stderr, NULL, _IOLBF, 0);
    void *l = dlopen(CORE, RTLD_NOW);
    if (!l) { LOG("dlopen: %s", dlerror()); return 1; }
    *(void **)&glc_create = dlsym(l, "GLCompilerCreate"); *(void **)&glc_build = dlsym(l, "GLCompilerBuildRequest"); *(void **)&glc_release = dlsym(l, "GLCompilerReleaseReply");
    if (!glc_create || !glc_build || !glc_release) { LOG("GLCompiler* missing"); return 1; }
    int s = socket(AF_UNIX, SOCK_STREAM, 0); struct sockaddr_un sa = { .sun_family = AF_UNIX };
    strncpy(sa.sun_path, SOCK_PATH, sizeof sa.sun_path - 1); unlink(SOCK_PATH);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) || chmod(SOCK_PATH, 0600) || listen(s, 16)) { LOG("socket: %s", strerror(errno)); return 1; }
    LOG("ready");
    for (;;) {
        int c = accept(s, NULL, NULL); if (c < 0) { if (errno != EINTR) sleep(1); continue; }
        uid_t u; gid_t g; if (getpeereid(c, &u, &g) || (u != 0 && u != 501)) { close(c); continue; }   /* root or mobile only */
        pthread_t t; if (pthread_create(&t, NULL, conn, (void *)(intptr_t)c)) close(c); else pthread_detach(t);
    }
}
