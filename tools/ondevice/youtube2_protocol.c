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

/* libSkeuSECompat: native iOS 6 YouTube (YouTube.framework / classic YouTube.app) translator v2.
 * R21b Area C (work/team/r21b_youtube2/). Active only in YouTube; off-switch: */
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <unistd.h>
#include <syslog.h>
#include <pthread.h>
#include <mach-o/dyld.h>
#include <CoreFoundation/CoreFoundation.h>

#define NP_NAME       "skeuse_youtube2"
#define NP_CLASS      "SkeuSEYouTubeProtocol"
#define OFF_PATH      "/private/var/tmp/skeuse_no_youtube"
#define PREFS_PATH    "/var/mobile/Library/Preferences/com.skeuse.youtube.plist"
#define DEFAULT_BASE  "https://inv.nadeko.net"
#define MAX_ITEMS     25
#define MAX_BATCH_IDS 20
#define MAX_POOL      8
#define MAX_ROTATE    4

typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef signed char BOOL_;

static struct {
    Class (*getClass)(const char *);
    SEL (*sel)(const char *);
    Class (*allocPair)(Class, const char *, size_t);
    void (*regPair)(Class);
    BOOL_ (*addMethod)(Class, SEL, void *, const char *);
    Class (*metaClass)(const char *);
    void *msg;
    void *(*poolPush)(void);
    void (*poolPop)(void *);
    void (*asyncF)(void *, void *, void (*)(void *));
    void *(*globalQ)(long, unsigned long);
    int (*vsnp)(char *, size_t, const char *, va_list);
    double (*strtod_)(const char *, char **);
    long (*strtol_)(const char *, char **, int);
} R;

static struct {
    CFStringRef (*StrCreate)(CFAllocatorRef, const char *, CFStringEncoding);
    Boolean (*StrGetC)(CFStringRef, char *, CFIndex, CFStringEncoding);
    CFTypeID (*StrType)(void), (*NumType)(void), (*DictType)(void), (*ArrType)(void), (*DataType)(void);
    const void *(*DictGet)(CFDictionaryRef, const void *);
    CFIndex (*ArrCount)(CFArrayRef);
    const void *(*ArrGet)(CFArrayRef, CFIndex);
    Boolean (*NumGet)(CFNumberRef, CFNumberType, void *);
    CFURLRef (*URLCreate)(CFAllocatorRef, CFStringRef, CFURLRef);
    CFStringRef (*URLHost)(CFURLRef);
    CFStringRef (*URLPath)(CFURLRef, Boolean);
    CFStringRef (*URLQuery)(CFURLRef, CFStringRef);
    CFStringRef (*Unescape)(CFAllocatorRef, CFStringRef, CFStringRef, CFStringEncoding);
    CFStringRef (*Escape)(CFAllocatorRef, CFStringRef, CFStringRef, CFStringRef, CFStringEncoding);
    CFDataRef (*DataCreate)(CFAllocatorRef, const UInt8 *, CFIndex);
    CFIndex (*DataLen)(CFDataRef);
    const UInt8 *(*DataPtr)(CFDataRef);
    CFMutableDictionaryRef (*MDictCreate)(CFAllocatorRef, CFIndex, const CFDictionaryKeyCallBacks *, const CFDictionaryValueCallBacks *);
    CFMutableDictionaryRef (*MDictCopy)(CFAllocatorRef, CFIndex, CFDictionaryRef);
    void (*DictSet)(CFMutableDictionaryRef, const void *, const void *);
    CFNumberRef (*NumCreate)(CFAllocatorRef, CFNumberType, const void *);
    CFComparisonResult (*StrCmp)(CFStringRef, CFStringRef, CFStringCompareFlags);
    const CFDictionaryKeyCallBacks *DKeyCB;
    const CFDictionaryValueCallBacks *DValCB;
} C;

#define SELN(s) R.sel(s)
#define MSG0(r, o, s) ((r (*)(id, SEL))R.msg)((o), SELN(s))
#define MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))R.msg)((o), SELN(s), (a1))
#define MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))R.msg)((o), SELN(s), (a1), (a2))
#define MSG3(r, o, s, t1, a1, t2, a2, t3, a3) ((r (*)(id, SEL, t1, t2, t3))R.msg)((o), SELN(s), (a1), (a2), (a3))
#define MSG4(r, o, s, t1, a1, t2, a2, t3, a3, t4, a4) \
    ((r (*)(id, SEL, t1, t2, t3, t4))R.msg)((o), SELN(s), (a1), (a2), (a3), (a4))

typedef enum {
    YT_CT_ATOM_XML = 0,
    YT_CT_JSON     = 1,
    YT_CT_JPEG     = 2,
    YT_CT_TEXT     = 3,
} yt_ctype_t;

typedef enum {
    YT_MODE_INVIDIOUS  = 0,
    YT_MODE_PIPED      = 1,
    YT_MODE_TUBEREPAIR = 2,
} yt_mode_t;

typedef enum {
    YT_ROUTE_NONE = 0,
    YT_ROUTE_STANDARDFEED,
    YT_ROUTE_CATEGORY_FEED,
    YT_ROUTE_SEARCH,
    YT_ROUTE_RECENT,
    YT_ROUTE_VIDEO,
    YT_ROUTE_RELATED,
    YT_ROUTE_COMMENTS,
    YT_ROUTE_USER_UPLOADS,
    YT_ROUTE_BATCH,
    YT_ROUTE_CATEGORIES,
    YT_ROUTE_SUGGESTIONS,
    YT_ROUTE_THUMBNAIL,
    YT_ROUTE_APPLELOGIN1,
    YT_ROUTE_APPLELOGIN2,
} yt_route_kind_t;

typedef struct {
    yt_route_kind_t kind;
    char feed[48];       /* standardfeed name: recently_featured, most_viewed, top_rated, ... */
    char category[48];   /* optional category term: Music, Games, Sports, ... */
    char country[8];     /* 2-letter region code, e.g. US */
    char video_id[32];   /* 11-char YouTube video id */
    char thumb_name[24]; /* hqdefault, default, mqdefault, sddefault, 0..3 */
    char author[96];     /* channel / username */
    char query[256];     /* decoded search query */
    char orderby[24];    /* relevance, published, viewCount, rating */
    int start_index;     /* 1-based openSearch:startIndex */
    int max_results;     /* openSearch:itemsPerPage (1..MAX_ITEMS) */
} yt_route_t;

typedef struct {
    char *p;
    size_t n;
    size_t cap;
    int bad;
    yt_ctype_t ctype;
} buf_t;

static CFStringRef NS_EMPTY, NS_ESC, NS_CT, NS_CL, NS_ERRDOM, NS_UA, NS_UAVAL;
static CFStringRef NS_CT_ATOM, NS_CT_JSON, NS_CT_JPEG, NS_CT_TEXT;
static CFStringRef S_GDATA, S_SUGGEST, S_GOOGLE, S_LOGIN1, S_LOGIN2;
static CFStringRef S_YTIMG, S_YTIMG1, S_YTIMG2, S_YTIMG3, S_YTIMG4, S_IMGYT;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;

/* Backend rotation pool state (protected by g_mtx) */
static char g_pool[MAX_POOL][256];
static int g_pool_count = 0;
static int g_active_idx = 0;
static yt_mode_t g_backend_mode = YT_MODE_INVIDIOUS;
static int g_proxy_thumbs = 1;
static int g_proxy_streams = 0;
static int g_graceful_empty = 1;

static const char *const k_default_invidious_pool[] = {
    "https://inv.nadeko.net",
    "https://yewtu.be",
    "https://invidious.nerdvpn.de",
};
static const char *const k_default_piped_pool[] = {
    "https://pipedapi.kavin.rocks",
    "https://pipedapi.adminforge.de",
};

/* Minimal valid 1x1 dark-gray baseline JPEG (SOI FF D8 FF E0 ... EOI FF D9) for thumbnail failure fallback */
static const unsigned char k_fallback_jpeg[160] = {
    0xff,0xd8,0xff,0xe0,0x00,0x10,0x4a,0x46,0x49,0x46,0x00,0x01,0x01,0x00,0x00,0x01,
    0x00,0x01,0x00,0x00,0xff,0xdb,0x00,0x43,0x00,0x08,0x06,0x06,0x07,0x06,0x05,0x08,
    0x07,0x07,0x07,0x09,0x09,0x08,0x0a,0x0c,0x14,0x0d,0x0c,0x0b,0x0b,0x0c,0x19,0x12,
    0x13,0x0f,0x14,0x1d,0x1a,0x1f,0x1e,0x1d,0x1a,0x1c,0x1c,0x20,0x24,0x2e,0x27,0x20,
    0x22,0x2c,0x23,0x1c,0x1c,0x28,0x37,0x29,0x2c,0x30,0x31,0x34,0x34,0x34,0x1f,0x27,
    0x39,0x3d,0x38,0x32,0x3c,0x2e,0x33,0x34,0x32,0xff,0xc0,0x00,0x0b,0x08,0x00,0x01,
    0x00,0x01,0x01,0x01,0x11,0x00,0xff,0xc4,0x00,0x14,0x00,0x01,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x09,0xff,0xc4,0x00,0x14,
    0x10,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0xff,0xda,0x00,0x08,0x01,0x01,0x00,0x00,0x3f,0x00,0xd2,0xcf,0x20,0xff,
};
/* Patch EOI marker properly via helper below so the embedded JPEG ends with FF D9 */

#ifdef SKEUSE_YT_HOST_TEST
static CFTypeRef yt_test_fetch_json(const char *url, int browser_ua);
static int yt_test_fetch_raw(const char *url, buf_t *out);
#define YT_FETCH_JSON(u, ua) yt_test_fetch_json((u), (ua))
#define YT_FETCH_RAW(u, o)   yt_test_fetch_raw((u), (o))
#else
static CFTypeRef yt_fetch_json_http(const char *url, int browser_ua);
static int yt_fetch_raw_http(const char *url, buf_t *out);
#define YT_FETCH_JSON(u, ua) yt_fetch_json_http((u), (ua))
#define YT_FETCH_RAW(u, o)   yt_fetch_raw_http((u), (o))
#endif

/* ---------------------------------------------------------------- growable text/binary buffer */
static int breserve(buf_t *b, size_t need) {
    if (b->bad) return 0;
    if (b->p && b->n + need < b->cap) return 1;
    size_t nc = (b->cap ? b->cap * 2 : 4096) + need + 1;
    char *np = malloc(nc);
    if (!np) { b->bad = 1; return 0; }
    if (b->p) { memcpy(np, b->p, b->n); free(b->p); }
    b->p = np;
    b->cap = nc;
    return 1;
}

static void bput_bytes(buf_t *b, const void *src, size_t len) {
    if (!src || len == 0 || b->bad) return;
    if (!breserve(b, len)) return;
    memcpy(b->p + b->n, src, len);
    b->n += len;
    b->p[b->n] = 0;
}

static void bput(buf_t *b, const char *fmt, ...) {
    if (b->bad) return;
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int k = R.vsnp(b->p ? b->p + b->n : NULL, b->p ? b->cap - b->n : 0, fmt, ap);
        va_end(ap);
        if (k < 0) { b->bad = 1; return; }
        if (b->p && b->n + (size_t)k < b->cap) { b->n += (size_t)k; return; }
        if (!breserve(b, (size_t)k)) return;
    }
}

static void bput_xml(buf_t *b, const char *s) {
    for (; s && *s; s++) {
        switch (*s) {
        case '&':  bput(b, "&amp;"); break;
        case '<':  bput(b, "&lt;"); break;
        case '>':  bput(b, "&gt;"); break;
        case '"':  bput(b, "&quot;"); break;
        case '\'': bput(b, "&apos;"); break;
        default:   if ((unsigned char)*s >= 0x20 || *s == '\n' || *s == '\r' || *s == '\t') bput(b, "%c", *s);
        }
    }
}

static void bput_json_str(buf_t *o, const char *s) {
    bput(o, "\"");
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') bput(o, "\\%c", *s);
        else if ((unsigned char)*s >= 0x20) bput(o, "%c", *s);
    }
    bput(o, "\"");
}

/* ---------------------------------------------------------------- JSON & string helpers */
static const void *jget(const void *d, const char *key) {
    if (!d || CFGetTypeID(d) != C.DictType()) return NULL;
    CFStringRef k = C.StrCreate(NULL, key, kCFStringEncodingUTF8);
    if (!k) return NULL;
    const void *v = C.DictGet(d, k);
    CFRelease(k);
    return v;
}
static const void *jidx(const void *a, CFIndex i) {
    if (!a || CFGetTypeID(a) != C.ArrType() || i < 0 || i >= C.ArrCount(a)) return NULL;
    return C.ArrGet(a, i);
}
static CFIndex jcount(const void *a) {
    return a && CFGetTypeID(a) == C.ArrType() ? C.ArrCount(a) : 0;
}
static int jnum(const void *n, double *out) {
    if (!n || CFGetTypeID(n) != C.NumType()) return 0;
    return C.NumGet(n, kCFNumberDoubleType, out);
}
static int jstr(const void *s, char *out, size_t cap) {
    out[0] = 0;
    if (!s || CFGetTypeID(s) != C.StrType()) return 0;
    return C.StrGetC(s, out, (CFIndex)cap, kCFStringEncodingUTF8);
}
static int jbool(const void *v, int *out) {
    if (!v || CFGetTypeID(v) != CFBooleanGetTypeID()) return 0;
    *out = CFBooleanGetValue((CFBooleanRef)v) ? 1 : 0;
    return 1;
}

static int sfmt(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int k = R.vsnp(out, cap, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)k >= cap) { out[0] = 0; return 0; }
    return 1;
}

static int ascii_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int str_ieq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static int str_icontains(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] &&
               ascii_lower((unsigned char)hay[i]) == ascii_lower((unsigned char)needle[i]))
            i++;
        if (i == nl) return 1;
    }
    return 0;
}

static void url_escape(const char *in, char *out, size_t cap) {
    out[0] = 0;
    if (!in) return;
    CFStringRef s = C.StrCreate(NULL, in, kCFStringEncodingUTF8);
    CFStringRef e = s ? C.Escape(NULL, s, NULL, NS_ESC, kCFStringEncodingUTF8) : NULL;
    if (e) { C.StrGetC(e, out, (CFIndex)cap, kCFStringEncodingUTF8); CFRelease(e); }
    if (s) CFRelease(s);
}

static int vid_ok(const char *s) {
    if (!s) return 0;
    size_t n = strlen(s);
    if (n < 6 || n > 20) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int slug_ok(const char *s, size_t max_len) {
    if (!s || !*s) return 0;
    size_t n = strlen(s);
    if (n > max_len) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '@'))
            return 0;
    }
    return 1;
}

static int http_url_ok(const char *u) {
    if (!u) return 0;
    if (strncmp(u, "https://", 8) != 0 && strncmp(u, "http://", 7) != 0) return 0;
    for (const char *p = u; *p; p++)
        if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7f) return 0;
    return 1;
}

/* Howard Hinnant civil_from_days: Unix epoch seconds (double) -> "YYYY-MM-DDTHH:MM:SS.000Z" (0 64-bit rt imports) */
static void fmt_iso8601(double epoch, char out[32]) {
    if (!(epoch > 0.0) || epoch > 253402300799.0) epoch = 0.0;
    uint32_t days = (uint32_t)(epoch / 86400.0);
    double rem_d = epoch - (double)days * 86400.0;
    uint32_t rem = rem_d >= 0.0 ? (uint32_t)rem_d : 0u;
    if (rem >= 86400u) { days++; rem -= 86400u; }
    unsigned hh = rem / 3600u;
    unsigned mm = (rem % 3600u) / 60u;
    unsigned ss = rem % 60u;

    uint32_t z = days + 719468u;
    uint32_t era = z / 146097u;
    uint32_t doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t y = yoe + era * 400u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    unsigned d = (unsigned)(doy - (153u * mp + 2u) / 5u + 1u);
    unsigned m = (unsigned)(mp < 10u ? mp + 3u : mp - 9u);
    if (m <= 2u) y += 1u;

    sfmt(out, 32, "%04u-%02u-%02uT%02u:%02u:%02u.000Z", (unsigned)y, m, d, hh, mm, ss);
}

static int query_param_from_str(const char *qs, const char *name, char *out, size_t cap) {
    out[0] = 0;
    if (!qs || !*qs || !name) return 0;
    size_t nl = strlen(name);
    const char *s = qs;
    while (s && *s) {
        if (strncmp(s, name, nl) == 0 && s[nl] == '=') {
            const char *v = s + nl + 1;
            const char *amp = strchr(v, '&');
            size_t len = amp ? (size_t)(amp - v) : strlen(v);
            if (len >= cap) len = cap - 1;
            char tmp[1024];
            if (len >= sizeof tmp) len = sizeof tmp - 1;
            memcpy(tmp, v, len);
            tmp[len] = 0;
            for (size_t i = 0; i < len; i++) if (tmp[i] == '+') tmp[i] = ' ';
            CFStringRef e = C.StrCreate(NULL, tmp, kCFStringEncodingUTF8);
            CFStringRef d = e ? C.Unescape(NULL, e, NS_EMPTY, kCFStringEncodingUTF8) : NULL;
            int ok = 0;
            if (d) {
                ok = C.StrGetC(d, out, (CFIndex)cap, kCFStringEncodingUTF8) ? 1 : 0;
                CFRelease(d);
            }
            if (e) CFRelease(e);
            if (!ok) { strlcpy(out, tmp, cap); ok = 1; }
            return ok;
        }
        s = strchr(s, '&');
        if (s) s++;
    }
    return 0;
}

/* ---------------------------------------------------------------- backend pool & preferences */
static void pool_add_locked(const char *url) {
    if (!url || !http_url_ok(url) || strlen(url) >= 256 || g_pool_count >= MAX_POOL) return;
    char norm[256];
    strlcpy(norm, url, sizeof norm);
    size_t n = strlen(norm);
    while (n > 8 && norm[n - 1] == '/') norm[--n] = 0;
    for (int i = 0; i < g_pool_count; i++)
        if (str_ieq(g_pool[i], norm)) return;
    strlcpy(g_pool[g_pool_count++], norm, 256);
}

static void yt_set_backend_pool(const char *primary, const char *const *fallbacks, int n_fallbacks,
                                const char *mode, int proxy_thumbs, int proxy_streams, int graceful_empty) {
    pthread_mutex_lock(&g_mtx);
    g_pool_count = 0;
    g_active_idx = 0;
    if (mode && str_ieq(mode, "piped")) g_backend_mode = YT_MODE_PIPED;
    else if (mode && str_ieq(mode, "tuberepair")) g_backend_mode = YT_MODE_TUBEREPAIR;
    else g_backend_mode = YT_MODE_INVIDIOUS;

    g_proxy_thumbs = proxy_thumbs ? 1 : 0;
    g_proxy_streams = proxy_streams ? 1 : 0;
    g_graceful_empty = graceful_empty ? 1 : 0;

    if (primary && http_url_ok(primary)) pool_add_locked(primary);
    for (int i = 0; i < n_fallbacks; i++) pool_add_locked(fallbacks[i]);

    if (g_pool_count == 0) {
        if (g_backend_mode == YT_MODE_PIPED) {
            for (unsigned i = 0; i < sizeof k_default_piped_pool / sizeof *k_default_piped_pool; i++)
                pool_add_locked(k_default_piped_pool[i]);
        } else {
            for (unsigned i = 0; i < sizeof k_default_invidious_pool / sizeof *k_default_invidious_pool; i++)
                pool_add_locked(k_default_invidious_pool[i]);
        }
    } else if (n_fallbacks == 0 && g_backend_mode != YT_MODE_TUBEREPAIR) {
        /* If user only configured a single URL, append defaults as fallbacks unless already present */
        if (g_backend_mode == YT_MODE_PIPED) {
            for (unsigned i = 0; i < sizeof k_default_piped_pool / sizeof *k_default_piped_pool; i++)
                pool_add_locked(k_default_piped_pool[i]);
        } else if (!primary || !http_url_ok(primary)) {
            for (unsigned i = 0; i < sizeof k_default_invidious_pool / sizeof *k_default_invidious_pool; i++)
                pool_add_locked(k_default_invidious_pool[i]);
        }
    }
    pthread_mutex_unlock(&g_mtx);
}

static void yt_load_prefs(void) {
    yt_set_backend_pool(DEFAULT_BASE, NULL, 0, "invidious", 1, 0, 1);
    CFStringRef path = C.StrCreate(NULL, PREFS_PATH, kCFStringEncodingUTF8);
    id d = path ? MSG1(id, R.getClass("NSDictionary"), "dictionaryWithContentsOfFile:", id, (id)path) : NULL;
    if (path) CFRelease(path);
    if (!d || CFGetTypeID(d) != C.DictType()) return;

    char url[256] = { 0 }, mode[32] = { 0 };
    int has_url = jstr(jget(d, "BackendURL"), url, sizeof url) && url[0];
    int has_mode = jstr(jget(d, "BackendMode"), mode, sizeof mode) && mode[0];
    int pt = 1, ps = 0, ge = 1;
    jbool(jget(d, "ProxyThumbnails"), &pt);
    jbool(jget(d, "ProxyStreams"), &ps);
    jbool(jget(d, "GracefulEmptyFallback"), &ge);

    char fb_buf[MAX_POOL][256];
    const char *fb_ptrs[MAX_POOL];
    int nfb = 0;
    const void *arr = jget(d, "FallbackURLs");
    for (CFIndex i = 0; i < jcount(arr) && nfb < MAX_POOL; i++) {
        if (jstr(jidx(arr, i), fb_buf[nfb], sizeof fb_buf[nfb]) && fb_buf[nfb][0]) {
            fb_ptrs[nfb] = fb_buf[nfb];
            nfb++;
        }
    }
    yt_set_backend_pool(has_url ? url : DEFAULT_BASE, fb_ptrs, nfb, has_mode ? mode : "invidious", pt, ps, ge);
}

typedef struct {
    char bases[MAX_POOL][256];
    int count;
    int start_idx;
    yt_mode_t mode;
    int proxy_thumbs;
    int proxy_streams;
    int graceful_empty;
} yt_cfg_snap_t;

static void yt_snapshot_cfg(yt_cfg_snap_t *s) {
    pthread_mutex_lock(&g_mtx);
    if (g_pool_count == 0) pool_add_locked(DEFAULT_BASE);
    s->count = g_pool_count;
    s->start_idx = g_active_idx % g_pool_count;
    s->mode = g_backend_mode;
    s->proxy_thumbs = g_proxy_thumbs;
    s->proxy_streams = g_proxy_streams;
    s->graceful_empty = g_graceful_empty;
    for (int i = 0; i < g_pool_count; i++) strlcpy(s->bases[i], g_pool[i], 256);
    pthread_mutex_unlock(&g_mtx);
}

static void yt_mark_active_idx(int idx) {
    pthread_mutex_lock(&g_mtx);
    if (g_pool_count > 0 && idx >= 0 && idx < g_pool_count) g_active_idx = idx;
    pthread_mutex_unlock(&g_mtx);
}

/* ---------------------------------------------------------------- privacy-hardened HTTP fetch */
#ifndef SKEUSE_YT_HOST_TEST
static id yt_make_private_request(const char *url, int browser_ua, double timeout) {
    CFStringRef us = C.StrCreate(NULL, url, kCFStringEncodingUTF8);
    CFURLRef u = us ? C.URLCreate(NULL, us, NULL) : NULL;
    if (us) CFRelease(us);
    if (!u) return NULL;
    id req = ((id (*)(id, SEL, id, unsigned long, double))R.msg)(R.getClass("NSMutableURLRequest"),
                 SELN("requestWithURL:cachePolicy:timeoutInterval:"), (id)u, 1 /* ignore local cache */, timeout);
    CFRelease(u);
    if (!req) return NULL;
    /* Strict privacy: never send or store cookies; never send device/account headers */
    MSG1(void, req, "setHTTPShouldHandleCookies:", BOOL_, 0);
    if (browser_ua) MSG2(void, req, "setValue:forHTTPHeaderField:", id, (id)NS_UAVAL, id, (id)NS_UA);
    return req;
}

static CFTypeRef yt_fetch_json_http(const char *url, int browser_ua) {
    id req = yt_make_private_request(url, browser_ua, 15.0);
    if (!req) return NULL;
    id resp = NULL, err = NULL;
    id data = MSG3(id, R.getClass("NSURLConnection"), "sendSynchronousRequest:returningResponse:error:",
                   id, req, id *, &resp, id *, &err);
    if (!data || !resp || !MSG1(BOOL_, resp, "respondsToSelector:", SEL, SELN("statusCode")) ||
        MSG0(long, resp, "statusCode") != 200) {
        syslog(LOG_NOTICE, NP_NAME ": json fetch failed (%s)", url);
        return NULL;
    }
    id obj = MSG3(id, R.getClass("NSJSONSerialization"), "JSONObjectWithData:options:error:",
                  id, data, unsigned long, 0, id *, NULL);
    return obj ? (CFTypeRef)MSG0(id, obj, "retain") : NULL;
}

static int yt_fetch_raw_http(const char *url, buf_t *out) {
    id req = yt_make_private_request(url, 1, 15.0);
    if (!req) return 0;
    id resp = NULL, err = NULL;
    id data = MSG3(id, R.getClass("NSURLConnection"), "sendSynchronousRequest:returningResponse:error:",
                   id, req, id *, &resp, id *, &err);
    if (!data || !resp || !MSG1(BOOL_, resp, "respondsToSelector:", SEL, SELN("statusCode")) ||
        MSG0(long, resp, "statusCode") != 200 || CFGetTypeID(data) != C.DataType()) {
        syslog(LOG_NOTICE, NP_NAME ": raw fetch failed (%s)", url);
        return 0;
    }
    CFIndex n = C.DataLen(data);
    if (n <= 0 || n > 4 * 1024 * 1024) return 0;
    bput_bytes(out, C.DataPtr(data), (size_t)n);
    return !out->bad && out->n == (size_t)n;
}
#endif

/* Rotating JSON fetch across the backend pool; writes winning base into used_base */
static CFTypeRef yt_fetch_json_rotating(const yt_cfg_snap_t *cfg, const char *path_and_query,
                                        char used_base[256]) {
    int tries = cfg->count < MAX_ROTATE ? cfg->count : MAX_ROTATE;
    for (int t = 0; t < tries; t++) {
        int idx = (cfg->start_idx + t) % cfg->count;
        char url[1024];
        if (!sfmt(url, sizeof url, "%s%s", cfg->bases[idx], path_and_query)) continue;
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (j) {
            if (used_base) strlcpy(used_base, cfg->bases[idx], 256);
            if (idx != cfg->start_idx) yt_mark_active_idx(idx);
            return j;
        }
    }
    return NULL;
}

/* ---------------------------------------------------------------- route parser */
static int is_ytimg_host(const char *host) {
    return str_ieq(host, "i.ytimg.com") || str_ieq(host, "img.youtube.com") ||
           str_ieq(host, "i1.ytimg.com") || str_ieq(host, "i2.ytimg.com") ||
           str_ieq(host, "i3.ytimg.com") || str_ieq(host, "i4.ytimg.com");
}

static int thumb_name_ok(const char *name) {
    return str_ieq(name, "hqdefault") || str_ieq(name, "default") ||
           str_ieq(name, "mqdefault") || str_ieq(name, "sddefault") ||
           !strcmp(name, "0") || !strcmp(name, "1") || !strcmp(name, "2") || !strcmp(name, "3");
}

/* Split standardfeed names like "most_viewed_Music" into feed="most_viewed", category="Music" */
static void split_standardfeed_category(yt_route_t *r) {
    static const char *const prefixes[] = {
        "most_viewed_", "most_popular_", "top_rated_", "recently_featured_",
        "most_discussed_", "most_linked_", "most_responded_",
    };
    for (unsigned i = 0; i < sizeof prefixes / sizeof *prefixes; i++) {
        size_t pl = strlen(prefixes[i]);
        if (strncmp(r->feed, prefixes[i], pl) == 0 && r->feed[pl] &&
            slug_ok(r->feed + pl, sizeof r->category - 1)) {
            strlcpy(r->category, r->feed + pl, sizeof r->category);
            r->feed[pl - 1] = 0; /* strip trailing '_' */
            return;
        }
    }
}

static int yt_parse_route(const char *host, const char *path, const char *query, yt_route_t *r) {
    memset(r, 0, sizeof *r);
    r->start_index = 1;
    r->max_results = 20;
    strlcpy(r->country, "US", sizeof r->country);
    strlcpy(r->orderby, "relevance", sizeof r->orderby);
    if (!host || !path) return 0;

    char tmp[64];
    if (query_param_from_str(query, "start-index", tmp, sizeof tmp)) {
        long v = R.strtol_(tmp, NULL, 10);
        if (v >= 1 && v <= 1000) r->start_index = (int)v;
    }
    if (query_param_from_str(query, "max-results", tmp, sizeof tmp)) {
        long v = R.strtol_(tmp, NULL, 10);
        if (v >= 1 && v <= MAX_ITEMS) r->max_results = (int)v;
    }
    if (query_param_from_str(query, "orderby", tmp, sizeof tmp) && slug_ok(tmp, sizeof r->orderby - 1)) {
        strlcpy(r->orderby, tmp, sizeof r->orderby);
    }

    if (str_ieq(host, "www.google.com")) {
        if (!strcmp(path, "/youtube/accounts/applelogin1")) { r->kind = YT_ROUTE_APPLELOGIN1; return 1; }
        if (!strcmp(path, "/youtube/accounts/applelogin2")) { r->kind = YT_ROUTE_APPLELOGIN2; return 1; }
        return 0;
    }
    if (str_ieq(host, "suggestqueries.google.com")) {
        if (!strcmp(path, "/complete/search")) {
            r->kind = YT_ROUTE_SUGGESTIONS;
            query_param_from_str(query, "q", r->query, sizeof r->query);
            return 1;
        }
        return 0;
    }
    if (is_ytimg_host(host)) {
        /* Accept /vi/<vid>/<name>.jpg or /vi_webp/<vid>/<name>.webp -> always serve JPEG */
        const char *rest = NULL;
        if (!strncmp(path, "/vi/", 4)) rest = path + 4;
        else if (!strncmp(path, "/vi_webp/", 9)) rest = path + 9;
        if (!rest) return 0;
        const char *sl = strchr(rest, '/');
        if (!sl || !sl[1]) return 0;
        size_t idlen = (size_t)(sl - rest);
        if (idlen >= sizeof r->video_id) return 0;
        memcpy(r->video_id, rest, idlen);
        r->video_id[idlen] = 0;
        if (!vid_ok(r->video_id)) return 0;
        const char *fn = sl + 1;
        const char *dot = strchr(fn, '.');
        size_t nlen = dot ? (size_t)(dot - fn) : strlen(fn);
        if (nlen == 0 || nlen >= sizeof r->thumb_name) return 0;
        memcpy(r->thumb_name, fn, nlen);
        r->thumb_name[nlen] = 0;
        if (!thumb_name_ok(r->thumb_name)) strlcpy(r->thumb_name, "hqdefault", sizeof r->thumb_name);
        r->kind = YT_ROUTE_THUMBNAIL;
        return 1;
    }
    if (!str_ieq(host, "gdata.youtube.com")) return 0;

    if (!strcmp(path, "/schemas/2007/categories.cat")) {
        r->kind = YT_ROUTE_CATEGORIES;
        return 1;
    }
    if (!strncmp(path, "/feeds/api/standardfeeds/", 25)) {
        const char *rest = path + 25;
        const char *sl = strchr(rest, '/');
        if (sl && (sl - rest) == 2 && rest[0] >= 'A' && rest[0] <= 'Z' && rest[1] >= 'A' && rest[1] <= 'Z') {
            r->country[0] = rest[0]; r->country[1] = rest[1]; r->country[2] = 0;
            rest = sl + 1;
        }
        if (!slug_ok(rest, sizeof r->feed - 1)) return 0;
        strlcpy(r->feed, rest, sizeof r->feed);
        split_standardfeed_category(r);
        r->kind = YT_ROUTE_STANDARDFEED;
        return 1;
    }
    if (!strcmp(path, "/feeds/api/videos/batch")) {
        r->kind = YT_ROUTE_BATCH;
        return 1;
    }
    if (!strncmp(path, "/feeds/api/videos/-/", 20)) {
        const char *cat = path + 20;
        if (!slug_ok(cat, sizeof r->category - 1)) return 0;
        strlcpy(r->category, cat, sizeof r->category);
        r->kind = YT_ROUTE_CATEGORY_FEED;
        return 1;
    }
    if (!strcmp(path, "/feeds/api/videos") || !strcmp(path, "/feeds/api/videos/")) {
        if (query_param_from_str(query, "q", r->query, sizeof r->query) && r->query[0]) {
            r->kind = YT_ROUTE_SEARCH;
        } else if (query_param_from_str(query, "category", r->category, sizeof r->category) &&
                   slug_ok(r->category, sizeof r->category - 1)) {
            r->kind = YT_ROUTE_CATEGORY_FEED;
        } else {
            r->kind = YT_ROUTE_RECENT;
        }
        return 1;
    }
    if (!strncmp(path, "/feeds/api/videos/", 18)) {
        const char *rest = path + 18;
        const char *sl = strchr(rest, '/');
        size_t idlen = sl ? (size_t)(sl - rest) : strlen(rest);
        if (idlen >= sizeof r->video_id) return 0;
        memcpy(r->video_id, rest, idlen);
        r->video_id[idlen] = 0;
        if (!vid_ok(r->video_id)) return 0;
        if (!sl || !sl[1]) { r->kind = YT_ROUTE_VIDEO; return 1; }
        if (!strcmp(sl, "/related")) { r->kind = YT_ROUTE_RELATED; return 1; }
        if (!strcmp(sl, "/comments")) { r->kind = YT_ROUTE_COMMENTS; return 1; }
        return 0;
    }
    if (!strncmp(path, "/feeds/api/users/", 17)) {
        const char *rest = path + 17;
        const char *sl = strchr(rest, '/');
        if (!sl || strcmp(sl, "/uploads") != 0) return 0;
        size_t alen = (size_t)(sl - rest);
        if (alen == 0 || alen >= sizeof r->author) return 0;
        memcpy(r->author, rest, alen);
        r->author[alen] = 0;
        if (!slug_ok(r->author, sizeof r->author - 1)) return 0;
        r->kind = YT_ROUTE_USER_UPLOADS;
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- H.264/AAC MP4 & HLS stream selection */
typedef struct {
    char hd_url[1024];      /* yt:format="8" (720p H.264/AAC MP4 or HLS) */
    char sd_url[1024];      /* yt:format="3","9","2" (360p H.264/AAC MP4 or HLS) */
    char hd_mime[64];
    char sd_mime[64];
} yt_streams_t;

static int extract_vid(const void *obj, char out[32]) {
    out[0] = 0;
    if (jstr(jget(obj, "videoId"), out, 32) && vid_ok(out)) return 1;
    char url[256];
    if (jstr(jget(obj, "url"), url, sizeof url)) {
        const char *v = strstr(url, "v=");
        if (v) {
            v += 2;
            const char *end = strchr(v, '&');
            size_t len = end ? (size_t)(end - v) : strlen(v);
            if (len < 32) {
                memcpy(out, v, len);
                out[len] = 0;
                if (vid_ok(out)) return 1;
            }
        }
    }
    out[0] = 0;
    return 0;
}

/* Reject codecs/containers incompatible with iOS 6 AVFoundation/MediaPlayer H.264/AAC decoder */
static int codec_ios6_incompatible(const char *type_or_codec) {
    if (!type_or_codec || !*type_or_codec) return 0;
    return str_icontains(type_or_codec, "vp8") ||
           str_icontains(type_or_codec, "vp9") ||
           str_icontains(type_or_codec, "vp09") ||
           str_icontains(type_or_codec, "av01") ||
           str_icontains(type_or_codec, "hev1") ||
           str_icontains(type_or_codec, "hvc1") ||
           str_icontains(type_or_codec, "webm") ||
           str_icontains(type_or_codec, "opus") ||
           str_icontains(type_or_codec, "vorbis");
}

static void select_h264_streams(const void *vobj, const char *vid, const char *base,
                                yt_mode_t mode, int proxy_streams, yt_streams_t *st) {
    memset(st, 0, sizeof *st);
    strlcpy(st->hd_mime, "video/mp4", sizeof st->hd_mime);
    strlcpy(st->sd_mime, "video/mp4", sizeof st->sd_mime);

    int is_live = 0;
    if (!jbool(jget(vobj, "liveNow"), &is_live)) jbool(jget(vobj, "isLive"), &is_live);

    /* Live streams: prefer HLS (application/x-mpegURL) directly for iOS 6 AVFoundation */
    char hls[1024] = { 0 };
    int has_hls = (jstr(jget(vobj, "hlsUrl"), hls, sizeof hls) ||
                   jstr(jget(vobj, "hls"), hls, sizeof hls)) && http_url_ok(hls);
    if (is_live && has_hls) {
        strlcpy(st->hd_url, hls, sizeof st->hd_url);
        strlcpy(st->sd_url, hls, sizeof st->sd_url);
        strlcpy(st->hd_mime, "application/x-mpegURL", sizeof st->hd_mime);
        strlcpy(st->sd_mime, "application/x-mpegURL", sizeof st->sd_mime);
        return;
    }

    char any_mp4[1024] = { 0 };

    /* 1. Invidious formatStreams[] (muxed progressive H.264+AAC MP4) */
    const void *fs = jget(vobj, "formatStreams");
    for (CFIndex i = 0; i < jcount(fs); i++) {
        const void *s = jidx(fs, i);
        char url[1024], itag[16], type[128], cont[32], res[32], enc[64];
        if (!jstr(jget(s, "url"), url, sizeof url) || !http_url_ok(url)) continue;
        jstr(jget(s, "itag"), itag, sizeof itag);
        jstr(jget(s, "type"), type, sizeof type);
        jstr(jget(s, "container"), cont, sizeof cont);
        jstr(jget(s, "resolution"), res, sizeof res);
        jstr(jget(s, "encoding"), enc, sizeof enc);
        int is_mp4 = str_ieq(cont, "mp4") || str_icontains(type, "video/mp4");
        if (!is_mp4) continue;
        if (codec_ios6_incompatible(type) || codec_ios6_incompatible(enc)) continue;
        if (!any_mp4[0]) strlcpy(any_mp4, url, sizeof any_mp4);
        if (!strcmp(itag, "22") || str_icontains(res, "720")) {
            if (!st->hd_url[0]) strlcpy(st->hd_url, url, sizeof st->hd_url);
        } else if (!strcmp(itag, "18") || str_icontains(res, "360")) {
            if (!st->sd_url[0]) strlcpy(st->sd_url, url, sizeof st->sd_url);
        }
    }

    /* 2. Piped videoStreams[] (filter videoOnly == false, video/mp4, H.264/AAC only) */
    const void *vs = jget(vobj, "videoStreams");
    for (CFIndex i = 0; i < jcount(vs); i++) {
        const void *s = jidx(vs, i);
        char url[1024], mime[128], qual[32], fmt[32], codec[64];
        int v_only = 0;
        if (!jstr(jget(s, "url"), url, sizeof url) || !http_url_ok(url)) continue;
        if (jbool(jget(s, "videoOnly"), &v_only) && v_only) continue;
        jstr(jget(s, "mimeType"), mime, sizeof mime);
        jstr(jget(s, "format"), fmt, sizeof fmt);
        jstr(jget(s, "quality"), qual, sizeof qual);
        jstr(jget(s, "codec"), codec, sizeof codec);
        if (!str_icontains(mime, "video/mp4") && !str_ieq(fmt, "MPEG_4")) continue;
        if (codec_ios6_incompatible(mime) || codec_ios6_incompatible(codec)) continue;
        if (!any_mp4[0]) strlcpy(any_mp4, url, sizeof any_mp4);
        if (str_icontains(qual, "720")) {
            if (!st->hd_url[0]) strlcpy(st->hd_url, url, sizeof st->hd_url);
        } else if (str_icontains(qual, "360")) {
            if (!st->sd_url[0]) strlcpy(st->sd_url, url, sizeof st->sd_url);
        }
    }

    /* 3. Fallback chain: any_mp4 -> HLS -> Invidious /latest_version itag=18 (reliable H.264/AAC) */
    if (!st->sd_url[0] && any_mp4[0]) strlcpy(st->sd_url, any_mp4, sizeof st->sd_url);
    if (!st->sd_url[0] && st->hd_url[0]) strlcpy(st->sd_url, st->hd_url, sizeof st->sd_url);
    if (!st->sd_url[0] && has_hls) {
        strlcpy(st->sd_url, hls, sizeof st->sd_url);
        strlcpy(st->sd_mime, "application/x-mpegURL", sizeof st->sd_mime);
        if (!st->hd_url[0]) {
            strlcpy(st->hd_url, hls, sizeof st->hd_url);
            strlcpy(st->hd_mime, "application/x-mpegURL", sizeof st->hd_mime);
        }
    }
    if (!st->sd_url[0] && mode == YT_MODE_INVIDIOUS && vid && vid[0] && base && base[0]) {
        sfmt(st->sd_url, sizeof st->sd_url, "%s/latest_version?id=%s&itag=18%s",
             base, vid, proxy_streams ? "&local=true" : "");
    }
    if (!st->hd_url[0]) {
        strlcpy(st->hd_url, st->sd_url, sizeof st->hd_url);
        strlcpy(st->hd_mime, st->sd_mime, sizeof st->hd_mime);
    }
}

/* ---------------------------------------------------------------- thumbnail rewriting & validation */
static void select_jpeg_thumbnails(const void *vobj, const char *vid, const char *base,
                                   int proxy_thumbs, char hq_out[512], char def_out[512]) {
    if (proxy_thumbs) {
        /* Canonical ytimg JPEG URLs intercepted by SkeuSEYouTubeProtocol for backend rotation + JPEG validation */
        sfmt(hq_out, 512, "http://i.ytimg.com/vi/%s/hqdefault.jpg", vid);
        sfmt(def_out, 512, "http://i.ytimg.com/vi/%s/default.jpg", vid);
        return;
    }
    sfmt(hq_out, 512, "https://i.ytimg.com/vi/%s/hqdefault.jpg", vid);
    sfmt(def_out, 512, "https://i.ytimg.com/vi/%s/default.jpg", vid);

    const void *thumbs = jget(vobj, "videoThumbnails");
    for (CFIndex i = 0; i < jcount(thumbs); i++) {
        char tu[512];
        if (!jstr(jget(jidx(thumbs, i), "url"), tu, sizeof tu)) continue;
        /* Never emit WebP thumbnails: iOS 6 ImageIO only decodes JPEG/PNG */
        if (str_icontains(tu, ".webp") || str_icontains(tu, "/vi_webp/")) continue;
        char full[512];
        if (tu[0] == '/' && base && base[0]) {
            if (!sfmt(full, sizeof full, "%s%s", base, tu)) continue;
        } else if (http_url_ok(tu)) {
            strlcpy(full, tu, sizeof full);
        } else {
            continue;
        }
        if (strstr(full, "hqdefault.jpg")) strlcpy(hq_out, full, 512);
        else if (strstr(full, "/default.jpg")) strlcpy(def_out, full, 512);
    }
}

/* Validate JPEG (FF D8 FF) or PNG (89 50 4E 47) magic bytes; reject HTML / WebP / empty */
static int image_bytes_ios6_ok(const unsigned char *p, size_t n) {
    if (!p || n < 16) return 0;
    if (p[0] == 0xff && p[1] == 0xd8 && p[2] == 0xff) return 1; /* JPEG */
    if (p[0] == 0x89 && p[1] == 0x50 && p[2] == 0x4e && p[3] == 0x47) return 1; /* PNG */
    return 0;
}

static void emit_fallback_jpeg(buf_t *out) {
    out->ctype = YT_CT_JPEG;
    bput_bytes(out, k_fallback_jpeg, sizeof k_fallback_jpeg);
    unsigned char eoi = 0xd9;
    bput_bytes(out, &eoi, 1);
}

/* ---------------------------------------------------------------- GData v2 Atom XML synthesis */
static void emit_feed_open(buf_t *o, int total, int start_index, int items_per_page) {
    o->ctype = YT_CT_ATOM_XML;
    bput(o, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<feed xmlns=\"http://www.w3.org/2005/Atom\""
            " xmlns:media=\"http://search.yahoo.com/mrss/\""
            " xmlns:openSearch=\"http://a9.com/-/spec/opensearch/1.1/\""
            " xmlns:gd=\"http://schemas.google.com/g/2005\""
            " xmlns:yt=\"http://gdata.youtube.com/schemas/2007\""
            " xmlns:batch=\"http://schemas.google.com/gdata/batch\">"
            "<link rel=\"http://schemas.google.com/g/2005#batch\" href=\"http://gdata.youtube.com/feeds/api/videos/batch\"/>"
            "<openSearch:totalResults>%d</openSearch:totalResults>"
            "<openSearch:startIndex>%d</openSearch:startIndex>"
            "<openSearch:itemsPerPage>%d</openSearch:itemsPerPage>",
         total, start_index, items_per_page);
}

static int emit_empty_feed(buf_t *o, int start_index, int max_results) {
    emit_feed_open(o, 0, start_index, max_results);
    bput(o, "</feed>");
    return !o->bad;
}

static int emit_video_entry(buf_t *o, const void *vobj, const char *base, yt_mode_t mode,
                            int proxy_thumbs, int proxy_streams, int standalone, int is_batch) {
    char vid[32], title[512], author[256], desc[2048], cat[128], thumb_hq[512], thumb_def[512], iso[32];
    if (!extract_vid(vobj, vid)) return 0;

    if (!jstr(jget(vobj, "title"), title, sizeof title) || !title[0]) strlcpy(title, vid, sizeof title);
    if (!jstr(jget(vobj, "author"), author, sizeof author) &&
        !jstr(jget(vobj, "uploaderName"), author, sizeof author))
        strlcpy(author, "YouTube", sizeof author);
    if (!jstr(jget(vobj, "description"), desc, sizeof desc) &&
        !jstr(jget(vobj, "shortDescription"), desc, sizeof desc))
        desc[0] = 0;
    if (!jstr(jget(vobj, "genre"), cat, sizeof cat) &&
        !jstr(jget(vobj, "category"), cat, sizeof cat))
        strlcpy(cat, "Entertainment", sizeof cat);

    double dur = 0, views = 0, likes = 0, dislikes = 0, pub = 0;
    if (!jnum(jget(vobj, "lengthSeconds"), &dur)) jnum(jget(vobj, "duration"), &dur);
    if (dur < 0) dur = 0;
    if (!jnum(jget(vobj, "viewCount"), &views)) jnum(jget(vobj, "views"), &views);
    if (views < 0) views = 0;
    if (!jnum(jget(vobj, "likeCount"), &likes)) jnum(jget(vobj, "likes"), &likes);
    if (likes < 0) likes = 0;
    if (!jnum(jget(vobj, "dislikeCount"), &dislikes)) jnum(jget(vobj, "dislikes"), &dislikes);
    if (dislikes < 0) dislikes = 0;
    if (jnum(jget(vobj, "published"), &pub) && pub > 0) {
        fmt_iso8601(pub, iso);
    } else if (jnum(jget(vobj, "uploaded"), &pub) && pub > 0) {
        fmt_iso8601(pub > 1e11 ? pub / 1000.0 : pub, iso);
    } else {
        strlcpy(iso, "2026-01-01T00:00:00.000Z", sizeof iso);
    }

    select_jpeg_thumbnails(vobj, vid, base, proxy_thumbs, thumb_hq, thumb_def);

    yt_streams_t st;
    select_h264_streams(vobj, vid, base, mode, proxy_streams, &st);

    if (standalone) {
        o->ctype = YT_CT_ATOM_XML;
        bput(o, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                "<entry xmlns=\"http://www.w3.org/2005/Atom\""
                " xmlns:media=\"http://search.yahoo.com/mrss/\""
                " xmlns:gd=\"http://schemas.google.com/g/2005\""
                " xmlns:yt=\"http://gdata.youtube.com/schemas/2007\">");
    } else {
        bput(o, "<entry>");
    }
    if (is_batch) bput(o, "<batch:status code=\"200\" reason=\"Success\"/>");
    bput(o, "<id>http://gdata.youtube.com/feeds/api/videos/%s</id>"
            "<published>%s</published><updated>%s</updated><title type=\"text\">",
         vid, iso, iso);
    bput_xml(o, title);
    bput(o, "</title><author><name>");
    bput_xml(o, author);
    bput(o, "</name></author>"
            "<yt:statistics viewCount=\"%.0f\"/>"
            "<yt:rating numLikes=\"%.0f\" numDislikes=\"%.0f\"/>"
            "<gd:comments><gd:feedLink href=\"http://gdata.youtube.com/feeds/api/videos/%s/comments\"/></gd:comments>"
            "<media:group>"
            "<yt:videoid>%s</yt:videoid>"
            "<media:credit role=\"uploader\">",
         views, likes, dislikes, vid, vid);
    bput_xml(o, author);
    bput(o, "</media:credit><media:category scheme=\"http://gdata.youtube.com/schemas/2007/categories.cat\" label=\"");
    bput_xml(o, cat);
    bput(o, "\">");
    bput_xml(o, cat);
    bput(o, "</media:category>");
    const void *kws = jget(vobj, "keywords");
    if (jcount(kws) > 0) {
        bput(o, "<media:keywords>");
        int kw_emitted = 0;
        for (CFIndex ki = 0; ki < jcount(kws) && kw_emitted < 12; ki++) {
            char kw[96];
            if (!jstr(jidx(kws, ki), kw, sizeof kw) || !kw[0]) continue;
            if (kw_emitted++) bput(o, ", ");
            bput_xml(o, kw);
        }
        bput(o, "</media:keywords>");
    }
    bput(o, "<media:description type=\"plain\">");
    bput_xml(o, desc);
    bput(o, "</media:description>"
            "<media:player url=\"https://www.youtube.com/watch?v=%s\"/>"
            "<media:thumbnail url=\"",
         vid);
    bput_xml(o, thumb_hq);
    bput(o, "\" height=\"360\" width=\"480\"/>"
            "<media:thumbnail url=\"");
    bput_xml(o, thumb_def);
    bput(o, "\" height=\"90\" width=\"120\"/>");

    if (st.hd_url[0]) {
        bput(o, "<media:content url=\""); bput_xml(o, st.hd_url);
        bput(o, "\" type=\"%s\" duration=\"%.0f\" yt:format=\"8\"/>", st.hd_mime, dur);
    }
    if (st.sd_url[0]) {
        static const int fmts[3] = { 3, 9, 2 };
        for (int k = 0; k < 3; k++) {
            bput(o, "<media:content url=\""); bput_xml(o, st.sd_url);
            bput(o, "\" type=\"%s\" duration=\"%.0f\" yt:format=\"%d\"/>", st.sd_mime, dur, fmts[k]);
        }
    }
    bput(o, "</media:group></entry>");
    return 1;
}

static int emit_video_list(buf_t *o, const void *arr, const char *base, yt_mode_t mode,
                           int proxy_thumbs, int proxy_streams, int start_index,
                           int max_results, int slice_offset) {
    if (!arr || CFGetTypeID(arr) != C.ArrType()) return 0;
    CFIndex total = C.ArrCount(arr);
    buf_t entries = { 0 };
    int matched = 0, emitted = 0;
    for (CFIndex i = 0; i < total; i++) {
        const void *item = jidx(arr, i);
        char t[32];
        if (jstr(jget(item, "type"), t, sizeof t) && t[0] &&
            !str_ieq(t, "video") && !str_ieq(t, "stream"))
            continue;
        if (matched < slice_offset) { matched++; continue; }
        if (emitted < max_results) {
            if (emit_video_entry(&entries, item, base, mode, proxy_thumbs, proxy_streams, 0, 0)) {
                emitted++;
                matched++;
            }
        } else {
            matched++;
        }
    }
    emit_feed_open(o, matched, start_index, max_results);
    if (entries.p) bput(o, "%s", entries.p);
    bput(o, "</feed>");
    free(entries.p);
    return !entries.bad && !o->bad;
}

static int emit_comments(buf_t *o, const char *vid, const void *j,
                         int start_index, int max_results, int slice_offset) {
    const void *arr = jget(j, "comments");
    if (!arr || CFGetTypeID(arr) != C.ArrType()) arr = j;
    if (!arr || CFGetTypeID(arr) != C.ArrType()) return 0;
    buf_t entries = { 0 };
    int matched = 0, emitted = 0;
    for (CFIndex i = 0; i < C.ArrCount(arr); i++) {
        const void *c = jidx(arr, i);
        char author[256], body[1024], iso[32];
        if (!jstr(jget(c, "content"), body, sizeof body) &&
            !jstr(jget(c, "commentText"), body, sizeof body))
            continue;
        if (matched < slice_offset) { matched++; continue; }
        matched++;
        if (emitted >= max_results) continue;
        if (!jstr(jget(c, "author"), author, sizeof author) &&
            !jstr(jget(c, "commentorName"), author, sizeof author))
            strlcpy(author, "Anonymous", sizeof author);
        double pub = 0;
        if (jnum(jget(c, "published"), &pub) && pub > 0) fmt_iso8601(pub, iso);
        else strlcpy(iso, "2026-01-01T00:00:00.000Z", sizeof iso);
        bput(&entries, "<entry><published>%s</published><content type=\"text\">", iso);
        bput_xml(&entries, body);
        bput(&entries, "</content><author><name>");
        bput_xml(&entries, author);
        bput(&entries, "</name></author></entry>");
        emitted++;
    }
    emit_feed_open(o, matched, start_index, max_results);
    if (vid && vid[0] && matched > slice_offset + emitted) {
        bput(o, "<link rel=\"next\" href=\"http://gdata.youtube.com/feeds/api/videos/%s/comments?start-index=%d&amp;max-results=%d\"/>",
             vid, start_index + emitted, max_results);
    }
    if (entries.p) bput(o, "%s", entries.p);
    bput(o, "</feed>");
    free(entries.p);
    return !entries.bad && !o->bad;
}

static int emit_suggestions(buf_t *o, const char *q, const void *j) {
    o->ctype = YT_CT_JSON;
    const void *arr = (j && CFGetTypeID(j) == C.DictType()) ? jget(j, "suggestions") : j;
    bput(o, "[");
    bput_json_str(o, q ? q : "");
    bput(o, ",[");
    int n = 0;
    for (CFIndex i = 0; i < jcount(arr) && n < 10; i++) {
        char s[256];
        if (!jstr(jidx(arr, i), s, sizeof s) || !s[0]) continue;
        if (n++) bput(o, ",");
        bput_json_str(o, s);
    }
    bput(o, "]]");
    return !o->bad;
}

static int emit_categories(buf_t *o) {
    static const struct { const char *term, *label; } cats[] = {
        { "Film", "Film & Animation" }, { "Autos", "Autos & Vehicles" },
        { "Music", "Music" }, { "Animals", "Pets & Animals" },
        { "Sports", "Sports" }, { "Games", "Gaming" },
        { "Comedy", "Comedy" }, { "Entertainment", "Entertainment" },
        { "News", "News & Politics" }, { "Howto", "Howto & Style" },
        { "Education", "Education" }, { "Tech", "Science & Technology" },
    };
    o->ctype = YT_CT_ATOM_XML;
    bput(o, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<app:categories xmlns:app=\"http://www.w3.org/2007/app\""
            " xmlns:atom=\"http://www.w3.org/2005/Atom\""
            " xmlns:yt=\"http://gdata.youtube.com/schemas/2007\""
            " fixed=\"yes\" scheme=\"http://gdata.youtube.com/schemas/2007/categories.cat\">");
    for (unsigned i = 0; i < sizeof cats / sizeof *cats; i++) {
        bput(o, "<atom:category term=\"%s\" label=\"", cats[i].term);
        bput_xml(o, cats[i].label);
        bput(o, "\"><yt:assignable/></atom:category>");
    }
    bput(o, "</app:categories>");
    return !o->bad;
}

/* Map GData category term to Invidious /api/v1/trending?type=... when supported, else NULL */
static const char *invidious_trending_type(const char *cat) {
    if (!cat || !*cat) return NULL;
    if (str_ieq(cat, "Music")) return "Music";
    if (str_ieq(cat, "Games") || str_ieq(cat, "Gaming")) return "Gaming";
    if (str_ieq(cat, "News")) return "News";
    if (str_ieq(cat, "Film") || str_ieq(cat, "Movies")) return "Movies";
    return NULL;
}

static const char *invidious_sort_by(const char *orderby) {
    if (str_ieq(orderby, "published")) return "upload_date";
    if (str_ieq(orderby, "viewCount")) return "view_count";
    if (str_ieq(orderby, "rating")) return "rating";
    return "relevance";
}

/* ---------------------------------------------------------------- main dispatcher */
static int yt_handle_request(const char *host, const char *path, const char *query,
                             const char *body, buf_t *out) {
    yt_route_t r;
    if (!yt_parse_route(host, path, query, &r)) return 0;

    if (r.kind == YT_ROUTE_APPLELOGIN1) {
        out->ctype = YT_CT_TEXT;
        bput(out, "r2=skeuse0000000000\nhmackr2=skeuse0000000000\n");
        return !out->bad;
    }
    if (r.kind == YT_ROUTE_APPLELOGIN2) {
        out->ctype = YT_CT_TEXT;
        bput(out, "Auth=skeuse_device_token\n");
        return !out->bad;
    }
    if (r.kind == YT_ROUTE_CATEGORIES) {
        return emit_categories(out);
    }

    yt_cfg_snap_t cfg;
    yt_snapshot_cfg(&cfg);

    /* Thumbnail proxy/rewriter: fetch JPEG via backend pool rotation -> direct i.ytimg.com -> embedded JPEG */
    if (r.kind == YT_ROUTE_THUMBNAIL) {
        out->ctype = YT_CT_JPEG;
        char url[512];
        int tries = cfg.count < MAX_ROTATE ? cfg.count : MAX_ROTATE;
        if (cfg.mode == YT_MODE_INVIDIOUS) {
            for (int t = 0; t < tries; t++) {
                int idx = (cfg.start_idx + t) % cfg.count;
                if (!sfmt(url, sizeof url, "%s/vi/%s/%s.jpg", cfg.bases[idx], r.video_id, r.thumb_name)) continue;
                buf_t tmp = { 0 };
                if (YT_FETCH_RAW(url, &tmp) && image_bytes_ios6_ok((const unsigned char *)tmp.p, tmp.n)) {
                    bput_bytes(out, tmp.p, tmp.n);
                    free(tmp.p);
                    if (idx != cfg.start_idx) yt_mark_active_idx(idx);
                    return !out->bad;
                }
                free(tmp.p);
            }
        }
        /* Direct HTTPS fallback to i.ytimg.com (sends only video ID, no cookies/headers) */
        if (sfmt(url, sizeof url, "https://i.ytimg.com/vi/%s/%s.jpg", r.video_id, r.thumb_name)) {
            buf_t tmp = { 0 };
            if (YT_FETCH_RAW(url, &tmp) && image_bytes_ios6_ok((const unsigned char *)tmp.p, tmp.n)) {
                bput_bytes(out, tmp.p, tmp.n);
                free(tmp.p);
                return !out->bad;
            }
            free(tmp.p);
        }
        emit_fallback_jpeg(out);
        return !out->bad;
    }

    /* TubeRepair raw GData passthrough mode (with instance rotation) */
    if (cfg.mode == YT_MODE_TUBEREPAIR && str_ieq(host, "gdata.youtube.com")) {
        out->ctype = YT_CT_ATOM_XML;
        int tries = cfg.count < MAX_ROTATE ? cfg.count : MAX_ROTATE;
        for (int t = 0; t < tries; t++) {
            int idx = (cfg.start_idx + t) % cfg.count;
            char url[1024];
            if (query && query[0]) {
                if (!sfmt(url, sizeof url, "%s%s?%s", cfg.bases[idx], path, query)) continue;
            } else {
                if (!sfmt(url, sizeof url, "%s%s", cfg.bases[idx], path)) continue;
            }
            if (YT_FETCH_RAW(url, out)) {
                if (idx != cfg.start_idx) yt_mark_active_idx(idx);
                return !out->bad;
            }
        }
        return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
    }

    char ep[768], esc[512], used_base[256];
    strlcpy(used_base, cfg.bases[cfg.start_idx], sizeof used_base);
    int page = (r.start_index - 1) / (r.max_results > 0 ? r.max_results : 20) + 1;
    if (page < 1) page = 1;
    int slice_off = r.start_index > 1 ? r.start_index - 1 : 0;

    switch (r.kind) {
    case YT_ROUTE_STANDARDFEED:
    case YT_ROUTE_CATEGORY_FEED:
    case YT_ROUTE_RECENT: {
        int server_paginated = 0;
        if (r.category[0]) {
            const char *ttype = (cfg.mode == YT_MODE_INVIDIOUS) ? invidious_trending_type(r.category) : NULL;
            if (ttype) {
                if (!sfmt(ep, sizeof ep, "/api/v1/trending?region=%s&type=%s", r.country, ttype)) return 0;
            } else {
                url_escape(r.category, esc, sizeof esc);
                if (cfg.mode == YT_MODE_PIPED) {
                    if (!sfmt(ep, sizeof ep, "/search?q=%s&filter=videos", esc)) return 0;
                } else {
                    if (!sfmt(ep, sizeof ep, "/api/v1/search?q=%s&type=video&sort_by=view_count&page=%d", esc, page)) return 0;
                    server_paginated = 1;
                }
            }
        } else if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/trending?region=%s", r.country)) return 0;
        } else if (str_ieq(r.feed, "most_viewed") || str_ieq(r.feed, "most_popular")) {
            if (!sfmt(ep, sizeof ep, "/api/v1/popular")) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/trending?region=%s", r.country)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j) return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
        const void *arr = (CFGetTypeID(j) == C.DictType()) ? jget(j, "items") : j;
        int ok = emit_video_list(out, arr, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams,
                                 r.start_index, r.max_results, server_paginated ? 0 : slice_off);
        CFRelease(j);
        if (!ok && cfg.graceful_empty) return emit_empty_feed(out, r.start_index, r.max_results);
        return ok;
    }
    case YT_ROUTE_SEARCH: {
        url_escape(r.query, esc, sizeof esc);
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/search?q=%s&filter=videos", esc)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/search?q=%s&type=video&sort_by=%s&page=%d",
                      esc, invidious_sort_by(r.orderby), page)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j) return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
        const void *arr = (CFGetTypeID(j) == C.DictType()) ? jget(j, "items") : j;
        int ok = emit_video_list(out, arr, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams,
                                 r.start_index, r.max_results, cfg.mode == YT_MODE_PIPED ? slice_off : 0);
        CFRelease(j);
        if (!ok && cfg.graceful_empty) return emit_empty_feed(out, r.start_index, r.max_results);
        return ok;
    }
    case YT_ROUTE_VIDEO: {
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/streams/%s", r.video_id)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/videos/%s", r.video_id)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j || CFGetTypeID(j) != C.DictType()) { if (j) CFRelease(j); return 0; }
        int ok = emit_video_entry(out, j, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams, 1, 0);
        if (!ok) {
            CFMutableDictionaryRef copy = C.MDictCopy(NULL, 0, (CFDictionaryRef)j);
            CFStringRef k = C.StrCreate(NULL, "videoId", kCFStringEncodingUTF8);
            CFStringRef v = C.StrCreate(NULL, r.video_id, kCFStringEncodingUTF8);
            if (copy && k && v) {
                C.DictSet(copy, k, v);
                ok = emit_video_entry(out, copy, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams, 1, 0);
            }
            if (k) CFRelease(k);
            if (v) CFRelease(v);
            if (copy) CFRelease(copy);
        }
        CFRelease(j);
        return ok && !out->bad;
    }
    case YT_ROUTE_RELATED: {
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/streams/%s", r.video_id)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/videos/%s", r.video_id)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j || CFGetTypeID(j) != C.DictType()) {
            if (j) CFRelease(j);
            return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
        }
        const void *rel = jget(j, "recommendedVideos");
        if (!rel) rel = jget(j, "relatedStreams");
        int ok = emit_video_list(out, rel, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams,
                                 r.start_index, r.max_results, slice_off);
        CFRelease(j);
        if (!ok && cfg.graceful_empty) return emit_empty_feed(out, r.start_index, r.max_results);
        return ok;
    }
    case YT_ROUTE_COMMENTS: {
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/comments/%s", r.video_id)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/comments/%s", r.video_id)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j) return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
        int ok = emit_comments(out, r.video_id, j, r.start_index, r.max_results, slice_off);
        CFRelease(j);
        if (!ok && cfg.graceful_empty) return emit_empty_feed(out, r.start_index, r.max_results);
        return ok;
    }
    case YT_ROUTE_USER_UPLOADS: {
        url_escape(r.author, esc, sizeof esc);
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/channel/%s", esc)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/channels/%s/videos", esc)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j) return cfg.graceful_empty ? emit_empty_feed(out, r.start_index, r.max_results) : 0;
        const void *arr = (CFGetTypeID(j) == C.DictType()) ? jget(j, "videos") : j;
        if (!arr && CFGetTypeID(j) == C.DictType()) arr = jget(j, "relatedStreams");
        int ok = emit_video_list(out, arr, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams,
                                 r.start_index, r.max_results, slice_off);
        CFRelease(j);
        if (!ok && cfg.graceful_empty) return emit_empty_feed(out, r.start_index, r.max_results);
        return ok;
    }
    case YT_ROUTE_BATCH: {
        buf_t entries = { 0 };
        int got = 0;
        const char *p = body ? body : "";
        while (got < MAX_BATCH_IDS) {
            const char *m = strstr(p, "/feeds/api/videos/");
            if (!m) break;
            m += 18;
            const char *e = strchr(m, '<');
            if (!e) break;
            size_t idlen = (size_t)(e - m);
            p = e + 1;
            if (idlen < 6 || idlen >= 32) continue;
            char vid[32];
            memcpy(vid, m, idlen);
            vid[idlen] = 0;
            if (!vid_ok(vid)) continue;
            if (cfg.mode == YT_MODE_PIPED) {
                if (!sfmt(ep, sizeof ep, "/streams/%s", vid)) continue;
            } else {
                if (!sfmt(ep, sizeof ep, "/api/v1/videos/%s", vid)) continue;
            }
            CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
            if (!j || CFGetTypeID(j) != C.DictType()) { if (j) CFRelease(j); continue; }
            if (emit_video_entry(&entries, j, used_base, cfg.mode, cfg.proxy_thumbs, cfg.proxy_streams, 0, 1)) got++;
            CFRelease(j);
        }
        emit_feed_open(out, got, 1, got > 0 ? got : 1);
        if (entries.p) bput(out, "%s", entries.p);
        bput(out, "</feed>");
        free(entries.p);
        return !entries.bad && !out->bad;
    }
    case YT_ROUTE_SUGGESTIONS: {
        url_escape(r.query, esc, sizeof esc);
        if (cfg.mode == YT_MODE_PIPED) {
            if (!sfmt(ep, sizeof ep, "/suggestions?query=%s", esc)) return 0;
        } else {
            if (!sfmt(ep, sizeof ep, "/api/v1/search/suggestions?q=%s", esc)) return 0;
        }
        CFTypeRef j = yt_fetch_json_rotating(&cfg, ep, used_base);
        if (!j) return cfg.graceful_empty ? emit_suggestions(out, r.query, NULL) : 0;
        int ok = emit_suggestions(out, r.query, j);
        CFRelease(j);
        return ok;
    }
    default:
        return 0;
    }
}

/* ---------------------------------------------------------------- NSURLProtocol plumbing */
static int np_url_is(id request, CFStringRef host, CFStringRef path) {
    id url = request ? MSG0(id, request, "URL") : NULL;
    if (!url) return 0;
    CFStringRef h = C.URLHost(url), p = h ? C.URLPath(url, 1) : NULL;
    int ok = h && p && C.StrCmp(h, host, kCFCompareCaseInsensitive) == kCFCompareEqualTo &&
             C.StrCmp(p, path, 0) == kCFCompareEqualTo;
    if (h) CFRelease(h);
    if (p) CFRelease(p);
    return ok;
}

static char *np_body(id request, size_t max) {
    id d = request ? MSG0(id, request, "HTTPBody") : NULL;
    if (!d || CFGetTypeID(d) != C.DataType()) return NULL;
    CFIndex n = C.DataLen(d);
    if (n <= 0 || (size_t)n > max) return NULL;
    char *s = malloc((size_t)n + 1);
    if (!s) return NULL;
    memcpy(s, C.DataPtr(d), (size_t)n);
    s[n] = 0;
    return s;
}

static int np_match(id request) {
    if (np_url_is(request, S_GOOGLE, S_LOGIN1) || np_url_is(request, S_GOOGLE, S_LOGIN2)) return 1;
    id url = request ? MSG0(id, request, "URL") : NULL;
    if (!url) return 0;
    CFStringRef h = C.URLHost(url);
    if (!h) return 0;
    int ok = (C.StrCmp(h, S_GDATA, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
             (C.StrCmp(h, S_SUGGEST, kCFCompareCaseInsensitive) == kCFCompareEqualTo);
    if (!ok) {
        pthread_mutex_lock(&g_mtx);
        int pt = g_proxy_thumbs;
        pthread_mutex_unlock(&g_mtx);
        if (pt) {
            ok = (C.StrCmp(h, S_YTIMG, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
                 (C.StrCmp(h, S_YTIMG1, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
                 (C.StrCmp(h, S_YTIMG2, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
                 (C.StrCmp(h, S_YTIMG3, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
                 (C.StrCmp(h, S_YTIMG4, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
                 (C.StrCmp(h, S_IMGYT, kCFCompareCaseInsensitive) == kCFCompareEqualTo);
        }
    }
    CFRelease(h);
    return ok;
}

static char *np_extract(id request) {
    id url = request ? MSG0(id, request, "URL") : NULL;
    if (!url) return NULL;
    CFStringRef hs = C.URLHost(url), ps = C.URLPath(url, 1), qs = C.URLQuery(url, NULL);
    char host[128] = { 0 }, path[512] = { 0 }, query[2048] = { 0 };
    if (hs) { C.StrGetC(hs, host, sizeof host, kCFStringEncodingUTF8); CFRelease(hs); }
    if (ps) { C.StrGetC(ps, path, sizeof path, kCFStringEncodingUTF8); CFRelease(ps); }
    if (qs) { C.StrGetC(qs, query, sizeof query, kCFStringEncodingUTF8); CFRelease(qs); }
    if (!host[0] || !path[0]) return NULL;
    char *body = np_body(request, 64 * 1024);
    buf_t b = { 0 };
    bput(&b, "%s\t%s\t%s\t%s", host, path, query, body ? body : "");
    free(body);
    if (b.bad || !b.p) { free(b.p); return NULL; }
    return b.p;
}

static int np_answer(const char *in, buf_t *out) {
    if (!in) return 0;
    const char *t1 = strchr(in, '\t');
    if (!t1) return 0;
    const char *t2 = strchr(t1 + 1, '\t');
    if (!t2) return 0;
    const char *t3 = strchr(t2 + 1, '\t');
    if (!t3) return 0;
    char host[128], path[512], query[2048];
    size_t hl = (size_t)(t1 - in), pl = (size_t)(t2 - (t1 + 1)), ql = (size_t)(t3 - (t2 + 1));
    if (hl >= sizeof host || pl >= sizeof path || ql >= sizeof query) return 0;
    memcpy(host, in, hl); host[hl] = 0;
    memcpy(path, t1 + 1, pl); path[pl] = 0;
    memcpy(query, t2 + 1, ql); query[ql] = 0;
    return yt_handle_request(host, path, query, t3 + 1, out);
}

#ifndef SKEUSE_YT_HOST_TEST
static void *g_pending[64];
static yt_ctype_t g_pending_ct[64];

static int pending_add(void *p) {
    for (unsigned i = 0; i < 64; i++) if (!g_pending[i]) { g_pending[i] = p; g_pending_ct[i] = YT_CT_ATOM_XML; return 1; }
    return 0;
}
static int pending_has(void *p) {
    for (unsigned i = 0; i < 64; i++) if (g_pending[i] == p) return 1;
    return 0;
}
static void pending_set_ct(void *p, yt_ctype_t ct) {
    for (unsigned i = 0; i < 64; i++) if (g_pending[i] == p) { g_pending_ct[i] = ct; return; }
}
static yt_ctype_t pending_get_ct(void *p) {
    for (unsigned i = 0; i < 64; i++) if (g_pending[i] == p) return g_pending_ct[i];
    return YT_CT_ATOM_XML;
}
static int pending_take(void *p) {
    for (unsigned i = 0; i < 64; i++) if (g_pending[i] == p) { g_pending[i] = NULL; return 1; }
    return 0;
}

typedef struct { id proto; id thread; char *in; } job_t;

static int np_live(id self) {
    pthread_mutex_lock(&g_mtx);
    int live = pending_has(self);
    pthread_mutex_unlock(&g_mtx);
    return live;
}

static CFStringRef ctype_cfstr(yt_ctype_t ct) {
    switch (ct) {
    case YT_CT_JSON: return NS_CT_JSON;
    case YT_CT_JPEG: return NS_CT_JPEG;
    case YT_CT_TEXT: return NS_CT_TEXT;
    default:         return NS_CT_ATOM;
    }
}

static BOOL_ p_canInit(id cls, SEL _cmd, id request) { (void)cls; (void)_cmd; return (BOOL_)np_match(request); }
static id p_canonical(id cls, SEL _cmd, id request) { (void)cls; (void)_cmd; return request; }

static void p_deliver(id self, SEL _cmd, id data) {
    (void)_cmd;
    if (np_live(self)) {
        id client = MSG0(id, self, "client");
        id url = MSG0(id, MSG0(id, self, "request"), "URL");
        if (data) {
            pthread_mutex_lock(&g_mtx);
            yt_ctype_t ct = pending_get_ct(self);
            pthread_mutex_unlock(&g_mtx);
            char clbuf[32];
            sfmt(clbuf, sizeof clbuf, "%ld", (long)C.DataLen((CFDataRef)data));
            CFStringRef clv = C.StrCreate(NULL, clbuf, kCFStringEncodingUTF8);
            const void *keys[2] = { NS_CT, NS_CL };
            const void *vals[2] = { ctype_cfstr(ct), clv ? clv : NS_EMPTY };
            CFDictionaryRef hdr = CFDictionaryCreate(NULL, keys, vals, 2, C.DKeyCB, C.DValCB);
            if (clv) CFRelease(clv);
            id resp = MSG0(id, R.getClass("NSHTTPURLResponse"), "alloc");
            resp = MSG4(id, resp, "initWithURL:statusCode:HTTPVersion:headerFields:", id, url, long, 200, id,
                        (id)NS_EMPTY, id, (id)hdr);
            if (hdr) CFRelease(hdr);
            MSG3(void, client, "URLProtocol:didReceiveResponse:cacheStoragePolicy:", id, self, id, resp,
                 unsigned long, 2 /* NSURLCacheStorageNotAllowed */);
            if (np_live(self)) MSG2(void, client, "URLProtocol:didLoadData:", id, self, id, data);
            if (np_live(self)) MSG1(void, client, "URLProtocolDidFinishLoading:", id, self);
            if (resp) MSG0(void, resp, "release");
        } else {
            id err = ((id (*)(id, SEL, CFStringRef, long, id))R.msg)(R.getClass("NSError"),
                         SELN("errorWithDomain:code:userInfo:"), NS_ERRDOM, -1004, NULL);
            MSG2(void, client, "URLProtocol:didFailWithError:", id, self, id, err);
        }
        pthread_mutex_lock(&g_mtx);
        pending_take(self);
        pthread_mutex_unlock(&g_mtx);
    }
    MSG0(void, self, "release");
}

static void job_run(void *ctx) {
    job_t *j = ctx;
    void *pool = R.poolPush();
    buf_t out = { 0 };
    id data = NULL;
    if (np_answer(j->in, &out) && out.p && !out.bad) {
        pthread_mutex_lock(&g_mtx);
        pending_set_ct(j->proto, out.ctype);
        pthread_mutex_unlock(&g_mtx);
        data = (id)C.DataCreate(NULL, (const UInt8 *)out.p, (CFIndex)out.n);
    }
    free(out.p);
    MSG4(void, j->proto, "performSelector:onThread:withObject:waitUntilDone:", SEL, SELN("skeuseDeliver:"), id,
         j->thread, id, data, BOOL_, 0);
    if (data) CFRelease(data);
    MSG0(void, j->thread, "release");
    free(j->in);
    free(j);
    R.poolPop(pool);
}

static void p_start(id self, SEL _cmd) {
    (void)_cmd;
    char *in = np_extract(MSG0(id, self, "request"));
    job_t *j = in ? calloc(1, sizeof *j) : NULL;
    pthread_mutex_lock(&g_mtx);
    int added = pending_add(self);
    pthread_mutex_unlock(&g_mtx);
    if (!j || !added) {
        free(in);
        free(j);
        if (!added) return;
        MSG0(id, self, "retain");
        p_deliver(self, NULL, NULL);
        return;
    }
    j->proto = MSG0(id, self, "retain");
    j->thread = MSG0(id, MSG0(id, R.getClass("NSThread"), "currentThread"), "retain");
    j->in = in;
    R.asyncF(R.globalQ(0, 0), j, job_run);
}

static void p_stop(id self, SEL _cmd) {
    (void)_cmd;
    pthread_mutex_lock(&g_mtx);
    pending_take(self);
    pthread_mutex_unlock(&g_mtx);
}

static int g_np_done;

static void np_try_install(void) {
    if (g_np_done || !R.getClass("NSURLProtocol") || !R.getClass("NSJSONSerialization")) return;
    g_np_done = 1;
    Class base = R.getClass("NSURLProtocol");
    Class c = R.allocPair(base, NP_CLASS, 0);
    if (!c) return;
    R.addMethod(c, SELN("startLoading"), (void *)p_start, "v@:");
    R.addMethod(c, SELN("stopLoading"), (void *)p_stop, "v@:");
    R.addMethod(c, SELN("skeuseDeliver:"), (void *)p_deliver, "v@:@");
    R.regPair(c);
    Class meta = R.metaClass(NP_CLASS);
    if (!meta) return;
    R.addMethod(meta, SELN("canInitWithRequest:"), (void *)p_canInit, "c@:@");
    R.addMethod(meta, SELN("canonicalRequestForRequest:"), (void *)p_canonical, "@@:@");
    MSG1(BOOL_, base, "registerClass:", Class, c);
    syslog(LOG_NOTICE, NP_NAME ": " NP_CLASS " registered");
}

static void np_on_add_image(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    if (!g_np_done) np_try_install();
}

__attribute__((constructor))
static void skeuse_youtube2_init(void) {
    static const char *const procs[] = { "YouTube", "YouTubeClassic", "ClassicYouTube", NULL };
    const char *(*getprogname_)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *me = getprogname_ ? getprogname_() : NULL;
    int want = 0;
    for (unsigned i = 0; me && procs[i]; i++) if (!strcmp(me, procs[i])) want = 1;
    if (!want) return;

    int (*open_)(const char *, int, ...) = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    if (!open_) return;
    int off = open_(OFF_PATH, 0);
    if (off >= 0) { close(off); return; }

    static const struct { void **p; const char *n; } sym[] = {
        { (void **)&R.getClass, "objc_getClass" }, { (void **)&R.sel, "sel_registerName" },
        { (void **)&R.allocPair, "objc_allocateClassPair" }, { (void **)&R.regPair, "objc_registerClassPair" },
        { (void **)&R.addMethod, "class_addMethod" }, { (void **)&R.metaClass, "objc_getMetaClass" },
        { (void **)&R.msg, "objc_msgSend" }, { (void **)&R.poolPush, "objc_autoreleasePoolPush" },
        { (void **)&R.poolPop, "objc_autoreleasePoolPop" }, { (void **)&R.asyncF, "dispatch_async_f" },
        { (void **)&R.globalQ, "dispatch_get_global_queue" }, { (void **)&R.vsnp, "vsnprintf" },
        { (void **)&R.strtod_, "strtod" }, { (void **)&R.strtol_, "strtol" },
        { (void **)&C.StrCreate, "CFStringCreateWithCString" }, { (void **)&C.StrGetC, "CFStringGetCString" },
        { (void **)&C.StrType, "CFStringGetTypeID" }, { (void **)&C.NumType, "CFNumberGetTypeID" },
        { (void **)&C.DictType, "CFDictionaryGetTypeID" }, { (void **)&C.ArrType, "CFArrayGetTypeID" },
        { (void **)&C.DataType, "CFDataGetTypeID" }, { (void **)&C.DictGet, "CFDictionaryGetValue" },
        { (void **)&C.ArrCount, "CFArrayGetCount" }, { (void **)&C.ArrGet, "CFArrayGetValueAtIndex" },
        { (void **)&C.NumGet, "CFNumberGetValue" }, { (void **)&C.URLCreate, "CFURLCreateWithString" },
        { (void **)&C.URLHost, "CFURLCopyHostName" }, { (void **)&C.URLPath, "CFURLCopyPath" },
        { (void **)&C.URLQuery, "CFURLCopyQueryString" },
        { (void **)&C.Unescape, "CFURLCreateStringByReplacingPercentEscapesUsingEncoding" },
        { (void **)&C.Escape, "CFURLCreateStringByAddingPercentEscapes" }, { (void **)&C.DataCreate, "CFDataCreate" },
        { (void **)&C.DataLen, "CFDataGetLength" }, { (void **)&C.DataPtr, "CFDataGetBytePtr" },
        { (void **)&C.MDictCreate, "CFDictionaryCreateMutable" }, { (void **)&C.MDictCopy, "CFDictionaryCreateMutableCopy" },
        { (void **)&C.DictSet, "CFDictionarySetValue" }, { (void **)&C.NumCreate, "CFNumberCreate" },
        { (void **)&C.StrCmp, "CFStringCompare" }, { (void **)&C.DKeyCB, "kCFTypeDictionaryKeyCallBacks" },
        { (void **)&C.DValCB, "kCFTypeDictionaryValueCallBacks" },
    };
    for (unsigned i = 0; i < sizeof sym / sizeof *sym; i++)
        if (!(*sym[i].p = dlsym(RTLD_DEFAULT, sym[i].n))) {
            syslog(LOG_NOTICE, NP_NAME ": missing %s, staying off", sym[i].n);
            return;
        }

    static const struct { CFStringRef *s; const char *v; } str[] = {
        { &NS_EMPTY, "" }, { &NS_ESC, "!*'();:@&=+$,/?%#[] \"<>" },
        { &NS_CT, "Content-Type" }, { &NS_CL, "Content-Length" },
        { &NS_CT_ATOM, "application/atom+xml; charset=utf-8" },
        { &NS_CT_JSON, "application/json; charset=utf-8" },
        { &NS_CT_JPEG, "image/jpeg" },
        { &NS_CT_TEXT, "text/plain; charset=utf-8" },
        { &NS_ERRDOM, "NSURLErrorDomain" },
        { &NS_UA, "User-Agent" },
        { &NS_UAVAL, "Mozilla/5.0 (iPhone; CPU iPhone OS 6_1_4 like Mac OS X)" },
        { &S_GDATA, "gdata.youtube.com" }, { &S_SUGGEST, "suggestqueries.google.com" },
        { &S_GOOGLE, "www.google.com" }, { &S_LOGIN1, "/youtube/accounts/applelogin1" },
        { &S_LOGIN2, "/youtube/accounts/applelogin2" },
        { &S_YTIMG, "i.ytimg.com" }, { &S_YTIMG1, "i1.ytimg.com" },
        { &S_YTIMG2, "i2.ytimg.com" }, { &S_YTIMG3, "i3.ytimg.com" },
        { &S_YTIMG4, "i4.ytimg.com" }, { &S_IMGYT, "img.youtube.com" },
    };
    for (unsigned i = 0; i < sizeof str / sizeof *str; i++)
        if (!(*str[i].s = C.StrCreate(NULL, str[i].v, kCFStringEncodingUTF8))) return;

    yt_load_prefs();
    np_try_install();
    _dyld_register_func_for_add_image(np_on_add_image);
}
#endif
