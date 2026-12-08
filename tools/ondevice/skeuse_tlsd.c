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

/* skeuse_tlsd: modern-TLS HTTPS fetch helper for the iOS 6 userland (arm64, runs under /usr/lib/dyld64 like
 * skeuse_bbd / skeuse_webd; only libSystem is used, no Apple frameworks). */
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
#include <poll.h>
#include <pthread.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include "bearssl/inc/bearssl.h"

#ifndef CA_PATH
#define CA_PATH   "/usr/share/skeuse/cacert.pem"
#endif
#define SOCK_PATH "/private/var/tmp/skeuse_tlsd.sock"
#define MAGIC_Q   0x51534c54u
#define MAGIC_R   0x52534c54u
#define MAX_URL   2048u
#define MAX_UA    256u
#define MAX_BODY  (4u << 20)
#define MAX_HDR   16384u
#define MAX_CONC  8
#define MAX_REDIR 4
#define TCP_PORT  19480

enum { E_OK = 0, E_POLICY = -4, E_DNS = -10, E_CONNECT = -11, E_TLS = -12, E_IO = -13, E_PROTO = -14,
       E_TOOBIG = -15, E_TIMEOUT = -16, E_REDIR = -17 };

/* ---------------------------------------------------------------- URL policy */
static int has_prefix_ci(const char *s, const char *p) {
    for (; *p; s++, p++) { char a = *s; if (a >= 'A' && a <= 'Z') a += 32; if (a != *p) return 0; }
    return 1;
}

struct purl { char host[256]; char port[8]; char path[MAX_URL + 2]; };

static int parse_url(const char *u, struct purl *o) {
    size_t n = strlen(u);
    if (n < 9 || n > MAX_URL || !has_prefix_ci(u, "https://")) return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)u[i] <= 0x20 || (unsigned char)u[i] >= 0x7f) return 0;
    const char *h = u + 8, *e = h;
    while (*e && *e != '/' && *e != '?' && *e != '#') e++;
    for (const char *p = h; p < e; p++) if (*p == '@' || *p == '\\') return 0;
    if (*h == '[') return 0;
    size_t hl = 0;
    while (h + hl < e && h[hl] != ':') hl++;
    if (hl == 0 || hl >= sizeof o->host) return 0;
    for (size_t i = 0; i < hl; i++) { char c = h[i]; o->host[i] = (c >= 'A' && c <= 'Z') ? c + 32 : c; }
    o->host[hl] = 0;
    strcpy(o->port, "443");
    if (h[hl] == ':') {
        size_t pl = (size_t)(e - (h + hl + 1));
        if (pl == 0 || pl > 5) return 0;
        for (size_t i = 0; i < pl; i++) { char c = h[hl + 1 + i]; if (c < '0' || c > '9') return 0; o->port[i] = c; }
        o->port[pl] = 0;
        if (atoi(o->port) < 1 || atoi(o->port) > 65535) return 0;
    }
    if (!strcmp(o->host, "localhost") || (hl > 6 && !strcmp(o->host + hl - 6, ".local")) ||
        (hl > 10 && !strcmp(o->host + hl - 10, ".localhost")) || (hl > 9 && !strcmp(o->host + hl - 9, ".internal"))) return 0;
    const char *rest = e;                                   /* path (+query), fragment dropped */
    size_t k = 0;
    if (*rest != '/') o->path[k++] = '/';
    for (; *rest && *rest != '#' && k < MAX_URL; rest++) o->path[k++] = *rest;
    o->path[k] = 0;
    return 1;
}

/* 1 when the numeric address is public unicast */
static int addr_public(const struct sockaddr *sa) {
    if (sa->sa_family == AF_INET) {
        uint32_t a = ntohl(((const struct sockaddr_in *)sa)->sin_addr.s_addr);
        unsigned b0 = a >> 24, b1 = (a >> 16) & 255;
        if (b0 == 0 || b0 == 10 || b0 == 127 || b0 >= 224 || (b0 == 169 && b1 == 254) || (b0 == 172 && b1 >= 16 && b1 <= 31) ||
            (b0 == 192 && b1 == 168) || (b0 == 100 && b1 >= 64 && b1 <= 127) || (b0 == 192 && b1 == 0 && ((a >> 8) & 255) == 0) ||
            (b0 == 198 && (b1 == 18 || b1 == 19))) return 0;
        return 1;
    }
    if (sa->sa_family == AF_INET6) {
        const uint8_t *b = ((const struct sockaddr_in6 *)sa)->sin6_addr.s6_addr;
        static const uint8_t zero[16];
        if (!memcmp(b, zero, 15) && (b[15] == 0 || b[15] == 1)) return 0;               /* :: and ::1 */
        if ((b[0] & 0xfe) == 0xfc || b[0] == 0xff || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80)) return 0;   /* ULA, mcast, link-local */
        static const uint8_t v4m[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
        if (!memcmp(b, v4m, 12)) {                                                       /* v4-mapped: judge the v4 part */
            struct sockaddr_in v; memset(&v, 0, sizeof v); v.sin_family = AF_INET; memcpy(&v.sin_addr, b + 12, 4);
            return addr_public((struct sockaddr *)&v);
        }
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- trust anchors (PEM -> br_x509_trust_anchor) */
static br_x509_trust_anchor *g_ta; static size_t g_ta_n;

typedef struct { uint8_t *p; size_t n, cap; } vec_t;
static int vec_add(vec_t *v, const void *d, size_t n) {
    if (v->n + n > v->cap) { size_t nc = v->cap ? v->cap * 2 : 512; while (nc < v->n + n) nc *= 2;
        uint8_t *np = realloc(v->p, nc); if (!np) return -1; v->p = np; v->cap = nc; }
    memcpy(v->p + v->n, d, n); v->n += n; return 0;
}
static void dn_append(void *ctx, const void *buf, size_t len) { vec_add((vec_t *)ctx, buf, len); }

static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A'; if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52; if (c == '+') return 62; if (c == '/') return 63; return -1;
}

static int add_anchor(const uint8_t *der, size_t len) {
    br_x509_decoder_context dc; vec_t dn = { 0, 0, 0 };
    br_x509_decoder_init(&dc, dn_append, &dn);
    br_x509_decoder_push(&dc, der, len);
    const br_x509_pkey *pk = br_x509_decoder_get_pkey(&dc);
    if (br_x509_decoder_last_error(&dc) != 0 || !pk || !br_x509_decoder_isCA(&dc)) { free(dn.p); return 0; }
    br_x509_trust_anchor *t = realloc(g_ta, (g_ta_n + 1) * sizeof *g_ta);
    if (!t) { free(dn.p); return 0; }
    g_ta = t;
    br_x509_trust_anchor *a = &g_ta[g_ta_n]; memset(a, 0, sizeof *a);
    a->dn.data = dn.p; a->dn.len = dn.n; a->flags = BR_X509_TA_CA; a->pkey.key_type = pk->key_type;
    if (pk->key_type == BR_KEYTYPE_RSA) {
        a->pkey.key.rsa.n = malloc(pk->key.rsa.nlen); a->pkey.key.rsa.e = malloc(pk->key.rsa.elen);
        if (!a->pkey.key.rsa.n || !a->pkey.key.rsa.e) return 0;
        memcpy(a->pkey.key.rsa.n, pk->key.rsa.n, pk->key.rsa.nlen); a->pkey.key.rsa.nlen = pk->key.rsa.nlen;
        memcpy(a->pkey.key.rsa.e, pk->key.rsa.e, pk->key.rsa.elen); a->pkey.key.rsa.elen = pk->key.rsa.elen;
    } else if (pk->key_type == BR_KEYTYPE_EC) {
        a->pkey.key.ec.curve = pk->key.ec.curve; a->pkey.key.ec.q = malloc(pk->key.ec.qlen);
        if (!a->pkey.key.ec.q) return 0;
        memcpy(a->pkey.key.ec.q, pk->key.ec.q, pk->key.ec.qlen); a->pkey.key.ec.qlen = pk->key.ec.qlen;
    } else { free(dn.p); return 0; }
    g_ta_n++;
    return 1;
}

static int load_anchors(void) {
    FILE *f = fopen(CA_PATH, "r");
    if (!f) return 0;
    char line[256]; vec_t der = { 0, 0, 0 }; int in = 0; unsigned acc = 0; int bits = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "-----BEGIN CERTIFICATE", 22)) { in = 1; der.n = 0; acc = 0; bits = 0; continue; }
        if (!strncmp(line, "-----END CERTIFICATE", 20)) { if (in && der.n) add_anchor(der.p, der.n); in = 0; continue; }
        if (!in || line[0] == '#') continue;
        for (char *p = line; *p; p++) {
            int v = b64v((unsigned char)*p); if (v < 0) continue;
            acc = (acc << 6) | (unsigned)v; bits += 6;
            if (bits >= 8) { bits -= 8; uint8_t b = (uint8_t)(acc >> bits); acc &= (1u << bits) - 1; if (vec_add(&der, &b, 1)) { in = 0; break; } }
        }
    }
    free(der.p); fclose(f);
    return g_ta_n > 50;                                  /* sanity: refuse a truncated/empty roots file */
}

/* ---------------------------------------------------------------- socket + TLS I/O */
struct conn { int fd; };

static int sock_read(void *ctx, unsigned char *buf, size_t len) {
    struct conn *c = ctx;
    for (;;) {
        struct pollfd p = { c->fd, POLLIN, 0 };
        int r = poll(&p, 1, 20000);
        if (r == 0) return -1;
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        ssize_t n = read(c->fd, buf, len);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return n <= 0 ? -1 : (int)n;
    }
}
static int sock_write(void *ctx, const unsigned char *buf, size_t len) {
    struct conn *c = ctx;
    for (;;) {
        struct pollfd p = { c->fd, POLLOUT, 0 };
        int r = poll(&p, 1, 20000);
        if (r == 0) return -1;
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        ssize_t n = write(c->fd, buf, len);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        return n <= 0 ? -1 : (int)n;
    }
}

static int dial(const struct purl *u, int *err) {
    struct addrinfo hints, *res = NULL, *ai;
    memset(&hints, 0, sizeof hints); hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
    if (getaddrinfo(u->host, u->port, &hints, &res) != 0 || !res) { *err = E_DNS; return -1; }
    int fd = -1, saw_public = 0;
    for (ai = res; ai && fd < 0; ai = ai->ai_next) {
        if (!addr_public(ai->ai_addr)) continue;
        saw_public = 1;
        int s = socket(ai->ai_family, ai->ai_socktype, 0);
        if (s < 0) continue;
        int one = 1; setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
        int r = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            struct pollfd p = { s, POLLOUT, 0 };
            if (poll(&p, 1, 8000) == 1) { int e = 0; socklen_t el = sizeof e; getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &el); r = e ? -1 : 0; }
            else r = -1;
        }
        if (r == 0) fd = s; else close(s);
    }
    freeaddrinfo(res);
    if (fd < 0) *err = saw_public ? E_CONNECT : E_POLICY;
    return fd;
}

struct resp { int status; vec_t body; char location[MAX_URL + 1]; };

static int hdr_get(const char *h, size_t hn, const char *name, char *out, size_t cap) {
    size_t nl = strlen(name);
    for (size_t i = 0; i < hn;) {
        const char *e = memchr(h + i, '\n', hn - i); size_t ll = e ? (size_t)(e - (h + i)) : hn - i;
        if (ll > nl + 1 && !strncasecmp(h + i, name, nl) && h[i + nl] == ':') {
            const char *v = h + i + nl + 1; size_t vl = ll - nl - 1;
            while (vl && (*v == ' ' || *v == '\t')) { v++; vl--; }
            while (vl && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) vl--;
            if (vl >= cap) return 0;
            memcpy(out, v, vl); out[vl] = 0; return 1;
        }
        i += ll + 1;
    }
    return 0;
}

/* One https GET (no redirect handling). Returns 0 and fills r, or a negative E_* */
static int fetch_once(const struct purl *u, const char *ua, struct resp *r) {
    int err = 0;
    int fd = dial(u, &err);
    if (fd < 0) return err;
    struct conn c = { fd };
    br_ssl_client_context *sc = calloc(1, sizeof *sc); br_x509_minimal_context *xc = calloc(1, sizeof *xc);
    unsigned char *iobuf = malloc(BR_SSL_BUFSIZE_BIDI); br_sslio_context *ioc = calloc(1, sizeof *ioc);
    int rc = E_TLS; vec_t raw = { 0, 0, 0 }; char *req = NULL;
    if (!sc || !xc || !iobuf || !ioc) goto out;
    br_ssl_client_init_full(sc, xc, g_ta, g_ta_n);
    { unsigned char seed[32]; int rf = open("/dev/urandom", O_RDONLY); ssize_t g = rf >= 0 ? read(rf, seed, sizeof seed) : -1;
      if (rf >= 0) close(rf);
      if (g != (ssize_t)sizeof seed) goto out;                                     /* no entropy: do not talk */
      br_ssl_engine_inject_entropy(&sc->eng, seed, sizeof seed); memset(seed, 0, sizeof seed); }
    br_ssl_engine_set_buffer(&sc->eng, iobuf, BR_SSL_BUFSIZE_BIDI, 1);
    if (!br_ssl_client_reset(sc, u->host, 0)) goto out;
    br_sslio_init(ioc, &sc->eng, sock_read, &c, sock_write, &c);

    size_t rl = strlen(u->path) + strlen(u->host) + strlen(ua) + 200;
    req = malloc(rl);
    if (!req) goto out;
    int n = snprintf(req, rl, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: application/json, */*;q=0.5\r\n"
                              "Accept-Encoding: identity\r\nConnection: close\r\n\r\n", u->path, u->host, *ua ? ua : "skeuse_tlsd");
    if (n <= 0 || (size_t)n >= rl || br_sslio_write_all(ioc, req, (size_t)n) < 0 || br_sslio_flush(ioc) < 0) {
        rc = br_ssl_engine_last_error(&sc->eng) ? E_TLS : E_IO; goto out;
    }

    unsigned char tmp[4096]; int clean = 0;      /* read until the peer closes (Connection: close); framing checked below */
    for (;;) {
        int g = br_sslio_read(ioc, tmp, sizeof tmp);
        if (g < 0) { clean = (br_ssl_engine_last_error(&sc->eng) == BR_ERR_OK); break; }
        if (vec_add(&raw, tmp, (size_t)g) || raw.n > MAX_BODY + MAX_HDR) { rc = E_TOOBIG; goto out; }
    }
    if (!raw.n) { rc = clean ? E_PROTO : E_TLS; goto out; }
    const char *h = (const char *)raw.p; size_t hn = raw.n, he = 0;
    for (size_t i = 0; i + 3 < hn && i < MAX_HDR; i++) if (!memcmp(h + i, "\r\n\r\n", 4)) { he = i + 4; break; }
    if (!he || hn < 12 || strncmp(h, "HTTP/1.", 7)) { rc = E_PROTO; goto out; }
    r->status = atoi(h + 9);
    r->location[0] = 0; hdr_get(h, he, "Location", r->location, sizeof r->location);
    char te[64] = "", cl[24] = "";
    hdr_get(h, he, "Transfer-Encoding", te, sizeof te); hdr_get(h, he, "Content-Length", cl, sizeof cl);
    const unsigned char *b = raw.p + he; size_t bn = raw.n - he;
    if (r->status / 100 == 1 || r->status == 204 || r->status == 304) { rc = 0; goto out; }
    if (te[0] && strcasestr(te, "chunked")) {
        size_t i = 0;
        for (;;) {
            size_t j = i; unsigned long sz = 0; int dig = 0;
            while (j < bn && b[j] != '\r' && b[j] != ';') {
                int ch = b[j] | 32, v = (b[j] >= '0' && b[j] <= '9') ? b[j] - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : -1;
                if (v < 0 || ++dig > 8) { rc = E_PROTO; goto out; }
                sz = sz * 16 + (unsigned)v; j++;
            }
            while (j + 1 < bn && !(b[j] == '\r' && b[j + 1] == '\n')) j++;
            if (j + 1 >= bn || !dig) { rc = E_PROTO; goto out; }
            j += 2;
            if (sz == 0) break;
            if (sz > bn || j + sz + 2 > bn || sz + r->body.n > MAX_BODY) { rc = E_PROTO; goto out; }
            if (vec_add(&r->body, b + j, sz)) { rc = E_IO; goto out; }
            i = j + sz + 2;
        }
        rc = 0;
    } else if (cl[0]) {
        char *end; unsigned long want = strtoul(cl, &end, 10);
        if (*end || want > MAX_BODY || bn < want) { rc = E_PROTO; goto out; }          /* truncated => fail, never partial */
        if (vec_add(&r->body, b, want)) { rc = E_IO; goto out; }
        rc = 0;
    } else {
        if (!clean) { rc = E_TLS; goto out; }                                          /* EOF-delimited needs a clean close */
        if (vec_add(&r->body, b, bn)) { rc = E_IO; goto out; }
        rc = 0;
    }
out:
    if (rc == E_TLS && sc && br_ssl_engine_last_error(&sc->eng))
        fprintf(stderr, "tls error %d for %s\n", br_ssl_engine_last_error(&sc->eng), u->host);
    free(req); free(raw.p); free(ioc); free(iobuf); free(xc); free(sc);
    close(fd);
    return rc;
}

static int do_fetch(const char *url, const char *ua, int *status, uint8_t **body, uint32_t *blen) {
    char cur[MAX_URL + 1]; strlcpy(cur, url, sizeof cur);
    *status = -1; *body = NULL; *blen = 0;
    for (int hop = 0; hop <= MAX_REDIR; hop++) {
        struct purl *u = calloc(1, sizeof *u); struct resp *r = calloc(1, sizeof *r);
        if (!u || !r) { free(u); free(r); return E_IO; }
        int rc = parse_url(cur, u) ? fetch_once(u, ua, r) : E_POLICY;
        if (rc == 0 && (r->status == 301 || r->status == 302 || r->status == 303 || r->status == 307 || r->status == 308) && r->location[0]) {
            if (r->location[0] == '/') {                                              /* relative: same origin */
                char nb[MAX_URL + 1]; int ndef = !strcmp(u->port, "443");
                snprintf(nb, sizeof nb, "https://%s%s%s%s", u->host, ndef ? "" : ":", ndef ? "" : u->port, r->location);
                strlcpy(cur, nb, sizeof cur);
            } else strlcpy(cur, r->location, sizeof cur);
            free(r->body.p); free(u); free(r);
            continue;                                                                  /* next hop re-applies full policy */
        }
        if (rc == 0) { *status = r->status; *body = r->body.p; *blen = (uint32_t)r->body.n; r->body.p = NULL; }
        free(r->body.p); free(u); free(r);
        return rc;
    }
    return E_REDIR;
}

/* ---------------------------------------------------------------- local socket server */
static int rd_full(int fd, void *b, size_t n) {
    uint8_t *p = b;
    while (n) { ssize_t r = read(fd, p, n); if (r < 0 && errno == EINTR) continue; if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int wr_full(int fd, const void *b, size_t n) {
    const uint8_t *p = b;
    while (n) { ssize_t r = write(fd, p, n); if (r < 0 && errno == EINTR) continue; if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}

static volatile int g_conc;

static void *conn_thread(void *arg) {
    int fd = (int)((intptr_t)arg >> 1), is_tcp = (int)((intptr_t)arg & 1);
    struct timeval tv = { 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int one = 1; setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    uid_t uid; gid_t gid; uint32_t h[4];
    char *url = NULL, *ua = NULL; int status = -1, err = 0; uint8_t *body = NULL; uint32_t blen = 0;
    if (!is_tcp && (getpeereid(fd, &uid, &gid) != 0 || (uid != 0 && uid != 501))) goto done;   /* loopback TCP has no peer uid: any local app may ask; policy below still applies */
    if (rd_full(fd, h, sizeof h) != 0 || h[0] != MAGIC_Q || h[1] == 0 || h[1] > MAX_URL || h[2] > MAX_UA) goto done;
    url = calloc(1, h[1] + 1); ua = calloc(1, h[2] + 1);
    if (!url || !ua || rd_full(fd, url, h[1]) != 0 || (h[2] && rd_full(fd, ua, h[2]) != 0)) goto done;
    if (strlen(url) != h[1]) { err = E_POLICY; goto reply; }
    for (char *p = ua; *p; p++) if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7f) { *ua = 0; break; }
    if (strstr(url, ".skeuse-trace.invalid")) {
        fprintf(stderr, "trace tcp=%d url=%.120s\n", is_tcp, url);
        err = E_POLICY;
        goto reply;
    }
    err = do_fetch(url, ua, &status, &body, &blen);
    { struct purl *lu = calloc(1, sizeof *lu);              /* host only: query strings carry coordinates, never logged */
      if (lu && parse_url(url, lu)) fprintf(stderr, "req host=%s status=%d err=%d len=%u\n", lu->host, status, err, blen);
      free(lu); }     /* h[3] (timeout) is advisory: socket waits are fixed at 8s/20s */
reply:;
    uint32_t rh[4] = { MAGIC_R, (uint32_t)status, (uint32_t)err, blen };
    if (wr_full(fd, rh, sizeof rh) == 0 && blen) wr_full(fd, body, blen);
done:
    free(body); free(url); free(ua);
    close(fd);
    __sync_sub_and_fetch(&g_conc, 1);
    return NULL;
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    signal(SIGPIPE, SIG_IGN);
    if (!load_anchors()) { fprintf(stderr, "skeuse_tlsd: cannot load enough roots from %s\n", CA_PATH); return 1; }
    fprintf(stderr, "skeuse_tlsd: %zu trust anchors\n", g_ta_n);
    unlink(SOCK_PATH);
    int ls = socket(AF_UNIX, SOCK_STREAM, 0);
    if (ls < 0) return 1;
    struct sockaddr_un sa; memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX; strlcpy(sa.sun_path, SOCK_PATH, sizeof sa.sun_path);
    mode_t old = umask(0111);                 /* socket created 0666: any local uid may ask, getpeereid then filters */
    int br = bind(ls, (struct sockaddr *)&sa, sizeof sa);
    umask(old);
    if (br != 0 || listen(ls, 16) != 0) { fprintf(stderr, "skeuse_tlsd: bind/listen failed: %d\n", errno); return 1; }
    fprintf(stderr, "skeuse_tlsd: ready on %s\n", SOCK_PATH);
    int ts = socket(AF_INET, SOCK_STREAM, 0);       /* 127.0.0.1:19480 only: sandboxed apps (Weather) cannot reach the unix socket */
    if (ts >= 0) {
        int one = 1; setsockopt(ts, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in ia; memset(&ia, 0, sizeof ia);
        ia.sin_len = sizeof ia; ia.sin_family = AF_INET; ia.sin_port = htons(TCP_PORT); ia.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(ts, (struct sockaddr *)&ia, sizeof ia) != 0 || listen(ts, 16) != 0) { fprintf(stderr, "skeuse_tlsd: tcp bind failed: %d\n", errno); close(ts); ts = -1; }
        else fprintf(stderr, "skeuse_tlsd: also on 127.0.0.1:%d\n", TCP_PORT);
    }
    for (;;) {
        struct pollfd pf[2] = { { ls, POLLIN, 0 }, { ts, POLLIN, 0 } };
        if (poll(pf, ts >= 0 ? 2 : 1, -1) < 0) { if (errno == EINTR) continue; usleep(100000); continue; }
        for (int k = 0; k < (ts >= 0 ? 2 : 1); k++) {
            if (!(pf[k].revents & POLLIN)) continue;
            int fd = accept(pf[k].fd, NULL, NULL);
            if (fd < 0) continue;
            if (__sync_add_and_fetch(&g_conc, 1) > MAX_CONC) { __sync_sub_and_fetch(&g_conc, 1); close(fd); continue; }
            pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
            pthread_attr_setstacksize(&a, 1u << 20);
            if (pthread_create(&t, &a, conn_thread, (void *)(intptr_t)((fd << 1) | k)) != 0) { __sync_sub_and_fetch(&g_conc, 1); close(fd); }
            pthread_attr_destroy(&a);
        }
    }
}
