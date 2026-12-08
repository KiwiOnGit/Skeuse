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

/* webkit2_safari.c — Round 21B Hardened armv7s MobileSafari Hook Dylib
 * Integrates out-of-process arm64 webkit2_webd rendering directly inside stock */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
#include <errno.h>
#include <syslog.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <mach-o/dyld.h>
#include <CoreFoundation/CoreFoundation.h>

#include "webkit2_ipc.h"

#define OFF_PATH SKEUSE_WEB_OFF_SWITCH
#define DRAG_THRESHOLD_PX 10

typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef void *Method;
typedef void *Ivar;
typedef void (*IMP)(void);
typedef signed char BOOL_;
typedef void *IOSurfaceRef;

/* 32-bit armv7s CGFloat == float */
typedef struct { float x; float y; } CGPoint32;
typedef struct { float width; float height; } CGSize32;
typedef struct { CGPoint32 origin; CGSize32 size; } CGRect32;

/* ---------- Resolved runtime symbols (zero new .tbd imports) ---------- */

static struct {
    Class (*getClass)(const char *);
    SEL   (*sel)(const char *);
    Method (*inst)(Class, SEL);
    IMP   (*getImp)(Method);
    IMP   (*setImp)(Method, IMP);
    Class (*allocPair)(Class, const char *, size_t);
    void  (*regPair)(Class);
    BOOL_ (*addMethod)(Class, SEL, IMP, const char *);
    Ivar  (*getIvar)(Class, const char *);
    ptrdiff_t (*ivarOffset)(Ivar);
    void *msg;
    void *msg_stret;
    IOSurfaceRef (*IOSurfaceLookup)(uint32_t csid);
    void (*dispatch_async_f)(void *queue, void *ctx, void (*work)(void *));
    void *main_queue;
} R;

static struct {
    CFStringRef (*StringCreateWithCString)(CFAllocatorRef, const char *, CFStringEncoding);
    Boolean     (*StringGetCString)(CFStringRef, char *, CFIndex, CFStringEncoding);
    CFURLRef    (*URLCreateWithString)(CFAllocatorRef, CFStringRef, CFURLRef);
    CFTypeID    (*StringGetTypeID)(void);
} C;

#define SELN(s) R.sel(s)
#define MSG0(r, o, s) ((r (*)(id, SEL))R.msg)((o), SELN(s))
#define MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))R.msg)((o), SELN(s), (a1))
#define MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))R.msg)((o), SELN(s), (a1), (a2))

static void msg_stret_rect(CGRect32 *out, id obj, const char *sel) {
    ((void (*)(CGRect32 *, id, SEL))R.msg_stret)(out, obj, SELN(sel));
}

static void msg_stret_point1(CGPoint32 *out, id obj, const char *sel, id arg1) {
    ((void (*)(CGPoint32 *, id, SEL, id))R.msg_stret)(out, obj, SELN(sel), arg1);
}

/* ---------- Per-tab bridge table ---------- */

struct safari_tab_slot {
    int          in_use;
    int          create_inflight;
    int          has_pending_url;
    uint32_t     conn_gen;
    id           tab_doc;         /* weak ref to TabDocument* (cleared on release) */
    id           host_view;       /* retained SkeuWebHostView3* */
    uint32_t     tab_id;          /* assigned by webkit2_webd */
    IOSurfaceRef cur_surface;
    uint32_t     cur_sid;
    uint32_t     width_px;
    uint32_t     height_px;
    uint32_t     scale_x100;
    uint32_t     content_w;
    uint32_t     content_h;
    int32_t      scroll_x;
    int32_t      scroll_y;
    /* Touch-to-scroll gesture state */
    int32_t      touch_start_x;
    int32_t      touch_start_y;
    int32_t      touch_last_x;
    int32_t      touch_last_y;
    int          dragging;
    /* Navigation metadata */
    float        progress;
    BOOL_        can_back;
    BOOL_        can_fwd;
    BOOL_        loading;
    char         url[SKEUSE_WEB_MAX_URL + 1];
    char         pending_url[SKEUSE_WEB_MAX_URL + 1];
    char         title[SKEUSE_WEB_MAX_TITLE + 1];
};

static struct safari_tab_slot g_slots[SKEUSE_WEB_MAX_TABS];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_sock_fd = -1;
static uint32_t g_conn_gen = 0;
static int g_reader_started = 0;
static struct skeuse_web_recovery g_recovery;
static Class g_host_view_cls = NULL;
static int g_installed = 0;

/* Cached TabDocument ivar offsets */
static ptrdiff_t g_off_delegate = -1;
static ptrdiff_t g_off_browser_view = -1;

/* Original TabDocument IMPs */
static void (*o_load_url)(id, SEL, id, BOOL_);

static id tab_get_ivar_obj(id tab, ptrdiff_t off) {
    if (!tab || off < 0) return NULL;
    return *(id *)((char *)tab + off);
}

static struct safari_tab_slot *slot_for_tab(id tab) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_slots[i].in_use && g_slots[i].tab_doc == tab) return &g_slots[i];
    }
    return NULL;
}

static struct safari_tab_slot *slot_for_host_view(id view) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_slots[i].in_use && g_slots[i].host_view == view) return &g_slots[i];
    }
    return NULL;
}

static struct safari_tab_slot *slot_for_id(uint32_t tab_id) {
    if (!tab_id) return NULL;
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_slots[i].in_use && g_slots[i].tab_id == tab_id &&
            g_slots[i].conn_gen == g_conn_gen) {
            return &g_slots[i];
        }
    }
    return NULL;
}

static int any_slot_in_use_locked(void) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_slots[i].in_use) return 1;
    }
    return 0;
}

/* ---------- Main-thread fallback visibility helper ---------- */

struct host_vis_job {
    int hidden;
    int trigger_fallback_reload;
};

static void apply_host_visibility_on_main(void *ctx) {
    struct host_vis_job *job = (struct host_vis_job *)ctx;
    if (!job) return;

    id hosts[SKEUSE_WEB_MAX_TABS];
    id tabs[SKEUSE_WEB_MAX_TABS];
    char urls[SKEUSE_WEB_MAX_TABS][SKEUSE_WEB_MAX_URL + 1];
    uint32_t n = 0;

    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (g_slots[i].in_use && g_slots[i].host_view) {
            hosts[n] = g_slots[i].host_view;
            tabs[n]  = g_slots[i].tab_doc;
            strncpy(urls[n], g_slots[i].url, SKEUSE_WEB_MAX_URL);
            urls[n][SKEUSE_WEB_MAX_URL] = '\0';
            MSG0(id, hosts[n], "retain");
            if (tabs[n]) MSG0(id, tabs[n], "retain");
            n++;
        }
    }
    pthread_mutex_unlock(&g_lock);

    for (uint32_t i = 0; i < n; i++) {
        MSG1(void, hosts[i], "setHidden:", BOOL_, job->hidden ? 1 : 0);
        if (job->trigger_fallback_reload && tabs[i] && urls[i][0] != '\0' && o_load_url) {
            CFStringRef cs = C.StringCreateWithCString(NULL, urls[i], kCFStringEncodingUTF8);
            CFURLRef cu = cs ? C.URLCreateWithString(NULL, cs, NULL) : NULL;
            if (cs) CFRelease(cs);
            if (cu) {
                o_load_url(tabs[i], SELN("loadURL:userDriven:"), (id)cu, 0);
                CFRelease(cu);
            }
        }
        if (tabs[i]) MSG0(void, tabs[i], "release");
        MSG0(void, hosts[i], "release");
    }
    free(job);
}

static void dispatch_host_visibility(int hidden, int trigger_fallback_reload) {
    struct host_vis_job *job = (struct host_vis_job *)malloc(sizeof(*job));
    if (!job) return;
    job->hidden = hidden;
    job->trigger_fallback_reload = trigger_fallback_reload;
    R.dispatch_async_f(R.main_queue, job, apply_host_visibility_on_main);
}

/* ---------- Socket transport + crash-recovery reader ---------- */

static void *ipc_reader_thread(void *arg);

/* On disconnect or write error:
 * - Close socket & bump g_conn_gen. */
static void reset_connection_locked(int fd) {
    if (g_sock_fd >= 0 && g_sock_fd == fd) {
        close(g_sock_fd);
        g_sock_fd = -1;
        g_conn_gen++;
        for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
            struct safari_tab_slot *s = &g_slots[i];
            if (s->in_use) {
                if (s->url[0] != '\0' && !s->has_pending_url) {
                    strncpy(s->pending_url, s->url, SKEUSE_WEB_MAX_URL);
                    s->pending_url[SKEUSE_WEB_MAX_URL] = '\0';
                    s->has_pending_url = 1;
                }
                s->tab_id = 0;
                s->create_inflight = 0;
            }
        }
        syslog(LOG_WARNING, "webkit2_safari: daemon disconnected (gen=%u); queued tabs for recovery",
               g_conn_gen);
    }
}

static int ipc_connect_locked(void) {
    if (g_sock_fd >= 0) return 0;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    skeuse_web_set_nosigpipe(fd);

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, SKEUSE_WEB_SOCK_PATH, sizeof(sa.sun_path) - 1);

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }

    int was_fallback = g_recovery.fallback_active;
    g_sock_fd = fd;
    g_conn_gen++;
    skeuse_web_recovery_on_success(&g_recovery);

    if (!g_reader_started) {
        pthread_t th;
        if (pthread_create(&th, NULL, ipc_reader_thread, NULL) == 0) {
            pthread_detach(th);
            g_reader_started = 1;
        }
    }
    if (was_fallback) {
        dispatch_host_visibility(0, 0);
    }
    syslog(LOG_NOTICE, "webkit2_safari: connected to webkit2_webd (gen=%u, reconnects=%u)",
           g_conn_gen, g_recovery.total_reconnects);
    return 0;
}

static int ipc_send_locked(uint32_t type, uint32_t tab_id,
                           const void *payload, uint32_t payload_len) {
    if (ipc_connect_locked() < 0) return -1;
    struct skeuse_web_hdr hdr;
    hdr.magic = SKEUSE_WEB_MAGIC_CMD;
    hdr.version = SKEUSE_WEB_PROTO_VER;
    hdr.type = type;
    hdr.tab_id = tab_id;
    hdr.payload_len = payload_len;

    if (skeuse_web_write_full(g_sock_fd, &hdr, sizeof(hdr)) < 0 ||
        (payload_len > 0 && skeuse_web_write_full(g_sock_fd, payload, payload_len) < 0)) {
        reset_connection_locked(g_sock_fd);
        return -1;
    }
    return 0;
}

static int ensure_tab_create_locked(struct safari_tab_slot *s) {
    if (!s || s->tab_id != 0) return 0;
    if (s->create_inflight) return 0;
    struct skeuse_web_create_tab req;
    req.width = s->width_px ? s->width_px : SKEUSE_WEB_DEFAULT_WIDTH;
    req.height = s->height_px ? s->height_px : SKEUSE_WEB_DEFAULT_HEIGHT;
    req.scale_x100 = s->scale_x100 ? s->scale_x100 : 200u;
    if (ipc_send_locked(WEB_CMD_CREATE_TAB, 0, &req, sizeof(req)) < 0) return -1;
    s->create_inflight = 1;
    return 0;
}

static void recreate_all_tabs_locked(void) {
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        struct safari_tab_slot *s = &g_slots[i];
        if (s->in_use && s->tab_id == 0 && !s->create_inflight) {
            if (ensure_tab_create_locked(s) < 0) break;
        }
    }
}

/* ---------- Main-thread UI update jobs ---------- */

struct frame_job {
    uint32_t tab_id;
    uint32_t conn_gen;
    struct skeuse_web_frame_ready ev;
};

static void apply_frame_on_main(void *ctx) {
    struct frame_job *job = (struct frame_job *)ctx;
    if (!job) return;

    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = (job->conn_gen == g_conn_gen) ? slot_for_id(job->tab_id) : NULL;
    id host = s ? s->host_view : NULL;
    if (host) MSG0(id, host, "retain");
    pthread_mutex_unlock(&g_lock);

    if (host && R.IOSurfaceLookup && job->ev.iosurface_id != 0) {
        IOSurfaceRef surf = R.IOSurfaceLookup(job->ev.iosurface_id);
        if (surf) {
            Class catx = R.getClass("CATransaction");
            if (catx) {
                MSG0(void, (id)catx, "begin");
                MSG1(void, (id)catx, "setDisableActions:", BOOL_, 1);
            }
            id layer = MSG0(id, host, "layer");
            if (layer) {
                MSG1(void, layer, "setContents:", id, (id)surf);
            }
            if (catx) MSG0(void, (id)catx, "commit");

            pthread_mutex_lock(&g_lock);
            struct safari_tab_slot *s2 = (job->conn_gen == g_conn_gen) ? slot_for_id(job->tab_id) : NULL;
            if (s2) {
                if (s2->cur_surface) CFRelease((CFTypeRef)s2->cur_surface);
                s2->cur_surface = surf;
                s2->cur_sid = job->ev.iosurface_id;
                s2->width_px = job->ev.width;
                s2->height_px = job->ev.height;
                s2->content_w = job->ev.content_w;
                s2->content_h = job->ev.content_h;
                surf = NULL;
            }
            pthread_mutex_unlock(&g_lock);
            if (surf) CFRelease((CFTypeRef)surf);
        }
    }

    if (host) MSG0(void, host, "release");
    free(job);
}

struct meta_job {
    uint32_t tab_id;
    uint32_t conn_gen;
    float    progress;
    BOOL_    can_back;
    BOOL_    can_fwd;
    BOOL_    loading;
    BOOL_    has_error;
    int      url_changed;
    int      title_changed;
};

static void apply_meta_on_main(void *ctx) {
    struct meta_job *job = (struct meta_job *)ctx;
    if (!job) return;

    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = (job->conn_gen == g_conn_gen) ? slot_for_id(job->tab_id) : NULL;
    id tab = s ? s->tab_doc : NULL;
    BOOL_ was_loading = s ? s->loading : 0;
    if (s) {
        s->progress = job->progress;
        s->can_back = job->can_back;
        s->can_fwd  = job->can_fwd;
        s->loading  = job->loading;
    }
    if (tab) MSG0(id, tab, "retain");
    pthread_mutex_unlock(&g_lock);

    if (tab) {
        id delegate = tab_get_ivar_obj(tab, g_off_delegate);
        if (delegate) {
            if (job->loading && !was_loading &&
                MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocumentDidStartLoading:"))) {
                MSG1(void, delegate, "tabDocumentDidStartLoading:", id, tab);
            }
            if (job->url_changed &&
                MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocumentDidUpdateURL:"))) {
                MSG1(void, delegate, "tabDocumentDidUpdateURL:", id, tab);
            }
            if (job->title_changed &&
                MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocumentDidUpdateTitle:"))) {
                MSG1(void, delegate, "tabDocumentDidUpdateTitle:", id, tab);
            }
            if (MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocument:progressChanged:"))) {
                MSG2(void, delegate, "tabDocument:progressChanged:", id, tab, float, job->progress);
            }
            if (MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocumentDidUpdateBackForward:"))) {
                MSG1(void, delegate, "tabDocumentDidUpdateBackForward:", id, tab);
            }
            if (!job->loading && was_loading &&
                MSG1(BOOL_, delegate, "respondsToSelector:", SEL, SELN("tabDocument:didFinishLoadingWithError:"))) {
                MSG2(void, delegate, "tabDocument:didFinishLoadingWithError:", id, tab, BOOL_, job->has_error);
            }
        }
        MSG0(void, tab, "release");
    }

    free(job);
}

static void *ipc_reader_thread(void *arg) {
    (void)arg;
    uint8_t buf[SKEUSE_WEB_MAX_PAYLOAD + 1];

    for (;;) {
        pthread_mutex_lock(&g_lock);
        int fd = g_sock_fd;
        uint32_t gen = g_conn_gen;
        if (fd < 0) {
            int need_reconnect = any_slot_in_use_locked();
            if (need_reconnect) {
                if (ipc_connect_locked() == 0) {
                    recreate_all_tabs_locked();
                    fd = g_sock_fd;
                    gen = g_conn_gen;
                } else {
                    int prev_fb = g_recovery.fallback_active;
                    uint32_t delay_ms = skeuse_web_recovery_on_failure(&g_recovery);
                    int entered_fb = (!prev_fb && g_recovery.fallback_active);
                    pthread_mutex_unlock(&g_lock);
                    if (entered_fb) {
                        syslog(LOG_ERR, "webkit2_safari: %u reconnect failures; falling back to stock Safari",
                               g_recovery.consecutive_failures);
                        dispatch_host_visibility(1, 1);
                    }
                    usleep((useconds_t)delay_ms * 1000u);
                    continue;
                }
            } else {
                pthread_mutex_unlock(&g_lock);
                usleep(250000);
                continue;
            }
        }
        pthread_mutex_unlock(&g_lock);

        struct skeuse_web_hdr hdr;
        if (skeuse_web_read_full(fd, &hdr, sizeof(hdr)) < 0) {
            pthread_mutex_lock(&g_lock);
            reset_connection_locked(fd);
            pthread_mutex_unlock(&g_lock);
            continue;
        }

        if (skeuse_web_validate_hdr(&hdr, SKEUSE_WEB_MAGIC_RSP) < 0) {
            pthread_mutex_lock(&g_lock);
            reset_connection_locked(fd);
            pthread_mutex_unlock(&g_lock);
            continue;
        }

        if (hdr.payload_len > 0 && skeuse_web_read_full(fd, buf, hdr.payload_len) < 0) {
            pthread_mutex_lock(&g_lock);
            reset_connection_locked(fd);
            pthread_mutex_unlock(&g_lock);
            continue;
        }
        buf[hdr.payload_len] = '\0';

        if (hdr.type == WEB_EVT_TAB_CREATED &&
            hdr.payload_len >= sizeof(struct skeuse_web_tab_created)) {
            struct skeuse_web_tab_created rsp;
            memcpy(&rsp, buf, sizeof(rsp));
            pthread_mutex_lock(&g_lock);
            if (g_conn_gen == gen) {
                for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
                    struct safari_tab_slot *s = &g_slots[i];
                    if (s->in_use && s->tab_id == 0 && s->create_inflight) {
                        s->create_inflight = 0;
                        if (rsp.status == 0 && rsp.tab_id != 0) {
                            s->tab_id = rsp.tab_id;
                            s->conn_gen = gen;
                            if (s->has_pending_url && s->pending_url[0] != '\0') {
                                uint32_t ulen = (uint32_t)strlen(s->pending_url);
                                if (ipc_send_locked(WEB_CMD_LOAD_URL, s->tab_id,
                                                    s->pending_url, ulen) == 0) {
                                    strncpy(s->url, s->pending_url, SKEUSE_WEB_MAX_URL);
                                    s->url[SKEUSE_WEB_MAX_URL] = '\0';
                                    s->loading = 1;
                                    s->progress = 0.1f;
                                }
                                s->has_pending_url = 0;
                                s->pending_url[0] = '\0';
                            }
                            if (s->scroll_x > 0 || s->scroll_y > 0) {
                                struct skeuse_web_scroll sc = { s->scroll_x, s->scroll_y, 1000u };
                                ipc_send_locked(WEB_CMD_SCROLL, s->tab_id, &sc, sizeof(sc));
                            }
                        }
                        break;
                    }
                }
            }
            pthread_mutex_unlock(&g_lock);
        } else if (hdr.type == WEB_EVT_FRAME_READY &&
                   hdr.payload_len >= sizeof(struct skeuse_web_frame_ready)) {
            struct frame_job *job = (struct frame_job *)malloc(sizeof(*job));
            if (job) {
                job->tab_id = hdr.tab_id;
                job->conn_gen = gen;
                memcpy(&job->ev, buf, sizeof(job->ev));
                R.dispatch_async_f(R.main_queue, job, apply_frame_on_main);
            }
        } else if (hdr.type == WEB_EVT_META_UPDATE &&
                   hdr.payload_len >= sizeof(struct skeuse_web_meta_update)) {
            struct skeuse_web_meta_update m;
            memcpy(&m, buf, sizeof(m));
            if (skeuse_web_validate_meta_len(hdr.payload_len, m.url_len, m.title_len) == 0) {
                int url_ch = 0, title_ch = 0;
                pthread_mutex_lock(&g_lock);
                struct safari_tab_slot *s = (g_conn_gen == gen) ? slot_for_id(hdr.tab_id) : NULL;
                if (s) {
                    if (m.url_len > 0) {
                        const char *up = (const char *)(buf + sizeof(m));
                        if (strncmp(s->url, up, m.url_len) != 0 || s->url[m.url_len] != '\0') {
                            memcpy(s->url, up, m.url_len);
                            s->url[m.url_len] = '\0';
                            url_ch = 1;
                        }
                    }
                    if (m.title_len > 0) {
                        const char *tp = (const char *)(buf + sizeof(m) + m.url_len);
                        if (strncmp(s->title, tp, m.title_len) != 0 || s->title[m.title_len] != '\0') {
                            memcpy(s->title, tp, m.title_len);
                            s->title[m.title_len] = '\0';
                            title_ch = 1;
                        }
                    }
                }
                pthread_mutex_unlock(&g_lock);

                struct meta_job *job = (struct meta_job *)malloc(sizeof(*job));
                if (job) {
                    job->tab_id = hdr.tab_id;
                    job->conn_gen = gen;
                    job->progress = (float)m.progress_x1000 / 1000.0f;
                    job->can_back = m.can_back ? 1 : 0;
                    job->can_fwd  = m.can_fwd ? 1 : 0;
                    job->loading  = m.loading ? 1 : 0;
                    job->has_error = m.has_error ? 1 : 0;
                    job->url_changed = url_ch;
                    job->title_changed = title_ch;
                    R.dispatch_async_f(R.main_queue, job, apply_meta_on_main);
                }
            }
        }
    }
    return NULL;
}

/* ---------- Runtime UIView subclass: SkeuWebHostView3 ---------- */

static void host_handle_touch(id self, id touches, uint32_t phase) {
    id touch = touches ? MSG0(id, touches, "anyObject") : NULL;
    if (!touch) return;

    CGPoint32 pt;
    msg_stret_point1(&pt, touch, "locationInView:", self);
    uint32_t taps = (uint32_t)MSG0(unsigned long, touch, "tapCount");

    float scale = MSG0(float, self, "contentScaleFactor");
    if (scale < 1.0f) scale = 2.0f;

    int32_t x_px = (int32_t)(pt.x * scale);
    int32_t y_px = (int32_t)(pt.y * scale);

    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_host_view(self);
    if (s && s->tab_id) {
        if (phase == WEB_TOUCH_BEGAN) {
            s->touch_start_x = x_px;
            s->touch_start_y = y_px;
            s->touch_last_x  = x_px;
            s->touch_last_y  = y_px;
            s->dragging = 0;
            struct skeuse_web_touch ev = { WEB_TOUCH_BEGAN, taps, x_px, y_px };
            ipc_send_locked(WEB_CMD_TOUCH, s->tab_id, &ev, sizeof(ev));
        } else if (phase == WEB_TOUCH_MOVED) {
            int32_t dx_start = x_px - s->touch_start_x;
            int32_t dy_start = y_px - s->touch_start_y;
            if (!s->dragging &&
                (dx_start > DRAG_THRESHOLD_PX || dx_start < -DRAG_THRESHOLD_PX ||
                 dy_start > DRAG_THRESHOLD_PX || dy_start < -DRAG_THRESHOLD_PX)) {
                s->dragging = 1;
            }
            if (s->dragging) {
                int32_t delta_x = s->touch_last_x - x_px;
                int32_t delta_y = s->touch_last_y - y_px;
                s->touch_last_x = x_px;
                s->touch_last_y = y_px;
                int32_t nx = s->scroll_x + delta_x;
                int32_t ny = s->scroll_y + delta_y;
                int32_t max_x = (s->content_w > s->width_px)  ? (int32_t)(s->content_w - s->width_px)  : 0;
                int32_t max_y = (s->content_h > s->height_px) ? (int32_t)(s->content_h - s->height_px) : 0;
                if (nx < 0) nx = 0;
                if (ny < 0) ny = 0;
                if (nx > max_x) nx = max_x;
                if (ny > max_y) ny = max_y;
                if (nx != s->scroll_x || ny != s->scroll_y) {
                    s->scroll_x = nx;
                    s->scroll_y = ny;
                    struct skeuse_web_scroll sc = { nx, ny, 1000u };
                    ipc_send_locked(WEB_CMD_SCROLL, s->tab_id, &sc, sizeof(sc));
                }
            } else {
                struct skeuse_web_touch ev = { WEB_TOUCH_MOVED, taps, x_px, y_px };
                ipc_send_locked(WEB_CMD_TOUCH, s->tab_id, &ev, sizeof(ev));
            }
        } else if (phase == WEB_TOUCH_ENDED) {
            if (s->dragging) {
                s->dragging = 0;
                struct skeuse_web_touch ev = { WEB_TOUCH_CANCELLED, 0, x_px, y_px };
                ipc_send_locked(WEB_CMD_TOUCH, s->tab_id, &ev, sizeof(ev));
            } else {
                struct skeuse_web_touch ev = { WEB_TOUCH_ENDED, taps, x_px, y_px };
                ipc_send_locked(WEB_CMD_TOUCH, s->tab_id, &ev, sizeof(ev));
            }
        } else {
            s->dragging = 0;
            struct skeuse_web_touch ev = { WEB_TOUCH_CANCELLED, 0, x_px, y_px };
            ipc_send_locked(WEB_CMD_TOUCH, s->tab_id, &ev, sizeof(ev));
        }
    }
    pthread_mutex_unlock(&g_lock);
}

static void hv_touches_began(id self, SEL _cmd, id touches, id event) {
    (void)_cmd; (void)event;
    host_handle_touch(self, touches, WEB_TOUCH_BEGAN);
}
static void hv_touches_moved(id self, SEL _cmd, id touches, id event) {
    (void)_cmd; (void)event;
    host_handle_touch(self, touches, WEB_TOUCH_MOVED);
}
static void hv_touches_ended(id self, SEL _cmd, id touches, id event) {
    (void)_cmd; (void)event;
    host_handle_touch(self, touches, WEB_TOUCH_ENDED);
}
static void hv_touches_cancelled(id self, SEL _cmd, id touches, id event) {
    (void)_cmd; (void)event;
    host_handle_touch(self, touches, WEB_TOUCH_CANCELLED);
}

static void hv_layout_subviews(id self, SEL _cmd) {
    (void)_cmd;
    CGRect32 b;
    msg_stret_rect(&b, self, "bounds");
    float scale = MSG0(float, self, "contentScaleFactor");
    if (scale < 1.0f) scale = 2.0f;

    uint32_t w = (uint32_t)(b.size.width * scale);
    uint32_t h = (uint32_t)(b.size.height * scale);
    if (w < SKEUSE_WEB_MIN_DIM || h < SKEUSE_WEB_MIN_DIM) return;

    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_host_view(self);
    if (s) {
        uint32_t sc = (uint32_t)(scale * 100.0f);
        if (s->tab_id && (w != s->width_px || h != s->height_px)) {
            struct skeuse_web_resize req = { w, h, sc };
            if (ipc_send_locked(WEB_CMD_RESIZE, s->tab_id, &req, sizeof(req)) == 0) {
                s->width_px = w;
                s->height_px = h;
                s->scale_x100 = sc;
            }
        } else if (!s->tab_id) {
            s->width_px = w;
            s->height_px = h;
            s->scale_x100 = sc;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

static void register_host_view_class(void) {
    if (g_host_view_cls) return;
    Class uiview = R.getClass("UIView");
    if (!uiview) return;
    Class cls = R.allocPair(uiview, "SkeuWebHostView3", 0);
    if (!cls) {
        g_host_view_cls = R.getClass("SkeuWebHostView3");
        return;
    }
    R.addMethod(cls, SELN("touchesBegan:withEvent:"), (IMP)hv_touches_began, "v@:@@");
    R.addMethod(cls, SELN("touchesMoved:withEvent:"), (IMP)hv_touches_moved, "v@:@@");
    R.addMethod(cls, SELN("touchesEnded:withEvent:"), (IMP)hv_touches_ended, "v@:@@");
    R.addMethod(cls, SELN("touchesCancelled:withEvent:"), (IMP)hv_touches_cancelled, "v@:@@");
    R.addMethod(cls, SELN("layoutSubviews"), (IMP)hv_layout_subviews, "v@:");
    R.regPair(cls);
    g_host_view_cls = cls;
}

/* ---------- TabDocument hooks ---------- */

static void (*o_create_doc_view)(id, SEL);
static void w_create_doc_view(id self, SEL _cmd) {
    o_create_doc_view(self, _cmd);

    id bview = tab_get_ivar_obj(self, g_off_browser_view);
    if (!bview || !g_host_view_cls) return;

    CGRect32 bounds;
    msg_stret_rect(&bounds, bview, "bounds");
    if (bounds.size.width < 1.0f || bounds.size.height < 1.0f) {
        bounds.origin.x = 0.0f; bounds.origin.y = 0.0f;
        bounds.size.width = 320.0f; bounds.size.height = 460.0f;
    }

    /* Allocate & configure host view BEFORE locking g_lock (zero self-deadlock) */
    id hv = MSG0(id, (id)g_host_view_cls, "alloc");
    hv = ((id (*)(id, SEL, CGRect32))R.msg)(hv, SELN("initWithFrame:"), bounds);
    if (!hv) return;
    MSG1(void, hv, "setAutoresizingMask:", unsigned long, 18ul);
    MSG1(void, hv, "setUserInteractionEnabled:", BOOL_, 1);
    float scale = MSG0(float, hv, "contentScaleFactor");
    if (scale < 1.0f) scale = 2.0f;

    uint32_t w = (uint32_t)(bounds.size.width * scale);
    uint32_t h = (uint32_t)(bounds.size.height * scale);
    uint32_t sc = (uint32_t)(scale * 100.0f);

    pthread_mutex_lock(&g_lock);
    if (slot_for_tab(self)) {
        pthread_mutex_unlock(&g_lock);
        MSG0(void, hv, "release");
        return;
    }

    struct safari_tab_slot *s = NULL;
    for (uint32_t i = 0; i < SKEUSE_WEB_MAX_TABS; i++) {
        if (!g_slots[i].in_use) {
            memset(&g_slots[i], 0, sizeof(g_slots[i]));
            g_slots[i].in_use = 1;
            g_slots[i].tab_doc = self;
            g_slots[i].host_view = hv;
            g_slots[i].width_px = w;
            g_slots[i].height_px = h;
            g_slots[i].scale_x100 = sc;
            s = &g_slots[i];
            break;
        }
    }
    if (!s) {
        pthread_mutex_unlock(&g_lock);
        MSG0(void, hv, "release");
        return;
    }

    /* Try initial connect; if daemon is restarting, reader thread will recover */
    if (ipc_connect_locked() == 0) {
        ensure_tab_create_locked(s);
    } else if (!g_reader_started) {
        pthread_t th;
        if (pthread_create(&th, NULL, ipc_reader_thread, NULL) == 0) {
            pthread_detach(th);
            g_reader_started = 1;
        }
    }
    int start_hidden = g_recovery.fallback_active;
    pthread_mutex_unlock(&g_lock);

    if (start_hidden) {
        MSG1(void, hv, "setHidden:", BOOL_, 1);
    }
    MSG1(void, bview, "addSubview:", id, hv);
}

static int url_is_http(const char *u) {
    return (strncmp(u, "http://", 7) == 0 || strncmp(u, "https://", 8) == 0);
}

static void w_load_url(id self, SEL _cmd, id url, BOOL_ user_driven) {
    char ubuf[SKEUSE_WEB_MAX_URL + 1];
    CFStringRef abs_str = url ? (CFStringRef)MSG0(id, url, "absoluteString") : NULL;
    if (abs_str && CFGetTypeID(abs_str) == C.StringGetTypeID() &&
        C.StringGetCString(abs_str, ubuf, (CFIndex)sizeof(ubuf), kCFStringEncodingUTF8) &&
        url_is_http(ubuf)) {
        int handled = 0;
        pthread_mutex_lock(&g_lock);
        struct safari_tab_slot *s = slot_for_tab(self);
        if (s && !g_recovery.fallback_active) {
            s->scroll_x = 0;
            s->scroll_y = 0;
            if (s->tab_id != 0) {
                if (ipc_send_locked(WEB_CMD_LOAD_URL, s->tab_id, ubuf, (uint32_t)strlen(ubuf)) == 0) {
                    strncpy(s->url, ubuf, SKEUSE_WEB_MAX_URL);
                    s->url[SKEUSE_WEB_MAX_URL] = '\0';
                    s->loading = 1;
                    s->progress = 0.1f;
                    handled = 1;
                }
            }
            if (!handled && s->tab_id == 0) {
                strncpy(s->pending_url, ubuf, SKEUSE_WEB_MAX_URL);
                s->pending_url[SKEUSE_WEB_MAX_URL] = '\0';
                s->has_pending_url = 1;
                strncpy(s->url, ubuf, SKEUSE_WEB_MAX_URL);
                s->url[SKEUSE_WEB_MAX_URL] = '\0';
                s->loading = 1;
                s->progress = 0.05f;
                if (ensure_tab_create_locked(s) == 0 || !g_recovery.fallback_active) {
                    handled = 1;
                }
            }
        }
        pthread_mutex_unlock(&g_lock);

        if (handled) {
            id del = tab_get_ivar_obj(self, g_off_delegate);
            if (del && MSG1(BOOL_, del, "respondsToSelector:", SEL, SELN("tabDocumentDidStartLoading:"))) {
                MSG1(void, del, "tabDocumentDidStartLoading:", id, self);
            }
            return;
        }
    }
    o_load_url(self, _cmd, url, user_driven);
}

static void (*o_go_back)(id, SEL);
static void w_go_back(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id &&
        ipc_send_locked(WEB_CMD_GO_BACK, s->tab_id, NULL, 0) == 0) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_unlock(&g_lock);
    o_go_back(self, _cmd);
}

static void (*o_go_fwd)(id, SEL);
static void w_go_fwd(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id &&
        ipc_send_locked(WEB_CMD_GO_FORWARD, s->tab_id, NULL, 0) == 0) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_unlock(&g_lock);
    o_go_fwd(self, _cmd);
}

static void (*o_reload)(id, SEL);
static void w_reload(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active) {
        if (s->tab_id && ipc_send_locked(WEB_CMD_RELOAD, s->tab_id, NULL, 0) == 0) {
            pthread_mutex_unlock(&g_lock);
            return;
        }
        if (s->tab_id == 0 && s->url[0] != '\0') {
            strncpy(s->pending_url, s->url, SKEUSE_WEB_MAX_URL);
            s->pending_url[SKEUSE_WEB_MAX_URL] = '\0';
            s->has_pending_url = 1;
            ensure_tab_create_locked(s);
            pthread_mutex_unlock(&g_lock);
            return;
        }
    }
    pthread_mutex_unlock(&g_lock);
    o_reload(self, _cmd);
}

static void (*o_stop)(id, SEL);
static void w_stop(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id &&
        ipc_send_locked(WEB_CMD_STOP, s->tab_id, NULL, 0) == 0) {
        s->loading = 0;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_unlock(&g_lock);
    o_stop(self, _cmd);
}

static BOOL_ (*o_can_back)(id, SEL);
static BOOL_ w_can_back(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id) {
        BOOL_ v = s->can_back;
        pthread_mutex_unlock(&g_lock);
        return v;
    }
    pthread_mutex_unlock(&g_lock);
    return o_can_back(self, _cmd);
}

static BOOL_ (*o_can_fwd)(id, SEL);
static BOOL_ w_can_fwd(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id) {
        BOOL_ v = s->can_fwd;
        pthread_mutex_unlock(&g_lock);
        return v;
    }
    pthread_mutex_unlock(&g_lock);
    return o_can_fwd(self, _cmd);
}

static BOOL_ (*o_is_loading)(id, SEL);
static BOOL_ w_is_loading(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && (s->tab_id || s->has_pending_url)) {
        BOOL_ v = s->loading;
        pthread_mutex_unlock(&g_lock);
        return v;
    }
    pthread_mutex_unlock(&g_lock);
    return o_is_loading(self, _cmd);
}

static float (*o_est_prog)(id, SEL);
static float w_est_prog(id self, SEL _cmd) {
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && (s->tab_id || s->has_pending_url)) {
        float v = s->progress;
        pthread_mutex_unlock(&g_lock);
        return v;
    }
    pthread_mutex_unlock(&g_lock);
    return o_est_prog(self, _cmd);
}

static id (*o_url)(id, SEL);
static id w_url(id self, SEL _cmd) {
    char ubuf[SKEUSE_WEB_MAX_URL + 1];
    int has = 0;
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && (s->tab_id || s->has_pending_url) && s->url[0] != '\0') {
        strncpy(ubuf, s->url, SKEUSE_WEB_MAX_URL);
        ubuf[SKEUSE_WEB_MAX_URL] = '\0';
        has = 1;
    }
    pthread_mutex_unlock(&g_lock);
    if (has) {
        CFStringRef cs = C.StringCreateWithCString(NULL, ubuf, kCFStringEncodingUTF8);
        CFURLRef cu = cs ? C.URLCreateWithString(NULL, cs, NULL) : NULL;
        if (cs) CFRelease(cs);
        if (cu) return MSG0(id, (id)cu, "autorelease");
    }
    return o_url(self, _cmd);
}

static id (*o_raw_title)(id, SEL);
static id w_raw_title(id self, SEL _cmd) {
    char tbuf[SKEUSE_WEB_MAX_TITLE + 1];
    int has = 0;
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && !g_recovery.fallback_active && s->tab_id && s->title[0] != '\0') {
        strncpy(tbuf, s->title, SKEUSE_WEB_MAX_TITLE);
        tbuf[SKEUSE_WEB_MAX_TITLE] = '\0';
        has = 1;
    }
    pthread_mutex_unlock(&g_lock);
    if (has) {
        CFStringRef cs = C.StringCreateWithCString(NULL, tbuf, kCFStringEncodingUTF8);
        if (cs) return MSG0(id, (id)cs, "autorelease");
    }
    return o_raw_title(self, _cmd);
}

static void (*o_set_active)(id, SEL, BOOL_);
static void w_set_active(id self, SEL _cmd, BOOL_ active) {
    o_set_active(self, _cmd, active);
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s && s->tab_id) {
        struct skeuse_web_set_active req = { active ? 1u : 0u };
        ipc_send_locked(WEB_CMD_SET_ACTIVE, s->tab_id, &req, sizeof(req));
    }
    pthread_mutex_unlock(&g_lock);
}

static void (*o_prep_release)(id, SEL);
static void w_prep_release(id self, SEL _cmd) {
    id hv = NULL;
    IOSurfaceRef surf = NULL;
    pthread_mutex_lock(&g_lock);
    struct safari_tab_slot *s = slot_for_tab(self);
    if (s) {
        if (s->tab_id) ipc_send_locked(WEB_CMD_DESTROY_TAB, s->tab_id, NULL, 0);
        hv = s->host_view;
        surf = s->cur_surface;
        memset(s, 0, sizeof(*s));
    }
    pthread_mutex_unlock(&g_lock);

    if (hv) {
        MSG0(void, hv, "removeFromSuperview");
        MSG0(void, hv, "release");
    }
    if (surf) CFRelease((CFTypeRef)surf);
    o_prep_release(self, _cmd);
}

/* ---------- Hook installer ---------- */

static int hook(const char *cls, const char *sel, IMP w, void *orig) {
    Class c = R.getClass(cls);
    Method m = c ? R.inst(c, SELN(sel)) : NULL;
    if (!m) return 0;
    *(IMP *)orig = R.getImp(m);
    R.setImp(m, w);
    return 1;
}

static void try_install(void) {
    if (g_installed) return;
    Class td = R.getClass("TabDocument");
    if (!td || !R.getClass("UIView")) return;

    Ivar iv_del = R.getIvar(td, "_delegate");
    Ivar iv_bv  = R.getIvar(td, "_browserView");
    if (iv_del) g_off_delegate = R.ivarOffset(iv_del);
    if (iv_bv)  g_off_browser_view = R.ivarOffset(iv_bv);

    register_host_view_class();

    int n = 0;
    n += hook("TabDocument", "_createDocumentView",    (IMP)w_create_doc_view, &o_create_doc_view);
    n += hook("TabDocument", "loadURL:userDriven:",    (IMP)w_load_url,        &o_load_url);
    n += hook("TabDocument", "goBack",                 (IMP)w_go_back,         &o_go_back);
    n += hook("TabDocument", "goForward",              (IMP)w_go_fwd,          &o_go_fwd);
    n += hook("TabDocument", "reload",                 (IMP)w_reload,          &o_reload);
    n += hook("TabDocument", "stopLoading",            (IMP)w_stop,            &o_stop);
    n += hook("TabDocument", "canGoBack",              (IMP)w_can_back,        &o_can_back);
    n += hook("TabDocument", "canGoForward",           (IMP)w_can_fwd,         &o_can_fwd);
    n += hook("TabDocument", "isLoading",              (IMP)w_is_loading,      &o_is_loading);
    n += hook("TabDocument", "estimatedProgress",      (IMP)w_est_prog,        &o_est_prog);
    n += hook("TabDocument", "URL",                    (IMP)w_url,             &o_url);
    n += hook("TabDocument", "rawTitle",               (IMP)w_raw_title,       &o_raw_title);
    n += hook("TabDocument", "setActive:",             (IMP)w_set_active,      &o_set_active);
    n += hook("TabDocument", "_prepareWebViewRelease", (IMP)w_prep_release,    &o_prep_release);

    g_installed = 1;
    syslog(LOG_NOTICE, "webkit2_safari: installed %d/14 TabDocument hooks (off_del=%td off_bv=%td)",
           n, g_off_delegate, g_off_browser_view);
}

static void on_add_image(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    if (!g_installed) try_install();
}

__attribute__((constructor))
static void webkit2_safari_init(void) {
    const char *(*getprogname_)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *me = getprogname_ ? getprogname_() : NULL;
    if (!me || strcmp(me, "MobileSafari") != 0) return;

    int (*open_)(const char *, int, ...) = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    if (!open_) return;
    int off = open_(OFF_PATH, 0);
    if (off >= 0) { close(off); return; }

    skeuse_web_recovery_init(&g_recovery);

    static const struct { void **p; const char *n; } sym[] = {
        { (void **)&R.getClass,         "objc_getClass" },
        { (void **)&R.sel,              "sel_registerName" },
        { (void **)&R.inst,             "class_getInstanceMethod" },
        { (void **)&R.getImp,           "method_getImplementation" },
        { (void **)&R.setImp,           "method_setImplementation" },
        { (void **)&R.allocPair,        "objc_allocateClassPair" },
        { (void **)&R.regPair,          "objc_registerClassPair" },
        { (void **)&R.addMethod,        "class_addMethod" },
        { (void **)&R.getIvar,          "class_getInstanceVariable" },
        { (void **)&R.ivarOffset,       "ivar_getOffset" },
        { (void **)&R.msg,              "objc_msgSend" },
        { (void **)&R.msg_stret,        "objc_msgSend_stret" },
        { (void **)&R.IOSurfaceLookup,  "IOSurfaceLookup" },
        { (void **)&R.dispatch_async_f, "dispatch_async_f" },
        { (void **)&R.main_queue,       "_dispatch_main_q" },
        { (void **)&C.StringCreateWithCString, "CFStringCreateWithCString" },
        { (void **)&C.StringGetCString,        "CFStringGetCString" },
        { (void **)&C.URLCreateWithString,     "CFURLCreateWithString" },
        { (void **)&C.StringGetTypeID,         "CFStringGetTypeID" },
    };
    for (unsigned i = 0; i < sizeof(sym) / sizeof(*sym); i++) {
        if (!(*sym[i].p = dlsym(RTLD_DEFAULT, sym[i].n))) return;
    }

    try_install();
    _dyld_register_func_for_add_image(on_add_image);
}
