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

/* skeuse_webd.c (DRAFT — work/team/drafts/, NOT applied to tools/ or deploy/)
 * Out-of-process arm64 WebKit helper daemon for iOS 6.1.4 MobileSafari (Route A). */

#include <stdint.h>
#include <stddef.h>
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
#include <CoreFoundation/CoreFoundation.h>

#include "skeuse_web_ipc.h"

#define IOSURFACE_LIB    "/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface"
#define COREGRAPHICS_LIB "/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics"
#define FOUNDATION_LIB   "/System/Library/Frameworks/Foundation.framework/Foundation"
#define WEBCORE_LIB      "/System/Library/PrivateFrameworks/WebCore.framework/WebCore"
#define WEBKITLEGACY_LIB "/System/Library/PrivateFrameworks/WebKitLegacy.framework/WebKitLegacy"

#define LOG(...) do { fprintf(stderr, "skeuse_webd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

typedef void *IOSurfaceRef;
typedef void *CGColorSpaceRef;
typedef void *CGContextRef;
typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef signed char BOOL_;

typedef struct { double x; double y; } CGPoint64;
typedef struct { double width; double height; } CGSize64;
typedef struct { CGPoint64 origin; CGSize64 size; } CGRect64;

/* kCGImageAlphaPremultipliedFirst (2) | kCGBitmapByteOrder32Little (1 << 13 = 8192) -> BGRA8888 */
#define SKEUSE_BGRA_BITMAP_INFO (2u | (2u << 12))
#define SKEUSE_PIXEL_FMT_BGRA   0x42475241u /* 'BGRA' */

/* ---------- Dynamic framework tables (all VAs verified in DSC64) ---------- */

static struct {
    IOSurfaceRef (*Create)(CFDictionaryRef props);         /* 0x1832b35c4 */
    uint32_t     (*GetID)(IOSurfaceRef s);                 /* 0x1832b3600 */
    int32_t      (*Lock)(IOSurfaceRef s, uint32_t opts, uint32_t *seed);   /* 0x1832b3790 */
    int32_t      (*Unlock)(IOSurfaceRef s, uint32_t opts, uint32_t *seed); /* 0x1832b37b4 */
    void        *(*GetBaseAddress)(IOSurfaceRef s);        /* 0x1832b38d8 */
    size_t       (*GetBytesPerRow)(IOSurfaceRef s);        /* 0x1832b3838 */
    size_t       (*GetWidth)(IOSurfaceRef s);              /* 0x1832b37f8 */
    size_t       (*GetHeight)(IOSurfaceRef s);             /* 0x1832b3818 */
    CFStringRef  kWidth;                                   /* 0x1a0f8c350 */
    CFStringRef  kHeight;                                  /* 0x1a0f8c358 */
    CFStringRef  kBytesPerElement;                         /* 0x1a0f8c338 */
    CFStringRef  kBytesPerRow;                             /* 0x1a0f8c330 */
    CFStringRef  kAllocSize;                               /* 0x1a0f8c378 */
    CFStringRef  kPixelFormat;                             /* 0x1a0f8c368 */
    CFStringRef  kIsGlobal;                                /* 0x1a0f8c328 */
} g_ios;

static struct {
    CGColorSpaceRef (*ColorSpaceCreateDeviceRGB)(void);    /* 0x182b9a5b8 */
    void            (*ColorSpaceRelease)(CGColorSpaceRef); /* 0x182dfee94 */
    CGContextRef    (*BitmapContextCreate)(void *data, size_t w, size_t h,
                                           size_t bpc, size_t bpr,
                                           CGColorSpaceRef cs, uint32_t info); /* 0x182acd5cc */
    void            (*ContextRelease)(CGContextRef);       /* 0x182d0d9fc */
    void            (*ContextFlush)(CGContextRef);         /* 0x182d1bdb0 */
    void            (*SetRGBFillColor)(CGContextRef, double r, double g, double b, double a); /* 0x182c4c80c */
    void            (*FillRect)(CGContextRef, CGRect64);   /* 0x182caf9bc */
    void            (*ScaleCTM)(CGContextRef, double sx, double sy);   /* 0x182c4b684 */
    void            (*TranslateCTM)(CGContextRef, double tx, double ty); /* 0x182c4b710 */
} g_cg;

static struct {
    Class (*getClass)(const char *);
    SEL   (*sel)(const char *);
    void *msg;
    void  (*WebKitInitialize)(void);                       /* 0x187215f90 */
    void  (*WebThreadEnable)(void);                        /* 0x1861521fc */
    void  (*WebThreadLock)(void);                          /* 0x186156e8c */
    void  (*WebThreadUnlock)(void);                        /* 0x1870115d4 */
    int   ready;
} g_wk;

#define WK_SEL(s) g_wk.sel(s)
#define WK_MSG0(r, o, s) ((r (*)(id, SEL))g_wk.msg)((o), WK_SEL(s))
#define WK_MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))g_wk.msg)((o), WK_SEL(s), (a1))
#define WK_MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))g_wk.msg)((o), WK_SEL(s), (a1), (a2))

enum {
    MODE_SMOKE    = 0,
    MODE_WEBKIT10 = 1,
};

static int g_mode = MODE_SMOKE;
static volatile sig_atomic_t g_stop = 0;

/* ---------- Per-tab state ---------- */

struct web_tab {
    uint32_t     tab_id;
    int          in_use;
    int          active;
    uint32_t     width;
    uint32_t     height;
    uint32_t     scale_x100;
    uint32_t     content_w;
    uint32_t     content_h;
    int32_t      scroll_x;
    int32_t      scroll_y;
    int32_t      last_tap_x;
    int32_t      last_tap_y;
    uint32_t     generation;
    IOSurfaceRef surface;
    uint32_t     surface_id;
    id           web_view;  /* Phase 2: WebKitLegacy WebView* */
    char         url[SKEUSE_WEB_MAX_URL + 1];
    char         title[SKEUSE_WEB_MAX_TITLE + 1];
    char         hist_prev[SKEUSE_WEB_MAX_URL + 1];
    char         hist_next[SKEUSE_WEB_MAX_URL + 1];
    uint32_t     can_back;
    uint32_t     can_fwd;
};

static struct web_tab g_tabs[SKEUSE_WEB_MAX_TABS];
static uint32_t g_next_tab_id = 1;
static pthread_mutex_t g_tab_lock = PTHREAD_MUTEX_INITIALIZER;

/* ---------- Framework loaders ---------- */

static int load_iosurface_and_cg(void) {
    void *h_ios = dlopen(IOSURFACE_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_cg  = dlopen(COREGRAPHICS_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_ios || !h_cg) {
        LOG("dlopen failed: ios=%p cg=%p (%s)", h_ios, h_cg, dlerror());
        return -1;
    }

    *(void **)&g_ios.Create         = dlsym(h_ios, "IOSurfaceCreate");
    *(void **)&g_ios.GetID          = dlsym(h_ios, "IOSurfaceGetID");
    *(void **)&g_ios.Lock           = dlsym(h_ios, "IOSurfaceLock");
    *(void **)&g_ios.Unlock         = dlsym(h_ios, "IOSurfaceUnlock");
    *(void **)&g_ios.GetBaseAddress = dlsym(h_ios, "IOSurfaceGetBaseAddress");
    *(void **)&g_ios.GetBytesPerRow = dlsym(h_ios, "IOSurfaceGetBytesPerRow");
    *(void **)&g_ios.GetWidth       = dlsym(h_ios, "IOSurfaceGetWidth");
    *(void **)&g_ios.GetHeight      = dlsym(h_ios, "IOSurfaceGetHeight");

    CFStringRef *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceWidth")))           g_ios.kWidth = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceHeight")))          g_ios.kHeight = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceBytesPerElement"))) g_ios.kBytesPerElement = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceBytesPerRow")))     g_ios.kBytesPerRow = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceAllocSize")))       g_ios.kAllocSize = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfacePixelFormat")))     g_ios.kPixelFormat = *pk;
    if ((pk = (CFStringRef *)dlsym(h_ios, "kIOSurfaceIsGlobal")))        g_ios.kIsGlobal = *pk;

    *(void **)&g_cg.ColorSpaceCreateDeviceRGB = dlsym(h_cg, "CGColorSpaceCreateDeviceRGB");
    *(void **)&g_cg.ColorSpaceRelease         = dlsym(h_cg, "CGColorSpaceRelease");
    *(void **)&g_cg.BitmapContextCreate       = dlsym(h_cg, "CGBitmapContextCreate");
    *(void **)&g_cg.ContextRelease            = dlsym(h_cg, "CGContextRelease");
    *(void **)&g_cg.ContextFlush              = dlsym(h_cg, "CGContextFlush");
    *(void **)&g_cg.SetRGBFillColor           = dlsym(h_cg, "CGContextSetRGBFillColor");
    *(void **)&g_cg.FillRect                  = dlsym(h_cg, "CGContextFillRect");
    *(void **)&g_cg.ScaleCTM                  = dlsym(h_cg, "CGContextScaleCTM");
    *(void **)&g_cg.TranslateCTM              = dlsym(h_cg, "CGContextTranslateCTM");

    if (!g_ios.Create || !g_ios.GetID || !g_ios.Lock || !g_ios.Unlock ||
        !g_ios.GetBaseAddress || !g_ios.GetBytesPerRow ||
        !g_ios.kWidth || !g_ios.kHeight || !g_ios.kPixelFormat || !g_ios.kIsGlobal ||
        !g_cg.ColorSpaceCreateDeviceRGB || !g_cg.BitmapContextCreate) {
        LOG("missing required IOSurface/CoreGraphics symbols");
        return -1;
    }
    return 0;
}

static int load_webkit10(void) {
    (void)dlopen(FOUNDATION_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_wc = dlopen(WEBCORE_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_wk = dlopen(WEBKITLEGACY_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_wc || !h_wk) {
        LOG("webkit10 dlopen failed: wc=%p wk=%p (%s)", h_wc, h_wk, dlerror());
        return -1;
    }

    *(void **)&g_wk.getClass         = dlsym(RTLD_DEFAULT, "objc_getClass");
    *(void **)&g_wk.sel              = dlsym(RTLD_DEFAULT, "sel_registerName");
    g_wk.msg                         = dlsym(RTLD_DEFAULT, "objc_msgSend");
    *(void **)&g_wk.WebKitInitialize = dlsym(h_wk, "WebKitInitialize");
    *(void **)&g_wk.WebThreadEnable  = dlsym(h_wc, "WebThreadEnable");
    *(void **)&g_wk.WebThreadLock    = dlsym(h_wc, "WebThreadLock");
    *(void **)&g_wk.WebThreadUnlock  = dlsym(h_wc, "WebThreadUnlock");

    if (!g_wk.getClass || !g_wk.sel || !g_wk.msg) {
        LOG("webkit10 missing ObjC runtime symbols");
        return -1;
    }
    if (g_wk.WebThreadEnable) g_wk.WebThreadEnable();
    if (g_wk.WebKitInitialize) g_wk.WebKitInitialize();
    g_wk.ready = 1;
    LOG("WebKitLegacy (iOS 10.2.1 DSC64) initialized");
    return 0;
}

/* ---------- IOSurface allocation & lifecycle ---------- */

static void tab_release_surface(struct web_tab *t) {
    if (t->surface) {
        CFRelease((CFTypeRef)t->surface);
        t->surface = NULL;
        t->surface_id = 0;
    }
}

static int tab_alloc_surface(struct web_tab *t, uint32_t w, uint32_t h) {
    if (w < 16) w = 640;
    if (h < 16) h = 920;
    if (w > 2048) w = 2048;
    if (h > 2048) h = 2048;

    tab_release_surface(t);

    /* 64-byte aligned stride for A9 GPU / IOSurfaceRoot optimal tiling */
    uint32_t bpe = 4;
    uint32_t bpr = (w * bpe + 63u) & ~63u;
    uint32_t alloc_sz = bpr * h;
    uint32_t pixfmt = SKEUSE_PIXEL_FMT_BGRA;

    CFNumberRef n_w   = CFNumberCreate(NULL, kCFNumberSInt32Type, &w);
    CFNumberRef n_h   = CFNumberCreate(NULL, kCFNumberSInt32Type, &h);
    CFNumberRef n_bpe = CFNumberCreate(NULL, kCFNumberSInt32Type, &bpe);
    CFNumberRef n_bpr = CFNumberCreate(NULL, kCFNumberSInt32Type, &bpr);
    CFNumberRef n_asz = CFNumberCreate(NULL, kCFNumberSInt32Type, &alloc_sz);
    CFNumberRef n_fmt = CFNumberCreate(NULL, kCFNumberSInt32Type, &pixfmt);

    const void *keys[7] = {
        g_ios.kWidth, g_ios.kHeight, g_ios.kBytesPerElement,
        g_ios.kBytesPerRow, g_ios.kAllocSize, g_ios.kPixelFormat, g_ios.kIsGlobal
    };
    const void *vals[7] = {
        n_w, n_h, n_bpe, n_bpr, n_asz, n_fmt, kCFBooleanTrue
    };

    CFDictionaryRef props = CFDictionaryCreate(
        NULL, keys, vals, 7,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    CFRelease(n_w); CFRelease(n_h); CFRelease(n_bpe);
    CFRelease(n_bpr); CFRelease(n_asz); CFRelease(n_fmt);

    if (!props) return -1;
    IOSurfaceRef s = g_ios.Create(props);
    CFRelease(props);
    if (!s) {
        LOG("IOSurfaceCreate(%ux%u) failed", w, h);
        return -1;
    }

    t->surface = s;
    t->surface_id = g_ios.GetID(s);
    t->width = w;
    t->height = h;
    if (t->content_w < w) t->content_w = w;
    if (t->content_h < h * 2) t->content_h = h * 2;
    LOG("tab %u: allocated global BGRA8888 IOSurface id=%u (%ux%u, bpr=%u)",
        t->tab_id, t->surface_id, w, h, bpr);
    return 0;
}

/* ---------- Phase 1 Smoke-Test Renderer (arm64 -> BGRA8888 IOSurface) ---------- */

static int render_smoke_frame(struct web_tab *t) {
    if (!t->surface && tab_alloc_surface(t, t->width, t->height) < 0) return -1;

    uint32_t seed = 0;
    if (g_ios.Lock(t->surface, 0, &seed) != 0) return -1;

    void *base = g_ios.GetBaseAddress(t->surface);
    size_t bpr = g_ios.GetBytesPerRow(t->surface);
    uint32_t w = t->width;
    uint32_t h = t->height;

    if (base && bpr >= (size_t)w * 4) {
        /* 1. Fill crisp scrolled checkerboard directly in BGRA8888 */
        uint32_t shift_y = (uint32_t)(t->scroll_y > 0 ? t->scroll_y : 0);
        for (uint32_t y = 0; y < h; y++) {
            uint32_t *row = (uint32_t *)((uint8_t *)base + (size_t)y * bpr);
            uint32_t ty = (y + shift_y) >> 5;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t tx = x >> 5;
                uint8_t luma = ((tx ^ ty) & 1u) ? 0xF2u : 0xE2u;
                /* BGRA8888 little-endian: 0xAARRGGBB */
                row[x] = 0xFF000000u | ((uint32_t)luma << 16) | ((uint32_t)luma << 8) | luma;
            }
        }

        /* 2. Overlay CoreGraphics banner + tap crosshair to validate CGBitmapContext */
        CGColorSpaceRef cs = g_cg.ColorSpaceCreateDeviceRGB();
        if (cs) {
            CGContextRef ctx = g_cg.BitmapContextCreate(
                base, w, h, 8, bpr, cs, SKEUSE_BGRA_BITMAP_INFO);
            if (ctx) {
                /* Top status accent bar (classic iOS 6 linen-blue tint) */
                g_cg.SetRGBFillColor(ctx, 0.22, 0.45, 0.72, 1.0);
                CGRect64 bar = { { 0.0, (double)h - 48.0 }, { (double)w, 48.0 } };
                g_cg.FillRect(ctx, bar);

                /* Generation progress stripe */
                double stripe_w = (double)((t->generation * 40u) % (w ? w : 1u));
                g_cg.SetRGBFillColor(ctx, 0.30, 0.78, 0.40, 1.0);
                CGRect64 prog = { { 0.0, (double)h - 56.0 }, { stripe_w, 8.0 } };
                g_cg.FillRect(ctx, prog);

                /* Last tap crosshair marker (CoreGraphics Y-origin is bottom-left) */
                if (t->last_tap_x >= 0 && t->last_tap_y >= 0) {
                    double cy = (double)h - (double)t->last_tap_y;
                    g_cg.SetRGBFillColor(ctx, 0.90, 0.20, 0.20, 0.85);
                    CGRect64 dot = { { (double)t->last_tap_x - 12.0, cy - 12.0 }, { 24.0, 24.0 } };
                    g_cg.FillRect(ctx, dot);
                }

                g_cg.ContextFlush(ctx);
                g_cg.ContextRelease(ctx);
            }
            g_cg.ColorSpaceRelease(cs);
        }
    }

    g_ios.Unlock(t->surface, 0, &seed);
    t->generation++;
    return 0;
}

/* ---------- Phase 2 WebKitLegacy Offscreen Compositor Skeleton ---------- */

/* UNVERIFIED on live hardware: iOS 10.2.1 WebKitLegacy offscreen WebView
 * layer rendering without a UIWindow/FrontBoard connection. */
static void webkit10_ensure_view(struct web_tab *t) {
    if (!g_wk.ready || t->web_view) return;
    Class cls = g_wk.getClass("WebView");
    if (!cls) return;
    if (g_wk.WebThreadLock) g_wk.WebThreadLock();
    id obj = WK_MSG0(id, (id)cls, "alloc");
    if (obj) {
        CGRect64 frame = { { 0.0, 0.0 }, { (double)t->width, (double)t->height } };
        t->web_view = ((id (*)(id, SEL, CGRect64, id, id))g_wk.msg)(
            obj, WK_SEL("initWithFrame:frameName:groupName:"), frame, NULL, NULL);
    }
    if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
}

static void webkit10_load_url(struct web_tab *t, const char *url_str) {
    webkit10_ensure_view(t);
    if (!t->web_view) return;

    Class ns_url = g_wk.getClass("NSURL");
    Class ns_req = g_wk.getClass("NSURLRequest");
    if (!ns_url || !ns_req) return;

    CFStringRef cf_url = CFStringCreateWithCString(NULL, url_str, kCFStringEncodingUTF8);
    if (!cf_url) return;

    if (g_wk.WebThreadLock) g_wk.WebThreadLock();
    id url = WK_MSG1(id, (id)ns_url, "URLWithString:", CFStringRef, cf_url);
    id req = url ? WK_MSG1(id, (id)ns_req, "requestWithURL:", id, url) : NULL;
    id main_frame = WK_MSG0(id, t->web_view, "mainFrame");
    if (main_frame && req) {
        WK_MSG1(void, main_frame, "loadRequest:", id, req);
    }
    if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
    CFRelease(cf_url);
}

static int webkit10_composite_frame(struct web_tab *t) {
    if (!t->surface && tab_alloc_surface(t, t->width, t->height) < 0) return -1;
    if (!t->web_view) return render_smoke_frame(t);

    uint32_t seed = 0;
    if (g_ios.Lock(t->surface, 0, &seed) != 0) return -1;

    void *base = g_ios.GetBaseAddress(t->surface);
    size_t bpr = g_ios.GetBytesPerRow(t->surface);
    CGColorSpaceRef cs = g_cg.ColorSpaceCreateDeviceRGB();
    if (cs && base) {
        CGContextRef ctx = g_cg.BitmapContextCreate(
            base, t->width, t->height, 8, bpr, cs, SKEUSE_BGRA_BITMAP_INFO);
        if (ctx) {
            /* White page backdrop */
            g_cg.SetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0);
            CGRect64 r = { { 0.0, 0.0 }, { (double)t->width, (double)t->height } };
            g_cg.FillRect(ctx, r);

            /* Flip Y for UIKit/WebKit top-left coordinates and apply scroll offset */
            g_cg.TranslateCTM(ctx, -(double)t->scroll_x, (double)t->height + (double)t->scroll_y);
            g_cg.ScaleCTM(ctx, 1.0, -1.0);

            /* UNVERIFIED: -[WAKView displayRectIgnoringOpacity:inContext:] or
             * -[CALayer renderInContext:] offscreen path on iOS 10.2.1 headless */
            if (g_wk.WebThreadLock) g_wk.WebThreadLock();
            id layer = WK_MSG0(id, t->web_view, "layer");
            if (layer) {
                WK_MSG1(void, layer, "renderInContext:", CGContextRef, ctx);
            }
            if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();

            g_cg.ContextFlush(ctx);
            g_cg.ContextRelease(ctx);
        }
        g_cg.ColorSpaceRelease(cs);
    }

    g_ios.Unlock(t->surface, 0, &seed);
    t->generation++;
    return 0;
}

/* ---------- Wire send helpers ('WEBR') ---------- */

static int send_frame(int fd, uint32_t type, uint32_t tab_id,
                      const void *payload, uint32_t payload_len) {
    struct skeuse_web_hdr hdr;
    hdr.magic = SKEUSE_WEB_MAGIC_RSP;
    hdr.version = SKEUSE_WEB_PROTO_VER;
    hdr.type = type;
    hdr.tab_id = tab_id;
    hdr.payload_len = payload_len;
    if (skeuse_web_write_full(fd, &hdr, sizeof(hdr)) < 0) return -1;
    if (payload_len > 0 && skeuse_web_write_full(fd, payload, payload_len) < 0) return -1;
    return 0;
}

static int push_frame_ready(int fd, struct web_tab *t) {
    struct skeuse_web_frame_ready ev;
    ev.iosurface_id = t->surface_id;
    ev.width = t->width;
    ev.height = t->height;
    ev.content_h = t->content_h;
    ev.content_w = t->content_w;
    ev.generation = t->generation;
    return send_frame(fd, WEB_EVT_FRAME_READY, t->tab_id, &ev, sizeof(ev));
}

static int push_meta_update(int fd, struct web_tab *t, uint32_t progress_x1000,
                            uint32_t loading, uint32_t has_error) {
    uint32_t ulen = (uint32_t)strlen(t->url);
    uint32_t tlen = (uint32_t)strlen(t->title);
    if (ulen > SKEUSE_WEB_MAX_URL) ulen = SKEUSE_WEB_MAX_URL;
    if (tlen > SKEUSE_WEB_MAX_TITLE) tlen = SKEUSE_WEB_MAX_TITLE;

    uint32_t total = (uint32_t)sizeof(struct skeuse_web_meta_update) + ulen + tlen;
    uint8_t *buf = (uint8_t *)malloc(total);
    if (!buf) return -1;

    struct skeuse_web_meta_update *m = (struct skeuse_web_meta_update *)buf;
    m->progress_x1000 = progress_x1000;
    m->can_back = t->can_back;
    m->can_fwd = t->can_fwd;
    m->loading = loading;
    m->has_error = has_error;
    m->url_len = ulen;
    m->title_len = tlen;
    if (ulen) memcpy(buf + sizeof(*m), t->url, ulen);
    if (tlen) memcpy(buf + sizeof(*m) + ulen, t->title, tlen);

    int rc = send_frame(fd, WEB_EVT_META_UPDATE, t->tab_id, buf, total);
    free(buf);
    return rc;
}

static struct web_tab *find_tab(uint32_t tab_id) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_tabs[i].in_use && g_tabs[i].tab_id == tab_id) return &g_tabs[i];
    }
    return NULL;
}

static struct web_tab *alloc_tab(void) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (!g_tabs[i].in_use) {
            memset(&g_tabs[i], 0, sizeof(g_tabs[i]));
            g_tabs[i].in_use = 1;
            g_tabs[i].active = 1;
            g_tabs[i].tab_id = g_next_tab_id++;
            g_tabs[i].last_tap_x = -1;
            g_tabs[i].last_tap_y = -1;
            return &g_tabs[i];
        }
    }
    return NULL;
}

static void destroy_tab(struct web_tab *t) {
    if (!t || !t->in_use) return;
    tab_release_surface(t);
    if (t->web_view && g_wk.ready) {
        if (g_wk.WebThreadLock) g_wk.WebThreadLock();
        WK_MSG0(void, t->web_view, "close");
        WK_MSG0(void, t->web_view, "release");
        if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
        t->web_view = NULL;
    }
    t->in_use = 0;
}

/* ---------- Client connection loop ---------- */

static int render_tab(struct web_tab *t) {
    return (g_mode == MODE_WEBKIT10) ? webkit10_composite_frame(t) : render_smoke_frame(t);
}

static void handle_client(int cfd) {
    uint8_t payload[SKEUSE_WEB_MAX_PAYLOAD + 1];

    while (!g_stop) {
        struct skeuse_web_hdr hdr;
        if (skeuse_web_read_full(cfd, &hdr, sizeof(hdr)) < 0) break;

        if (hdr.magic != SKEUSE_WEB_MAGIC_CMD ||
            hdr.version != SKEUSE_WEB_PROTO_VER ||
            hdr.payload_len > SKEUSE_WEB_MAX_PAYLOAD) {
            LOG("bad frame hdr magic=0x%08x ver=%u len=%u", hdr.magic, hdr.version, hdr.payload_len);
            break;
        }
        if (hdr.payload_len > 0) {
            if (skeuse_web_read_full(cfd, payload, hdr.payload_len) < 0) break;
        }
        payload[hdr.payload_len] = '\0';

        pthread_mutex_lock(&g_tab_lock);

        if (hdr.type == WEB_CMD_CREATE_TAB) {
            struct skeuse_web_tab_created rsp = { 0, -ENOSPC };
            struct web_tab *t = alloc_tab();
            if (t) {
                uint32_t w = 640, h = 920, sc = 200;
                if (hdr.payload_len >= sizeof(struct skeuse_web_create_tab)) {
                    struct skeuse_web_create_tab req;
                    memcpy(&req, payload, sizeof(req));
                    w = req.width; h = req.height; sc = req.scale_x100;
                }
                t->width = w; t->height = h; t->scale_x100 = sc;
                snprintf(t->title, sizeof(t->title), "SkeuSE WebKit (%s)",
                         g_mode == MODE_WEBKIT10 ? "WebKit10" : "Phase1 Smoke");
                if (tab_alloc_surface(t, w, h) == 0 && render_tab(t) == 0) {
                    rsp.tab_id = t->tab_id;
                    rsp.status = 0;
                    send_frame(cfd, WEB_EVT_TAB_CREATED, t->tab_id, &rsp, sizeof(rsp));
                    push_frame_ready(cfd, t);
                    push_meta_update(cfd, t, 1000, 0, 0);
                } else {
                    destroy_tab(t);
                    rsp.status = -ENOMEM;
                    send_frame(cfd, WEB_EVT_TAB_CREATED, 0, &rsp, sizeof(rsp));
                }
            } else {
                send_frame(cfd, WEB_EVT_TAB_CREATED, 0, &rsp, sizeof(rsp));
            }
            pthread_mutex_unlock(&g_tab_lock);
            continue;
        }

        struct web_tab *t = find_tab(hdr.tab_id);
        if (!t) {
            pthread_mutex_unlock(&g_tab_lock);
            continue;
        }

        switch (hdr.type) {
        case WEB_CMD_LOAD_URL: {
            uint32_t ulen = hdr.payload_len;
            if (ulen > SKEUSE_WEB_MAX_URL) ulen = SKEUSE_WEB_MAX_URL;
            if (t->url[0] != '\0') {
                memcpy(t->hist_prev, t->url, sizeof(t->hist_prev));
                t->can_back = 1;
            }
            t->hist_next[0] = '\0';
            t->can_fwd = 0;
            memcpy(t->url, payload, ulen);
            t->url[ulen] = '\0';
            t->scroll_x = 0;
            t->scroll_y = 0;

            push_meta_update(cfd, t, 200, 1, 0);
            if (g_mode == MODE_WEBKIT10) {
                webkit10_load_url(t, t->url);
            } else {
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
            }
            if (render_tab(t) == 0) {
                push_frame_ready(cfd, t);
            }
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_RESIZE: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_resize)) {
                struct skeuse_web_resize req;
                memcpy(&req, payload, sizeof(req));
                t->scale_x100 = req.scale_x100;
                if (req.width != t->width || req.height != t->height) {
                    if (tab_alloc_surface(t, req.width, req.height) == 0 && render_tab(t) == 0) {
                        push_frame_ready(cfd, t);
                    }
                }
            }
            break;
        }
        case WEB_CMD_TOUCH: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_touch)) {
                struct skeuse_web_touch req;
                memcpy(&req, payload, sizeof(req));
                t->last_tap_x = req.x_px;
                t->last_tap_y = req.y_px;
                if (req.phase == WEB_TOUCH_ENDED && render_tab(t) == 0) {
                    push_frame_ready(cfd, t);
                }
            }
            break;
        }
        case WEB_CMD_SCROLL: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_scroll)) {
                struct skeuse_web_scroll req;
                memcpy(&req, payload, sizeof(req));
                t->scroll_x = req.offset_x;
                t->scroll_y = req.offset_y;
                if (render_tab(t) == 0) {
                    push_frame_ready(cfd, t);
                }
            }
            break;
        }
        case WEB_CMD_KEY_INPUT: {
            /* Phase 2: forward to focused DOM element via WebView insertText:/deleteBackward: */
            if (render_tab(t) == 0) push_frame_ready(cfd, t);
            break;
        }
        case WEB_CMD_GO_BACK: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                if (g_wk.WebThreadLock) g_wk.WebThreadLock();
                WK_MSG0(BOOL_, t->web_view, "goBack");
                if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
            } else if (t->can_back && t->hist_prev[0]) {
                memcpy(t->hist_next, t->url, sizeof(t->hist_next));
                memcpy(t->url, t->hist_prev, sizeof(t->url));
                t->hist_prev[0] = '\0';
                t->can_back = 0;
                t->can_fwd = 1;
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
            }
            if (render_tab(t) == 0) push_frame_ready(cfd, t);
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_GO_FORWARD: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                if (g_wk.WebThreadLock) g_wk.WebThreadLock();
                WK_MSG0(BOOL_, t->web_view, "goForward");
                if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
            } else if (t->can_fwd && t->hist_next[0]) {
                memcpy(t->hist_prev, t->url, sizeof(t->hist_prev));
                memcpy(t->url, t->hist_next, sizeof(t->url));
                t->hist_next[0] = '\0';
                t->can_fwd = 0;
                t->can_back = 1;
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
            }
            if (render_tab(t) == 0) push_frame_ready(cfd, t);
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_RELOAD: {
            push_meta_update(cfd, t, 300, 1, 0);
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                if (g_wk.WebThreadLock) g_wk.WebThreadLock();
                WK_MSG1(void, t->web_view, "reload:", id, NULL);
                if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
            }
            if (render_tab(t) == 0) push_frame_ready(cfd, t);
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_STOP: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                if (g_wk.WebThreadLock) g_wk.WebThreadLock();
                WK_MSG1(void, t->web_view, "stopLoading:", id, NULL);
                if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
            }
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_SET_ACTIVE: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_set_active)) {
                struct skeuse_web_set_active req;
                memcpy(&req, payload, sizeof(req));
                t->active = req.active ? 1 : 0;
                if (!t->active) {
                    /* Single-active-tab RAM budget: release backing IOSurface when backgrounded */
                    tab_release_surface(t);
                } else if (render_tab(t) == 0) {
                    push_frame_ready(cfd, t);
                }
            }
            break;
        }
        case WEB_CMD_DESTROY_TAB: {
            destroy_tab(t);
            break;
        }
        default:
            break;
        }

        pthread_mutex_unlock(&g_tab_lock);
    }

    /* Clean up tabs on disconnect so IOSurfaces do not leak */
    pthread_mutex_lock(&g_tab_lock);
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_tabs[i].in_use) destroy_tab(&g_tabs[i]);
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--mode=webkit10") == 0) g_mode = MODE_WEBKIT10;
        else if (strcmp(argv[i], "--mode=smoke") == 0) g_mode = MODE_SMOKE;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    if (load_iosurface_and_cg() < 0) return 1;
    if (g_mode == MODE_WEBKIT10 && load_webkit10() < 0) {
        LOG("falling back to Phase 1 smoke mode");
        g_mode = MODE_SMOKE;
    }

    int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) {
        LOG("socket() failed: %s", strerror(errno));
        return 1;
    }

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(SKEUSE_WEB_SOCK_PATH) >= sizeof(sa.sun_path)) {
        LOG("socket path too long");
        close(lfd);
        return 1;
    }
    strncpy(sa.sun_path, SKEUSE_WEB_SOCK_PATH, sizeof(sa.sun_path) - 1);

    unlink(SKEUSE_WEB_SOCK_PATH);
    /* Atomic 0600 socket creation: set umask(0177) BEFORE bind() (no chmod race) */
    mode_t old_mask = umask(0177);
    int brc = bind(lfd, (struct sockaddr *)&sa, sizeof(sa));
    umask(old_mask);
    if (brc < 0) {
        LOG("bind(%s) failed: %s", SKEUSE_WEB_SOCK_PATH, strerror(errno));
        close(lfd);
        return 1;
    }

    if (listen(lfd, 4) < 0) {
        LOG("listen() failed: %s", strerror(errno));
        unlink(SKEUSE_WEB_SOCK_PATH);
        close(lfd);
        return 1;
    }

    LOG("listening on %s (mode=%s)", SKEUSE_WEB_SOCK_PATH,
        g_mode == MODE_WEBKIT10 ? "webkit10" : "smoke");

    while (!g_stop) {
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }

        uid_t euid = (uid_t)-1;
        gid_t egid = (gid_t)-1;
        if (getpeereid(cfd, &euid, &egid) != 0 || (euid != 0 && euid != 501)) {
            LOG("rejected unauthorized peer uid=%u", (unsigned)euid);
            close(cfd);
            continue;
        }

        LOG("accepted MobileSafari peer uid=%u", (unsigned)euid);
        handle_client(cfd);
        close(cfd);
    }

    unlink(SKEUSE_WEB_SOCK_PATH);
    close(lfd);
    return 0;
}
