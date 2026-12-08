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

/* webkit10_helpers.h — Pure-C helpers for webkit10_webd2 (arm64) and host ASan/UBSan tests.
 * Covers: */
#ifndef SKEUSE_WEBKIT10_HELPERS_H
#define SKEUSE_WEBKIT10_HELPERS_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

#include "skeuse_web_ipc.h"

/* Frame & Jetsam memory limits */
#define WK10_MIN_DIM               16u
#define WK10_DEFAULT_WIDTH         640u
#define WK10_DEFAULT_HEIGHT        920u
#define WK10_MAX_WIDTH             1536u
#define WK10_MAX_HEIGHT            2048u
#define WK10_MAX_FRAME_BYTES       (12u * 1024u * 1024u)
#define WK10_SURFACE_BUDGET_BYTES  (32u * 1024u * 1024u)
#define WK10_URLCACHE_MEM_CAP      (4u * 1024u * 1024u)
#define WK10_URLCACHE_DISK_CAP     (16u * 1024u * 1024u)
#define WK10_BF_LIST_CAP           16
#define WK10_TILE_POOL_CAP         8u

/* skeuse_tlsd protocol constants (matching tools/ondevice/skeuse_tlsd.c:52-63) */
#define WK10_TLSD_SOCK_PATH   "/private/var/tmp/skeuse_tlsd.sock"
#define WK10_NO_WEB_TLSD_PATH "/private/var/tmp/skeuse_no_web_tlsd"
#define WK10_TLSD_MAGIC_Q1    0x51534c54u /* 'TLSQ' v1 request  */
#define WK10_TLSD_MAGIC_R1    0x52534c54u /* 'TLSR' v1 response */
#define WK10_TLSD_MAGIC_Q2    0x51324c54u /* 'TL2Q' v2 request  (with Accept) */
#define WK10_TLSD_MAGIC_R2    0x52324c54u /* 'TL2R' v2 response (with Content-Type + final URL) */
#define WK10_TLSD_MAX_URL     2048u
#define WK10_TLSD_MAX_UA      256u
#define WK10_TLSD_MAX_CT      256u
#define WK10_TLSD_MAX_BODY    (4u << 20)

enum wk10_tlsd_err {
    WK10_TLSD_OK       = 0,
    WK10_TLSD_POLICY   = -4,
    WK10_TLSD_DNS      = -10,
    WK10_TLSD_CONNECT  = -11,
    WK10_TLSD_TLS      = -12,
    WK10_TLSD_IO       = -13,
    WK10_TLSD_PROTO    = -14,
    WK10_TLSD_TOOBIG   = -15,
    WK10_TLSD_TIMEOUT  = -16,
    WK10_TLSD_REDIR    = -17,
    WK10_TLSD_SOCK_ERR = -20,
    WK10_TLSD_EOF      = -21,
};

struct wk10_tlsd_resp {
    int32_t  http_status;
    int32_t  err;
    uint32_t body_len;
    uint8_t *body;
    char     content_type[WK10_TLSD_MAX_CT + 1];
    char     final_url[WK10_TLSD_MAX_URL + 1];
    int      used_v2;
};

struct wk10_bgra_stats {
    uint32_t total_pixels;
    uint32_t non_white_pixels;
    uint32_t non_black_pixels;
    uint32_t distinct_rgb_samples;
};

/* ---------- Overflow-safe IPC & dimension validators ---------- */

static inline int webkit10_validate_hdr(const struct skeuse_web_hdr *hdr, uint32_t expected_magic) {
    if (!hdr) return -1;
    if (hdr->magic != expected_magic) return -1;
    if (hdr->version != SKEUSE_WEB_PROTO_VER) return -1;
    if (hdr->payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    return 0;
}

static inline int webkit10_validate_key_len(uint32_t payload_len, uint32_t text_len) {
    if (payload_len > SKEUSE_WEB_MAX_PAYLOAD) return -1;
    if (payload_len < (uint32_t)sizeof(struct skeuse_web_key_input)) return -1;
    if (text_len > SKEUSE_WEB_MAX_TEXT) return -1;
    uint64_t need = (uint64_t)sizeof(struct skeuse_web_key_input) + (uint64_t)text_len;
    if (need > (uint64_t)payload_len) return -1;
    return 0;
}

static inline int webkit10_clamp_frame_dims(uint32_t *w, uint32_t *h,
                                            uint32_t *out_bpr,
                                            uint32_t *out_alloc_bytes) {
    if (!w || !h || !out_bpr || !out_alloc_bytes) return -1;
    uint32_t cw = *w;
    uint32_t ch = *h;
    if (cw < WK10_MIN_DIM) cw = WK10_DEFAULT_WIDTH;
    if (ch < WK10_MIN_DIM) ch = WK10_DEFAULT_HEIGHT;
    if (cw > WK10_MAX_WIDTH)  cw = WK10_MAX_WIDTH;
    if (ch > WK10_MAX_HEIGHT) ch = WK10_MAX_HEIGHT;

    uint64_t bpr64 = ((uint64_t)cw * 4ull + 63ull) & ~63ull;
    if (bpr64 == 0 || bpr64 > WK10_MAX_FRAME_BYTES) return -1;
    uint64_t alloc64 = bpr64 * (uint64_t)ch;
    if (alloc64 > WK10_MAX_FRAME_BYTES) {
        uint64_t max_h = WK10_MAX_FRAME_BYTES / bpr64;
        if (max_h < WK10_MIN_DIM) return -1;
        ch = (uint32_t)max_h;
        alloc64 = bpr64 * (uint64_t)ch;
    }
    *w = cw;
    *h = ch;
    *out_bpr = (uint32_t)bpr64;
    *out_alloc_bytes = (uint32_t)alloc64;
    return 0;
}

/* ---------- BGRA8888 -> PPM (P6) writer & pixel stats ---------- */

static inline void webkit10_bgra_compute_stats(const void *base, uint32_t w, uint32_t h,
                                               size_t bpr, struct wk10_bgra_stats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!base || w == 0 || h == 0 || bpr < (size_t)w * 4u) return;

    uint32_t seen[64];
    uint32_t seen_n = 0;
    uint32_t step_y = (h > 64u) ? (h / 64u) : 1u;
    uint32_t step_x = (w > 64u) ? (w / 64u) : 1u;

    out->total_pixels = w * h;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = (const uint8_t *)base + (size_t)y * bpr;
        for (uint32_t x = 0; x < w; x++) {
            uint8_t b = row[x * 4u + 0u];
            uint8_t g = row[x * 4u + 1u];
            uint8_t r = row[x * 4u + 2u];
            if (r != 0xFFu || g != 0xFFu || b != 0xFFu) out->non_white_pixels++;
            if (r != 0x00u || g != 0x00u || b != 0x00u) out->non_black_pixels++;
            if ((y % step_y) == 0u && (x % step_x) == 0u && seen_n < 64u) {
                uint32_t rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                int dup = 0;
                for (uint32_t k = 0; k < seen_n; k++) {
                    if (seen[k] == rgb) { dup = 1; break; }
                }
                if (!dup) seen[seen_n++] = rgb;
            }
        }
    }
    out->distinct_rgb_samples = seen_n;
}

static inline int webkit10_write_ppm_bgra(const char *path, const void *base,
                                          uint32_t w, uint32_t h, size_t bpr) {
    if (!path || !base || w == 0 || h == 0 || bpr < (size_t)w * 4u) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;

    if (fprintf(f, "P6\n%u %u\n255\n", w, h) < 0) {
        fclose(f);
        return -1;
    }

    uint8_t *rgb_row = (uint8_t *)malloc((size_t)w * 3u);
    if (!rgb_row) {
        fclose(f);
        return -1;
    }

    int rc = 0;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *src = (const uint8_t *)base + (size_t)y * bpr;
        for (uint32_t x = 0; x < w; x++) {
            rgb_row[x * 3u + 0u] = src[x * 4u + 2u]; /* R */
            rgb_row[x * 3u + 1u] = src[x * 4u + 1u]; /* G */
            rgb_row[x * 3u + 2u] = src[x * 4u + 0u]; /* B */
        }
        if (fwrite(rgb_row, 1, (size_t)w * 3u, f) != (size_t)w * 3u) {
            rc = -1;
            break;
        }
    }

    free(rgb_row);
    if (fclose(f) != 0) rc = -1;
    return rc;
}

/* ---------- MIME type sniffing (for v1 skeuse_tlsd responses without Content-Type) ---------- */

static inline int webkit10_ends_with_ci(const char *s, size_t slen, const char *suf) {
    size_t n = strlen(suf);
    if (slen < n) return 0;
    return strncasecmp(s + slen - n, suf, n) == 0;
}

static inline const char *webkit10_guess_mime(const char *url, const uint8_t *body, size_t blen) {
    /* 1. Binary magic bytes first (most reliable for images/fonts) */
    if (body && blen >= 8) {
        if (body[0] == 0x89 && body[1] == 'P' && body[2] == 'N' && body[3] == 'G')
            return "image/png";
        if (body[0] == 0xFF && body[1] == 0xD8 && body[2] == 0xFF)
            return "image/jpeg";
        if (memcmp(body, "GIF87a", 6) == 0 || memcmp(body, "GIF89a", 6) == 0)
            return "image/gif";
        if (blen >= 12 && memcmp(body, "RIFF", 4) == 0 && memcmp(body + 8, "WEBP", 4) == 0)
            return "image/webp";
        if (memcmp(body, "wOF2", 4) == 0)
            return "font/woff2";
        if (memcmp(body, "wOFF", 4) == 0)
            return "font/woff";
        if (body[0] == 0x00 && body[1] == 0x00 && body[2] == 0x01 && body[3] == 0x00)
            return "image/x-icon";
    }

    /* 2. URL path extension and common query hints (e.g. MediaWiki load.php?only=styles) */
    if (url) {
        const char *q = strchr(url, '?');
        const char *h = strchr(url, '#');
        const char *end = url + strlen(url);
        if (q && q < end) end = q;
        if (h && h < end) end = h;

        if (q) {
            if (strstr(q, "only=styles"))  return "text/css; charset=utf-8";
            if (strstr(q, "only=scripts")) return "application/javascript; charset=utf-8";
        }

        const char *scheme = strstr(url, "://");
        const char *path = scheme ? strchr(scheme + 3, '/') : url;
        if (path && path < end) {
            size_t plen = (size_t)(end - path);
            if (webkit10_ends_with_ci(path, plen, ".css") ||
                webkit10_ends_with_ci(path, plen, "/css") ||
                webkit10_ends_with_ci(path, plen, "/css2") ||
                strstr(path, "/_/ss/") != NULL)              return "text/css; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".js") ||
                webkit10_ends_with_ci(path, plen, ".mjs") ||
                strstr(path, "/_/js/") != NULL)              return "application/javascript; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".html") ||
                webkit10_ends_with_ci(path, plen, ".htm"))   return "text/html; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".svg"))   return "image/svg+xml";
            if (webkit10_ends_with_ci(path, plen, ".png"))   return "image/png";
            if (webkit10_ends_with_ci(path, plen, ".jpg") ||
                webkit10_ends_with_ci(path, plen, ".jpeg"))  return "image/jpeg";
            if (webkit10_ends_with_ci(path, plen, ".gif"))   return "image/gif";
            if (webkit10_ends_with_ci(path, plen, ".ico"))   return "image/x-icon";
            if (webkit10_ends_with_ci(path, plen, ".webp"))  return "image/webp";
            if (webkit10_ends_with_ci(path, plen, ".json"))  return "application/json; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".xml"))   return "application/xml; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".txt"))   return "text/plain; charset=utf-8";
            if (webkit10_ends_with_ci(path, plen, ".woff2")) return "font/woff2";
            if (webkit10_ends_with_ci(path, plen, ".woff"))  return "font/woff";
            if (webkit10_ends_with_ci(path, plen, ".ttf"))   return "font/ttf";
        }
    }

    /* 3. Text prefix sniffing for extensionless URLs */
    if (body && blen > 0) {
        size_t i = 0;
        while (i < blen && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n')) i++;
        if (i + 3 < blen && body[i] == 0xEF && body[i + 1] == 0xBB && body[i + 2] == 0xBF) i += 3;
        const char *p = (const char *)(body + i);
        size_t rem = blen - i;
        if (rem >= 9 && strncasecmp(p, "<!doctype", 9) == 0) return "text/html; charset=utf-8";
        if (rem >= 5 && strncasecmp(p, "<html", 5) == 0)     return "text/html; charset=utf-8";
        if (rem >= 5 && strncasecmp(p, "<head", 5) == 0)     return "text/html; charset=utf-8";
        if (rem >= 4 && strncasecmp(p, "<svg", 4) == 0)      return "image/svg+xml";
        if (rem >= 5 && strncasecmp(p, "<?xml", 5) == 0)     return "application/xml; charset=utf-8";
        if (rem >= 1 && (p[0] == '{' || p[0] == '['))        return "application/json; charset=utf-8";
        if ((rem >= 8 && strncasecmp(p, "@charset", 8) == 0) ||
            (rem >= 10 && strncasecmp(p, "@font-face", 10) == 0) ||
            (rem >= 7 && strncasecmp(p, "@import", 7) == 0) ||
            (rem >= 6 && strncasecmp(p, "@media", 6) == 0) ||
            (rem >= 5 && strncasecmp(p, ":root", 5) == 0))   return "text/css; charset=utf-8";
    }

    return "text/html; charset=utf-8";
}

/* Map skeuse_tlsd E_* error to Foundation NSURLErrorDomain code */
static inline long webkit10_tlsd_err_to_nsurl(int32_t err) {
    switch (err) {
    case WK10_TLSD_DNS:      return -1003; /* NSURLErrorCannotFindHost */
    case WK10_TLSD_CONNECT:  return -1004; /* NSURLErrorCannotConnectToHost */
    case WK10_TLSD_TLS:      return -1202; /* NSURLErrorServerCertificateUntrusted */
    case WK10_TLSD_TIMEOUT:  return -1001; /* NSURLErrorTimedOut */
    case WK10_TLSD_REDIR:    return -1007; /* NSURLErrorHTTPTooManyRedirects */
    case WK10_TLSD_POLICY:   return -1002; /* NSURLErrorUnsupportedURL */
    case WK10_TLSD_TOOBIG:   return -1103; /* NSURLErrorDataLengthExceedsMaximum */
    case WK10_TLSD_PROTO:    return -1011; /* NSURLErrorBadServerResponse */
    default:                 return -1000; /* NSURLErrorBadURL / generic */
    }
}

/* ---------- skeuse_tlsd wire client (v1 'TLSQ'/'TLSR' and v2 'TL2Q'/'TL2R') ---------- */

static inline void webkit10_tlsd_resp_free(struct wk10_tlsd_resp *r) {
    if (!r) return;
    free(r->body);
    r->body = NULL;
    r->body_len = 0;
}

/*
 * Perform one v1 ('TLSQ'/'TLSR') exchange over an already-connected fd.
 * Returns 0 on wire success (check out->err / out->http_status), or negative WK10_TLSD_*.
 */
static inline int webkit10_tlsd_exchange_v1(int fd, const char *url, const char *ua,
                                            uint32_t timeout_ms, struct wk10_tlsd_resp *out) {
    if (fd < 0 || !url || !out) return WK10_TLSD_SOCK_ERR;
    memset(out, 0, sizeof(*out));
    out->http_status = -1;

    size_t ulen = strlen(url);
    size_t ualen = ua ? strlen(ua) : 0;
    if (ulen == 0 || ulen > WK10_TLSD_MAX_URL) return WK10_TLSD_POLICY;
    if (ualen > WK10_TLSD_MAX_UA) ualen = WK10_TLSD_MAX_UA;

    uint32_t qh[4] = { WK10_TLSD_MAGIC_Q1, (uint32_t)ulen, (uint32_t)ualen, timeout_ms };
    if (skeuse_web_write_full(fd, qh, sizeof(qh)) < 0 ||
        skeuse_web_write_full(fd, url, ulen) < 0 ||
        (ualen > 0 && skeuse_web_write_full(fd, ua, ualen) < 0)) {
        out->err = WK10_TLSD_IO;
        return WK10_TLSD_IO;
    }

    uint32_t rh[4];
    if (skeuse_web_read_full(fd, rh, sizeof(rh)) < 0) {
        out->err = WK10_TLSD_EOF;
        return WK10_TLSD_EOF;
    }
    if (rh[0] != WK10_TLSD_MAGIC_R1 || rh[3] > WK10_TLSD_MAX_BODY) {
        out->err = WK10_TLSD_PROTO;
        return WK10_TLSD_PROTO;
    }

    out->http_status = (int32_t)rh[1];
    out->err = (int32_t)rh[2];
    out->body_len = rh[3];
    out->used_v2 = 0;

    if (out->body_len > 0) {
        out->body = (uint8_t *)malloc(out->body_len);
        if (!out->body) {
            out->err = WK10_TLSD_IO;
            out->body_len = 0;
            return WK10_TLSD_IO;
        }
        if (skeuse_web_read_full(fd, out->body, out->body_len) < 0) {
            free(out->body);
            out->body = NULL;
            out->body_len = 0;
            out->err = WK10_TLSD_IO;
            return WK10_TLSD_IO;
        }
    }
    return 0;
}

/* Perform one v2 ('TL2Q'/'TL2R') exchange over an already-connected fd.
 * Wire: */
static inline int webkit10_tlsd_exchange_v2(int fd, const char *url, const char *ua,
                                            uint32_t timeout_ms, struct wk10_tlsd_resp *out) {
    if (fd < 0 || !url || !out) return WK10_TLSD_SOCK_ERR;
    memset(out, 0, sizeof(*out));
    out->http_status = -1;

    size_t ulen = strlen(url);
    size_t ualen = ua ? strlen(ua) : 0;
    if (ulen == 0 || ulen > WK10_TLSD_MAX_URL) return WK10_TLSD_POLICY;
    if (ualen > WK10_TLSD_MAX_UA) ualen = WK10_TLSD_MAX_UA;

    uint32_t qh[4] = { WK10_TLSD_MAGIC_Q2, (uint32_t)ulen, (uint32_t)ualen, timeout_ms };
    if (skeuse_web_write_full(fd, qh, sizeof(qh)) < 0 ||
        skeuse_web_write_full(fd, url, ulen) < 0 ||
        (ualen > 0 && skeuse_web_write_full(fd, ua, ualen) < 0)) {
        out->err = WK10_TLSD_IO;
        return WK10_TLSD_IO;
    }

    uint32_t rh[6];
    if (skeuse_web_read_full(fd, rh, sizeof(rh)) < 0) {
        out->err = WK10_TLSD_EOF;
        return WK10_TLSD_EOF;
    }
    if (rh[0] != WK10_TLSD_MAGIC_R2 || rh[3] > WK10_TLSD_MAX_CT ||
        rh[4] > WK10_TLSD_MAX_URL || rh[5] > WK10_TLSD_MAX_BODY) {
        out->err = WK10_TLSD_PROTO;
        return WK10_TLSD_PROTO;
    }

    out->http_status = (int32_t)rh[1];
    out->err = (int32_t)rh[2];
    uint32_t ct_len = rh[3];
    uint32_t fu_len = rh[4];
    out->body_len = rh[5];
    out->used_v2 = 1;

    if (ct_len > 0) {
        if (skeuse_web_read_full(fd, out->content_type, ct_len) < 0) {
            out->err = WK10_TLSD_IO;
            return WK10_TLSD_IO;
        }
        out->content_type[ct_len] = '\0';
    }
    if (fu_len > 0) {
        if (skeuse_web_read_full(fd, out->final_url, fu_len) < 0) {
            out->err = WK10_TLSD_IO;
            return WK10_TLSD_IO;
        }
        out->final_url[fu_len] = '\0';
    }
    if (out->body_len > 0) {
        out->body = (uint8_t *)malloc(out->body_len);
        if (!out->body) {
            out->err = WK10_TLSD_IO;
            out->body_len = 0;
            return WK10_TLSD_IO;
        }
        if (skeuse_web_read_full(fd, out->body, out->body_len) < 0) {
            free(out->body);
            out->body = NULL;
            out->body_len = 0;
            out->err = WK10_TLSD_IO;
            return WK10_TLSD_IO;
        }
    }
    return 0;
}

static inline int webkit10_tlsd_connect(const char *sock_path, uint32_t timeout_ms) {
    if (!sock_path) sock_path = WK10_TLSD_SOCK_PATH;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
#ifdef SO_NOSIGPIPE
    { int one = 1; (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)); }
#endif
    struct timeval tv;
    tv.tv_sec = (timeout_ms >= 1000u) ? (long)(timeout_ms / 1000u) : 15;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(sa.sun_path)) {
        close(fd);
        return -1;
    }
    strncpy(sa.sun_path, sock_path, sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/*
 * High-level fetch via skeuse_tlsd with automatic v2 -> v1 fallback.
 * *v1_only_latch starts at 0; if v2 gets EOF from a v1-only skeuse_tlsd, it latches to 1
 * and immediately retries on a fresh connection using v1 ('TLSQ'/'TLSR').
 */
static inline int webkit10_tlsd_fetch(const char *sock_path, const char *url, const char *ua,
                                      uint32_t timeout_ms, volatile int *v1_only_latch,
                                      struct wk10_tlsd_resp *out) {
    int try_v2 = (!v1_only_latch || !*v1_only_latch);
    if (try_v2) {
        int fd = webkit10_tlsd_connect(sock_path, timeout_ms);
        if (fd < 0) {
            memset(out, 0, sizeof(*out));
            out->http_status = -1;
            out->err = WK10_TLSD_SOCK_ERR;
            return WK10_TLSD_SOCK_ERR;
        }
        int rc = webkit10_tlsd_exchange_v2(fd, url, ua, timeout_ms, out);
        close(fd);
        if (rc == 0) return 0;
        if (rc != WK10_TLSD_EOF) return rc;
        /* v1-only skeuse_tlsd closed on unknown magic 'TL2Q': latch to v1 and retry */
        if (v1_only_latch) *v1_only_latch = 1;
    }

    int fd = webkit10_tlsd_connect(sock_path, timeout_ms);
    if (fd < 0) {
        memset(out, 0, sizeof(*out));
        out->http_status = -1;
        out->err = WK10_TLSD_SOCK_ERR;
        return WK10_TLSD_SOCK_ERR;
    }
    int rc = webkit10_tlsd_exchange_v1(fd, url, ua, timeout_ms, out);
    close(fd);
    return rc;
}

#endif /* SKEUSE_WEBKIT10_HELPERS_H */
