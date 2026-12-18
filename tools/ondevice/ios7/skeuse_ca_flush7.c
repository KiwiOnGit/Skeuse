/*
 * Skeuse - iOS 7.1.2 on iPhone SE (1st gen, A9).
 * Port of tools/skeuse_ca_flush.c for iOS 7.1.2 (11D257) QuartzCore.
 * Hooks libGFXShar10.dylib dlsym to flush gldFlushContext on gldSetInteger(0x2c1)
 * (or SwapBegin fallback) and adds vsync disable grace.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <syslog.h>

struct mach_header;
extern uint32_t _dyld_image_count(void);
extern const struct mach_header *_dyld_get_image_header(uint32_t i);
extern const char *_dyld_get_image_name(uint32_t i);
extern void _dyld_register_func_for_add_image(void (*f)(const struct mach_header *, intptr_t));

#define OFF_PATH  "/private/var/tmp/skeuse_no_caflush"
#define QC_NAME   "/System/Library/Frameworks/QuartzCore.framework/QuartzCore"
#define QC_TEXT   0x2f954000u            /* unslid QuartzCore mach header in the 11D257 armv7s cache */
#define BEGIN_PTR 0x3871defcu            /* QuartzCore __DATA -> IOMobileFramebufferSwapBegin */
#define BEGIN_FN  0x32779229u
#define VSEN_PTR  0x3871de9cu            /* -> IOMobileFramebufferEnableVSyncNotifications */
#define VSEN_FN   0x327792c1u
#define VSDIS_PTR 0x3871de8cu            /* -> IOMobileFramebufferDisableVSyncNotifications */
#define VSDIS_FN  0x327792d9u
#define GFX_NAME  "/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib"

static void cf7_log(const char *msg) {
    int fd = open("/private/var/tmp/skeuse_caflush7.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) { write(fd, msg, strlen(msg)); write(fd, "\n", 1); close(fd); }
}

#define NREG 16
static struct { const char *name; void *wrapper; void **next; } g_reg[NREG];
static unsigned g_nreg;
static void reg_wrap(const char *name, void *wrapper, void **next) {
    if (g_nreg >= NREG) return;
    g_reg[g_nreg].name = name; g_reg[g_nreg].wrapper = wrapper; g_reg[g_nreg].next = next;
    g_nreg++;
}

static void *(*g_real_dlsym)(void *, const char *);
static void *volatile g_flush_outer;
typedef void (*ps_fn)(void *, uint32_t, int32_t);
typedef void (*ti_fn)(void *, uint32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t, const void *);
typedef void (*ts_fn)(void *, uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, const void *);
static ps_fn g_ps_orig[2];
static ti_fn g_ti_orig[4];
static ts_fn g_ts_orig[4];
static volatile int g_ps_logn, g_tx_logn;
static void log_ps(int idx, void *gc, uint32_t pname, int32_t param) {
    if (g_ps_logn < 30) {
        int n = __sync_fetch_and_add(&g_ps_logn, 1);
        if (n < 30) {
            char b[96];
            snprintf(b, sizeof b, "ps[%d] gc=%p pname=%#x param=%d", idx, gc, pname, param);
            cf7_log(b);
        }
    }
    g_ps_orig[idx](gc, pname, param);
}
static void w_ps0(void *gc, uint32_t p, int32_t v) { log_ps(0, gc, p, v); }
static void w_ps1(void *gc, uint32_t p, int32_t v) { log_ps(1, gc, p, v); }
#include <stdlib.h>
static uintptr_t g_qc_slide;
static int bpp_for(uint32_t f, uint32_t ty) {
    int c;
    switch (f) {
    case 0x1906: case 0x1909: case 0x1903: c = 1; break;
    case 0x190A: case 0x8227: c = 2; break;
    case 0x1907: c = 3; break;
    case 0x1908: case 0x80E1: c = 4; break;
    default: return 0;
    }
    switch (ty) {
    case 0x1401: return c;
    case 0x8363: case 0x8033: case 0x8034: case 0x8365: case 0x8366: return 2;
    case 0x8367: return 4;
    case 0x8D61: case 0x140B: return 2 * c;
    case 0x1406: return 4 * c;
    default: return 0;
    }
}
static void *repack_qc_img(uintptr_t lr, void *fp, int32_t l, int32_t w, int32_t h, uint32_t f, uint32_t ty, const void *px) {
    if (!px || w <= 0 || h <= 0 || l < 0 || l > 15 || !fp) return NULL;
    uintptr_t u = lr - g_qc_slide;
    if (u != 0x2f97557bu && u != 0x2f9754e3u) return NULL;
    uint32_t *img = *(uint32_t **)((char *)fp - 0x3c);
    if (!img) return NULL;
    int bpp = bpp_for(f, ty);
    if (!bpp) return NULL;
    size_t packed = (size_t)w * (size_t)bpp;
    uint32_t irb = img[0x4c / 4 + l];
    size_t dst_rb = (packed + 3u) & ~3u;
    if (irb <= dst_rb || irb > packed + 4096u) return NULL;
    if (dst_rb > (64u << 20) / (size_t)h) return NULL;
    uint8_t *dst = (uint8_t *)malloc(dst_rb * (size_t)h);
    if (!dst) return NULL;
    const uint8_t *src = (const uint8_t *)px;
    for (int32_t y = 0; y < h; y++) memcpy(dst + (size_t)y * dst_rb, src + (size_t)y * (size_t)irb, packed);
    if (g_tx_logn < 15) {
        int n = __sync_fetch_and_add(&g_tx_logn, 1);
        if (n < 15) {
            char b[128];
            snprintf(b, sizeof b, "repack %dx%d f=%#x rb=%u->%zu", w, h, f, irb, dst_rb);
            cf7_log(b);
        }
    }
    return dst;
}
#define WTI(i) static void w_ti##i(void *gc, uint32_t t, int32_t l, int32_t ifmt, int32_t w, int32_t h, uint32_t bd, uint32_t f, uint32_t ty, const void *px) { \
    void *c = repack_qc_img((uintptr_t)__builtin_return_address(0), __builtin_frame_address(1), l, w, h, f, ty, px); \
    g_ti_orig[i](gc, t, l, ifmt, w, h, bd, f, ty, c ? c : px); \
    free(c); }
#define WTS(i) static void w_ts##i(void *gc, uint32_t t, int32_t l, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t f, uint32_t ty, const void *px) { \
    void *c = repack_qc_img((uintptr_t)__builtin_return_address(0), __builtin_frame_address(1), l, w, h, f, ty, px); \
    g_ts_orig[i](gc, t, l, x, y, w, h, f, ty, c ? c : px); \
    free(c); }
WTI(0) WTI(1) WTI(2) WTI(3)
WTS(0) WTS(1) WTS(2) WTS(3)
static void hook_glengin1_after_compat(void) {
    static volatile int done;
    if (done) return;
    for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++) {
        const char *nm = _dyld_get_image_name(i);
        if (nm && strstr(nm, "/GLEngin1.bundle/GLEngin1")) {
            uintptr_t slide = (uintptr_t)_dyld_get_image_header(i) - 0x2cf48000u;
            volatile uint32_t *s0 = (volatile uint32_t *)(0x2d02c9d0u + slide);
            if (*s0 == 0x2cf7abf5u + (uint32_t)slide) return; /* wait until skeuse_gl_rowbytes runs */
            done = 1;
            volatile uint32_t *s1 = (volatile uint32_t *)(0x2d02c9ccu + slide);
            g_ps_orig[0] = (ps_fn)(uintptr_t)*s0; *s0 = (uint32_t)(uintptr_t)w_ps0;
            g_ps_orig[1] = (ps_fn)(uintptr_t)*s1; *s1 = (uint32_t)(uintptr_t)w_ps1;
            static const uint32_t ti_va[4] = { 0x2d02c028u, 0x2d02ced0u, 0x2d02ced4u, 0x2d02c02cu };
            static const uint32_t ts_va[4] = { 0x2d02ced8u, 0x2d02cedcu, 0x2d02c030u, 0x2d02c034u };
            void *ti_w[4] = { w_ti0, w_ti1, w_ti2, w_ti3 };
            void *ts_w[4] = { w_ts0, w_ts1, w_ts2, w_ts3 };
            for (int k = 0; k < 4; k++) {
                volatile uint32_t *p = (volatile uint32_t *)(ti_va[k] + slide);
                g_ti_orig[k] = (ti_fn)(uintptr_t)*p; *p = (uint32_t)(uintptr_t)ti_w[k];
                volatile uint32_t *q = (volatile uint32_t *)(ts_va[k] + slide);
                g_ts_orig[k] = (ts_fn)(uintptr_t)*q; *q = (uint32_t)(uintptr_t)ts_w[k];
            }
            cf7_log("wrapped GLEngin1 ps/ti/ts after compat");
            break;
        }
    }
}
static void *my_dlopen(const char *path, int mode) {
    void *h = dlopen(path, mode);
    if (path && strstr(path, "GLEngin1")) hook_glengin1_after_compat();
    return h;
}
struct interpose_s { void *rep, *orig; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose_s ip_dlopen[] = { {(void *)my_dlopen, (void *)dlopen} };
static void *w_dlsym(void *h, const char *name) {
    void *r = g_real_dlsym(h, name);
    if (!r || !name || name[0] != 'g') return r;
    for (unsigned i = 0; i < g_nreg; i++)
        if (!strcmp(name, g_reg[i].name)) {
            if (*g_reg[i].next && *g_reg[i].next != r) continue;
            *g_reg[i].next = r;
            r = g_reg[i].wrapper;
        }
    if (!strcmp(name, "gldFlushContext") && !g_flush_outer) g_flush_outer = r;
    return r;
}

static volatile uint32_t *import_slot(const struct mach_header *mh, intptr_t slide, const char *sym) {
    const uint8_t *p = (const uint8_t *)mh;
    if (((const uint32_t *)p)[0] != 0xfeedfaceu) return NULL;
    uint32_t ncmds = ((const uint32_t *)p)[4];
    const uint8_t *c = p + 28;
    const uint32_t *symtab = NULL, *dysym = NULL;
    uint32_t le_vm = 0, le_fo = 0; int have_le = 0;
    for (uint32_t i = 0; i < ncmds; i++, c += ((const uint32_t *)c)[1]) {
        const uint32_t *w = (const uint32_t *)c;
        if (w[0] == 2) symtab = w;
        else if (w[0] == 0xb) dysym = w;
        else if (w[0] == 1 && !memcmp(c + 8, "__LINKEDIT", 11)) { le_vm = w[6]; le_fo = w[8]; have_le = 1; }
    }
    if (!symtab || !dysym || !have_le) return NULL;
    uintptr_t le = (uintptr_t)le_vm + (uintptr_t)slide - le_fo;
    const uint32_t *ind = (const uint32_t *)(le + dysym[14]);
    uint32_t nind = dysym[15], nsyms = symtab[3];
    const uint8_t *nl = (const uint8_t *)(le + symtab[2]);
    const char *str = (const char *)(le + symtab[4]);
    c = p + 28;
    for (uint32_t i = 0; i < ncmds; i++, c += ((const uint32_t *)c)[1]) {
        const uint32_t *w = (const uint32_t *)c;
        if (w[0] != 1) continue;
        const uint32_t *sec = w + 14;
        for (uint32_t k = 0; k < w[12]; k++, sec += 17) {
            uint32_t type = sec[14] & 0xff;
            if (type != 6 && type != 7) continue;
            for (uint32_t j = 0; j < sec[9] / 4; j++) {
                uint32_t si = sec[15] + j;
                if (si >= nind) break;
                uint32_t idx = ind[si];
                if (idx & 0xc0000000u || idx >= nsyms) continue;
                if (!strcmp(str + *(const uint32_t *)(nl + 12 * idx), sym))
                    return (volatile uint32_t *)(sec[8] + (uintptr_t)slide + 4 * j);
            }
        }
    }
    return NULL;
}

static int image_named(const struct mach_header *mh, const char *want) {
    for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++)
        if (_dyld_get_image_header(i) == mh) {
            const char *nm = _dyld_get_image_name(i);
            return nm && !strcmp(nm, want);
        }
    return 0;
}

static uint32_t text_size(const struct mach_header *mh) {
    const uint8_t *c = (const uint8_t *)mh + 28;
    for (uint32_t i = 0, n = ((const uint32_t *)mh)[4]; i < n; i++, c += ((const uint32_t *)c)[1])
        if (((const uint32_t *)c)[0] == 1 && !memcmp(c + 8, "__TEXT", 7)) return ((const uint32_t *)c)[7];
    return 0;
}

static void on_add_image(const struct mach_header *mh, intptr_t slide) {
    static volatile uint32_t done;
    if (done || !image_named(mh, GFX_NAME)) return;
    volatile uint32_t *slot = import_slot(mh, slide, "_dlsym");
    if (!slot) { cf7_log("no _dlsym slot in libGFXShar10"); return; }
    uint32_t cur = *slot, lo = (uint32_t)(uintptr_t)mh;
    if (cur != (uint32_t)(uintptr_t)g_real_dlsym && !(cur >= lo && cur < lo + text_size(mh))) {
        cf7_log("libGFXShar10 dlsym slot unexpected");
        return;
    }
    done = 1;
    *slot = (uint32_t)(uintptr_t)w_dlsym;
    cf7_log("hooked libGFXShar10 _dlsym");
}

typedef uint32_t (*gld2_fn)(void *, uint32_t);
typedef uint32_t (*gld1_fn)(void *);
typedef uint32_t (*gldseti_fn)(void *, uint32_t, const int32_t *);
typedef int (*begin_fn)(void *, int *);
static gld2_fn g_update_next;
static gld1_fn g_flush_next, g_destroy_next;
static gldseti_fn g_seti_next;
static begin_fn g_begin;
static void *(*g_pthread_self)(void);
static int g_flush_on;
static volatile int g_token_seen;

#define NTHR 8
static struct { void *volatile thr; void *volatile ctx; } g_thr[NTHR];

static uint32_t w_update(void *ctx, uint32_t flags) {
    void *me = g_pthread_self();
    for (int i = 0; i < NTHR; i++) {
        void *t = g_thr[i].thr;
        if (t == me || (!t && __sync_bool_compare_and_swap(&g_thr[i].thr, NULL, me))) { g_thr[i].ctx = ctx; break; }
    }
    return g_update_next(ctx, flags);
}
static uint32_t w_flush(void *ctx) { return g_flush_next(ctx); }
static uint32_t w_destroy(void *ctx) {
    for (int i = 0; i < NTHR; i++)
        __sync_bool_compare_and_swap(&g_thr[i].ctx, ctx, NULL);
    return g_destroy_next(ctx);
}
static uint32_t w_seti(void *ctx, uint32_t pname, const int32_t *params) {
    uint32_t r = g_seti_next(ctx, pname, params);
    gld1_fn flush = (gld1_fn)g_flush_outer;
    if (pname == 0x2c1 && ctx && flush && g_flush_next) {
        if (!g_token_seen) { g_token_seen = 1; cf7_log("0x2c1 swap-token flush active"); }
        flush(ctx);
    }
    return r;
}

static int w_begin(void *fb, int *id) {
    gld1_fn flush = (gld1_fn)g_flush_outer;
    if (g_flush_on && !g_token_seen && flush && g_flush_next) {
        void *me = g_pthread_self();
        for (int i = 0; i < NTHR; i++)
            if (g_thr[i].thr == me) {
                void *ctx = g_thr[i].ctx;
                if (ctx) flush(ctx);
                break;
            }
    }
    return g_begin(fb, id);
}

/* vsync disable grace */
#define VSYNC_GRACE_TICKS 30
#define NOGRACE_PATH "/private/var/tmp/skeuse_no_vsyncgrace"
typedef void (*vscb_fn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef int (*vsen_fn)(void *, void *, void *);
typedef int (*vsdis_fn)(void *);
static pthread_mutex_t g_vmtx = PTHREAD_MUTEX_INITIALIZER;
static int (*g_mtx_lock)(pthread_mutex_t *), (*g_mtx_unlock)(pthread_mutex_t *);
static int g_grace_on, g_pend, g_real_on;
static void *g_prim_fb;
static uint32_t g_en_refcon;
static vsen_fn g_vsen;
static vsdis_fn g_vsdis;
static vscb_fn g_vscb;

static void w_vscb(uint32_t a0, uint32_t c_lo, uint32_t c_hi, uint32_t t_lo, uint32_t t_hi, uint32_t d_lo, uint32_t d_hi, uint32_t refcon) {
    if (g_grace_on) {
        g_mtx_lock(&g_vmtx);
        if (g_pend && refcon == g_en_refcon) {
            if (--g_pend == 0) { g_vsdis(g_prim_fb); g_real_on = 0; }
            g_mtx_unlock(&g_vmtx);
            return;
        }
        g_mtx_unlock(&g_vmtx);
    }
    g_vscb(a0, c_lo, c_hi, t_lo, t_hi, d_lo, d_hi, refcon);
}
static int w_vsen(void *fb, void *cb, void *refcon) {
    g_mtx_lock(&g_vmtx);
    if (!g_prim_fb && fb) g_prim_fb = fb;
    if (fb != g_prim_fb) { int r = g_vsen(fb, cb, refcon); g_mtx_unlock(&g_vmtx); return r; }
    if (cb && (!g_vscb || g_vscb == (vscb_fn)cb)) { g_vscb = (vscb_fn)cb; cb = (void *)w_vscb; }
    if (g_pend && cb == (void *)w_vscb && (uint32_t)(uintptr_t)refcon == g_en_refcon) {
        g_pend = 0; g_mtx_unlock(&g_vmtx); return 0;
    }
    if (g_pend) { g_vsdis(g_prim_fb); g_pend = 0; g_real_on = 0; }
    int r = g_vsen(fb, cb, refcon);
    if (!r) { g_real_on = 1; g_en_refcon = (uint32_t)(uintptr_t)refcon; }
    g_mtx_unlock(&g_vmtx);
    return r;
}
static int w_vsdis(void *fb) {
    g_mtx_lock(&g_vmtx);
    if (fb != g_prim_fb) { int r = g_vsdis(fb); g_mtx_unlock(&g_vmtx); return r; }
    if (g_grace_on && g_real_on) {
        if (!g_pend) g_pend = VSYNC_GRACE_TICKS;
        g_mtx_unlock(&g_vmtx);
        return 0;
    }
    int r = g_vsdis(fb);
    if (!r) g_real_on = 0;
    g_mtx_unlock(&g_vmtx);
    return r;
}

__attribute__((constructor))
static void skeuse_ca_flush7_init(void) {
    const char *(*getprogname_)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *me = getprogname_ ? getprogname_() : NULL;
    if (!me || strcmp(me, "backboardd")) return;
    *(void **)&g_real_dlsym = dlsym(RTLD_DEFAULT, "dlsym");
    *(void **)&g_pthread_self = dlsym(RTLD_DEFAULT, "pthread_self");
    int (*vm_protect_)(unsigned, uint32_t, uint32_t, int, int) =
        (int (*)(unsigned, uint32_t, uint32_t, int, int))dlsym(RTLD_DEFAULT, "vm_protect");
    unsigned *task_self = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
    if (!g_real_dlsym || !g_pthread_self || !vm_protect_ || !task_self) return;

    const struct mach_header *qc = NULL;
    for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++) {
        const char *nm = _dyld_get_image_name(i);
        if (nm && !strcmp(nm, QC_NAME)) { qc = _dyld_get_image_header(i); break; }
    }
    if (!qc) { cf7_log("QuartzCore not found"); return; }
    uint32_t slide = (uint32_t)(uintptr_t)qc - QC_TEXT;
    g_qc_slide = slide;
    void **p = (void **)(uintptr_t)(BEGIN_PTR + slide);
    if ((uint32_t)(uintptr_t)*p != BEGIN_FN + slide) {
        cf7_log("SwapBegin pointer mismatch");
        return;
    }
    if (vm_protect_(*task_self, (BEGIN_PTR + slide) & ~0xfffu, 0x1000, 0, 3)) {
        cf7_log("vm_protect failed");
        return;
    }
    g_flush_on = access(OFF_PATH, F_OK) != 0;
    if (g_flush_on) {
        reg_wrap("gldUpdateDrawFramebuffer", (void *)w_update, (void **)&g_update_next);
        reg_wrap("gldFlushContext", (void *)w_flush, (void **)&g_flush_next);
        reg_wrap("gldDestroyContext", (void *)w_destroy, (void **)&g_destroy_next);
        reg_wrap("gldSetInteger", (void *)w_seti, (void **)&g_seti_next);
    }
    g_begin = (begin_fn)*p;
    *p = (void *)w_begin;

    void **pen = (void **)(uintptr_t)(VSEN_PTR + slide), **pdis = (void **)(uintptr_t)(VSDIS_PTR + slide);
    *(void **)&g_mtx_lock = dlsym(RTLD_DEFAULT, "pthread_mutex_lock");
    *(void **)&g_mtx_unlock = dlsym(RTLD_DEFAULT, "pthread_mutex_unlock");
    if (access(NOGRACE_PATH, F_OK) != 0 && g_mtx_lock && g_mtx_unlock &&
        (uint32_t)(uintptr_t)*pen == VSEN_FN + slide && (uint32_t)(uintptr_t)*pdis == VSDIS_FN + slide) {
        g_grace_on = 1;
        g_vsen = (vsen_fn)*pen; g_vsdis = (vsdis_fn)*pdis;
        *pen = (void *)w_vsen; *pdis = (void *)w_vsdis;
    }
    _dyld_register_func_for_add_image(on_add_image);
    cf7_log("skeuse_ca_flush7 installed OK");
}
