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

/* libSkeuSECompat: native iOS 6 YouTube (YouTube.framework / classic YouTube.app) translator.
 * R21 Area 5 (work/team/r21_youtube/). Active only in YouTube; off-switch: */
#define NP_NAME   "skeuse_youtube"
#define NP_CLASS  "SkeuSEYouTubeProtocol"
#include "skeuse_netproto.h"

#define OFF_PATH      "/private/var/tmp/skeuse_no_youtube"
#define PREFS_PATH    "/var/mobile/Library/Preferences/com.skeuse.youtube.plist"
#define DEFAULT_BASE  "https://inv.nadeko.net"
#define MAX_ITEMS     25
#define MAX_BATCH_IDS 20

typedef enum {
    YT_MODE_INVIDIOUS = 0,
    YT_MODE_PIPED     = 1,
    YT_MODE_TUBEREPAIR = 2,
} yt_mode_t;

typedef enum {
    YT_ROUTE_NONE = 0,
    YT_ROUTE_STANDARDFEED,
    YT_ROUTE_SEARCH,
    YT_ROUTE_RECENT,
    YT_ROUTE_VIDEO,
    YT_ROUTE_RELATED,
    YT_ROUTE_COMMENTS,
    YT_ROUTE_USER_UPLOADS,
    YT_ROUTE_BATCH,
    YT_ROUTE_CATEGORIES,
    YT_ROUTE_SUGGESTIONS,
    YT_ROUTE_APPLELOGIN1,
    YT_ROUTE_APPLELOGIN2,
} yt_route_kind_t;

typedef struct {
    yt_route_kind_t kind;
    char feed[48];       /* standardfeed name: recently_featured, most_viewed, top_rated, ... */
    char country[8];     /* 2-letter region code, e.g. US */
    char video_id[32];   /* 11-char YouTube video id */
    char author[96];     /* channel / username */
    char query[256];     /* decoded search query */
    int start_index;     /* 1-based openSearch:startIndex */
    int max_results;     /* openSearch:itemsPerPage (1..MAX_ITEMS) */
} yt_route_t;

static CFStringRef S_GDATA, S_SUGGEST, S_GOOGLE, S_LOGIN1, S_LOGIN2;
static char g_backend_url[256] = DEFAULT_BASE;
static yt_mode_t g_backend_mode = YT_MODE_INVIDIOUS;

#ifdef SKEUSE_YT_HOST_TEST
static CFTypeRef yt_test_fetch_json(const char *url, int browser_ua);
static int yt_test_fetch_raw(const char *url, buf_t *out);
#define YT_FETCH_JSON(u, ua) yt_test_fetch_json((u), (ua))
#define YT_FETCH_RAW(u, o)   yt_test_fetch_raw((u), (o))
#else
#define YT_FETCH_JSON(u, ua) fetch_json((u), (ua))
#define YT_FETCH_RAW(u, o)   yt_fetch_raw_http((u), (o))
#endif

/* ---------------------------------------------------------------- small pure-C helpers (0 new imports) */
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

static int jbool(const void *v, int *out) {
    if (!v || CFGetTypeID(v) != CFBooleanGetTypeID()) return 0;
    *out = CFBooleanGetValue((CFBooleanRef)v) ? 1 : 0;
    return 1;
}

/* Howard Hinnant civil_from_days: Unix epoch seconds (double) -> "YYYY-MM-DDTHH:MM:SS.000Z" (0 libc/rt imports) */
static void fmt_iso8601(double epoch, char out[32]) {
    if (!(epoch > 0.0) || epoch > 253402300799.0) epoch = 0.0; /* clamp to [1970, 9999] */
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

/* Extract a query parameter value from a raw query string (percent-decoded, '+' -> ' ') */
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

/* ---------------------------------------------------------------- preferences */
static void yt_set_backend(const char *url, const char *mode) {
    if (url && http_url_ok(url) && strlen(url) < sizeof g_backend_url) {
        strlcpy(g_backend_url, url, sizeof g_backend_url);
        size_t n = strlen(g_backend_url);
        while (n > 8 && g_backend_url[n - 1] == '/') g_backend_url[--n] = 0;
    } else {
        strlcpy(g_backend_url, DEFAULT_BASE, sizeof g_backend_url);
    }
    if (mode && str_ieq(mode, "piped")) g_backend_mode = YT_MODE_PIPED;
    else if (mode && str_ieq(mode, "tuberepair")) g_backend_mode = YT_MODE_TUBEREPAIR;
    else g_backend_mode = YT_MODE_INVIDIOUS;
}

static void yt_load_prefs(void) {
    CFStringRef path = C.StrCreate(NULL, PREFS_PATH, kCFStringEncodingUTF8);
    id d = path ? MSG1(id, R.getClass("NSDictionary"), "dictionaryWithContentsOfFile:", id, (id)path) : NULL;
    if (path) CFRelease(path);
    if (!d || CFGetTypeID(d) != C.DictType()) return;
    char url[256], mode[32];
    int has_url = jstr(jget(d, "BackendURL"), url, sizeof url) && url[0];
    int has_mode = jstr(jget(d, "BackendMode"), mode, sizeof mode) && mode[0];
    pthread_mutex_lock(&g_mtx);
    yt_set_backend(has_url ? url : DEFAULT_BASE, has_mode ? mode : "invidious");
    pthread_mutex_unlock(&g_mtx);
}

static void yt_get_backend(char url[256], yt_mode_t *mode) {
    pthread_mutex_lock(&g_mtx);
    strlcpy(url, g_backend_url, 256);
    *mode = g_backend_mode;
    pthread_mutex_unlock(&g_mtx);
}

#ifndef SKEUSE_YT_HOST_TEST
/* Raw HTTPS GET for TubeRepair GData passthrough mode (preserves standard TLS validation) */
static int yt_fetch_raw_http(const char *url, buf_t *out) {
    CFStringRef us = C.StrCreate(NULL, url, kCFStringEncodingUTF8);
    CFURLRef u = us ? C.URLCreate(NULL, us, NULL) : NULL;
    if (us) CFRelease(us);
    if (!u) return 0;
    id req = ((id (*)(id, SEL, id, unsigned long, double))R.msg)(R.getClass("NSMutableURLRequest"),
                 SELN("requestWithURL:cachePolicy:timeoutInterval:"), (id)u, 1, 20.0);
    CFRelease(u);
    if (req) MSG2(void, req, "setValue:forHTTPHeaderField:", id, (id)NS_UAVAL, id, (id)NS_UA);
    id resp = NULL, err = NULL;
    id data = req ? MSG3(id, R.getClass("NSURLConnection"), "sendSynchronousRequest:returningResponse:error:",
                         id, req, id *, &resp, id *, &err) : NULL;
    if (!data || !resp || !MSG1(BOOL_, resp, "respondsToSelector:", SEL, SELN("statusCode")) ||
        MSG0(long, resp, "statusCode") != 200 || CFGetTypeID(data) != C.DataType()) {
        syslog(LOG_NOTICE, NP_NAME ": raw fetch failed (%s)", url);
        return 0;
    }
    CFIndex n = C.DataLen(data);
    if (n <= 0 || n > 4 * 1024 * 1024) return 0;
    char *p = malloc((size_t)n + 1);
    if (!p) return 0;
    memcpy(p, C.DataPtr(data), (size_t)n);
    p[n] = 0;
    out->p = p; out->n = (size_t)n; out->cap = (size_t)n + 1; out->bad = 0;
    return 1;
}
#endif

/* ---------------------------------------------------------------- route parser */
static int yt_parse_route(const char *host, const char *path, const char *query, yt_route_t *r) {
    memset(r, 0, sizeof *r);
    r->start_index = 1;
    r->max_results = 20;
    strlcpy(r->country, "US", sizeof r->country);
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
        r->kind = YT_ROUTE_STANDARDFEED;
        return 1;
    }
    if (!strcmp(path, "/feeds/api/videos/batch")) {
        r->kind = YT_ROUTE_BATCH;
        return 1;
    }
    if (!strcmp(path, "/feeds/api/videos") || !strcmp(path, "/feeds/api/videos/")) {
        if (query_param_from_str(query, "q", r->query, sizeof r->query) && r->query[0]) {
            r->kind = YT_ROUTE_SEARCH;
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
        if (!sl || !sl[1]) {
            r->kind = YT_ROUTE_VIDEO;
            return 1;
        }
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

/* ---------------------------------------------------------------- H.264 MP4 stream selection */
typedef struct {
    char hd_url[1024];      /* yt:format="8" (720p H.264 MP4, itag=22) */
    char sd_url[1024];      /* yt:format="3","9","2" (360p H.264 MP4, itag=18) */
    char hd_mime[64];
    char sd_mime[64];
} yt_streams_t;

/* Extract 11-char video id from Piped "/watch?v=<ID>" or raw "<ID>" */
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

/* Pick playable progressive H.264 MP4 (or HLS fallback) streams from Invidious or Piped video JSON */
static void select_h264_streams(const void *vobj, const char *vid, const char *base,
                                yt_mode_t mode, yt_streams_t *st) {
    memset(st, 0, sizeof *st);
    strlcpy(st->hd_mime, "video/mp4", sizeof st->hd_mime);
    strlcpy(st->sd_mime, "video/mp4", sizeof st->sd_mime);
    char any_mp4[1024];
    any_mp4[0] = 0;

    /* 1. Invidious formatStreams[] (muxed progressive streams) */
    const void *fs = jget(vobj, "formatStreams");
    for (CFIndex i = 0; i < jcount(fs); i++) {
        const void *s = jidx(fs, i);
        char url[1024], itag[16], type[128], cont[32], res[32];
        if (!jstr(jget(s, "url"), url, sizeof url) || !http_url_ok(url)) continue;
        jstr(jget(s, "itag"), itag, sizeof itag);
        jstr(jget(s, "type"), type, sizeof type);
        jstr(jget(s, "container"), cont, sizeof cont);
        jstr(jget(s, "resolution"), res, sizeof res);
        int is_mp4 = str_ieq(cont, "mp4") || str_icontains(type, "video/mp4");
        if (!is_mp4) continue;
        if (str_icontains(type, "vp9") || str_icontains(type, "av01") || str_icontains(type, "webm")) continue;
        if (!any_mp4[0]) strlcpy(any_mp4, url, sizeof any_mp4);
        if (!strcmp(itag, "22") || str_icontains(res, "720")) {
            if (!st->hd_url[0]) strlcpy(st->hd_url, url, sizeof st->hd_url);
        } else if (!strcmp(itag, "18") || str_icontains(res, "360")) {
            if (!st->sd_url[0]) strlcpy(st->sd_url, url, sizeof st->sd_url);
        }
    }

    /* 2. Piped videoStreams[] (filter videoOnly == false, video/mp4 only) */
    const void *vs = jget(vobj, "videoStreams");
    for (CFIndex i = 0; i < jcount(vs); i++) {
        const void *s = jidx(vs, i);
        char url[1024], mime[128], qual[32], fmt[32];
        int v_only = 0;
        if (!jstr(jget(s, "url"), url, sizeof url) || !http_url_ok(url)) continue;
        if (jbool(jget(s, "videoOnly"), &v_only) && v_only) continue;
        jstr(jget(s, "mimeType"), mime, sizeof mime);
        jstr(jget(s, "format"), fmt, sizeof fmt);
        jstr(jget(s, "quality"), qual, sizeof qual);
        if (!str_icontains(mime, "video/mp4") && !str_ieq(fmt, "MPEG_4")) continue;
        if (str_icontains(mime, "vp9") || str_icontains(mime, "av01")) continue;
        if (!any_mp4[0]) strlcpy(any_mp4, url, sizeof any_mp4);
        if (str_icontains(qual, "720")) {
            if (!st->hd_url[0]) strlcpy(st->hd_url, url, sizeof st->hd_url);
        } else if (str_icontains(qual, "360")) {
            if (!st->sd_url[0]) strlcpy(st->sd_url, url, sizeof st->sd_url);
        }
    }

    /* 3. Fallback chain: any_mp4 -> HLS -> Invidious /latest_version progressive MP4 */
    if (!st->sd_url[0] && any_mp4[0]) strlcpy(st->sd_url, any_mp4, sizeof st->sd_url);
    if (!st->sd_url[0] && st->hd_url[0]) strlcpy(st->sd_url, st->hd_url, sizeof st->sd_url);
    if (!st->sd_url[0]) {
        char hls[1024];
        if ((jstr(jget(vobj, "hlsUrl"), hls, sizeof hls) || jstr(jget(vobj, "hls"), hls, sizeof hls)) &&
            http_url_ok(hls)) {
            strlcpy(st->sd_url, hls, sizeof st->sd_url);
            strlcpy(st->sd_mime, "application/x-mpegURL", sizeof st->sd_mime);
            if (!st->hd_url[0]) {
                strlcpy(st->hd_url, hls, sizeof st->hd_url);
                strlcpy(st->hd_mime, "application/x-mpegURL", sizeof st->hd_mime);
            }
        }
    }
    if (!st->sd_url[0] && mode == YT_MODE_INVIDIOUS && vid && vid[0]) {
        sfmt(st->sd_url, sizeof st->sd_url, "%s/latest_version?id=%s&itag=18", base, vid);
    }
    if (!st->hd_url[0]) {
        if (mode == YT_MODE_INVIDIOUS && vid && vid[0] && !any_mp4[0] &&
            !strcmp(st->sd_mime, "video/mp4") && strstr(st->sd_url, "/latest_version?")) {
            sfmt(st->hd_url, sizeof st->hd_url, "%s/latest_version?id=%s&itag=22", base, vid);
        } else {
            strlcpy(st->hd_url, st->sd_url, sizeof st->hd_url);
            strlcpy(st->hd_mime, st->sd_mime, sizeof st->hd_mime);
        }
    }
}

/* ---------------------------------------------------------------- GData v2 Atom XML synthesis */
static void emit_feed_open(buf_t *o, int total, int start_index, int items_per_page) {
    bput(o, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<feed xmlns=\"http://www.w3.org/2005/Atom\""
            " xmlns:media=\"http://search.yahoo.com/mrss/\""
            " xmlns:openSearch=\"http://a9.com/-/spec/opensearch/1.1/\""
            " xmlns:gd=\"http://schemas.google.com/g/2005\""
            " xmlns:yt=\"http://gdata.youtube.com/schemas/2007\""
            " xmlns:batch=\"http://schemas.google.com/gdata/batch\">"
            "<openSearch:totalResults>%d</openSearch:totalResults>"
            "<openSearch:startIndex>%d</openSearch:startIndex>"
            "<openSearch:itemsPerPage>%d</openSearch:itemsPerPage>",
         total, start_index, items_per_page);
}

/* Emit a single <entry> matching YTFeedRequest's libxml2 SAX parser (0x37b8de61) */
static int emit_video_entry(buf_t *o, const void *vobj, const char *base, yt_mode_t mode,
                            int standalone, int is_batch) {
    char vid[32], title[512], author[256], desc[2048], cat[128], thumb[512], iso[32];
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
        /* Piped uploaded is milliseconds since epoch */
        fmt_iso8601(pub > 1e11 ? pub / 1000.0 : pub, iso);
    } else {
        strlcpy(iso, "2026-01-01T00:00:00.000Z", sizeof iso);
    }

    /* YTFeedRequest matches 'hqdefault' or 'default' in media:thumbnail/@url (0x37b9a8e6) */
    sfmt(thumb, sizeof thumb, "https://i.ytimg.com/vi/%s/hqdefault.jpg", vid);
    const void *thumbs = jget(vobj, "videoThumbnails");
    for (CFIndex i = 0; i < jcount(thumbs); i++) {
        char tu[512];
        if (jstr(jget(jidx(thumbs, i), "url"), tu, sizeof tu) && http_url_ok(tu) &&
            strstr(tu, "hqdefault")) {
            strlcpy(thumb, tu, sizeof thumb);
            break;
        }
    }

    yt_streams_t st;
    select_h264_streams(vobj, vid, base, mode, &st);

    if (standalone) {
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
    bput(o, "</media:credit><media:category label=\"");
    bput_xml(o, cat);
    bput(o, "\">");
    bput_xml(o, cat);
    bput(o, "</media:category><media:description type=\"plain\">");
    bput_xml(o, desc);
    bput(o, "</media:description>"
            "<media:player url=\"https://www.youtube.com/watch?v=%s\"/>"
            "<media:thumbnail url=\"",
         vid);
    bput_xml(o, thumb);
    bput(o, "\" height=\"360\" width=\"480\"/>");

    /* Emit profiles 8 (WiFi HD), 3 (WiFi SD), 9 (3G HQ), 2 (EDGE fallback) for -[YTVideo bestVideoReference] */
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
                           int start_index, int max_results) {
    if (!arr || CFGetTypeID(arr) != C.ArrType()) return 0;
    CFIndex total = C.ArrCount(arr);
    buf_t entries = { 0 };
    int emitted = 0;
    for (CFIndex i = 0; i < total && emitted < max_results; i++) {
        const void *item = jidx(arr, i);
        /* Invidious /search can mix channels/playlists; skip non-video items */
        char t[32];
        if (jstr(jget(item, "type"), t, sizeof t) && t[0] &&
            !str_ieq(t, "video") && !str_ieq(t, "stream"))
            continue;
        if (emit_video_entry(&entries, item, base, mode, 0, 0)) emitted++;
    }
    emit_feed_open(o, emitted, start_index, max_results);
    if (entries.p) bput(o, "%s", entries.p);
    bput(o, "</feed>");
    free(entries.p);
    return !entries.bad && !o->bad;
}

static int emit_comments(buf_t *o, const void *j, int start_index, int max_results) {
    const void *arr = jget(j, "comments");
    if (!arr || CFGetTypeID(arr) != C.ArrType()) arr = j;
    if (!arr || CFGetTypeID(arr) != C.ArrType()) return 0;
    buf_t entries = { 0 };
    int emitted = 0;
    for (CFIndex i = 0; i < C.ArrCount(arr) && emitted < max_results; i++) {
        const void *c = jidx(arr, i);
        char author[256], body[1024], iso[32];
        if (!jstr(jget(c, "content"), body, sizeof body) &&
            !jstr(jget(c, "commentText"), body, sizeof body))
            continue;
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
    emit_feed_open(o, emitted, start_index, max_results);
    if (entries.p) bput(o, "%s", entries.p);
    bput(o, "</feed>");
    free(entries.p);
    return !entries.bad && !o->bad;
}

static void bput_json_str(buf_t *o, const char *s) {
    bput(o, "\"");
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') bput(o, "\\%c", *s);
        else if ((unsigned char)*s >= 0x20) bput(o, "%c", *s);
    }
    bput(o, "\"");
}

static int emit_suggestions(buf_t *o, const char *q, const void *j) {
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

/* ---------------------------------------------------------------- main dispatcher */
static int yt_handle_request(const char *host, const char *path, const char *query,
                             const char *body, buf_t *out) {
    yt_route_t r;
    if (!yt_parse_route(host, path, query, &r)) return 0;

    if (r.kind == YT_ROUTE_APPLELOGIN1) {
        bput(out, "r2=skeuse0000000000\nhmackr2=skeuse0000000000\n");
        return !out->bad;
    }
    if (r.kind == YT_ROUTE_APPLELOGIN2) {
        bput(out, "Auth=skeuse_device_token\n");
        return !out->bad;
    }
    if (r.kind == YT_ROUTE_CATEGORIES) {
        return emit_categories(out);
    }

    char base[256];
    yt_mode_t mode;
    yt_get_backend(base, &mode);

    /* TubeRepair / raw GData passthrough mode */
    if (mode == YT_MODE_TUBEREPAIR && str_ieq(host, "gdata.youtube.com")) {
        char url[1024];
        if (query && query[0]) {
            if (!sfmt(url, sizeof url, "%s%s?%s", base, path, query)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s%s", base, path)) return 0;
        }
        return YT_FETCH_RAW(url, out);
    }

    char url[1024], esc[512];
    int page = (r.start_index - 1) / (r.max_results > 0 ? r.max_results : 20) + 1;
    if (page < 1) page = 1;

    switch (r.kind) {
    case YT_ROUTE_STANDARDFEED:
    case YT_ROUTE_RECENT: {
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/trending?region=%s", base, r.country)) return 0;
        } else if (str_ieq(r.feed, "most_viewed") || str_ieq(r.feed, "most_popular")) {
            if (!sfmt(url, sizeof url, "%s/api/v1/popular", base)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/trending?region=%s", base, r.country)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j) return 0;
        int ok = emit_video_list(out, j, base, mode, r.start_index, r.max_results);
        CFRelease(j);
        return ok;
    }
    case YT_ROUTE_SEARCH: {
        url_escape(r.query, esc, sizeof esc);
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/search?q=%s&filter=videos", base, esc)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/search?q=%s&type=video&page=%d", base, esc, page)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j) return 0;
        const void *arr = (CFGetTypeID(j) == C.DictType()) ? jget(j, "items") : j;
        int ok = emit_video_list(out, arr, base, mode, r.start_index, r.max_results);
        CFRelease(j);
        return ok;
    }
    case YT_ROUTE_VIDEO: {
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/streams/%s", base, r.video_id)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/videos/%s", base, r.video_id)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j || CFGetTypeID(j) != C.DictType()) { if (j) CFRelease(j); return 0; }
        /* Piped /streams/<ID> omits videoId inside JSON; inject fallback via wrapper? */
        int ok = emit_video_entry(out, j, base, mode, 1, 0);
        if (!ok) {
            /* If backend JSON omitted videoId (e.g. Piped /streams/<ID>), copy dict and add videoId */
            CFMutableDictionaryRef copy = C.MDictCopy(NULL, 0, (CFDictionaryRef)j);
            CFStringRef k = C.StrCreate(NULL, "videoId", kCFStringEncodingUTF8);
            CFStringRef v = C.StrCreate(NULL, r.video_id, kCFStringEncodingUTF8);
            if (copy && k && v) {
                C.DictSet(copy, k, v);
                ok = emit_video_entry(out, copy, base, mode, 1, 0);
            }
            if (k) CFRelease(k);
            if (v) CFRelease(v);
            if (copy) CFRelease(copy);
        }
        CFRelease(j);
        return ok && !out->bad;
    }
    case YT_ROUTE_RELATED: {
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/streams/%s", base, r.video_id)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/videos/%s", base, r.video_id)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j || CFGetTypeID(j) != C.DictType()) { if (j) CFRelease(j); return 0; }
        const void *rel = jget(j, "recommendedVideos");
        if (!rel) rel = jget(j, "relatedStreams");
        int ok = emit_video_list(out, rel, base, mode, r.start_index, r.max_results);
        CFRelease(j);
        return ok;
    }
    case YT_ROUTE_COMMENTS: {
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/comments/%s", base, r.video_id)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/comments/%s", base, r.video_id)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j) return 0;
        int ok = emit_comments(out, j, r.start_index, r.max_results);
        CFRelease(j);
        return ok;
    }
    case YT_ROUTE_USER_UPLOADS: {
        url_escape(r.author, esc, sizeof esc);
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/channel/%s", base, esc)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/channels/%s/videos", base, esc)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j) return 0;
        const void *arr = (CFGetTypeID(j) == C.DictType()) ? jget(j, "videos") : j;
        if (!arr && CFGetTypeID(j) == C.DictType()) arr = jget(j, "relatedStreams");
        int ok = emit_video_list(out, arr, base, mode, r.start_index, r.max_results);
        CFRelease(j);
        return ok;
    }
    case YT_ROUTE_BATCH: {
        /* Parse <id>http://gdata.youtube.com/feeds/api/videos/<ID></id> from POST body */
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
            if (mode == YT_MODE_PIPED) {
                if (!sfmt(url, sizeof url, "%s/streams/%s", base, vid)) continue;
            } else {
                if (!sfmt(url, sizeof url, "%s/api/v1/videos/%s", base, vid)) continue;
            }
            CFTypeRef j = YT_FETCH_JSON(url, 1);
            if (!j || CFGetTypeID(j) != C.DictType()) { if (j) CFRelease(j); continue; }
            if (emit_video_entry(&entries, j, base, mode, 0, 1)) got++;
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
        if (mode == YT_MODE_PIPED) {
            if (!sfmt(url, sizeof url, "%s/suggestions?query=%s", base, esc)) return 0;
        } else {
            if (!sfmt(url, sizeof url, "%s/api/v1/search/suggestions?q=%s", base, esc)) return 0;
        }
        CFTypeRef j = YT_FETCH_JSON(url, 1);
        if (!j) return 0;
        int ok = emit_suggestions(out, r.query, j);
        CFRelease(j);
        return ok;
    }
    default:
        return 0;
    }
}

/* ---------------------------------------------------------------- NSURLProtocol hooks */
static int np_match(id request) {
    if (np_url_is(request, S_GOOGLE, S_LOGIN1) || np_url_is(request, S_GOOGLE, S_LOGIN2)) return 1;
    id url = request ? MSG0(id, request, "URL") : NULL;
    if (!url) return 0;
    CFStringRef h = C.URLHost(url);
    if (!h) return 0;
    int ok = (C.StrCmp(h, S_GDATA, kCFCompareCaseInsensitive) == kCFCompareEqualTo) ||
             (C.StrCmp(h, S_SUGGEST, kCFCompareCaseInsensitive) == kCFCompareEqualTo);
    CFRelease(h);
    return ok;
}

/* Pack "host\tpath\tquery\tbody" for background job_run */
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
__attribute__((constructor))
static void skeuse_youtube_init(void) {
    static const char *const procs[] = { "YouTube", NULL };
    (void)np_query_param;   /* keep -Wall -Wextra -Werror clean with shared skeuse_netproto.h */
    if (!np_setup(procs, OFF_PATH)) return;
    static const struct { CFStringRef *s; const char *v; } str[] = {
        { &S_GDATA, "gdata.youtube.com" },
        { &S_SUGGEST, "suggestqueries.google.com" },
        { &S_GOOGLE, "www.google.com" },
        { &S_LOGIN1, "/youtube/accounts/applelogin1" },
        { &S_LOGIN2, "/youtube/accounts/applelogin2" },
    };
    for (unsigned i = 0; i < sizeof str / sizeof *str; i++)
        if (!(*str[i].s = C.StrCreate(NULL, str[i].v, kCFStringEncodingUTF8))) return;
    yt_load_prefs();
    np_start();
}
#endif
