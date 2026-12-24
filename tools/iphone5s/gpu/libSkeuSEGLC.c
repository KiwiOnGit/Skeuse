/* libSkeuSEGLC: client half of skeuse_glcd (iPhone 5s). iOS 10's AGXCompilerConnection binds its XPC connection calls and
 * the few functions iOS 6 lacks here; XPC dictionaries and data objects stay iOS 6's own. */
typedef unsigned int u32; typedef unsigned long ul; typedef unsigned long long u64; typedef void *xo;
struct sun { unsigned char len, fam; char path[104]; };
extern int socket(int, int, int), connect(int, const void *, u32), close(int), printf(const char *, ...);
extern long read(int, void *, ul), write(int, const void *, ul);
extern void *malloc(ul), free(void *);
extern int setsockopt(int, int, int, const void *, u32);
extern xo xpc_dictionary_create(const void *, const void *, ul);
extern const void *xpc_dictionary_get_data(xo, const char *, ul *);
extern u64 xpc_dictionary_get_uint64(xo, const char *);
extern void xpc_dictionary_set_data(xo, const char *, const void *, ul), xpc_dictionary_set_bool(xo, const char *, _Bool);

static int io(int fd, void *b, ul n, int w) { char *p = b; while (n) { long r = w ? write(fd, p, n) : read(fd, p, n); if (r <= 0) return -1; p += r; n -= (ul)r; } return 0; }
static int dial(void) {
    static const char P[] = "/private/var/mobile/Library/Caches/skeuse_glcd.sock";
    struct sun a = { sizeof a, 1, {0} }; for (ul i = 0; i < sizeof P; i++) a.path[i] = P[i];
    int s = socket(1, 1, 0), one = 1; if (s < 0) return -1;
    setsockopt(s, 0xffff, 0x1022, &one, sizeof one);   /* SO_NOSIGPIPE */
    if (connect(s, &a, sizeof a)) { close(s); return -1; }
    return s;
}
/* the "connection" is only ever stored, passed back to us and released, so an empty dictionary stands in for it */
xo xpc_connection_create(const char *n, void *q) { (void)n; (void)q; return xpc_dictionary_create(0, 0, 0); }
void xpc_connection_set_event_handler(xo c, void *h) { (void)c; (void)h; }
void xpc_connection_resume(xo c) { (void)c; }
void xpc_connection_cancel(xo c) { (void)c; }
xo xpc_connection_send_message_with_reply_sync(xo c, xo m) {
    (void)c; ul sl = 0, bl = 0; void *out = 0;
    const void *s = xpc_dictionary_get_data(m, "state", &sl), *b = xpc_dictionary_get_data(m, "bitcode", &bl);
    u32 h[4] = { 0x514c4c47u, (u32)xpc_dictionary_get_uint64(m, "architecture"), s ? sl : 0, b ? bl : 0 }, r[3] = {0, 0, 0};
    int fd = dial(), ok = 0;
    if (fd >= 0) {
        ok = !io(fd, h, sizeof h, 1) && !io(fd, (void *)s, h[2], 1) && !io(fd, (void *)b, h[3], 1) && !io(fd, r, sizeof r, 0) && r[0] == 0x524c4c47u && r[2] <= (64u << 20);
        if (ok && r[2]) ok = (out = malloc(r[2])) && !io(fd, out, r[2], 0);
        close(fd);
    }
    xo d = xpc_dictionary_create(0, 0, 0);
    if (ok && r[2]) xpc_dictionary_set_data(d, "reply", out, r[2]);
    xpc_dictionary_set_bool(d, "error", ok && r[1]);   /* despite its name the key is true on success */
    free(out);
    return d;
}
/* iOS 10 only: tracing (ignored) and the on-disk shader cache (reported unavailable) */
char _os_activity_current[64];
void *_os_activity_create(void *a, const char *b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
void os_activity_scope_enter(void *a, void *b) { (void)a; (void)b; }
void os_activity_scope_leave(void *b) { (void)b; }
void _os_trace_with_buffer(void) {}
_Bool MGGetBoolAnswer(void *k) { (void)k; return 0; }
int fscache_open_with_key(void) { return -1; }
int fscache_get_cache_keys(void) { return -1; }
int fscache_maps_async(void) { return -1; }

/* ---- frame flush (backboardd only) ----
 * iOS 6 QuartzCore never flushes GL before IOMobileFramebufferSwapBegin. skeuse_ca_flush.c fixes that on the SE by wrapping
 * gld* symbols, but AGXGLDriver only hands those out through gldPopulateContextDispatch, so its hooks never bind here.
 * Do it with the public API: glFlush() on the calling thread's current EAGLContext. Off: /private/var/tmp/skeuse_no_glflush */
#define QC_NAME "/System/Library/Frameworks/QuartzCore.framework/QuartzCore"
#define QC_TEXT 0x32d2c000u      /* same constants as skeuse_ca_flush.c (10B350 armv7s cache) */
#define BEGIN_PTR 0x39794e00u
#define BEGIN_FN 0x34fdf1a1u
#define ANY ((void *)-2)         /* RTLD_DEFAULT */
extern void *dlsym(void *, const char *), *dlopen(const char *, int);
extern int strcmp(const char *, const char *), access(const char *, int);
extern void syslog(int, const char *, ...);
typedef struct { const char *fname; void *fbase; const char *sname; void *saddr; } dlinfo;
static int (*g_begin)(void *, int *); static void (*g_glflush)(void); static void *g_cls, *g_sel; static void *(*g_msg)(void *, void *);
static int w_begin(void *fb, int *id) { if (g_msg(g_cls, g_sel)) g_glflush(); return g_begin(fb, id); }
__attribute__((constructor)) static void flush_init(void) {
    const char *(*pn)(void) = dlsym(ANY, "getprogname"); const char *me = pn ? pn() : 0;
    if (!me || strcmp(me, "backboardd") || !access("/private/var/tmp/skeuse_no_glflush", 0)) return;
    u32 (*cnt)(void) = dlsym(ANY, "_dyld_image_count"); void *(*hdr)(u32) = dlsym(ANY, "_dyld_get_image_header");
    const char *(*nam)(u32) = dlsym(ANY, "_dyld_get_image_name"); int (*addr)(const void *, dlinfo *) = dlsym(ANY, "dladdr");
    int (*prot)(u32, u32, u32, int, int) = dlsym(ANY, "vm_protect"); u32 *self = dlsym(ANY, "mach_task_self_");
    void *(*getcls)(const char *) = dlsym(ANY, "objc_getClass"), *(*getsel)(const char *) = dlsym(ANY, "sel_registerName");
    void *gl = dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", 1); g_glflush = gl ? dlsym(gl, "glFlush") : 0; g_msg = dlsym(ANY, "objc_msgSend");
    if (!cnt || !hdr || !nam || !addr || !prot || !self || !getcls || !getsel || !g_glflush || !g_msg) return;
    g_cls = getcls("EAGLContext"); g_sel = getsel("currentContext"); if (!g_cls || !g_sel) return;
    for (u32 i = 0, n = cnt(); i < n; i++) {
        const char *nm = nam(i); if (!nm || strcmp(nm, QC_NAME)) continue;
        u32 slide = (u32)hdr(i) - QC_TEXT, *p = (u32 *)(BEGIN_PTR + slide); dlinfo di = {0};
        /* the slot must hold QuartzCore's own value or skeuse_ca_flush's wrapper */
        int ok = *p == BEGIN_FN + slide || (addr((void *)*p, &di) && di.fname && !strcmp(di.fname, "/usr/lib/libSkeuSECompat.dylib"));
        if (!ok || prot(*self, (u32)p & ~0xfffu, 0x1000, 0, 3)) { syslog(3, "skeuse_glc: SwapBegin slot holds %#x, not hooking", *p); return; }
        g_begin = (int (*)(void *, int *))*p; *p = (u32)w_begin;
        syslog(5, "skeuse_glc: glFlush before SwapBegin on (next %#x, slide %#x)", (u32)g_begin, slide); return;
    }
}
