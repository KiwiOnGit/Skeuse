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

/* webkit2_ipc.h — Round 21B Cross-Arch (armv7s <-> arm64) WebKit2 IPC Protocol
 * Shared wire framing, memory/frame-size caps, overflow-safe validators, and */
#ifndef SKEUSE_WEBKIT2_IPC_H
#define SKEUSE_WEBKIT2_IPC_H

#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>

#define SKEUSE_WEB_SOCK_PATH    "/private/var/mobile/Library/Caches/skeuse_webkit2d.sock"
#define SKEUSE_WEB_OFF_SWITCH   "/private/var/tmp/skeuse_no_safari"
#define SKEUSE_WEB_MAGIC_CMD    0x43424557u  /* 'WEBC' little-endian (client -> daemon) */
#define SKEUSE_WEB_MAGIC_RSP    0x52424557u  /* 'WEBR' little-endian (daemon -> client) */
#define SKEUSE_WEB_PROTO_VER    3u

/* Protocol payload caps */
#define SKEUSE_WEB_MAX_TABS     8u
#define SKEUSE_WEB_MAX_URL      4096u
#define SKEUSE_WEB_MAX_TITLE    512u
#define SKEUSE_WEB_MAX_TEXT     1024u
#define SKEUSE_WEB_MAX_ERRMSG   512u
#define SKEUSE_WEB_MAX_PAYLOAD  8192u

/* Memory, cache & IOSurface frame-size caps */
#define SKEUSE_WEB_MIN_DIM              16u
#define SKEUSE_WEB_DEFAULT_WIDTH        640u
#define SKEUSE_WEB_DEFAULT_HEIGHT       920u
#define SKEUSE_WEB_MAX_WIDTH            1536u
#define SKEUSE_WEB_MAX_HEIGHT           2048u
#define SKEUSE_WEB_MAX_FRAME_BYTES      (12u * 1024u * 1024u) /* 12 MiB per surface */
#define SKEUSE_WEB_SURFACE_BUDGET_BYTES (32u * 1024u * 1024u) /* 32 MiB total pool  */
#define SKEUSE_WEB_RSS_SOFT_LIMIT_KB    (96u * 1024u)         /* 96 MiB RSS trim    */
#define SKEUSE_WEB_URLCACHE_MEM_CAP     (4u * 1024u * 1024u)  /* 4 MiB NSURLCache   */
#define SKEUSE_WEB_URLCACHE_DISK_CAP    (16u * 1024u * 1024u) /* 16 MiB disk cache  */
#define SKEUSE_WEB_BF_LIST_CAP          16                    /* max back/fwd items */
#define SKEUSE_WEB_TILE_POOL_CAP        8u                    /* tile cache cap     */

/* Crash recovery / reconnect constants */
#define SKEUSE_WEB_RECONNECT_BASE_MS    250u
#define SKEUSE_WEB_RECONNECT_MAX_MS     4000u
#define SKEUSE_WEB_FALLBACK_THRESHOLD   5u

/* Client -> Daemon command types ('WEBC') */
enum skeuse_web_cmd_type {
    WEB_CMD_CREATE_TAB   = 1,
    WEB_CMD_LOAD_URL     = 2,
    WEB_CMD_RESIZE       = 3,
    WEB_CMD_TOUCH        = 4,
    WEB_CMD_SCROLL       = 5,
    WEB_CMD_KEY_INPUT    = 6,
    WEB_CMD_GO_BACK      = 7,
    WEB_CMD_GO_FORWARD   = 8,
    WEB_CMD_RELOAD       = 9,
    WEB_CMD_STOP         = 10,
    WEB_CMD_DESTROY_TAB  = 11,
    WEB_CMD_SET_ACTIVE   = 12,
    WEB_CMD_PING         = 13,
    WEB_CMD_MEM_PRESSURE = 14,
    WEB_CMD_GET_STATS    = 15,
};

/* Daemon -> Client response / push event types ('WEBR') */
enum skeuse_web_evt_type {
    WEB_EVT_TAB_CREATED = 100,
    WEB_EVT_FRAME_READY = 101,
    WEB_EVT_META_UPDATE = 102,
    WEB_EVT_TEXT_FOCUS  = 103,
    WEB_EVT_ERROR       = 104,
    WEB_EVT_PONG        = 105,
    WEB_EVT_STATS       = 106,
};

enum skeuse_web_touch_phase {
    WEB_TOUCH_BEGAN     = 0,
    WEB_TOUCH_MOVED     = 1,
    WEB_TOUCH_ENDED     = 2,
    WEB_TOUCH_CANCELLED = 3,
};

enum skeuse_web_key_action {
    WEB_KEY_INSERT_TEXT = 0,
    WEB_KEY_BACKSPACE   = 1,
    WEB_KEY_RETURN      = 2,
};

enum skeuse_web_mem_level {
    WEB_MEM_WARN     = 1,
    WEB_MEM_CRITICAL = 2,
};

/* 20-byte common frame header */
struct skeuse_web_hdr {
    uint32_t magic;       /* SKEUSE_WEB_MAGIC_CMD or SKEUSE_WEB_MAGIC_RSP */
    uint32_t version;     /* SKEUSE_WEB_PROTO_VER */
    uint32_t type;        /* skeuse_web_cmd_type or skeuse_web_evt_type */
    uint32_t tab_id;      /* tab slot id (1..N; 0 for CREATE_TAB/PING/STATS) */
    uint32_t payload_len; /* bytes following header (<= SKEUSE_WEB_MAX_PAYLOAD) */
};

/* WEB_CMD_CREATE_TAB payload */
struct skeuse_web_create_tab {
    uint32_t width;       /* backing pixel width  (e.g. 640) */
    uint32_t height;      /* backing pixel height (e.g. 920) */
    uint32_t scale_x100;  /* UIKit scale * 100    (e.g. 200 for 2.0x) */
};

/* WEB_CMD_RESIZE payload */
struct skeuse_web_resize {
    uint32_t width;
    uint32_t height;
    uint32_t scale_x100;
};

/* WEB_CMD_TOUCH payload */
struct skeuse_web_touch {
    uint32_t phase;       /* enum skeuse_web_touch_phase */
    uint32_t tap_count;
    int32_t  x_px;        /* backing pixel X */
    int32_t  y_px;        /* backing pixel Y */
};

/* WEB_CMD_SCROLL payload */
struct skeuse_web_scroll {
    int32_t  offset_x;    /* backing pixel scroll X */
    int32_t  offset_y;    /* backing pixel scroll Y */
    uint32_t zoom_x1000;  /* zoomScale * 1000 (1000 = 1.0x) */
};

/* WEB_CMD_KEY_INPUT payload: fixed header + UTF-8 text[text_len] */
struct skeuse_web_key_input {
    uint32_t action;      /* enum skeuse_web_key_action */
    uint32_t text_len;    /* <= SKEUSE_WEB_MAX_TEXT */
};

/* WEB_CMD_SET_ACTIVE payload */
struct skeuse_web_set_active {
    uint32_t active;      /* 1 = active/foreground, 0 = hibernated/background */
};

/* WEB_CMD_PING payload */
struct skeuse_web_ping {
    uint32_t seq;
};

/* WEB_CMD_MEM_PRESSURE payload */
struct skeuse_web_mem_pressure {
    uint32_t level;       /* enum skeuse_web_mem_level */
};

/* WEB_EVT_TAB_CREATED payload */
struct skeuse_web_tab_created {
    uint32_t tab_id;      /* assigned tab_id (0 on failure) */
    int32_t  status;      /* 0 = OK, negative errno on failure */
};

/* WEB_EVT_FRAME_READY payload */
struct skeuse_web_frame_ready {
    uint32_t iosurface_id; /* global IOSurfaceID from IOSurfaceGetID() */
    uint32_t width;        /* rendered pixel width */
    uint32_t height;       /* rendered pixel height */
    uint32_t content_h;    /* full document height in pixels */
    uint32_t content_w;    /* full document width in pixels */
    uint32_t generation;   /* monotonically increasing frame counter */
};

/* WEB_EVT_META_UPDATE payload: fixed header + url[url_len] + title[title_len] */
struct skeuse_web_meta_update {
    uint32_t progress_x1000; /* 0..1000 */
    uint32_t can_back;       /* 0 or 1 */
    uint32_t can_fwd;        /* 0 or 1 */
    uint32_t loading;        /* 0 or 1 */
    uint32_t has_error;      /* 0 or 1 */
    uint32_t url_len;        /* UTF-8 byte count (<= SKEUSE_WEB_MAX_URL) */
    uint32_t title_len;      /* UTF-8 byte count (<= SKEUSE_WEB_MAX_TITLE) */
};

/* WEB_EVT_TEXT_FOCUS payload */
struct skeuse_web_text_focus {
    uint32_t focused;     /* 1 = show keyboard, 0 = resign */
    uint32_t input_type;  /* 0 = default, 1 = URL, 2 = email, 3 = password */
    int32_t  x_px;
    int32_t  y_px;
    uint32_t w_px;
    uint32_t h_px;
};

/* WEB_EVT_ERROR payload: fixed header + msg[msg_len] */
struct skeuse_web_error {
    int32_t  code;
    uint32_t msg_len;     /* <= SKEUSE_WEB_MAX_ERRMSG */
};

/* WEB_EVT_PONG payload */
struct skeuse_web_pong {
    uint32_t seq;
    uint32_t active_tabs;
};

/* WEB_EVT_STATS payload */
struct skeuse_web_stats {
    uint32_t active_tabs;
    uint32_t surface_count;
    uint32_t total_surface_bytes;
    uint32_t rss_kb;
    uint32_t surface_budget_bytes;
    uint32_t trim_count;
};

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct skeuse_web_hdr) == 20, "hdr size mismatch");
_Static_assert(sizeof(struct skeuse_web_create_tab) == 12, "create_tab size mismatch");
_Static_assert(sizeof(struct skeuse_web_resize) == 12, "resize size mismatch");
_Static_assert(sizeof(struct skeuse_web_touch) == 16, "touch size mismatch");
_Static_assert(sizeof(struct skeuse_web_scroll) == 12, "scroll size mismatch");
_Static_assert(sizeof(struct skeuse_web_key_input) == 8, "key_input size mismatch");
_Static_assert(sizeof(struct skeuse_web_ping) == 4, "ping size mismatch");
_Static_assert(sizeof(struct skeuse_web_mem_pressure) == 4, "mem_pressure size mismatch");
_Static_assert(sizeof(struct skeuse_web_tab_created) == 8, "tab_created size mismatch");
_Static_assert(sizeof(struct skeuse_web_frame_ready) == 24, "frame_ready size mismatch");
_Static_assert(sizeof(struct skeuse_web_meta_update) == 28, "meta_update size mismatch");
_Static_assert(sizeof(struct skeuse_web_error) == 8, "error size mismatch");
_Static_assert(sizeof(struct skeuse_web_pong) == 8, "pong size mismatch");
_Static_assert(sizeof(struct skeuse_web_stats) == 24, "stats size mismatch");
#endif

/* Overflow-safe frame header validation */
static inline int skeuse_web_validate_hdr(const struct skeuse_web_hdr *hdr, uint32_t expected_magic) {
    if (!hdr) return -1;
    if (hdr->magic != expected_magic) return -1;
    if (hdr->version != SKEUSE_WEB_PROTO_VER) return -1;
    if (hdr->payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    return 0;
}

/* Overflow-safe META_UPDATE length validator */
static inline int skeuse_web_validate_meta_len(uint32_t payload_len,
                                               uint32_t url_len,
                                               uint32_t title_len) {
    if (payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    if (payload_len < (uint32_t)sizeof(struct skeuse_web_meta_update)) return -1;
    if (url_len > SKEUSE_WEB_MAX_URL) return -1;
    if (title_len > SKEUSE_WEB_MAX_TITLE) return -1;
    uint64_t need = (uint64_t)sizeof(struct skeuse_web_meta_update)
                  + (uint64_t)url_len
                  + (uint64_t)title_len;
    if (need > (uint64_t)payload_len) return -1;
    return 0;
}

/* Overflow-safe KEY_INPUT length validator */
static inline int skeuse_web_validate_key_len(uint32_t payload_len, uint32_t text_len) {
    if (payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    if (payload_len < (uint32_t)sizeof(struct skeuse_web_key_input)) return -1;
    if (text_len > SKEUSE_WEB_MAX_TEXT) return -1;
    uint64_t need = (uint64_t)sizeof(struct skeuse_web_key_input) + (uint64_t)text_len;
    if (need > (uint64_t)payload_len) return -1;
    return 0;
}

/* Overflow-safe ERROR length validator */
static inline int skeuse_web_validate_error_len(uint32_t payload_len, uint32_t msg_len) {
    if (payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    if (payload_len < (uint32_t)sizeof(struct skeuse_web_error)) return -1;
    if (msg_len > SKEUSE_WEB_MAX_ERRMSG) return -1;
    uint64_t need = (uint64_t)sizeof(struct skeuse_web_error) + (uint64_t)msg_len;
    if (need > (uint64_t)payload_len) return -1;
    return 0;
}

/* Overflow-safe frame dimension & byte-cap clamping for BGRA8888 IOSurfaces.
 * Enforces: */
static inline int skeuse_web_clamp_frame_dims(uint32_t *w, uint32_t *h,
                                              uint32_t *out_bpr,
                                              uint32_t *out_alloc_bytes) {
    if (!w || !h || !out_bpr || !out_alloc_bytes) return -1;
    uint32_t cw = *w;
    uint32_t ch = *h;
    if (cw < SKEUSE_WEB_MIN_DIM) cw = SKEUSE_WEB_DEFAULT_WIDTH;
    if (ch < SKEUSE_WEB_MIN_DIM) ch = SKEUSE_WEB_DEFAULT_HEIGHT;
    if (cw > SKEUSE_WEB_MAX_WIDTH)  cw = SKEUSE_WEB_MAX_WIDTH;
    if (ch > SKEUSE_WEB_MAX_HEIGHT) ch = SKEUSE_WEB_MAX_HEIGHT;

    uint64_t bpr64 = ((uint64_t)cw * 4ull + 63ull) & ~63ull;
    if (bpr64 == 0 || bpr64 > SKEUSE_WEB_MAX_FRAME_BYTES) return -1;
    uint64_t alloc64 = bpr64 * (uint64_t)ch;
    if (alloc64 > SKEUSE_WEB_MAX_FRAME_BYTES) {
        uint64_t max_h = SKEUSE_WEB_MAX_FRAME_BYTES / bpr64;
        if (max_h < SKEUSE_WEB_MIN_DIM) return -1;
        ch = (uint32_t)max_h;
        alloc64 = bpr64 * (uint64_t)ch;
    }
    *w = cw;
    *h = ch;
    *out_bpr = (uint32_t)bpr64;
    *out_alloc_bytes = (uint32_t)alloc64;
    return 0;
}

/*
 * Client crash-recovery backoff state machine (shared between webkit2_safari.c
 * and host ASan/UBSan tests).
 */
struct skeuse_web_recovery {
    uint32_t consecutive_failures;
    uint32_t backoff_ms;
    uint32_t total_reconnects;
    int      fallback_active;
};

static inline void skeuse_web_recovery_init(struct skeuse_web_recovery *r) {
    if (!r) return;
    r->consecutive_failures = 0;
    r->backoff_ms = SKEUSE_WEB_RECONNECT_BASE_MS;
    r->total_reconnects = 0;
    r->fallback_active = 0;
}

static inline void skeuse_web_recovery_on_success(struct skeuse_web_recovery *r) {
    if (!r) return;
    r->consecutive_failures = 0;
    r->backoff_ms = SKEUSE_WEB_RECONNECT_BASE_MS;
    r->total_reconnects++;
    r->fallback_active = 0;
}

static inline uint32_t skeuse_web_recovery_on_failure(struct skeuse_web_recovery *r) {
    if (!r) return SKEUSE_WEB_RECONNECT_MAX_MS;
    uint32_t delay = r->backoff_ms ? r->backoff_ms : SKEUSE_WEB_RECONNECT_BASE_MS;
    if (r->consecutive_failures < 0xFFFFFFFFu) r->consecutive_failures++;
    if (r->consecutive_failures >= SKEUSE_WEB_FALLBACK_THRESHOLD) {
        r->fallback_active = 1;
    }
    uint32_t next = delay <= (SKEUSE_WEB_RECONNECT_MAX_MS / 2u)
                  ? (delay * 2u) : SKEUSE_WEB_RECONNECT_MAX_MS;
    r->backoff_ms = next;
    return delay;
}

/* Prevent SIGPIPE termination on broken UNIX socket peer */
static inline void skeuse_web_set_nosigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)fd;
#endif
}

static inline int skeuse_web_read_full(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static inline int skeuse_web_write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < n) {
        ssize_t w = write(fd, p + sent, n - sent);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) return -1;
        sent += (size_t)w;
    }
    return 0;
}

#endif /* SKEUSE_WEBKIT2_IPC_H */
