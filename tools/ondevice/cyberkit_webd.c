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

/* webkit10_webd2.c — Round 22b Phase 2 arm64 WebKitLegacy Offscreen Daemon & Snapshot CLI
 * Out-of-process arm64 WebKitLegacy daemon for iOS 6.1.4 MobileSafari (Route A). */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <dlfcn.h>
#include <dirent.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/ucontext.h>
#include <sys/un.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <CoreFoundation/CoreFoundation.h>

#include "skeuse_web_ipc.h"
#include "webkit10_helpers.h"

#define IOSURFACE_LIB    "/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface"
#define COREGRAPHICS_LIB "/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics"
#define CORETEXT_LIB     "/System/Library/Frameworks/CoreText.framework/CoreText"
#define GRAPHICSSVC_LIB  "/System/Library/PrivateFrameworks/GraphicsServices.framework/GraphicsServices"
#define QUARTZCORE_LIB   "/System/Library/Frameworks/QuartzCore.framework/QuartzCore"
#define FOUNDATION_LIB   "/System/Library/Frameworks/Foundation.framework/Foundation"
#define CFNETWORK_LIB    "/System/Library/Frameworks/CFNetwork.framework/CFNetwork"
#define CYBERKIT_COMPAT_LIB "/usr/lib/skeuse_webkit/libSkeuSEWebCompat.dylib"
#define CYBERKIT_JSC_LIB    "/usr/lib/skeuse_webkit/CyberScriptCore.framework/CyberScriptCore"
#define WEBCORE_LIB         "/usr/lib/skeuse_webkit/CyberCore.framework/CyberCore"
#define WEBKITLEGACY_LIB    "/usr/lib/skeuse_webkit/CyberKitLegacy.framework/CyberKitLegacy"

#define LOG(...) do { fprintf(stderr, "skeuse_cyberkitd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

typedef void *IOSurfaceRef;
typedef void *CGColorSpaceRef;
typedef void *CGContextRef;
typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef void (*IMP)(void);
typedef _Bool BOOL_; /* arm64 ObjC BOOL == C99 _Bool ('B' in DSC64 encodings) */

typedef struct { double x; double y; } CGPoint64;
typedef struct { double width; double height; } CGSize64;
typedef struct { CGPoint64 origin; CGSize64 size; } CGRect64;

/* kCGImageAlphaPremultipliedFirst (2) | kCGBitmapByteOrder32Little (2 << 12) -> BGRA8888 */
#define SKEUSE_BGRA_BITMAP_INFO (2u | (2u << 12))
#define SKEUSE_PIXEL_FMT_BGRA   0x42475241u /* 'BGRA' */

/* WebCore WebEventType enum (verified in DSC64 WebCore) */
enum {
    WEBEVT_MOUSE_DOWN   = 0,
    WEBEVT_MOUSE_UP     = 1,
    WEBEVT_MOUSE_MOVED  = 2,
    WEBEVT_SCROLL_WHEEL = 3,
    WEBEVT_KEY_DOWN     = 4,
    WEBEVT_KEY_UP       = 5,
};

enum {
    MODE_SMOKE    = 0,
    MODE_WEBKIT10 = 1,
};

enum {
    RENDER_WAKVIEW = 0, /* -[WAKView displayRectIgnoringOpacity:inContext:] */
    RENDER_LAYER   = 1, /* -[CALayer renderInContext:] on WAKWindow.rootLayer */
};

/* ---------- Dynamic framework tables (all VAs verified in DSC64) ---------- */

static struct {
    IOSurfaceRef (*Create)(CFDictionaryRef props);
    uint32_t     (*GetID)(IOSurfaceRef s);
    int32_t      (*Lock)(IOSurfaceRef s, uint32_t opts, uint32_t *seed);
    int32_t      (*Unlock)(IOSurfaceRef s, uint32_t opts, uint32_t *seed);
    void        *(*GetBaseAddress)(IOSurfaceRef s);
    size_t       (*GetBytesPerRow)(IOSurfaceRef s);
    size_t       (*GetWidth)(IOSurfaceRef s);
    size_t       (*GetHeight)(IOSurfaceRef s);
    CFStringRef  kWidth;
    CFStringRef  kHeight;
    CFStringRef  kBytesPerElement;
    CFStringRef  kBytesPerRow;
    CFStringRef  kAllocSize;
    CFStringRef  kPixelFormat;
    CFStringRef  kIsGlobal;
} g_ios;

static struct {
    CGColorSpaceRef (*ColorSpaceCreateDeviceRGB)(void);
    CGColorSpaceRef (*ColorSpaceCreateCalibratedRGB)(const double *wp, const double *bp,
                                                     const double *gamma, const double *matrix);
    void            (*ColorSpaceRelease)(CGColorSpaceRef);
    CGContextRef    (*BitmapContextCreate)(void *data, size_t w, size_t h,
                                           size_t bpc, size_t bpr,
                                           CGColorSpaceRef cs, uint32_t info);
    void            (*ContextRelease)(CGContextRef);
    void            (*ContextFlush)(CGContextRef);
    void            (*SetRGBFillColor)(CGContextRef, double r, double g, double b, double a);
    void            (*FillRect)(CGContextRef, CGRect64);
    void            (*ScaleCTM)(CGContextRef, double sx, double sy);
    void            (*TranslateCTM)(CGContextRef, double tx, double ty);
    void            (*SaveGState)(CGContextRef);
    void            (*RestoreGState)(CGContextRef);
} g_cg;

static struct {
    Class (*getClass)(const char *);
    Class (*objGetClass)(id);
    SEL   (*sel)(const char *);
    void *msg;
    Class (*allocPair)(Class, const char *, size_t);
    void  (*regPair)(Class);
    BOOL_ (*addMethod)(Class, SEL, IMP, const char *);
    void *(*poolPush)(void);
    void  (*poolPop)(void *);
    void  (*WebKitInitialize)(void);
    void  (*WebThreadEnable)(void);
    void  (*WebThreadLock)(void);
    void  (*WebThreadUnlock)(void);
    void  (*WebThreadLockAny)(void);
    void  (*WebThreadUnlockAny)(void);
    Class frame_delegate_cls;
    Class policy_delegate_cls;
    Class tls_protocol_cls;
    int   ready;
} g_wk;

#define WK_SEL(s) g_wk.sel(s)
#define WK_MSG0(r, o, s) ((r (*)(id, SEL))g_wk.msg)((o), WK_SEL(s))
#define WK_MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))g_wk.msg)((o), WK_SEL(s), (a1))
#define WK_MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))g_wk.msg)((o), WK_SEL(s), (a1), (a2))
#define WK_MSG3(r, o, s, t1, a1, t2, a2, t3, a3) \
    ((r (*)(id, SEL, t1, t2, t3))g_wk.msg)((o), WK_SEL(s), (a1), (a2), (a3))
#define WK_MSG4(r, o, s, t1, a1, t2, a2, t3, a3, t4, a4) \
    ((r (*)(id, SEL, t1, t2, t3, t4))g_wk.msg)((o), WK_SEL(s), (a1), (a2), (a3), (a4))

static int g_mode = MODE_WEBKIT10;
static int g_render_path = RENDER_WAKVIEW;
static const char *g_sock_path = SKEUSE_WEB_SOCK_PATH;
static const char *g_tlsd_sock_path = WK10_TLSD_SOCK_PATH;
static int g_no_web_tlsd = 0;
static volatile int g_tlsd_v1_only = 0;
static volatile sig_atomic_t g_stop = 0;

/* ---------- Per-tab state & global memory accounting ---------- */

#define SMOKE_HIST_CAP 16u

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
    uint64_t     last_use_seq;
    IOSurfaceRef surface;
    uint32_t     surface_id;
    uint32_t     surface_bytes;
    /* WebKitLegacy objects */
    id           host_layer;      /* CALayer* */
    id           wak_window;      /* WAKWindow* */
    id           web_view;        /* WebView* (WAKView subclass) */
    id           frame_delegate;  /* SkeuSEFrameLoadDelegate10* */
    id           policy_delegate; /* SkeuSEPolicyDelegate10* */
    /* Navigation / delegate state */
    uint32_t     progress_x1000;
    uint32_t     loading;
    uint32_t     has_error;
    uint32_t     did_finish;
    uint32_t     can_back;
    uint32_t     can_fwd;
    int          meta_dirty;
    int          frame_dirty;
    char         url[SKEUSE_WEB_MAX_URL + 1];
    char         title[SKEUSE_WEB_MAX_TITLE + 1];
    /* Smoke-mode history stack */
    char         smoke_hist[SMOKE_HIST_CAP][SKEUSE_WEB_MAX_URL + 1];
    uint32_t     smoke_hist_len;
    uint32_t     smoke_hist_idx;
};

static struct web_tab g_tabs[SKEUSE_WEB_MAX_TABS];
static uint32_t g_next_tab_id = 1;
static uint64_t g_use_seq = 1;
static uint32_t g_surface_count = 0;
static uint32_t g_total_surface_bytes = 0;
static pthread_mutex_t g_tab_lock;

static void init_tab_lock(void) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_tab_lock, &attr);
    pthread_mutexattr_destroy(&attr);
}

/* Strict global lock order: WebThreadLock (outer) -> g_tab_lock (inner). */
static void acquire_all_locks(void) {
    if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
        if (!pthread_main_np() && g_wk.WebThreadLockAny) g_wk.WebThreadLockAny();
        else if (g_wk.WebThreadLock) g_wk.WebThreadLock();
    }
    pthread_mutex_lock(&g_tab_lock);
}

static void release_all_locks(void) {
    pthread_mutex_unlock(&g_tab_lock);
    if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
        if (!pthread_main_np() && g_wk.WebThreadUnlockAny) g_wk.WebThreadUnlockAny();
        else if (g_wk.WebThreadUnlock) g_wk.WebThreadUnlock();
    }
}

static struct web_tab *find_tab(uint32_t tab_id) {
    if (!tab_id) return NULL;
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_tabs[i].in_use && g_tabs[i].tab_id == tab_id) return &g_tabs[i];
    }
    return NULL;
}

static struct web_tab *find_tab_by_webview(id wv) {
    if (!wv) return NULL;
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_tabs[i].in_use && g_tabs[i].web_view == wv) return &g_tabs[i];
    }
    return NULL;
}

/* Yield with BOTH locks released so main thread CFRunLoop + WebThread run freely. */
static struct web_tab *pump_runloop_unlocked(double seconds, uint32_t tab_id) {
    release_all_locks();
    if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
        if (pthread_main_np()) {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
        } else {
            useconds_t us = (useconds_t)(seconds * 1000000.0);
            if (us > 0) usleep(us);
        }
    }
    acquire_all_locks();
    return tab_id ? find_tab(tab_id) : NULL;
}

static void copy_cfstring_utf8(CFStringRef s, char *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) return;
    dst[0] = '\0';
    if (!s || CFGetTypeID((CFTypeRef)s) != CFStringGetTypeID()) return;
    if (!CFStringGetCString(s, dst, (CFIndex)dst_cap, kCFStringEncodingUTF8)) {
        dst[dst_cap - 1] = '\0';
    }
}

/* ---------- SkeuSETLSURLProtocol (NSURLProtocol -> skeuse_tlsd BearSSL bridge) ---------- */

#define TLS_SLOT_CAP 64

struct tls_req_slot {
    int  in_use;
    int  cancelled;
    int  is_head;
    id   proto;
    char url[WK10_TLSD_MAX_URL + 1];
    char ua[WK10_TLSD_MAX_UA + 1];
};

static struct tls_req_slot g_tls_slots[TLS_SLOT_CAP];
static pthread_mutex_t g_tls_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_tls_cond = PTHREAD_COND_INITIALIZER;
static int g_tls_inflight = 0;
#define TLS_MAX_INFLIGHT 8

static int tls_slot_is_cancelled(struct tls_req_slot *slot) {
    pthread_mutex_lock(&g_tls_lock);
    int c = slot->cancelled;
    pthread_mutex_unlock(&g_tls_lock);
    return c;
}

static void *tls_worker_thread(void *arg) {
    struct tls_req_slot *slot = (struct tls_req_slot *)arg;
    void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;

    id proto = slot->proto;
    char url[WK10_TLSD_MAX_URL + 1];
    char ua[WK10_TLSD_MAX_UA + 1];
    int is_head = slot->is_head;

    pthread_mutex_lock(&g_tls_lock);
    strncpy(url, slot->url, sizeof(url) - 1);
    url[sizeof(url) - 1] = '\0';
    strncpy(ua, slot->ua, sizeof(ua) - 1);
    ua[sizeof(ua) - 1] = '\0';
    pthread_mutex_unlock(&g_tls_lock);

    pthread_mutex_lock(&g_tls_lock);
    while (g_tls_inflight >= TLS_MAX_INFLIGHT && !slot->cancelled) {
        pthread_cond_wait(&g_tls_cond, &g_tls_lock);
    }
    int was_cancelled = slot->cancelled;
    if (!was_cancelled) g_tls_inflight++;
    pthread_mutex_unlock(&g_tls_lock);

    struct wk10_tlsd_resp resp;
    memset(&resp, 0, sizeof(resp));
    int rc = was_cancelled ? -1 : webkit10_tlsd_fetch(g_tlsd_sock_path, url, ua, 15000u, &g_tlsd_v1_only, &resp);

    if (!was_cancelled) {
        pthread_mutex_lock(&g_tls_lock);
        if (g_tls_inflight > 0) g_tls_inflight--;
        pthread_cond_signal(&g_tls_cond);
        pthread_mutex_unlock(&g_tls_lock);
    }

    if (!tls_slot_is_cancelled(slot)) {
        id client = WK_MSG0(id, proto, "client");
        id req = WK_MSG0(id, proto, "request");
        id req_url = req ? WK_MSG0(id, req, "URL") : NULL;

        if (client) {
            if (rc != 0 || resp.err != WK10_TLSD_OK || resp.http_status <= 0) {
                int32_t eff_err = (rc != 0) ? rc : resp.err;
                long ns_code = webkit10_tlsd_err_to_nsurl(eff_err);
                LOG("tlsd error: url=%.120s rc=%d err=%d status=%d -> NSURLError %ld",
                    url, rc, resp.err, resp.http_status, ns_code);
                Class err_cls = g_wk.getClass("NSError");
                CFStringRef dom = CFStringCreateWithCString(NULL, "NSURLErrorDomain", kCFStringEncodingUTF8);
                if (err_cls && dom) {
                    id ns_err = WK_MSG3(id, (id)err_cls, "errorWithDomain:code:userInfo:",
                                        id, (id)dom, long, ns_code, id, NULL);
                    if (ns_err) {
                        WK_MSG2(void, client, "URLProtocol:didFailWithError:", id, proto, id, ns_err);
                    }
                }
                if (dom) CFRelease(dom);
            } else {
                const char *mime = resp.content_type[0]
                    ? resp.content_type
                    : webkit10_guess_mime(resp.final_url[0] ? resp.final_url : url,
                                          resp.body, resp.body_len);

                id resp_url = req_url;
                id final_url_obj = NULL;
                if (resp.final_url[0] && strcmp(resp.final_url, url) != 0) {
                    Class nsurl_cls = g_wk.getClass("NSURL");
                    CFStringRef fu_cf = CFStringCreateWithCString(NULL, resp.final_url, kCFStringEncodingUTF8);
                    if (nsurl_cls && fu_cf) {
                        final_url_obj = WK_MSG1(id, (id)nsurl_cls, "URLWithString:", id, (id)fu_cf);
                        if (final_url_obj) resp_url = final_url_obj;
                    }
                    if (fu_cf) CFRelease(fu_cf);
                }

                char cl_buf[32];
                snprintf(cl_buf, sizeof(cl_buf), "%u", resp.body_len);
                CFStringRef k_ct = CFStringCreateWithCString(NULL, "Content-Type", kCFStringEncodingUTF8);
                CFStringRef v_ct = CFStringCreateWithCString(NULL, mime, kCFStringEncodingUTF8);
                CFStringRef k_cl = CFStringCreateWithCString(NULL, "Content-Length", kCFStringEncodingUTF8);
                CFStringRef v_cl = CFStringCreateWithCString(NULL, cl_buf, kCFStringEncodingUTF8);
                CFStringRef ver  = CFStringCreateWithCString(NULL, "HTTP/1.1", kCFStringEncodingUTF8);

                const void *keys[2] = { k_ct, k_cl };
                const void *vals[2] = { v_ct, v_cl };
                CFDictionaryRef hdrs = (k_ct && v_ct && k_cl && v_cl)
                    ? CFDictionaryCreate(NULL, keys, vals, 2,
                                         &kCFTypeDictionaryKeyCallBacks,
                                         &kCFTypeDictionaryValueCallBacks)
                    : NULL;

                Class http_rsp_cls = g_wk.getClass("NSHTTPURLResponse");
                id http_rsp = NULL;
                if (http_rsp_cls && resp_url && ver) {
                    id alloc_rsp = WK_MSG0(id, (id)http_rsp_cls, "alloc");
                    if (alloc_rsp) {
                        http_rsp = WK_MSG4(id, alloc_rsp,
                                           "initWithURL:statusCode:HTTPVersion:headerFields:",
                                           id, resp_url, long, (long)resp.http_status,
                                           id, (id)ver, id, (id)hdrs);
                    }
                }

                LOG("tlsd ok: url=%.100s status=%d len=%u mime=%.48s",
                    url, resp.http_status, resp.body_len, mime);
                if (http_rsp) {
                    /* NSURLCacheStorageAllowedInMemoryOnly = 1 */
                    WK_MSG3(void, client, "URLProtocol:didReceiveResponse:cacheStoragePolicy:",
                            id, proto, id, http_rsp, unsigned long, 1ul);
                    if (!is_head && resp.body && resp.body_len > 0 && !tls_slot_is_cancelled(slot)) {
                        CFDataRef data = CFDataCreate(NULL, resp.body, (CFIndex)resp.body_len);
                        if (data) {
                            WK_MSG2(void, client, "URLProtocol:didLoadData:",
                                    id, proto, id, (id)data);
                            CFRelease(data);
                        }
                    }
                    if (!tls_slot_is_cancelled(slot)) {
                        WK_MSG1(void, client, "URLProtocolDidFinishLoading:", id, proto);
                    }
                    WK_MSG0(void, http_rsp, "release");
                } else {
                    Class err_cls = g_wk.getClass("NSError");
                    CFStringRef dom = CFStringCreateWithCString(NULL, "NSURLErrorDomain", kCFStringEncodingUTF8);
                    if (err_cls && dom) {
                        id ns_err = WK_MSG3(id, (id)err_cls, "errorWithDomain:code:userInfo:",
                                            id, (id)dom, long, -1011l, id, NULL);
                        if (ns_err) WK_MSG2(void, client, "URLProtocol:didFailWithError:", id, proto, id, ns_err);
                    }
                    if (dom) CFRelease(dom);
                }

                if (hdrs) CFRelease(hdrs);
                if (k_ct) CFRelease(k_ct);
                if (v_ct) CFRelease(v_ct);
                if (k_cl) CFRelease(k_cl);
                if (v_cl) CFRelease(v_cl);
                if (ver)  CFRelease(ver);
            }
        }
    }

    webkit10_tlsd_resp_free(&resp);

    pthread_mutex_lock(&g_tls_lock);
    slot->in_use = 0;
    slot->proto = NULL;
    slot->cancelled = 0;
    pthread_mutex_unlock(&g_tls_lock);

    WK_MSG0(void, proto, "release");
    if (pool && g_wk.poolPop) g_wk.poolPop(pool);
    return NULL;
}

static BOOL_ tls_proto_can_init(id self, SEL _cmd, id request) {
    (void)self; (void)_cmd;
    if (g_no_web_tlsd || !request) return 0;

    id url = WK_MSG0(id, request, "URL");
    if (!url) return 0;
    id scheme = WK_MSG0(id, url, "scheme");
    if (!scheme) return 0;
    char sbuf[16];
    copy_cfstring_utf8((CFStringRef)scheme, sbuf, sizeof(sbuf));
    if (strcasecmp(sbuf, "https") != 0) return 0;

    /* Only intercept GET and HEAD (skeuse_tlsd is GET-only) */
    id method = WK_MSG0(id, request, "HTTPMethod");
    if (method) {
        char mbuf[16];
        copy_cfstring_utf8((CFStringRef)method, mbuf, sizeof(mbuf));
        if (mbuf[0] && strcasecmp(mbuf, "GET") != 0 && strcasecmp(mbuf, "HEAD") != 0) {
            return 0;
        }
    }

    id abs_s = WK_MSG0(id, url, "absoluteString");
    if (!abs_s) return 0;
    char ubuf[WK10_TLSD_MAX_URL + 2];
    copy_cfstring_utf8((CFStringRef)abs_s, ubuf, sizeof(ubuf));
    size_t ulen = strlen(ubuf);
    if (ulen < 9 || ulen > WK10_TLSD_MAX_URL) return 0;
    return 1;
}

static id tls_proto_canonical(id self, SEL _cmd, id request) {
    (void)self; (void)_cmd;
    return request;
}

static void tls_proto_start_loading(id self, SEL _cmd) {
    (void)_cmd;
    id req = WK_MSG0(id, self, "request");
    id url = req ? WK_MSG0(id, req, "URL") : NULL;
    id abs_s = url ? WK_MSG0(id, url, "absoluteString") : NULL;
    if (!abs_s) {
        id client = WK_MSG0(id, self, "client");
        Class err_cls = g_wk.getClass("NSError");
        CFStringRef dom = CFStringCreateWithCString(NULL, "NSURLErrorDomain", kCFStringEncodingUTF8);
        if (client && err_cls && dom) {
            id ns_err = WK_MSG3(id, (id)err_cls, "errorWithDomain:code:userInfo:",
                                id, (id)dom, long, -1000l, id, NULL);
            if (ns_err) WK_MSG2(void, client, "URLProtocol:didFailWithError:", id, self, id, ns_err);
        }
        if (dom) CFRelease(dom);
        return;
    }

    struct tls_req_slot *slot = NULL;
    pthread_mutex_lock(&g_tls_lock);
    for (int i = 0; i < TLS_SLOT_CAP; i++) {
        if (!g_tls_slots[i].in_use) {
            memset(&g_tls_slots[i], 0, sizeof(g_tls_slots[i]));
            g_tls_slots[i].in_use = 1;
            g_tls_slots[i].proto = self;
            slot = &g_tls_slots[i];
            break;
        }
    }
    pthread_mutex_unlock(&g_tls_lock);

    if (!slot) {
        LOG("tlsd slot table full");
        id client = WK_MSG0(id, self, "client");
        Class err_cls = g_wk.getClass("NSError");
        CFStringRef dom = CFStringCreateWithCString(NULL, "NSURLErrorDomain", kCFStringEncodingUTF8);
        if (client && err_cls && dom) {
            id ns_err = WK_MSG3(id, (id)err_cls, "errorWithDomain:code:userInfo:",
                                id, (id)dom, long, -1001l, id, NULL);
            if (ns_err) WK_MSG2(void, client, "URLProtocol:didFailWithError:", id, self, id, ns_err);
        }
        if (dom) CFRelease(dom);
        return;
    }

    copy_cfstring_utf8((CFStringRef)abs_s, slot->url, sizeof(slot->url));

    /* Extract User-Agent header or fall back to iOS 10 MobileSafari UA */
    CFStringRef ua_k = CFStringCreateWithCString(NULL, "User-Agent", kCFStringEncodingUTF8);
    id ua_v = ua_k ? WK_MSG1(id, req, "valueForHTTPHeaderField:", id, (id)ua_k) : NULL;
    if (ua_k) CFRelease(ua_k);
    if (ua_v) {
        copy_cfstring_utf8((CFStringRef)ua_v, slot->ua, sizeof(slot->ua));
    }
    if (!slot->ua[0]) {
        strncpy(slot->ua,
                "Mozilla/5.0 (iPhone; CPU iPhone OS 16_0 like Mac OS X) "
                "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.0 Mobile/15E148 Safari/604.1",
                sizeof(slot->ua) - 1);
    }

    id method = WK_MSG0(id, req, "HTTPMethod");
    if (method) {
        char mbuf[16];
        copy_cfstring_utf8((CFStringRef)method, mbuf, sizeof(mbuf));
        if (strcasecmp(mbuf, "HEAD") == 0) slot->is_head = 1;
    }

    WK_MSG0(id, self, "retain");

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 512u * 1024u);
    if (pthread_create(&th, &attr, tls_worker_thread, slot) != 0) {
        pthread_mutex_lock(&g_tls_lock);
        slot->in_use = 0;
        slot->proto = NULL;
        pthread_mutex_unlock(&g_tls_lock);
        WK_MSG0(void, self, "release");
    }
    pthread_attr_destroy(&attr);
}

static void tls_proto_stop_loading(id self, SEL _cmd) {
    (void)_cmd;
    pthread_mutex_lock(&g_tls_lock);
    for (int i = 0; i < TLS_SLOT_CAP; i++) {
        if (g_tls_slots[i].in_use && g_tls_slots[i].proto == self) {
            g_tls_slots[i].cancelled = 1;
        }
    }
    pthread_cond_broadcast(&g_tls_cond);
    pthread_mutex_unlock(&g_tls_lock);
}

static void register_tls_url_protocol(void) {
    if (g_no_web_tlsd) {
        LOG("SkeuSETLSURLProtocol disabled (--no-tlsd or %s)", WK10_NO_WEB_TLSD_PATH);
        return;
    }
    if (!g_wk.allocPair || !g_wk.addMethod || !g_wk.regPair || !g_wk.objGetClass) return;
    Class base = g_wk.getClass("NSURLProtocol");
    if (!base) {
        LOG("NSURLProtocol class not found");
        return;
    }
    if (!g_wk.tls_protocol_cls) {
        Class cls = g_wk.allocPair(base, "SkeuSETLSURLProtocol", 0);
        if (!cls) {
            g_wk.tls_protocol_cls = g_wk.getClass("SkeuSETLSURLProtocol");
        } else {
            Class meta = g_wk.objGetClass((id)cls);
            if (meta) {
                g_wk.addMethod(meta, WK_SEL("canInitWithRequest:"),
                               (IMP)tls_proto_can_init, "B@:@");
                g_wk.addMethod(meta, WK_SEL("canonicalRequestForRequest:"),
                               (IMP)tls_proto_canonical, "@@:@");
            }
            g_wk.addMethod(cls, WK_SEL("startLoading"),
                           (IMP)tls_proto_start_loading, "v@:");
            g_wk.addMethod(cls, WK_SEL("stopLoading"),
                           (IMP)tls_proto_stop_loading, "v@:");
            g_wk.regPair(cls);
            g_wk.tls_protocol_cls = cls;
        }
    }
    if (g_wk.tls_protocol_cls) {
        BOOL_ ok = WK_MSG1(BOOL_, (id)base, "registerClass:", Class, g_wk.tls_protocol_cls);
        LOG("SkeuSETLSURLProtocol registered=%d (sock=%s)", (int)ok, g_tlsd_sock_path);
    }
}

/* ---------- WebKitLegacy FrameLoadDelegate & PolicyDelegate ---------- */

static void sync_webview_nav_meta(struct web_tab *t) {
    if (!t || !t->web_view || !g_wk.ready) return;
    id url_s = WK_MSG0(id, t->web_view, "mainFrameURL");
    if (url_s) {
        char tmp[SKEUSE_WEB_MAX_URL + 1];
        copy_cfstring_utf8((CFStringRef)url_s, tmp, sizeof(tmp));
        if (tmp[0]) strncpy(t->url, tmp, SKEUSE_WEB_MAX_URL);
    }
    id title_s = WK_MSG0(id, t->web_view, "mainFrameTitle");
    if (title_s) {
        char tmp[SKEUSE_WEB_MAX_TITLE + 1];
        copy_cfstring_utf8((CFStringRef)title_s, tmp, sizeof(tmp));
        if (tmp[0]) strncpy(t->title, tmp, SKEUSE_WEB_MAX_TITLE);
    }
    t->can_back = WK_MSG0(BOOL_, t->web_view, "canGoBack") ? 1u : 0u;
    t->can_fwd  = WK_MSG0(BOOL_, t->web_view, "canGoForward") ? 1u : 0u;
    double est = WK_MSG0(double, t->web_view, "estimatedProgress");
    if (est < 0.0) est = 0.0;
    if (est > 1.0) est = 1.0;
    t->progress_x1000 = (uint32_t)(est * 1000.0);
}

static void fl_did_start_provisional(id self, SEL _cmd, id sender, id frame) {
    (void)self; (void)_cmd;
    pthread_mutex_lock(&g_tab_lock);
    struct web_tab *t = find_tab_by_webview(sender);
    if (t) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (!frame || !main_f || frame == main_f) {
            t->loading = 1;
            t->has_error = 0;
            t->did_finish = 0;
            t->progress_x1000 = 150;
            LOG("cmd LOAD_URL tab=%u url=%.160s", t->tab_id, t->url);
            sync_webview_nav_meta(t);
            t->meta_dirty = 1;
            LOG("tab %u: didStartProvisional url=%.120s", t->tab_id, t->url);
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void fl_did_commit(id self, SEL _cmd, id sender, id frame) {
    (void)self; (void)_cmd;
    pthread_mutex_lock(&g_tab_lock);
    struct web_tab *t = find_tab_by_webview(sender);
    if (t) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (!frame || !main_f || frame == main_f) {
            t->loading = 1;
            sync_webview_nav_meta(t);
            if (t->progress_x1000 < 500) t->progress_x1000 = 500;
            t->meta_dirty = 1;
            t->frame_dirty = 1;
            LOG("tab %u: didCommit url=%.120s", t->tab_id, t->url);
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void fl_did_receive_title(id self, SEL _cmd, id sender, id title, id frame) {
    (void)self; (void)_cmd;
    pthread_mutex_lock(&g_tab_lock);
    struct web_tab *t = find_tab_by_webview(sender);
    if (t) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (!frame || !main_f || frame == main_f) {
            if (title) copy_cfstring_utf8((CFStringRef)title, t->title, sizeof(t->title));
            t->meta_dirty = 1;
            LOG("tab %u: didReceiveTitle title=%.80s", t->tab_id, t->title);
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void fl_did_finish(id self, SEL _cmd, id sender, id frame) {
    (void)self; (void)_cmd;
    pthread_mutex_lock(&g_tab_lock);
    struct web_tab *t = find_tab_by_webview(sender);
    if (t) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (!frame || !main_f || frame == main_f) {
            sync_webview_nav_meta(t);
            t->loading = 0;
            t->has_error = 0;
            t->did_finish = 1;
            t->progress_x1000 = 1000;
            t->meta_dirty = 1;
            t->frame_dirty = 1;
            LOG("tab %u: didFinishLoad url=%.120s title=%.80s", t->tab_id, t->url, t->title);
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void fl_did_fail_provisional(id self, SEL _cmd, id sender, id error, id frame) {
    (void)self; (void)_cmd;
    if (error) {
        char dom[128] = "?";
        char desc[256] = "";
        id d_obj = WK_MSG0(id, error, "domain");
        if (d_obj) copy_cfstring_utf8((CFStringRef)d_obj, dom, sizeof(dom));
        long code = WK_MSG0(long, error, "code");
        id l_obj = WK_MSG0(id, error, "localizedDescription");
        if (l_obj) copy_cfstring_utf8((CFStringRef)l_obj, desc, sizeof(desc));
        LOG("load failed: domain=%s code=%ld desc=%s", dom, code, desc);
    }
    pthread_mutex_lock(&g_tab_lock);
    struct web_tab *t = find_tab_by_webview(sender);
    if (t) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (!frame || !main_f || frame == main_f) {
            sync_webview_nav_meta(t);
            t->loading = 0;
            t->has_error = 1;
            t->did_finish = 1;
            t->progress_x1000 = 1000;
            t->meta_dirty = 1;
            t->frame_dirty = 1;
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
}

static void fl_did_fail(id self, SEL _cmd, id sender, id error, id frame) {
    fl_did_fail_provisional(self, _cmd, sender, error, frame);
}

/* Redirect target="_blank" new-window navigations into the same mainFrame */
static void pol_decide_new_window(id self, SEL _cmd, id sender, id action,
                                  id request, id frame_name, id listener) {
    (void)self; (void)_cmd; (void)action; (void)frame_name;
    if (listener) WK_MSG0(void, listener, "ignore");
    if (sender && request) {
        id main_f = WK_MSG0(id, sender, "mainFrame");
        if (main_f) WK_MSG1(void, main_f, "loadRequest:", id, request);
    }
}

static BOOL_ nsurlreq_hsts_false(id self, SEL _cmd) {
    (void)self; (void)_cmd;
    return 0;
}

static void register_delegate_classes(void) {
    if (!g_wk.allocPair || !g_wk.addMethod || !g_wk.regPair) return;
    /* iOS 11+ CFNetwork selector used by CyberCore 616.1.12 ResourceRequest */
    {
        Class req_cls = g_wk.getClass("NSURLRequest");
        if (req_cls) {
            g_wk.addMethod(req_cls, WK_SEL("_schemeWasUpgradedDueToDynamicHSTS"),
                           (IMP)nsurlreq_hsts_false, "B@:");
        }
    }
    Class base = g_wk.getClass("NSObject");
    if (!base) return;

    if (!g_wk.frame_delegate_cls) {
        Class cls = g_wk.allocPair(base, "SkeuSEFrameLoadDelegate10", 0);
        if (!cls) {
            g_wk.frame_delegate_cls = g_wk.getClass("SkeuSEFrameLoadDelegate10");
        } else {
            g_wk.addMethod(cls, WK_SEL("webView:didStartProvisionalLoadForFrame:"),
                           (IMP)fl_did_start_provisional, "v@:@@");
            g_wk.addMethod(cls, WK_SEL("webView:didCommitLoadForFrame:"),
                           (IMP)fl_did_commit, "v@:@@");
            g_wk.addMethod(cls, WK_SEL("webView:didReceiveTitle:forFrame:"),
                           (IMP)fl_did_receive_title, "v@:@@@");
            g_wk.addMethod(cls, WK_SEL("webView:didFinishLoadForFrame:"),
                           (IMP)fl_did_finish, "v@:@@");
            g_wk.addMethod(cls, WK_SEL("webView:didFailProvisionalLoadWithError:forFrame:"),
                           (IMP)fl_did_fail_provisional, "v@:@@@");
            g_wk.addMethod(cls, WK_SEL("webView:didFailLoadWithError:forFrame:"),
                           (IMP)fl_did_fail, "v@:@@@");
            g_wk.regPair(cls);
            g_wk.frame_delegate_cls = cls;
        }
    }

    if (!g_wk.policy_delegate_cls) {
        Class cls = g_wk.allocPair(base, "SkeuSEPolicyDelegate10", 0);
        if (!cls) {
            g_wk.policy_delegate_cls = g_wk.getClass("SkeuSEPolicyDelegate10");
        } else {
            g_wk.addMethod(
                cls,
                WK_SEL("webView:decidePolicyForNewWindowAction:request:newFrameName:decisionListener:"),
                (IMP)pol_decide_new_window, "v@:@@@@@");
            g_wk.regPair(cls);
            g_wk.policy_delegate_cls = cls;
        }
    }
}

/* ---------- Jetsam Hygiene & Cache Caps ---------- */

static void apply_global_cache_caps(void) {
    if (!g_wk.ready) return;

    Class wv_cls = g_wk.getClass("WebView");
    if (wv_cls) {
        WK_MSG1(void, (id)wv_cls, "_setCacheModel:", unsigned long, 0ul);
        WK_MSG1(void, (id)wv_cls, "_setTileCacheLayerPoolCapacity:", unsigned int, WK10_TILE_POOL_CAP);
    }

    Class wp_cls = g_wk.getClass("WebPreferences");
    if (wp_cls) {
        id prefs = WK_MSG0(id, (id)wp_cls, "standardPreferences");
        if (prefs) {
            WK_MSG1(void, prefs, "setCacheModel:", unsigned long, 0ul);
            WK_MSG1(void, prefs, "setUsesPageCache:", BOOL_, 0);
            WK_MSG1(void, prefs, "setOfflineWebApplicationCacheEnabled:", BOOL_, 0);
            WK_MSG1(void, prefs, "setDiskImageCacheEnabled:", BOOL_, 0);
        }
    }

    Class uc_cls = g_wk.getClass("NSURLCache");
    if (uc_cls) {
        id cache = WK_MSG0(id, (id)uc_cls, "sharedURLCache");
        if (cache) {
            WK_MSG1(void, cache, "setMemoryCapacity:", unsigned long, (unsigned long)WK10_URLCACHE_MEM_CAP);
            WK_MSG1(void, cache, "setDiskCapacity:", unsigned long, (unsigned long)WK10_URLCACHE_DISK_CAP);
        }
    }
}

static void tab_release_surface(struct web_tab *t) {
    if (t->surface) {
        CFRelease((CFTypeRef)t->surface);
        t->surface = NULL;
        t->surface_id = 0;
        if (g_surface_count > 0) g_surface_count--;
        if (g_total_surface_bytes >= t->surface_bytes) {
            g_total_surface_bytes -= t->surface_bytes;
        } else {
            g_total_surface_bytes = 0;
        }
        t->surface_bytes = 0;
    }
}

static void evict_surfaces_for_budget(struct web_tab *target, uint32_t need_bytes) {
    while (g_total_surface_bytes + need_bytes > WK10_SURFACE_BUDGET_BYTES) {
        struct web_tab *victim = NULL;
        for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
            struct web_tab *t = &g_tabs[i];
            if (!t->in_use || !t->surface || t == target) continue;
            if (!victim ||
                (!t->active && victim->active) ||
                (t->active == victim->active && t->last_use_seq < victim->last_use_seq)) {
                victim = t;
            }
        }
        if (!victim) break;
        tab_release_surface(victim);
    }
}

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

    *(void **)&g_cg.ColorSpaceCreateDeviceRGB     = dlsym(h_cg, "CGColorSpaceCreateDeviceRGB");
    *(void **)&g_cg.ColorSpaceCreateCalibratedRGB = dlsym(h_cg, "CGColorSpaceCreateCalibratedRGB");
    *(void **)&g_cg.ColorSpaceRelease             = dlsym(h_cg, "CGColorSpaceRelease");
    *(void **)&g_cg.BitmapContextCreate       = dlsym(h_cg, "CGBitmapContextCreate");
    *(void **)&g_cg.ContextRelease            = dlsym(h_cg, "CGContextRelease");
    *(void **)&g_cg.ContextFlush              = dlsym(h_cg, "CGContextFlush");
    *(void **)&g_cg.SetRGBFillColor           = dlsym(h_cg, "CGContextSetRGBFillColor");
    *(void **)&g_cg.FillRect                  = dlsym(h_cg, "CGContextFillRect");
    *(void **)&g_cg.ScaleCTM                  = dlsym(h_cg, "CGContextScaleCTM");
    *(void **)&g_cg.TranslateCTM              = dlsym(h_cg, "CGContextTranslateCTM");
    *(void **)&g_cg.SaveGState                = dlsym(h_cg, "CGContextSaveGState");
    *(void **)&g_cg.RestoreGState             = dlsym(h_cg, "CGContextRestoreGState");

    if (!g_ios.Create || !g_ios.GetID || !g_ios.Lock || !g_ios.Unlock ||
        !g_ios.GetBaseAddress || !g_ios.GetBytesPerRow ||
        !g_ios.kWidth || !g_ios.kHeight || !g_ios.kBytesPerElement || !g_ios.kBytesPerRow ||
        !g_ios.kAllocSize || !g_ios.kPixelFormat || !g_ios.kIsGlobal ||
        !g_cg.ColorSpaceCreateDeviceRGB || !g_cg.ColorSpaceRelease ||
        !g_cg.BitmapContextCreate || !g_cg.ContextRelease || !g_cg.ContextFlush ||
        !g_cg.SetRGBFillColor || !g_cg.FillRect || !g_cg.ScaleCTM || !g_cg.TranslateCTM) {
        LOG("missing required IOSurface/CoreGraphics symbols");
        return -1;
    }
    return 0;
}

static CGColorSpaceRef make_rgb_colorspace(void) {
    if (g_cg.ColorSpaceCreateCalibratedRGB) {
        static const double wp[3] = { 0.95047, 1.0, 1.08883 };
        static const double bp[3] = { 0.0, 0.0, 0.0 };
        static const double gm[3] = { 2.2, 2.2, 2.2 };
        static const double mx[9] = {
            0.4124, 0.2126, 0.0193,
            0.3576, 0.7152, 0.1192,
            0.1805, 0.0722, 0.9505
        };
        CGColorSpaceRef cs = g_cg.ColorSpaceCreateCalibratedRGB(wp, bp, gm, mx);
        if (cs) return cs;
    }
    return g_cg.ColorSpaceCreateDeviceRGB ? g_cg.ColorSpaceCreateDeviceRGB() : NULL;
}

static void *(*g_orig_ct_create_for_css)(CFStringRef, uint16_t, uint32_t, double) = NULL;
static void *(*g_ct_create_with_name)(CFStringRef, double, const void *) = NULL;
static void *(*g_ct_copy_with_traits)(void *, double, const void *, uint32_t, uint32_t) = NULL;
static CGColorSpaceRef (*g_orig_cg_cs_with_name)(CFStringRef) = NULL;
static CGColorSpaceRef g_cached_srgb_cs = NULL;

static void *my_CTFontCreateForCSS(CFStringRef name, uint16_t weight, uint32_t traits, double size) {
    if (g_orig_ct_create_for_css) {
        void *f = g_orig_ct_create_for_css(name, weight, traits, size);
        if (f) return f;
    }
    if (!g_ct_create_with_name) return NULL;
    if (size <= 0.0) size = 16.0;
    void *base = name ? g_ct_create_with_name(name, size, NULL) : NULL;
    if (!base) {
        CFStringRef fb = CFStringCreateWithCString(NULL, "Helvetica", kCFStringEncodingUTF8);
        if (fb) {
            base = g_ct_create_with_name(fb, size, NULL);
            CFRelease(fb);
        }
    }
    if (base && g_ct_copy_with_traits) {
        uint32_t want = traits;
        if (weight >= 600) want |= (1u << 1); /* kCTFontTraitBold */
        if (want) {
            void *styled = g_ct_copy_with_traits(base, size, NULL, want, want);
            if (styled) {
                CFRelease((CFTypeRef)base);
                return styled;
            }
        }
    }
    return base;
}

static CGColorSpaceRef my_CGColorSpaceCreateWithName(CFStringRef name) {
    if (g_orig_cg_cs_with_name) {
        CGColorSpaceRef cs = g_orig_cg_cs_with_name(name);
        if (cs) return cs;
    }
    if (!g_cached_srgb_cs) g_cached_srgb_cs = make_rgb_colorspace();
    if (g_cached_srgb_cs) {
        CFRetain((CFTypeRef)g_cached_srgb_cs);
        return g_cached_srgb_cs;
    }
    return NULL;
}

static int patch_image_got_slots(const char *img_substr, void *target, void *replacement) {
    if (!target || !replacement) return 0;
    int patched = 0;
    uint32_t cnt = _dyld_image_count();
    for (uint32_t i = 0; i < cnt; i++) {
        const char *iname = _dyld_get_image_name(i);
        if (!iname || !strstr(iname, img_substr)) continue;
        const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(i);
        if (!mh || mh->magic != MH_MAGIC_64) continue;
        intptr_t slide = _dyld_get_image_vmaddr_slide(i);
        const uint8_t *cmdp = (const uint8_t *)(mh + 1);
        for (uint32_t c = 0; c < mh->ncmds; c++) {
            const struct load_command *lc = (const struct load_command *)cmdp;
            if (lc->cmd == LC_SEGMENT_64) {
                const struct segment_command_64 *seg = (const struct segment_command_64 *)lc;
                if (strcmp(seg->segname, "__DATA") == 0 || strcmp(seg->segname, "__DATA_CONST") == 0) {
                    const struct section_64 *secs = (const struct section_64 *)(seg + 1);
                    for (uint32_t s = 0; s < seg->nsects; s++) {
                        if (strcmp(secs[s].sectname, "__la_symbol_ptr") == 0 ||
                            strcmp(secs[s].sectname, "__nl_symbol_ptr") == 0 ||
                            strcmp(secs[s].sectname, "__got") == 0) {
                            void **ptrs = (void **)((uintptr_t)secs[s].addr + (uintptr_t)slide);
                            size_t nptrs = (size_t)(secs[s].size / sizeof(void *));
                            for (size_t k = 0; k < nptrs; k++) {
                                if (ptrs[k] == target) {
                                    ptrs[k] = replacement;
                                    patched++;
                                }
                            }
                        }
                    }
                }
            }
            cmdp += lc->cmdsize;
        }
    }
    return patched;
}

static void register_fonts_dir(const char *dir_path, int (*gs_add_file)(const char *),
                               Boolean (*ct_reg_url)(CFURLRef, uint32_t, CFErrorRef *),
                               int *added_out, int *total_out) {
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') continue;
        size_t len = strlen(name);
        if (len < 5) continue;
        const char *ext = name + len - 4;
        if (strcasecmp(ext, ".ttf") != 0 && strcasecmp(ext, ".ttc") != 0 && strcasecmp(ext, ".otf") != 0) {
            continue;
        }
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", dir_path, name);
        struct stat st;
        if (stat(full, &st) != 0 || st.st_size > (4 * 1024 * 1024)) continue;
        (*total_out)++;
        int ok = 0;
        if (gs_add_file && gs_add_file(full)) ok = 1;
        if (ct_reg_url) {
            CFURLRef u = CFURLCreateFromFileSystemRepresentation(
                NULL, (const UInt8 *)full, (CFIndex)strlen(full), false);
            if (u) {
                if (ct_reg_url(u, 1u /* kCTFontManagerScopeProcess */, NULL)) ok = 1;
                CFRelease(u);
            }
        }
        if (ok) (*added_out)++;
    }
    closedir(d);
}

static void register_gs_fonts_from_ios6(void) {
    void *h_gs = dlopen(GRAPHICSSVC_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_ct = dlopen(CORETEXT_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_gs) {
        LOG("dlopen GraphicsServices failed: %s", dlerror());
        return;
    }
    void (*gs_init)(void) = NULL;
    void (*gs_purge)(void) = NULL;
    int  (*gs_add_file)(const char *) = NULL;
    Boolean (*ct_reg_url)(CFURLRef, uint32_t, CFErrorRef *) = NULL;
    uintptr_t g_cache_addr = (uintptr_t)dlsym(h_gs, "gGSFontCache");
    *(void **)&gs_init     = dlsym(h_gs, "GSFontInitialize");
    *(void **)&gs_purge    = dlsym(h_gs, "GSFontPurgeFontCache");
    *(void **)&gs_add_file = dlsym(h_gs, "GSFontAddFromFile");
    if (h_ct) *(void **)&ct_reg_url = dlsym(h_ct, "CTFontManagerRegisterFontsForURL");
    if (gs_init) gs_init();
    if (gs_purge) gs_purge();
    /* Replace immutable iOS 10 GraphicsServices internal name->path dicts (relative to gGSFontCache)
     * with empty mutable copies so GSFontAddFromFile registers real on-device font paths. */
    if (g_cache_addr) {
        static const ptrdiff_t offs[3] = { -0x208, -0x200, -0x1f8 };
        for (int i = 0; i < 3; i++) {
            CFDictionaryRef *slot = (CFDictionaryRef *)(g_cache_addr + offs[i]);
            CFDictionaryRef old = *slot;
            if (old && CFGetTypeID((CFTypeRef)old) == CFDictionaryGetTypeID()) {
                CFMutableDictionaryRef empty = CFDictionaryCreateMutableCopy(NULL, 0, old);
                if (empty) {
                    CFDictionaryRemoveAllValues(empty);
                    *slot = empty;
                }
            }
        }
    }

    int added = 0, total = 0;
    register_fonts_dir("/private/var/tmp/skeuse_fonts", gs_add_file, ct_reg_url, &added, &total);
    register_fonts_dir("/usr/share/skeuse/fonts", gs_add_file, ct_reg_url, &added, &total);
    register_fonts_dir("/System/Library/Fonts/Cache", gs_add_file, NULL, &added, &total);
    LOG("GSFont/CoreText registered %d/%d fonts", added, total);
}

static CGColorSpaceRef create_srgb_colorspace_fallback(void) {
    if (!g_cached_srgb_cs) {
        g_cached_srgb_cs = make_rgb_colorspace();
    }
    if (g_cached_srgb_cs) {
        CFRetain((CFTypeRef)g_cached_srgb_cs);
        return g_cached_srgb_cs;
    }
    return NULL;
}

static void patch_cg_srgb_colorspace_table(void *h_cg) {
    if (!h_cg) return;
    CGColorSpaceRef (*cs_with_name)(CFStringRef) = NULL;
    *(void **)&cs_with_name = dlsym(h_cg, "CGColorSpaceCreateWithName");
    CFStringRef *k_srgb = (CFStringRef *)dlsym(h_cg, "kCGColorSpaceSRGB");
    if (!cs_with_name || !k_srgb || !*k_srgb) return;

    /* Trigger CoreGraphics dispatch_once table init; if sRGB already works, nothing to do. */
    CGColorSpaceRef probe = cs_with_name(*k_srgb);
    if (probe) {
        CFRelease((CFTypeRef)probe);
        return;
    }

    /* iOS 10.2.1 DSC64 CoreGraphics: CGColorSpaceCreateWithName @ 0x182b9a6d8,
     * name->creator CFDictionary slot @ 0x1a6d97500 (delta +0x241fce28). */
    uintptr_t dict_slot_addr = (uintptr_t)cs_with_name + (uintptr_t)(0x1a6d97500ull - 0x182b9a6d8ull);
    CFDictionaryRef *dict_slot = (CFDictionaryRef *)dict_slot_addr;
    CFDictionaryRef orig_dict = *dict_slot;
    if (!orig_dict || CFGetTypeID((CFTypeRef)orig_dict) != CFDictionaryGetTypeID()) return;

    CFMutableDictionaryRef mdict = CFDictionaryCreateMutableCopy(NULL, 0, orig_dict);
    if (!mdict) return;

    const char *names[] = {
        "kCGColorSpaceSRGB", "kCGColorSpaceExtendedSRGB", "kCGColorSpaceGenericRGB",
        "kCGColorSpaceGenericRGBLinear", "kCGColorSpaceDisplayP3",
        "kCGColorSpaceLinearSRGB", "kCGColorSpaceITUR_709",
        "kCGColorSpaceITUR_2020", "kCGColorSpaceROMMRGB", NULL
    };
    int replaced = 0;
    for (int i = 0; names[i]; i++) {
        CFStringRef *sym = (CFStringRef *)dlsym(h_cg, names[i]);
        if (sym && *sym) {
            CFDictionarySetValue(mdict, *sym, (const void *)create_srgb_colorspace_fallback);
            replaced++;
        }
    }
    *dict_slot = mdict;

    CGColorSpaceRef verify = cs_with_name(*k_srgb);
    LOG("patched CoreGraphics ColorSpace table (%d keys); kCGColorSpaceSRGB -> %p", replaced, verify);
    if (verify) CFRelease((CFTypeRef)verify);
}

static void install_ios10_compat_hooks(void) {
    register_gs_fonts_from_ios6();
    void *h_ct = dlopen(CORETEXT_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_cg = dlopen(COREGRAPHICS_LIB, RTLD_NOW | RTLD_GLOBAL);
    patch_cg_srgb_colorspace_table(h_cg);
    if (h_ct) {
        *(void **)&g_orig_ct_create_for_css = dlsym(h_ct, "CTFontCreateForCSS");
        *(void **)&g_ct_create_with_name    = dlsym(h_ct, "CTFontCreateWithName");
        *(void **)&g_ct_copy_with_traits    = dlsym(h_ct, "CTFontCreateCopyWithSymbolicTraits");
    }
    if (h_cg) {
        *(void **)&g_orig_cg_cs_with_name   = dlsym(h_cg, "CGColorSpaceCreateWithName");
    }
    int n_css = 0, n_cs = 0;
    if (g_orig_ct_create_for_css && g_ct_create_with_name) {
        n_css += patch_image_got_slots("CyberCore", (void *)g_orig_ct_create_for_css, (void *)my_CTFontCreateForCSS);
        n_css += patch_image_got_slots("CyberKitLegacy", (void *)g_orig_ct_create_for_css, (void *)my_CTFontCreateForCSS);
    }
    if (g_orig_cg_cs_with_name) {
        n_cs += patch_image_got_slots("CyberCore", (void *)g_orig_cg_cs_with_name, (void *)my_CGColorSpaceCreateWithName);
        n_cs += patch_image_got_slots("CyberKitLegacy", (void *)g_orig_cg_cs_with_name, (void *)my_CGColorSpaceCreateWithName);
        n_cs += patch_image_got_slots("QuartzCore", (void *)g_orig_cg_cs_with_name, (void *)my_CGColorSpaceCreateWithName);
        n_cs += patch_image_got_slots("ImageIO", (void *)g_orig_cg_cs_with_name, (void *)my_CGColorSpaceCreateWithName);
    }
    LOG("installed compat GOT hooks: CTFontCreateForCSS=%d CGColorSpaceCreateWithName=%d", n_css, n_cs);
}

static int load_webkit10(void) {
    (void)dlopen(FOUNDATION_LIB, RTLD_NOW | RTLD_GLOBAL);
    (void)dlopen(CFNETWORK_LIB, RTLD_NOW | RTLD_GLOBAL);
    (void)dlopen(QUARTZCORE_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_icu = dlopen("/usr/lib/libicucore.A.dylib", RTLD_NOW | RTLD_GLOBAL);
    if (h_icu) {
        void (*set_dir)(const char *) = (void (*)(const char *))dlsym(h_icu, "u_setDataDirectory");
        void *(*open_uts)(uint32_t, int32_t *) = (void *(*)(uint32_t, int32_t *))dlsym(h_icu, "uidna_openUTS46");
        int32_t uerr = 0;
        if (set_dir) set_dir("/usr/share/skeuse");
        void *u = open_uts ? open_uts(0x3c, &uerr) : NULL;
        LOG("ICU probe: u_setDataDirectory=%p uidna_openUTS46(0x3c) -> %p err=%d", set_dir, u, uerr);
    }
    void *h_compat = dlopen(CYBERKIT_COMPAT_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_compat) { LOG("dlopen compat failed: %s", dlerror()); return -1; }
    void *h_jsc = dlopen(CYBERKIT_JSC_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_jsc) { LOG("dlopen CyberScriptCore failed: %s", dlerror()); return -1; }
    void *h_wc = dlopen(WEBCORE_LIB, RTLD_NOW | RTLD_GLOBAL);
    void *h_wk = dlopen(WEBKITLEGACY_LIB, RTLD_NOW | RTLD_GLOBAL);
    if (!h_wc || !h_wk) {
        LOG("webkit10 dlopen failed: wc=%p wk=%p (%s)", h_wc, h_wk, dlerror());
        return -1;
    }
    install_ios10_compat_hooks();

    *(void **)&g_wk.getClass         = dlsym(RTLD_DEFAULT, "objc_getClass");
    *(void **)&g_wk.objGetClass      = dlsym(RTLD_DEFAULT, "object_getClass");
    *(void **)&g_wk.sel              = dlsym(RTLD_DEFAULT, "sel_registerName");
    g_wk.msg                         = dlsym(RTLD_DEFAULT, "objc_msgSend");
    *(void **)&g_wk.allocPair        = dlsym(RTLD_DEFAULT, "objc_allocateClassPair");
    *(void **)&g_wk.regPair          = dlsym(RTLD_DEFAULT, "objc_registerClassPair");
    *(void **)&g_wk.addMethod        = dlsym(RTLD_DEFAULT, "class_addMethod");
    *(void **)&g_wk.poolPush         = dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPush");
    *(void **)&g_wk.poolPop          = dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPop");
    *(void **)&g_wk.WebKitInitialize = dlsym(h_wk, "CyberKitInitialize");
    *(void **)&g_wk.WebThreadEnable    = dlsym(h_wc, "WebThreadEnable");
    *(void **)&g_wk.WebThreadLock      = dlsym(h_wc, "WebThreadLock");
    *(void **)&g_wk.WebThreadUnlock    = dlsym(h_wc, "WebThreadUnlock");
    *(void **)&g_wk.WebThreadLockAny   = dlsym(h_wc, "WebThreadLockFromAnyThread");
    *(void **)&g_wk.WebThreadUnlockAny = dlsym(h_wc, "WebThreadUnlockFromAnyThread");

    if (!g_wk.getClass || !g_wk.sel || !g_wk.msg) {
        LOG("webkit10 missing ObjC runtime symbols");
        return -1;
    }

    int off_fd = open(WK10_NO_WEB_TLSD_PATH, O_RDONLY);
    if (off_fd >= 0) {
        close(off_fd);
        g_no_web_tlsd = 1;
    }

    void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
    if (g_wk.WebKitInitialize) g_wk.WebKitInitialize();
    if (g_wk.WebThreadEnable) g_wk.WebThreadEnable();
    void (*init_sqlite_tracker)(void) = dlsym(h_wc, "_ZN9CyberCore30WebSQLiteDatabaseTrackerClient36sharedWebSQLiteDatabaseTrackerClientEv");
    if (init_sqlite_tracker) init_sqlite_tracker();
    void (*init_atoms)(void) = dlsym(h_wc, "_ZN9CyberCore27initializeCommonAtomStringsEv");
    if (init_atoms) init_atoms();
    register_delegate_classes();
    register_tls_url_protocol();
    g_wk.ready = 1;
    if (pool && g_wk.poolPop) g_wk.poolPop(pool);

    LOG("CyberKitLegacy 616.1.12 (Safari 16.4) initialized (render=%s, tlsd=%s)",
        g_render_path == RENDER_LAYER ? "CALayer" : "WAKView",
        g_no_web_tlsd ? "off" : "on");
    return 0;
}

/* ---------- IOSurface allocation ---------- */

static int tab_alloc_surface(struct web_tab *t, uint32_t req_w, uint32_t req_h) {
    uint32_t w = req_w, h = req_h, bpr = 0, alloc_sz = 0;
    if (webkit10_clamp_frame_dims(&w, &h, &bpr, &alloc_sz) < 0) return -1;

    t->last_use_seq = g_use_seq++;
    if (t->surface && t->width == w && t->height == h && t->surface_bytes == alloc_sz) {
        return 0;
    }

    tab_release_surface(t);
    evict_surfaces_for_budget(t, alloc_sz);

    uint32_t bpe = 4;
    uint32_t pixfmt = SKEUSE_PIXEL_FMT_BGRA;

    CFNumberRef n_w   = CFNumberCreate(NULL, kCFNumberSInt32Type, &w);
    CFNumberRef n_h   = CFNumberCreate(NULL, kCFNumberSInt32Type, &h);
    CFNumberRef n_bpe = CFNumberCreate(NULL, kCFNumberSInt32Type, &bpe);
    CFNumberRef n_bpr = CFNumberCreate(NULL, kCFNumberSInt32Type, &bpr);
    CFNumberRef n_asz = CFNumberCreate(NULL, kCFNumberSInt32Type, &alloc_sz);
    CFNumberRef n_fmt = CFNumberCreate(NULL, kCFNumberSInt32Type, &pixfmt);

    if (!n_w || !n_h || !n_bpe || !n_bpr || !n_asz || !n_fmt) {
        if (n_w) CFRelease(n_w);
        if (n_h) CFRelease(n_h);
        if (n_bpe) CFRelease(n_bpe);
        if (n_bpr) CFRelease(n_bpr);
        if (n_asz) CFRelease(n_asz);
        if (n_fmt) CFRelease(n_fmt);
        return -1;
    }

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
    t->surface_bytes = alloc_sz;
    t->width = w;
    t->height = h;
    g_surface_count++;
    g_total_surface_bytes += alloc_sz;
    if (t->content_w < w) t->content_w = w;
    if (t->content_h < h * 2) t->content_h = h * 2;
    return 0;
}

/* ---------- Smoke-Test Renderer (fallback / --mode=smoke) ---------- */

static int render_smoke_frame(struct web_tab *t) {
    if (!t->surface && tab_alloc_surface(t, t->width, t->height) < 0) return -1;
    uint32_t seed = 0;
    if (g_ios.Lock(t->surface, 0, &seed) != 0) return -1;

    void *base = g_ios.GetBaseAddress(t->surface);
    size_t bpr = g_ios.GetBytesPerRow(t->surface);
    uint32_t w = t->width, h = t->height;

    if (base && bpr >= (size_t)w * 4) {
        uint32_t shift_y = (uint32_t)(t->scroll_y > 0 ? t->scroll_y : 0);
        for (uint32_t y = 0; y < h; y++) {
            uint32_t *row = (uint32_t *)((uint8_t *)base + (size_t)y * bpr);
            uint32_t ty = (y + shift_y) >> 5;
            for (uint32_t x = 0; x < w; x++) {
                uint32_t tx = x >> 5;
                uint8_t luma = ((tx ^ ty) & 1u) ? 0xF2u : 0xE2u;
                row[x] = 0xFF000000u | ((uint32_t)luma << 16) | ((uint32_t)luma << 8) | luma;
            }
        }
        CGColorSpaceRef cs = make_rgb_colorspace();
        if (cs) {
            CGContextRef ctx = g_cg.BitmapContextCreate(
                base, w, h, 8, bpr, cs, SKEUSE_BGRA_BITMAP_INFO);
            if (ctx) {
                g_cg.SetRGBFillColor(ctx, 0.22, 0.45, 0.72, 1.0);
                CGRect64 bar = { { 0.0, (double)h - 48.0 }, { (double)w, 48.0 } };
                g_cg.FillRect(ctx, bar);
                g_cg.ContextFlush(ctx);
                g_cg.ContextRelease(ctx);
            }
            g_cg.ColorSpaceRelease(cs);
        }
    }

    g_ios.Unlock(t->surface, 0, &seed);
    t->generation++;
    t->frame_dirty = 0;
    return 0;
}

/* ---------- WebKitLegacy Offscreen Engine ---------- */

static double tab_scale(const struct web_tab *t) {
    double base = (t->scale_x100 >= 100u && t->scale_x100 <= 400u)
                ? ((double)t->scale_x100 / 100.0) : 2.0;
    /* Modern mobile sites target >=375pt CSS width; on 320pt (640px) iPhone SE,
     * use a 375pt CSS viewport scaled uniformly into 640px so nothing wraps or stretches. */
    uint32_t w = t->width ? t->width : WK10_DEFAULT_WIDTH;
    if (w >= 600u && ((double)w / base) < 375.0) {
        return (double)w / 375.0;
    }
    return base;
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void webkit10_update_geometry(struct web_tab *t) {
    if (!g_wk.ready || !t->web_view) return;
    double scale = tab_scale(t);
    double pt_w = (double)t->width / scale;
    double pt_h = (double)t->height / scale;
    if (pt_w < 16.0) pt_w = 320.0;
    if (pt_h < 16.0) pt_h = 460.0;
    CGRect64 rect = { { 0.0, 0.0 }, { pt_w, pt_h } };
    CGSize64 sz = { pt_w, pt_h };

    if (t->host_layer) {
        ((void (*)(id, SEL, CGRect64))g_wk.msg)(t->host_layer, WK_SEL("setBounds:"), rect);
        ((void (*)(id, SEL, double))g_wk.msg)(t->host_layer, WK_SEL("setContentsScale:"), scale);
    }
    if (t->wak_window) {
        ((void (*)(id, SEL, double))g_wk.msg)(t->wak_window, WK_SEL("setScreenScale:"), scale);
        ((void (*)(id, SEL, CGSize64))g_wk.msg)(t->wak_window, WK_SEL("setScreenSize:"), sz);
        ((void (*)(id, SEL, CGSize64))g_wk.msg)(t->wak_window, WK_SEL("setAvailableScreenSize:"), sz);
        ((void (*)(id, SEL, CGRect64))g_wk.msg)(t->wak_window, WK_SEL("setContentRect:"), rect);
    }
    ((void (*)(id, SEL, CGRect64))g_wk.msg)(t->web_view, WK_SEL("setFrame:"), rect);
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void webkit10_ensure_view(struct web_tab *t) {
    if (!g_wk.ready || t->web_view) return;
    Class wv_cls  = g_wk.getClass("WebView");
    Class win_cls = g_wk.getClass("WAKWindow");
    Class lay_cls = g_wk.getClass("CALayer");
    if (!wv_cls) return;

    double scale = tab_scale(t);
    double pt_w = (double)(t->width ? t->width : WK10_DEFAULT_WIDTH) / scale;
    double pt_h = (double)(t->height ? t->height : WK10_DEFAULT_HEIGHT) / scale;
    CGRect64 frame = { { 0.0, 0.0 }, { pt_w, pt_h } };
    CGSize64 sz = { pt_w, pt_h };

    if (lay_cls) {
        id layer = WK_MSG0(id, WK_MSG0(id, (id)lay_cls, "alloc"), "init");
        if (layer) {
            ((void (*)(id, SEL, CGRect64))g_wk.msg)(layer, WK_SEL("setBounds:"), frame);
            ((void (*)(id, SEL, double))g_wk.msg)(layer, WK_SEL("setContentsScale:"), scale);
            t->host_layer = layer;
        }
    }

    if (win_cls) {
        id win = WK_MSG0(id, (id)win_cls, "alloc");
        if (win) {
            if (t->host_layer) {
                win = WK_MSG1(id, win, "initWithLayer:", id, t->host_layer);
            } else {
                win = ((id (*)(id, SEL, CGRect64))g_wk.msg)(win, WK_SEL("initWithFrame:"), frame);
            }
            if (win) {
                ((void (*)(id, SEL, double))g_wk.msg)(win, WK_SEL("setScreenScale:"), scale);
                ((void (*)(id, SEL, CGSize64))g_wk.msg)(win, WK_SEL("setScreenSize:"), sz);
                ((void (*)(id, SEL, CGSize64))g_wk.msg)(win, WK_SEL("setAvailableScreenSize:"), sz);
                ((void (*)(id, SEL, CGRect64))g_wk.msg)(win, WK_SEL("setContentRect:"), frame);
                WK_MSG1(void, win, "setVisible:", BOOL_, 1);
                WK_MSG0(void, win, "makeKeyWindow");
                t->wak_window = win;
            }
        }
    }

    id obj = WK_MSG0(id, (id)wv_cls, "alloc");
    if (obj) {
        t->web_view = ((id (*)(id, SEL, CGRect64, id, id))g_wk.msg)(
            obj, WK_SEL("initWithFrame:frameName:groupName:"), frame, NULL, NULL);
    }

    if (t->web_view) {
        WK_MSG1(void, t->web_view, "setMaintainsBackForwardList:", BOOL_, 1);
        WK_MSG1(void, t->web_view, "setDrawsBackground:", BOOL_, 1);
        WK_MSG1(void, t->web_view, "setShouldUpdateWhileOffscreen:", BOOL_, 1);
        WK_MSG1(void, t->web_view, "setUsesPageCache:", BOOL_, 0);
        if (WK_MSG1(BOOL_, t->web_view, "respondsToSelector:", SEL,
                    WK_SEL("_setIncludesFlattenedCompositingLayersWhenDrawingToBitmap:"))) {
            WK_MSG1(void, t->web_view, "_setIncludesFlattenedCompositingLayersWhenDrawingToBitmap:", BOOL_, 1);
        }
        /* Disable offscreen GPU compositing layers so WAKView paints 100% of DOM/CSS into CGContext/IOSurface */
        {
            id prefs = WK_MSG0(id, t->web_view, "preferences");
            if (prefs) {
                if (WK_MSG1(BOOL_, prefs, "respondsToSelector:", SEL, WK_SEL("setAcceleratedCompositingEnabled:")))
                    WK_MSG1(void, prefs, "setAcceleratedCompositingEnabled:", BOOL_, 0);
                if (WK_MSG1(BOOL_, prefs, "respondsToSelector:", SEL, WK_SEL("setAcceleratedDrawingEnabled:")))
                    WK_MSG1(void, prefs, "setAcceleratedDrawingEnabled:", BOOL_, 0);
                if (WK_MSG1(BOOL_, prefs, "respondsToSelector:", SEL, WK_SEL("setAccelerated2dCanvasEnabled:")))
                    WK_MSG1(void, prefs, "setAccelerated2dCanvasEnabled:", BOOL_, 0);
            }
        }
        {
            CFStringRef cua = CFStringCreateWithCString(
                NULL,
                "Mozilla/5.0 (iPhone; CPU iPhone OS 16_0 like Mac OS X) "
                "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/16.0 Mobile/15E148 Safari/604.1",
                kCFStringEncodingUTF8);
            if (cua) {
                WK_MSG1(void, t->web_view, "setCustomUserAgent:", id, (id)cua);
                CFRelease(cua);
            }
        }

        id bfl = WK_MSG0(id, t->web_view, "backForwardList");
        if (bfl) {
            WK_MSG1(void, bfl, "setCapacity:", int, WK10_BF_LIST_CAP);
            WK_MSG1(void, bfl, "setPageCacheSize:", unsigned long, 0ul);
        }

        if (g_wk.frame_delegate_cls) {
            id del = WK_MSG0(id, WK_MSG0(id, (id)g_wk.frame_delegate_cls, "alloc"), "init");
            if (del) {
                t->frame_delegate = del;
                WK_MSG1(void, t->web_view, "setFrameLoadDelegate:", id, del);
            }
        }
        if (g_wk.policy_delegate_cls) {
            id pdel = WK_MSG0(id, WK_MSG0(id, (id)g_wk.policy_delegate_cls, "alloc"), "init");
            if (pdel) {
                t->policy_delegate = pdel;
                WK_MSG1(void, t->web_view, "setPolicyDelegate:", id, pdel);
            }
        }
        if (t->wak_window) {
            WK_MSG1(void, t->wak_window, "setContentView:", id, t->web_view);
        }
    }
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void webkit10_load_url(struct web_tab *t, const char *url_str) {
    webkit10_ensure_view(t);
    if (!t->web_view) return;

    Class ns_url = g_wk.getClass("NSURL");
    Class ns_req = g_wk.getClass("NSURLRequest");
    if (!ns_url || !ns_req) return;

    CFStringRef cf_url = CFStringCreateWithCString(NULL, url_str, kCFStringEncodingUTF8);
    if (!cf_url) return;

    id url = WK_MSG1(id, (id)ns_url, "URLWithString:", CFStringRef, cf_url);
    id req = url ? WK_MSG1(id, (id)ns_req, "requestWithURL:", id, url) : NULL;
    id main_frame = WK_MSG0(id, t->web_view, "mainFrame");
    if (main_frame && req) {
        WK_MSG1(void, main_frame, "loadRequest:", id, req);
    }
    CFRelease(cf_url);
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner)
 * Returns 1 if an editable text input was focused, 0 otherwise. */
static int webkit10_send_touch(struct web_tab *t, const struct skeuse_web_touch *req) {
    if (!g_wk.ready || !t->wak_window || !t->web_view) return 0;

    double scale = tab_scale(t);
    double css_x = (double)req->x_px / scale;
    double css_y = (double)req->y_px / scale;
    CGPoint64 pt = { css_x, css_y };
    double ts = CFAbsoluteTimeGetCurrent();

    if (req->phase == WEB_TOUCH_ENDED) {
        char js[1024];
        snprintf(js, sizeof(js),
            "(function(x,y){"
            "var el=document.elementFromPoint(x,y);"
            "if(!el)return '0';"
            "var cur=el;"
            "while(cur&&cur.nodeType===1){"
            "var tg=cur.tagName;"
            "if(tg==='INPUT'||tg==='TEXTAREA'||cur.isContentEditable){"
            "if(cur.type==='submit'||cur.type==='button'||cur.type==='checkbox'||cur.type==='radio'){"
            "if(cur.click)cur.click();return '0';}"
            "cur.focus();if(cur.click)cur.click();return '1';}"
            "if(tg==='A'||tg==='BUTTON'||tg==='SELECT'||tg==='LABEL'||"
            "cur.getAttribute('role')==='button'||cur.getAttribute('role')==='link'||cur.onclick){"
            "if(cur.click)cur.click();"
            "else{var ev=document.createEvent('MouseEvents');"
            "ev.initMouseEvent('click',true,true,window,1,0,0,x,y,false,false,false,false,0,null);"
            "cur.dispatchEvent(ev);}"
            "return '0';}"
            "cur=cur.parentElement;}"
            "if(el.click)el.click();"
            "return '0';})(%.2f,%.2f);",
            css_x, css_y);
        int focused = 0;
        CFStringRef cf_js = CFStringCreateWithCString(NULL, js, kCFStringEncodingUTF8);
        if (cf_js) {
            id res = WK_MSG1(id, t->web_view, "stringByEvaluatingJavaScriptFromString:", id, (id)cf_js);
            if (res) {
                char rb[8] = "";
                copy_cfstring_utf8((CFStringRef)res, rb, sizeof(rb));
                if (rb[0] == '1') focused = 1;
            }
            CFRelease(cf_js);
        }
        LOG("touch click tab=%u px=(%d,%d) css=(%.1f,%.1f) focused=%d",
            t->tab_id, req->x_px, req->y_px, css_x, css_y, focused);
        return focused;
    }

    Class we_cls = g_wk.getClass("WebEvent");
    if (!we_cls) return 0;

    int evt_type = -1;
    if (req->phase == WEB_TOUCH_BEGAN)      evt_type = WEBEVT_MOUSE_DOWN;
    else if (req->phase == WEB_TOUCH_MOVED) evt_type = WEBEVT_MOUSE_MOVED;
    if (evt_type < 0) return 0;

    id ev = WK_MSG0(id, (id)we_cls, "alloc");
    if (ev) {
        ev = ((id (*)(id, SEL, int, double, CGPoint64))g_wk.msg)(
            ev, WK_SEL("initWithMouseEventType:timeStamp:location:"), evt_type, ts, pt);
        if (ev) {
            WK_MSG1(void, t->wak_window, "sendEvent:", id, ev);
            WK_MSG0(void, ev, "release");
        }
    }
    return 0;
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void webkit10_apply_scroll(struct web_tab *t, int32_t ox, int32_t oy) {
    int32_t max_x = (t->content_w > t->width)  ? (int32_t)(t->content_w - t->width)  : 0;
    int32_t max_y = (t->content_h > t->height) ? (int32_t)(t->content_h - t->height) : 0;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    if (ox > max_x) ox = max_x;
    if (oy > max_y) oy = max_y;
    t->scroll_x = ox;
    t->scroll_y = oy;

    if (!g_wk.ready || !t->web_view) return;
    double scale = tab_scale(t);
    CGPoint64 pt = { (double)ox / scale, (double)oy / scale };

    id main_frame = WK_MSG0(id, t->web_view, "mainFrame");
    id frame_view = main_frame ? WK_MSG0(id, main_frame, "frameView") : NULL;
    id scroll_v   = frame_view ? WK_MSG0(id, frame_view, "_scrollView") : NULL;
    if (scroll_v) {
        ((void (*)(id, SEL, CGPoint64))g_wk.msg)(scroll_v, WK_SEL("scrollPoint:"), pt);
        ((void (*)(id, SEL, CGPoint64))g_wk.msg)(scroll_v, WK_SEL("setActualScrollPosition:"), pt);
    }
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void webkit10_send_key(struct web_tab *t, uint32_t action,
                              const char *text, uint32_t text_len) {
    if (!g_wk.ready || !t->web_view || !t->wak_window) return;

    char js[2560];
    if (action == WEB_KEY_BACKSPACE) {
        snprintf(js, sizeof(js),
            "(function(){var el=document.activeElement;if(!el)return;"
            "if(typeof el.value==='string'){"
            "var s=el.selectionStart,e=el.selectionEnd;"
            "if(typeof s==='number'&&typeof e==='number'){"
            "if(s!==e){el.value=el.value.slice(0,s)+el.value.slice(e);el.selectionStart=el.selectionEnd=s;}"
            "else if(s>0){el.value=el.value.slice(0,s-1)+el.value.slice(s);el.selectionStart=el.selectionEnd=s-1;}"
            "}else if(el.value.length>0){el.value=el.value.slice(0,-1);}"
            "var ev=document.createEvent('Event');ev.initEvent('input',true,true);el.dispatchEvent(ev);"
            "}})();");
    } else if (action == WEB_KEY_RETURN) {
        snprintf(js, sizeof(js),
            "(function(){var el=document.activeElement;if(!el)return;"
            "var isMulti=(el.tagName==='TEXTAREA'&&!el.form&&el.name!=='q'&&el.getAttribute('role')!=='combobox'&&(!el.rows||el.rows>2));"
            "if(isMulti){el.value+='\\n';"
            "var ev=document.createEvent('Event');ev.initEvent('input',true,true);el.dispatchEvent(ev);return;}"
            "var names=['keydown','keypress','keyup'];"
            "for(var i=0;i<3;i++){var ke=document.createEvent('Event');ke.initEvent(names[i],true,true);ke.keyCode=13;ke.which=13;ke.key='Enter';el.dispatchEvent(ke);}"
            "var f=el.form||((el.closest)?el.closest('form'):null);"
            "if(f){"
            "var btn=f.querySelector('button[type=\"submit\"],input[type=\"submit\"]');"
            "if(btn&&btn.click){btn.click();}"
            "else if(f.requestSubmit){f.requestSubmit();}"
            "else{f.submit();}"
            "}"
            "})();");
    } else if (text && text_len > 0) {
        char esc[SKEUSE_WEB_MAX_TEXT * 2 + 1];
        size_t o = 0;
        uint32_t n = text_len > SKEUSE_WEB_MAX_TEXT ? SKEUSE_WEB_MAX_TEXT : text_len;
        for (uint32_t i = 0; i < n && o + 2 < sizeof(esc); i++) {
            unsigned char c = (unsigned char)text[i];
            if (c == '\\' || c == '\'' || c == '"') { esc[o++] = '\\'; esc[o++] = (char)c; }
            else if (c == '\n') { esc[o++] = '\\'; esc[o++] = 'n'; }
            else if (c == '\r') { esc[o++] = '\\'; esc[o++] = 'r'; }
            else if (c >= 0x20) { esc[o++] = (char)c; }
        }
        esc[o] = '\0';
        snprintf(js, sizeof(js),
            "(function(ch){var el=document.activeElement;if(!el)return;"
            "if(typeof el.value==='string'){"
            "var s=el.selectionStart,e=el.selectionEnd;"
            "if(typeof s==='number'&&typeof e==='number'){"
            "el.value=el.value.slice(0,s)+ch+el.value.slice(e);el.selectionStart=el.selectionEnd=s+ch.length;"
            "}else{el.value+=ch;}"
            "var ev=document.createEvent('Event');ev.initEvent('input',true,true);el.dispatchEvent(ev);"
            "}})('%s');", esc);
    } else {
        return;
    }

    CFStringRef cf_js = CFStringCreateWithCString(NULL, js, kCFStringEncodingUTF8);
    if (cf_js) {
        (void)WK_MSG1(id, t->web_view, "stringByEvaluatingJavaScriptFromString:", id, (id)cf_js);
        CFRelease(cf_js);
    }
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static int webkit10_composite_frame(struct web_tab *t) {
    if (!t->surface && tab_alloc_surface(t, t->width, t->height) < 0) return -1;
    if (!t->web_view) return render_smoke_frame(t);

    uint32_t seed = 0;
    if (g_ios.Lock(t->surface, 0, &seed) != 0) return -1;

    void *base = g_ios.GetBaseAddress(t->surface);
    size_t bpr = g_ios.GetBytesPerRow(t->surface);
    double scale = tab_scale(t);
    double pt_w = (double)t->width / scale;
    double pt_h = (double)t->height / scale;

    CGColorSpaceRef cs = make_rgb_colorspace();
    if (cs && base && bpr >= (size_t)t->width * 4) {
        CGContextRef ctx = g_cg.BitmapContextCreate(
            base, t->width, t->height, 8, bpr, cs, SKEUSE_BGRA_BITMAP_INFO);
        if (ctx) {
            g_cg.SetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0);
            CGRect64 bg = { { 0.0, 0.0 }, { (double)t->width, (double)t->height } };
            g_cg.FillRect(ctx, bg);

            if (g_cg.SaveGState) g_cg.SaveGState(ctx);
            /* WAKScrollView already applies scroll offset; do NOT double-translate */
            g_cg.TranslateCTM(ctx, 0.0, (double)t->height);
            g_cg.ScaleCTM(ctx, scale, -scale);

            id main_frame = WK_MSG0(id, t->web_view, "mainFrame");
            id frame_view = main_frame ? WK_MSG0(id, main_frame, "frameView") : NULL;
            id doc_view   = frame_view ? WK_MSG0(id, frame_view, "documentView") : NULL;
            if (doc_view) {
                WK_MSG0(void, doc_view, "layoutIfNeeded");
                CGRect64 db = ((CGRect64 (*)(id, SEL))g_wk.msg)(doc_view, WK_SEL("bounds"));
                if (db.size.width > 1.0)  t->content_w = (uint32_t)(db.size.width * scale);
                if (db.size.height > 1.0) t->content_h = (uint32_t)(db.size.height * scale);
                if (t->content_w < t->width)  t->content_w = t->width;
                if (t->content_h < t->height) t->content_h = t->height;
            }
            if (t->wak_window) {
                WK_MSG0(void, t->wak_window, "layoutTilesNow");
            }

            if (g_render_path == RENDER_LAYER) {
                id layer = t->wak_window ? WK_MSG0(id, t->wak_window, "rootLayer") : NULL;
                if (!layer) layer = t->host_layer;
                if (layer) {
                    WK_MSG1(void, layer, "renderInContext:", CGContextRef, ctx);
                }
            } else {
                CGRect64 dirty = { { 0.0, 0.0 }, { pt_w, pt_h } };
                ((void (*)(id, SEL, CGRect64, CGContextRef))g_wk.msg)(
                    t->web_view, WK_SEL("displayRectIgnoringOpacity:inContext:"), dirty, ctx);
            }

            if (g_cg.RestoreGState) g_cg.RestoreGState(ctx);
            g_cg.ContextFlush(ctx);
            g_cg.ContextRelease(ctx);
        }
        g_cg.ColorSpaceRelease(cs);
    }

    g_ios.Unlock(t->surface, 0, &seed);
    t->generation++;
    t->frame_dirty = 0;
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
    t->meta_dirty = 0;
    return rc;
}

/* ---------- Tab allocation & destruction ---------- */

static struct web_tab *alloc_tab(void) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (!g_tabs[i].in_use) {
            memset(&g_tabs[i], 0, sizeof(g_tabs[i]));
            g_tabs[i].in_use = 1;
            g_tabs[i].active = 1;
            g_tabs[i].tab_id = g_next_tab_id++;
            if (g_next_tab_id == 0) g_next_tab_id = 1;
            g_tabs[i].last_tap_x = -1;
            g_tabs[i].last_tap_y = -1;
            g_tabs[i].last_use_seq = g_use_seq++;
            return &g_tabs[i];
        }
    }
    return NULL;
}

/* Caller holds WebThreadLock (outer) + g_tab_lock (inner) */
static void destroy_tab(struct web_tab *t) {
    if (!t || !t->in_use) return;
    tab_release_surface(t);
    if (g_wk.ready) {
        if (t->web_view) {
            WK_MSG1(void, t->web_view, "setFrameLoadDelegate:", id, NULL);
            WK_MSG1(void, t->web_view, "setPolicyDelegate:", id, NULL);
            WK_MSG0(void, t->web_view, "close");
            if (t->wak_window) {
                WK_MSG1(void, t->wak_window, "setContentView:", id, NULL);
            }
            WK_MSG0(void, t->web_view, "release");
            t->web_view = NULL;
        }
        if (t->wak_window) {
            WK_MSG0(void, t->wak_window, "release");
            t->wak_window = NULL;
        }
        if (t->host_layer) {
            WK_MSG0(void, t->host_layer, "release");
            t->host_layer = NULL;
        }
        if (t->frame_delegate) {
            WK_MSG0(void, t->frame_delegate, "release");
            t->frame_delegate = NULL;
        }
        if (t->policy_delegate) {
            WK_MSG0(void, t->policy_delegate, "release");
            t->policy_delegate = NULL;
        }
    }
    t->in_use = 0;
}

static int render_tab(struct web_tab *t) {
    return (g_mode == MODE_WEBKIT10) ? webkit10_composite_frame(t) : render_smoke_frame(t);
}

static int any_tab_needs_flush(uint32_t tick) {
    int need = 0;
    pthread_mutex_lock(&g_tab_lock);
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        struct web_tab *t = &g_tabs[i];
        if (!t->in_use || !t->active) continue;
        if (t->frame_dirty || t->meta_dirty ||
            (g_mode == MODE_WEBKIT10 && t->loading && (tick % 10u) == 0u)) {
            need = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_tab_lock);
    return need;
}

static int flush_dirty_tabs(int cfd, uint32_t tick) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        struct web_tab *t = &g_tabs[i];
        if (!t->in_use || !t->active) continue;
        if (g_mode == MODE_WEBKIT10 && t->loading && (tick % 10u) == 0u) {
            sync_webview_nav_meta(t);
            t->meta_dirty = 1;
            t->frame_dirty = 1;
        }
        if (t->frame_dirty) {
            if (render_tab(t) == 0 && push_frame_ready(cfd, t) < 0) return -1;
        }
        if (t->meta_dirty) {
            if (push_meta_update(cfd, t, t->progress_x1000, t->loading, t->has_error) < 0) return -1;
        }
    }
    return 0;
}

static void smoke_hist_push(struct web_tab *t, const char *url) {
    if (t->smoke_hist_len > 0 && t->smoke_hist_idx + 1 < t->smoke_hist_len) {
        t->smoke_hist_len = t->smoke_hist_idx + 1;
    }
    if (t->smoke_hist_len >= SMOKE_HIST_CAP) {
        memmove(&t->smoke_hist[0], &t->smoke_hist[1],
                (SMOKE_HIST_CAP - 1) * sizeof(t->smoke_hist[0]));
        t->smoke_hist_len = SMOKE_HIST_CAP - 1;
    }
    strncpy(t->smoke_hist[t->smoke_hist_len], url, SKEUSE_WEB_MAX_URL);
    t->smoke_hist[t->smoke_hist_len][SKEUSE_WEB_MAX_URL] = '\0';
    t->smoke_hist_idx = t->smoke_hist_len;
    t->smoke_hist_len++;
    t->can_back = (t->smoke_hist_idx > 0) ? 1u : 0u;
    t->can_fwd  = (t->smoke_hist_idx + 1 < t->smoke_hist_len) ? 1u : 0u;
}

/* ---------- Client connection loop (skeuse_web_ipc.h v1) ---------- */

static void handle_client(int cfd) {
    uint8_t payload[SKEUSE_WEB_MAX_PAYLOAD + 1];
    uint32_t tick = 0;

#ifdef SO_NOSIGPIPE
    { int one = 1; (void)setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)); }
#endif

    while (!g_stop) {
        struct pollfd pfd;
        pfd.fd = cfd;
        pfd.events = POLLIN;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, (g_mode == MODE_WEBKIT10) ? 16 : 250);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }

        if (pr == 0) {
            tick++;
            void *pool = (g_mode == MODE_WEBKIT10 && g_wk.poolPush) ? g_wk.poolPush() : NULL;
            if (g_mode == MODE_WEBKIT10 && g_wk.ready && pthread_main_np()) {
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.025, false);
            }
            int frc = 0;
            if (any_tab_needs_flush(tick)) {
                acquire_all_locks();
                frc = flush_dirty_tabs(cfd, tick);
                release_all_locks();
            }
            if (pool && g_wk.poolPop) g_wk.poolPop(pool);
            if (frc < 0) break;
            continue;
        }

        if (g_mode == MODE_WEBKIT10 && g_wk.ready && pthread_main_np()) {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, false);
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
        if (!(pfd.revents & POLLIN)) continue;

        struct skeuse_web_hdr hdr;
        if (skeuse_web_read_full(cfd, &hdr, sizeof(hdr)) < 0) break;
        if (webkit10_validate_hdr(&hdr, SKEUSE_WEB_MAGIC_CMD) < 0) {
            LOG("bad frame hdr magic=0x%08x ver=%u len=%u", hdr.magic, hdr.version, hdr.payload_len);
            break;
        }
        if (hdr.payload_len > 0) {
            if (skeuse_web_read_full(cfd, payload, hdr.payload_len) < 0) break;
        }
        payload[hdr.payload_len] = '\0';

        void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
        acquire_all_locks();

        if (hdr.type == WEB_CMD_CREATE_TAB) {
            struct skeuse_web_tab_created rsp = { 0, -ENOSPC };
            struct web_tab *t = alloc_tab();
            if (t) {
                uint32_t w = WK10_DEFAULT_WIDTH, h = WK10_DEFAULT_HEIGHT, sc = 200;
                if (hdr.payload_len >= sizeof(struct skeuse_web_create_tab)) {
                    struct skeuse_web_create_tab req;
                    memcpy(&req, payload, sizeof(req));
                    w = req.width; h = req.height; sc = req.scale_x100;
                }
                t->width = w; t->height = h; t->scale_x100 = sc;
                snprintf(t->title, sizeof(t->title), "Skeuse (%s)",
                         g_mode == MODE_WEBKIT10 ? "CyberKit16" : "Smoke");
                if (g_mode == MODE_WEBKIT10) webkit10_ensure_view(t);
                if (tab_alloc_surface(t, w, h) == 0 && render_tab(t) == 0) {
                    rsp.tab_id = t->tab_id;
                    rsp.status = 0;
                    LOG("cmd CREATE_TAB -> tab=%u size=%ux%u scale=%u sid=%u",
                        t->tab_id, t->width, t->height, t->scale_x100, t->surface_id);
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
            release_all_locks();
            if (pool && g_wk.poolPop) g_wk.poolPop(pool);
            continue;
        }

        struct web_tab *t = find_tab(hdr.tab_id);
        if (!t) {
            release_all_locks();
            if (pool && g_wk.poolPop) g_wk.poolPop(pool);
            continue;
        }
        t->last_use_seq = g_use_seq++;

        switch (hdr.type) {
        case WEB_CMD_LOAD_URL: {
            uint32_t ulen = hdr.payload_len;
            if (ulen > SKEUSE_WEB_MAX_URL) ulen = SKEUSE_WEB_MAX_URL;
            memcpy(t->url, payload, ulen);
            t->url[ulen] = '\0';
            t->scroll_x = 0;
            t->scroll_y = 0;
            t->loading = 1;
            t->has_error = 0;
            t->did_finish = 0;
            t->progress_x1000 = 150;
            LOG("cmd LOAD_URL tab=%u url=%.160s", t->tab_id, t->url);

            if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
                push_meta_update(cfd, t, 150, 1, 0);
                webkit10_load_url(t, t->url);
                t = pump_runloop_unlocked(0.020, hdr.tab_id);
                if (t && render_tab(t) == 0) push_frame_ready(cfd, t);
            } else {
                smoke_hist_push(t, t->url);
                push_meta_update(cfd, t, 150, 1, 0);
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
                t->loading = 0;
                t->progress_x1000 = 1000;
                if (render_tab(t) == 0) push_frame_ready(cfd, t);
                push_meta_update(cfd, t, 1000, 0, 0);
            }
            break;
        }
        case WEB_CMD_RESIZE: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_resize)) {
                struct skeuse_web_resize req;
                memcpy(&req, payload, sizeof(req));
                t->scale_x100 = req.scale_x100;
                if (tab_alloc_surface(t, req.width, req.height) == 0) {
                    if (g_mode == MODE_WEBKIT10) webkit10_update_geometry(t);
                    if (render_tab(t) == 0) push_frame_ready(cfd, t);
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
                if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
                    int focused = webkit10_send_touch(t, &req);
                    if (req.phase == WEB_TOUCH_ENDED) {
                        struct skeuse_web_text_focus tf;
                        memset(&tf, 0, sizeof(tf));
                        tf.focused = focused ? 1u : 0u;
                        tf.x_px = req.x_px;
                        tf.y_px = req.y_px;
                        send_frame(cfd, WEB_EVT_TEXT_FOCUS, t->tab_id, &tf, sizeof(tf));
                        t = pump_runloop_unlocked(0.025, hdr.tab_id);
                        if (t && render_tab(t) == 0) push_frame_ready(cfd, t);
                        if (t && t->meta_dirty) {
                            push_meta_update(cfd, t, t->progress_x1000, t->loading, t->has_error);
                        }
                    }
                } else if (req.phase == WEB_TOUCH_ENDED && render_tab(t) == 0) {
                    push_frame_ready(cfd, t);
                }
            }
            break;
        }
        case WEB_CMD_SCROLL: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_scroll)) {
                struct skeuse_web_scroll req;
                memcpy(&req, payload, sizeof(req));
                webkit10_apply_scroll(t, req.offset_x, req.offset_y);
                /* Coalesce queued scroll events: only rasterize when no newer event is waiting. */
                struct pollfd peek = { cfd, POLLIN, 0 };
                if (poll(&peek, 1, 0) <= 0) {
                    if (render_tab(t) == 0) push_frame_ready(cfd, t);
                } else {
                    t->frame_dirty = 1;
                }
            }
            break;
        }
        case WEB_CMD_KEY_INPUT: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_key_input)) {
                struct skeuse_web_key_input req;
                memcpy(&req, payload, sizeof(req));
                if (webkit10_validate_key_len(hdr.payload_len, req.text_len) == 0) {
                    const char *txt = (const char *)(payload + sizeof(req));
                    if (g_mode == MODE_WEBKIT10 && g_wk.ready) {
                        webkit10_send_key(t, req.action, txt, req.text_len);
                        t = pump_runloop_unlocked(req.action == WEB_KEY_RETURN ? 0.050 : 0.015, hdr.tab_id);
                    }
                    if (t && render_tab(t) == 0) push_frame_ready(cfd, t);
                    if (t && t->meta_dirty) {
                        push_meta_update(cfd, t, t->progress_x1000, t->loading, t->has_error);
                    }
                }
            }
            break;
        }
        case WEB_CMD_GO_BACK: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                WK_MSG0(BOOL_, t->web_view, "goBack");
                t = pump_runloop_unlocked(0.015, hdr.tab_id);
                if (t) sync_webview_nav_meta(t);
            } else if (t->smoke_hist_idx > 0 && t->smoke_hist_len > 0) {
                t->smoke_hist_idx--;
                strncpy(t->url, t->smoke_hist[t->smoke_hist_idx], SKEUSE_WEB_MAX_URL);
                t->url[SKEUSE_WEB_MAX_URL] = '\0';
                t->can_back = (t->smoke_hist_idx > 0) ? 1u : 0u;
                t->can_fwd  = (t->smoke_hist_idx + 1 < t->smoke_hist_len) ? 1u : 0u;
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
            }
            if (t) {
                if (render_tab(t) == 0) push_frame_ready(cfd, t);
                push_meta_update(cfd, t, t->loading ? t->progress_x1000 : 1000u, t->loading, 0);
            }
            break;
        }
        case WEB_CMD_GO_FORWARD: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                WK_MSG0(BOOL_, t->web_view, "goForward");
                t = pump_runloop_unlocked(0.015, hdr.tab_id);
                if (t) sync_webview_nav_meta(t);
            } else if (t->smoke_hist_idx + 1 < t->smoke_hist_len) {
                t->smoke_hist_idx++;
                strncpy(t->url, t->smoke_hist[t->smoke_hist_idx], SKEUSE_WEB_MAX_URL);
                t->url[SKEUSE_WEB_MAX_URL] = '\0';
                t->can_back = (t->smoke_hist_idx > 0) ? 1u : 0u;
                t->can_fwd  = (t->smoke_hist_idx + 1 < t->smoke_hist_len) ? 1u : 0u;
                snprintf(t->title, sizeof(t->title), "Smoke: %.200s", t->url);
            }
            if (t) {
                if (render_tab(t) == 0) push_frame_ready(cfd, t);
                push_meta_update(cfd, t, t->loading ? t->progress_x1000 : 1000u, t->loading, 0);
            }
            break;
        }
        case WEB_CMD_RELOAD: {
            t->loading = 1;
            t->progress_x1000 = 200;
            push_meta_update(cfd, t, 200, 1, 0);
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                WK_MSG1(void, t->web_view, "reload:", id, NULL);
                t = pump_runloop_unlocked(0.015, hdr.tab_id);
            } else {
                t->loading = 0;
                t->progress_x1000 = 1000;
                push_meta_update(cfd, t, 1000, 0, 0);
            }
            if (t && render_tab(t) == 0) push_frame_ready(cfd, t);
            break;
        }
        case WEB_CMD_STOP: {
            if (g_mode == MODE_WEBKIT10 && t->web_view && g_wk.ready) {
                WK_MSG1(void, t->web_view, "stopLoading:", id, NULL);
            }
            t->loading = 0;
            t->progress_x1000 = 1000;
            push_meta_update(cfd, t, 1000, 0, 0);
            break;
        }
        case WEB_CMD_SET_ACTIVE: {
            if (hdr.payload_len >= sizeof(struct skeuse_web_set_active)) {
                struct skeuse_web_set_active req;
                memcpy(&req, payload, sizeof(req));
                t->active = req.active ? 1 : 0;
                LOG("cmd SET_ACTIVE tab=%u active=%d", t->tab_id, t->active);
                if (!t->active) {
                    tab_release_surface(t);
                } else if (render_tab(t) == 0) {
                    push_frame_ready(cfd, t);
                }
            }
            break;
        }
        case WEB_CMD_DESTROY_TAB: {
            LOG("cmd DESTROY_TAB tab=%u", t->tab_id);
            destroy_tab(t);
            break;
        }
        default:
            break;
        }

        release_all_locks();
        if (pool && g_wk.poolPop) g_wk.poolPop(pool);
    }

    /* Clean up tabs on disconnect */
    void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
    acquire_all_locks();
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_tabs[i].in_use) destroy_tab(&g_tabs[i]);
    }
    release_all_locks();
    if (pool && g_wk.poolPop) g_wk.poolPop(pool);
}

/* ---------- Standalone CLI Snapshot Mode (--snapshot <url> <out.ppm>) ---------- */

static uint64_t now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ull + (uint64_t)(tv.tv_usec / 1000);
}

static uint64_t now_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ull + (uint64_t)tv.tv_usec;
}

static void get_mem_kb(uint64_t *rss_kb, uint64_t *peak_rss_kb) {
    *rss_kb = 0;
    *peak_rss_kb = 0;
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        *peak_rss_kb = (uint64_t)ru.ru_maxrss / 1024ull;
    }
    struct mach_task_basic_info mi;
    mach_msg_type_number_t cnt = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&mi, &cnt) == KERN_SUCCESS) {
        *rss_kb = (uint64_t)mi.resident_size / 1024ull;
        if (mi.resident_size_max / 1024ull > *peak_rss_kb) {
            *peak_rss_kb = (uint64_t)mi.resident_size_max / 1024ull;
        }
    }
}

static void write_str(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    (void)write(2, s, n);
}

static void write_hex64(uint64_t v) {
    static const char hex[] = "0123456789abcdef";
    char buf[18];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 16; i++) buf[2 + i] = hex[(v >> (60 - i * 4)) & 0xfu];
    (void)write(2, buf, 18);
}

static void crash_handler(int sig, siginfo_t *si, void *uctx) {
    write_str("\nCRASH sig="); write_hex64((uint64_t)sig);
    write_str(" si="); write_hex64((uint64_t)(uintptr_t)si);
    write_str(" uctx="); write_hex64((uint64_t)(uintptr_t)uctx);
    write_str("\n");
    void **fp = (void **)__builtin_frame_address(0);
    for (int i = 0; i < 20 && fp && ((uintptr_t)fp & 7) == 0 && (uintptr_t)fp > 0x100000000ull; i++) {
        void *lr = fp[1];
        Dl_info dli;
        write_str("  fp="); write_hex64((uint64_t)(uintptr_t)fp);
        write_str(" lr="); write_hex64((uint64_t)(uintptr_t)lr);
        if (dladdr(lr, &dli)) {
            if (dli.dli_fname) { write_str(" "); write_str(dli.dli_fname); }
            if (dli.dli_sname) { write_str(" "); write_str(dli.dli_sname); }
            write_str(" +"); write_hex64((uint64_t)((uintptr_t)lr - (uintptr_t)dli.dli_fbase));
        }
        write_str("\n");
        void **next = (void **)fp[0];
        if (next <= fp || (uintptr_t)next - (uintptr_t)fp > 0x100000) break;
        fp = next;
    }
    _exit(128 + sig);
}

static void install_crash_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS,  &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGILL,  &sa, NULL);
    sigaction(SIGTRAP, &sa, NULL);
}

static int run_snapshot(const char *url, const char *out_ppm,
                        uint32_t w, uint32_t h, uint32_t scale_x100, uint32_t timeout_s) {
    if (load_iosurface_and_cg() < 0) return 1;
    if (load_webkit10() < 0) return 1;

    uint64_t t0 = now_ms();
    void *init_pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
    acquire_all_locks();

    struct web_tab *t = alloc_tab();
    if (!t) {
        release_all_locks();
        if (init_pool && g_wk.poolPop) g_wk.poolPop(init_pool);
        return 1;
    }
    t->width = w;
    t->height = h;
    t->scale_x100 = scale_x100;
    strncpy(t->url, url, SKEUSE_WEB_MAX_URL);
    t->url[SKEUSE_WEB_MAX_URL] = '\0';
    t->loading = 1;
    t->did_finish = 0;
    t->has_error = 0;

    if (tab_alloc_surface(t, w, h) < 0) {
        destroy_tab(t);
        release_all_locks();
        if (init_pool && g_wk.poolPop) g_wk.poolPop(init_pool);
        return 1;
    }

    webkit10_ensure_view(t);
    webkit10_load_url(t, t->url);
    release_all_locks();
    if (init_pool && g_wk.poolPop) g_wk.poolPop(init_pool);

    uint64_t deadline = t0 + (uint64_t)timeout_s * 1000ull;
    int finished = 0;
    while (!g_stop && now_ms() < deadline) {
        void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.050, false);
        if (pool && g_wk.poolPop) g_wk.poolPop(pool);

        pthread_mutex_lock(&g_tab_lock);
        finished = (t->did_finish || (!t->loading && t->progress_x1000 >= 1000));
        pthread_mutex_unlock(&g_tab_lock);
        if (finished) break;
    }
    uint64_t load_ms = now_ms() - t0;

    /* Extra settle ticks so layout, fonts, and subresources finish painting */
    for (int i = 0; i < 6 && !g_stop; i++) {
        void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.050, false);
        if (pool && g_wk.poolPop) g_wk.poolPop(pool);
    }

    void *end_pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
    acquire_all_locks();
    sync_webview_nav_meta(t);
    uint64_t c0 = now_us();
    int comp_rc = webkit10_composite_frame(t);
    uint64_t comp_us = now_us() - c0;

    int write_rc = -1;
    struct wk10_bgra_stats stats;
    memset(&stats, 0, sizeof(stats));

    if (comp_rc == 0 && t->surface) {
        uint32_t seed = 0;
        if (g_ios.Lock(t->surface, 1 /* kIOSurfaceLockReadOnly */, &seed) == 0) {
            void *base = g_ios.GetBaseAddress(t->surface);
            size_t bpr = g_ios.GetBytesPerRow(t->surface);
            webkit10_bgra_compute_stats(base, t->width, t->height, bpr, &stats);
            write_rc = webkit10_write_ppm_bgra(out_ppm, base, t->width, t->height, bpr);
            g_ios.Unlock(t->surface, 1, &seed);
        }
    }

    uint64_t elapsed = now_ms() - t0;
    uint64_t rss_kb = 0, peak_rss_kb = 0;
    get_mem_kb(&rss_kb, &peak_rss_kb);
    double fps = comp_us > 0 ? (1000000.0 / (double)comp_us) : 0.0;
    double non_white_pct = stats.total_pixels
        ? (100.0 * (double)stats.non_white_pixels / (double)stats.total_pixels) : 0.0;
    LOG("snapshot done: elapsed=%llums load=%llums comp=%.2fms (%.1ffps) rss=%lluKB peak_rss=%lluKB "
        "finished=%d err=%u title=\"%.80s\" url=\"%.120s\" "
        "size=%ux%u content=%ux%u non_white=%u/%u (%.2f%%) colors=%u ppm=%s (%s)",
        (unsigned long long)elapsed, (unsigned long long)load_ms,
        (double)comp_us / 1000.0, fps,
        (unsigned long long)rss_kb, (unsigned long long)peak_rss_kb,
        finished, t->has_error, t->title, t->url,
        t->width, t->height, t->content_w, t->content_h,
        stats.non_white_pixels, stats.total_pixels, non_white_pct,
        stats.distinct_rgb_samples, out_ppm, write_rc == 0 ? "OK" : "FAIL");

    int exit_rc = (write_rc == 0 && !t->has_error) ? 0 : 1;
    destroy_tab(t);
    release_all_locks();
    if (end_pool && g_wk.poolPop) g_wk.poolPop(end_pool);
    return exit_rc;
}

static void *ipc_server_thread(void *arg) {
    int lfd = *(int *)arg;
    while (!g_stop) {
        if (g_mode == MODE_WEBKIT10 && g_wk.ready && pthread_main_np()) {
            void *pool = g_wk.poolPush ? g_wk.poolPush() : NULL;
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.020, false);
            if (pool && g_wk.poolPop) g_wk.poolPop(pool);
        }
        struct pollfd lpfd;
        lpfd.fd = lfd;
        lpfd.events = POLLIN;
        lpfd.revents = 0;
        int pr = poll(&lpfd, 1, 20);
        if (pr <= 0) continue;

        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        uid_t euid = (uid_t)-1;
        gid_t egid = (gid_t)-1;
        if (getpeereid(cfd, &euid, &egid) != 0 || (euid != 0 && euid != 501)) {
            LOG("rejected peer uid=%u", (unsigned)euid);
            close(cfd);
            continue;
        }
        LOG("client connected (uid=%u)", (unsigned)euid);
        handle_client(cfd);
        close(cfd);
        LOG("client disconnected");
    }
    return NULL;
}

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

int main(int argc, char **argv) {
    const char *snap_url = NULL;
    const char *snap_out = NULL;
    uint32_t snap_w = WK10_DEFAULT_WIDTH;
    uint32_t snap_h = WK10_DEFAULT_HEIGHT;
    uint32_t snap_scale = 200u;
    uint32_t snap_timeout = 15u;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--mode=webkit10") == 0) g_mode = MODE_WEBKIT10;
        else if (strcmp(argv[i], "--mode=smoke") == 0) g_mode = MODE_SMOKE;
        else if (strcmp(argv[i], "--render=layer") == 0) g_render_path = RENDER_LAYER;
        else if (strcmp(argv[i], "--render=wakview") == 0) g_render_path = RENDER_WAKVIEW;
        else if (strncmp(argv[i], "--socket=", 9) == 0) g_sock_path = argv[i] + 9;
        else if (strncmp(argv[i], "--tlsd-sock=", 12) == 0) g_tlsd_sock_path = argv[i] + 12;
        else if (strcmp(argv[i], "--no-tlsd") == 0) g_no_web_tlsd = 1;
        else if (strncmp(argv[i], "--width=", 8) == 0) snap_w = (uint32_t)atoi(argv[i] + 8);
        else if (strncmp(argv[i], "--height=", 9) == 0) snap_h = (uint32_t)atoi(argv[i] + 9);
        else if (strncmp(argv[i], "--scale=", 8) == 0) snap_scale = (uint32_t)atoi(argv[i] + 8);
        else if (strncmp(argv[i], "--timeout=", 10) == 0) snap_timeout = (uint32_t)atoi(argv[i] + 10);
        else if (strcmp(argv[i], "--snapshot") == 0 && i + 2 < argc) {
            snap_url = argv[++i];
            snap_out = argv[++i];
        }
    }

    init_tab_lock();
    install_crash_handlers();
    signal(SIGPIPE, SIG_IGN);
    /* Disable JIT by default until dynamic-codesigning entitlement is provisioned */
    setenv("JSC_useJIT", "false", 0);
    /* Auto-configure ICU_DATA for CyberScriptCore's embedded ICU 73 (icudt73l.dat) */
    if (!getenv("ICU_DATA")) {
        struct stat st;
        if (stat("/usr/share/skeuse/icudt73l.dat", &st) == 0) {
            setenv("ICU_DATA", "/usr/share/skeuse", 0);
        } else if (stat("/usr/share/icu/icudt73l.dat", &st) == 0) {
            setenv("ICU_DATA", "/usr/share/icu", 0);
        }
    }
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    if (snap_url && snap_out) {
        g_mode = MODE_WEBKIT10;
        return run_snapshot(snap_url, snap_out, snap_w, snap_h, snap_scale, snap_timeout);
    }

    if (load_iosurface_and_cg() < 0) return 1;
    if (g_mode == MODE_WEBKIT10 && load_webkit10() < 0) {
        LOG("falling back to smoke mode");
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
    if (strlen(g_sock_path) >= sizeof(sa.sun_path)) {
        LOG("socket path too long: %s", g_sock_path);
        close(lfd);
        return 1;
    }
    strncpy(sa.sun_path, g_sock_path, sizeof(sa.sun_path) - 1);
    unlink(g_sock_path);

    /* Atomic mode 0600 (no chmod race) */
    mode_t prev_mask = umask(0177);
    int brc = bind(lfd, (struct sockaddr *)&sa, sizeof(sa));
    umask(prev_mask);
    if (brc < 0) {
        LOG("bind(%s) failed: %s", g_sock_path, strerror(errno));
        close(lfd);
        return 1;
    }
    chmod(g_sock_path, 0666);
    if (listen(lfd, 4) < 0) {
        LOG("listen() failed: %s", strerror(errno));
        unlink(g_sock_path);
        close(lfd);
        return 1;
    }

    LOG("listening on %s (mode=%s, render=%s, tlsd=%s)",
        g_sock_path,
        g_mode == MODE_WEBKIT10 ? "webkit10" : "smoke",
        g_render_path == RENDER_LAYER ? "layer" : "wakview",
        g_no_web_tlsd ? "off" : "on");

    /* Run IPC server directly on the main thread so CyberCore's pthread_main_np() / isMainThread()
     * assertions hold for all WebView creation, navigation, touch, scroll, and paint operations. */
    ipc_server_thread(&lfd);
    unlink(g_sock_path);
    close(lfd);
    return 0;
}
