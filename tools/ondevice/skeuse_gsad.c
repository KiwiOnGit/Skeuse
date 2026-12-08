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

/* skeuse_gsad.c (DRAFT — work/team/drafts/, NOT applied to tools/ or deploy/)
 * arm64 GrandSlam (GSA) 2FA helper daemon for SkeuSE. */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <dlfcn.h>
#include <time.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <dispatch/dispatch.h>
#include <CoreFoundation/CoreFoundation.h>

#define SOCK_PATH       "/private/var/mobile/Library/Caches/skeuse_gsad.sock"
#define AIAS_LIB        "/System/Library/PrivateFrameworks/AppleIDAuthSupport.framework/AppleIDAuthSupport"
#define AUTHKIT_LIB     "/System/Library/PrivateFrameworks/AuthKit.framework/AuthKit"
#define FOUNDATION_LIB  "/System/Library/Frameworks/Foundation.framework/Foundation"
#define MG_LIB          "/usr/lib/libMobileGestalt.dylib"

#define GSA_SERVICE_URL "https://gsa.apple.com/grandslam/GsService2"
#define GSA_PET_APP_ID  "com.apple.gs.idms.pet"

#define GSA_MAGIC_REQ   0x51415347u  /* 'GSAQ' */
#define GSA_MAGIC_RSP   0x52415347u  /* 'GSAR' */
#define GSA_PROTO_VER   1u

enum {
    GSA_CMD_BEGIN  = 1,
    GSA_CMD_SUBMIT = 2,
    GSA_CMD_CANCEL = 3,
};

enum {
    GSA_STATUS_PASSTHROUGH = 0,
    GSA_STATUS_CODE_SENT   = 1,
    GSA_STATUS_OK          = 2,
    GSA_STATUS_BAD_CODE    = 3,
};

#define GSA_SID_LEN       16u
#define GSA_MAX_FIELD     512u
#define GSA_MAX_SESSIONS  8
#define GSA_SESSION_TTL_S 120

#define LOG(...) do { fprintf(stderr, "skeuse_gsad: " __VA_ARGS__); fputc('\n', stderr); } while (0)

static void secure_zero(void *p, size_t n) {
    volatile uint8_t *vp = (volatile uint8_t *)p;
    while (n--) *vp++ = 0;
}

/* ---------- Verified AppleIDAuthSupport.framework exports (0x196b6c000) ---------- */
/* All signatures verified from dyld_shared_cache_arm64 disassembly AND akd call sites
 * (see work/team/r20_draft_gsad_wiring.md): */
typedef void *AIASRef;
typedef void *AIASTokenRef;

static struct {
    AIASRef (*Create)(Boolean server, CFDictionaryRef options, CFErrorRef *err);
    Boolean (*Authenticate)(AIASRef ctx, CFURLRef url, CFErrorRef *err);
    Boolean (*Step)(AIASRef ctx, CFTypeRef input, CFTypeRef *output, CFErrorRef *err);
    Boolean (*IsDone)(AIASRef ctx);
    Boolean (*Success)(AIASRef ctx);
    CFDictionaryRef (*GetStatus)(AIASRef ctx); /* non-retained */
    CFDictionaryRef (*CopyProvidedData)(AIASRef ctx, Boolean serverData); /* retained */
    AIASTokenRef (*CopyToken)(AIASRef ctx); /* retained */
    CFDictionaryRef (*CopyAppTokensOptions)(AIASTokenRef token, CFURLRef url,
                                            CFArrayRef apps, CFDictionaryRef options,
                                            CFErrorRef *err); /* retained */
    /* Constant keys (verified CFString values in dyld_shared_cache_arm64 @ 0x1a3f96510..0x1a3f966c8) */
    CFStringRef kUsername;           /* "u" */
    CFStringRef kPassword;           /* "Password" */
    CFStringRef kClientProvidedData; /* "cpd" */
    CFStringRef kClientInfo;         /* "kAppleIDAuthSupportClientInfo" */
    CFStringRef kStatus;             /* "Status" */
    CFStringRef kAlternateDSID;      /* "adsid" */
    CFStringRef kGsIdmsToken;        /* "GsIdmsToken" */
    CFStringRef kGsIdmsSessionKey;   /* "sk" */
    CFStringRef kApplication;        /* "app" */
    CFStringRef kToken;              /* "t" */
} AIAS;

/* ObjC runtime helpers for AuthKit / NSURLSession */
typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef signed char BOOL_;

static struct {
    Class (*getClass)(const char *);
    SEL (*sel)(const char *);
    void *msg;
    void *(*poolPush)(void);
    void (*poolPop)(void *);
    CFTypeRef (*MGCopyAnswer)(CFStringRef);
} O;

#define SELN(s) O.sel(s)
#define MSG0(r, o, s) ((r (*)(id, SEL))O.msg)((o), SELN(s))
#define MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))O.msg)((o), SELN(s), (a1))
#define MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))O.msg)((o), SELN(s), (a1), (a2))

static id nsstr(const char *s) {
    Class cls = O.getClass("NSString");
    if (!cls || !s) return NULL;
    return MSG1(id, (id)cls, "stringWithUTF8String:", const char *, s);
}

static int nsstr_to_buf(id ns, char *out, size_t cap) {
    if (!ns || !out || cap == 0) return -1;
    const char *p = MSG0(const char *, ns, "UTF8String");
    if (!p || !*p) return -1;
    strlcpy(out, p, cap);
    return 0;
}

static size_t base64_encode(const uint8_t *in, size_t len, char *out, size_t out_cap) {
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t need = 4 * ((len + 2) / 3) + 1;
    if (out_cap < need) return 0;
    size_t i = 0, j = 0;
    while (i < len) {
        uint32_t a = in[i++];
        uint32_t b = (i < len) ? in[i++] : 0;
        uint32_t c = (i < len) ? in[i++] : 0;
        uint32_t t = (a << 16) | (b << 8) | c;
        out[j++] = tbl[(t >> 18) & 0x3f];
        out[j++] = tbl[(t >> 12) & 0x3f];
        out[j++] = (i > len + 1) ? '=' : tbl[(t >> 6) & 0x3f];
        out[j++] = (i > len) ? '=' : tbl[t & 0x3f];
    }
    /* Fix padding for 1 or 2 trailing bytes */
    if (len % 3 == 1) {
        out[j - 2] = '=';
        out[j - 1] = '=';
    } else if (len % 3 == 2) {
        out[j - 1] = '=';
    }
    out[j] = '\0';
    return j;
}

/* ---------- Pending 2FA session table (RAM-only, 120s TTL) ---------- */

struct gsa_session {
    int in_use;
    uint8_t sid[GSA_SID_LEN];
    time_t created_at;
    char username[256];
    char password[256];
    char adsid[128];
    char gs_idms_token[512];
    AIASTokenRef aias_token; /* retained AppleIDAuthSupport token for apptokens */
};

static pthread_mutex_t g_sess_lock = PTHREAD_MUTEX_INITIALIZER;
static struct gsa_session g_sessions[GSA_MAX_SESSIONS];

static void session_clear(struct gsa_session *s) {
    if (s->aias_token) {
        CFRelease((CFTypeRef)s->aias_token);
        s->aias_token = NULL;
    }
    secure_zero(s, sizeof *s);
}

static void sessions_gc_locked(time_t now) {
    for (int i = 0; i < GSA_MAX_SESSIONS; i++) {
        if (g_sessions[i].in_use && (now - g_sessions[i].created_at) > GSA_SESSION_TTL_S) {
            session_clear(&g_sessions[i]);
        }
    }
}

static struct gsa_session *session_alloc_locked(const uint8_t sid[GSA_SID_LEN]) {
    time_t now = time(NULL);
    sessions_gc_locked(now);
    int slot = -1;
    time_t oldest = now + 1;
    int oldest_idx = 0;
    for (int i = 0; i < GSA_MAX_SESSIONS; i++) {
        if (!g_sessions[i].in_use) { slot = i; break; }
        if (g_sessions[i].created_at < oldest) { oldest = g_sessions[i].created_at; oldest_idx = i; }
    }
    if (slot < 0) {
        slot = oldest_idx;
        session_clear(&g_sessions[slot]);
    }
    g_sessions[slot].in_use = 1;
    memcpy(g_sessions[slot].sid, sid, GSA_SID_LEN);
    g_sessions[slot].created_at = now;
    return &g_sessions[slot];
}

static struct gsa_session *session_find_locked(const uint8_t sid[GSA_SID_LEN]) {
    time_t now = time(NULL);
    sessions_gc_locked(now);
    for (int i = 0; i < GSA_MAX_SESSIONS; i++) {
        if (g_sessions[i].in_use && memcmp(g_sessions[i].sid, sid, GSA_SID_LEN) == 0)
            return &g_sessions[i];
    }
    return NULL;
}

/* ---------- Genuine On-Device Anisette Headers (AuthKit -> akd -> com.apple.adid) ---------- */

struct anisette_headers {
    char md[256];         /* X-Apple-I-MD (AKAnisetteData.oneTimePassword) */
    char md_m[256];       /* X-Apple-I-MD-M (AKAnisetteData.machineID) */
    char md_rinfo[32];    /* X-Apple-I-MD-RINFO (AKAnisetteData.routingInfo) */
    char device_id[128];  /* X-Mme-Device-Id (MGCopyAnswer UniqueDeviceID) */
    char serial[64];      /* X-Apple-I-SRL-NO (MGCopyAnswer SerialNumber) */
    char client_time[32]; /* X-Apple-I-Client-Time (UTC ISO-8601) */
    char client_info[160];/* X-MMe-Client-Info */
};

/* Fetches genuine hardware-bound Anisette headers using iOS 10.2.1 AuthKit.framework:
 * AKAnisetteProvisioningController @ 0x1a6d8f728 */
static int fetch_anisette_headers(struct anisette_headers *out) {
    memset(out, 0, sizeof *out);

    /* 1. UTC ISO-8601 timestamp */
    time_t now = time(NULL);
    struct tm gmt;
    gmtime_r(&now, &gmt);
    strftime(out->client_time, sizeof out->client_time, "%Y-%m-%dT%H:%M:%SZ", &gmt);

    /* 2. Client info matching iPhone SE (iPhone8,4) on iOS 10.2.1 (r18_a_native_2fa.md §3.1) */
    snprintf(out->client_info, sizeof out->client_info,
             "<iPhone8,4> <iPhone OS;10.2.1;14D27> <com.apple.AuthKit/1 (com.apple.akd/1.0)>");

    /* 3. Hardware UDID & Serial from MobileGestalt */
    if (O.MGCopyAnswer) {
        CFStringRef udid = (CFStringRef)O.MGCopyAnswer(CFSTR("UniqueDeviceID"));
        if (udid) {
            CFStringGetCString(udid, out->device_id, sizeof out->device_id, kCFStringEncodingUTF8);
            CFRelease(udid);
        }
        CFStringRef ser = (CFStringRef)O.MGCopyAnswer(CFSTR("SerialNumber"));
        if (ser) {
            CFStringGetCString(ser, out->serial, sizeof out->serial, kCFStringEncodingUTF8);
            CFRelease(ser);
        }
    }

    /* 4. Fetch genuine AKAnisetteData via AuthKit.framework (in-process ObjC -> akd XPC -> adid) */
    if (!O.getClass || !O.sel || !O.msg) {
        LOG("fetch_anisette_headers: ObjC runtime unavailable");
        return -1;
    }

    Class ctrlCls = O.getClass("AKAnisetteProvisioningController");
    if (!ctrlCls) {
        LOG("fetch_anisette_headers: AKAnisetteProvisioningController class unavailable");
        return -1;
    }

    id ctrl = MSG0(id, MSG0(id, (id)ctrlCls, "alloc"), "init");
    if (!ctrl) {
        LOG("fetch_anisette_headers: AKAnisetteProvisioningController init failed");
        return -1;
    }

    id errObj = NULL;
    id data = MSG2(id, ctrl, "fetchAnisetteDataAndProvisionIfNecessary:error:",
                   BOOL_, (BOOL_)1, id *, &errObj);
    if (!data) {
        if (errObj) {
            id desc = MSG0(id, errObj, "localizedDescription");
            const char *ds = desc ? MSG0(const char *, desc, "UTF8String") : "unknown";
            LOG("fetch_anisette_headers: akd/adid error: %s", ds ? ds : "unknown");
        } else {
            LOG("fetch_anisette_headers: nil AKAnisetteData");
        }
        MSG0(void, ctrl, "release");
        return -1;
    }

    id otp = MSG0(id, data, "oneTimePassword");
    id mid = MSG0(id, data, "machineID");
    uint64_t rinfo = MSG0(uint64_t, data, "routingInfo");

    int ok = (nsstr_to_buf(otp, out->md, sizeof out->md) == 0 &&
              nsstr_to_buf(mid, out->md_m, sizeof out->md_m) == 0);
    snprintf(out->md_rinfo, sizeof out->md_rinfo, "%llu", (unsigned long long)rinfo);

    MSG0(void, ctrl, "release");
    if (!ok) {
        secure_zero(out, sizeof *out);
        LOG("fetch_anisette_headers: empty OTP or MID");
        return -1;
    }
    return 0;
}

/* ---------- Helper: Build ClientProvidedData (cpd) dictionary ---------- */

static void dict_set_cstr(CFMutableDictionaryRef d, CFStringRef key, const char *val) {
    if (!d || !key || !val || !*val) return;
    CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, val, kCFStringEncodingUTF8);
    if (s) {
        CFDictionarySetValue(d, key, s);
        CFRelease(s);
    }
}

static CFMutableDictionaryRef build_cpd(const struct anisette_headers *ani) {
    CFMutableDictionaryRef cpd = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!cpd) return NULL;
    dict_set_cstr(cpd, CFSTR("X-Apple-I-MD"),          ani->md);
    dict_set_cstr(cpd, CFSTR("X-Apple-I-MD-M"),        ani->md_m);
    dict_set_cstr(cpd, CFSTR("X-Apple-I-MD-RINFO"),    ani->md_rinfo);
    dict_set_cstr(cpd, CFSTR("X-Mme-Device-Id"),       ani->device_id);
    dict_set_cstr(cpd, CFSTR("X-Apple-I-SRL-NO"),      ani->serial);
    dict_set_cstr(cpd, CFSTR("X-Apple-I-Client-Time"), ani->client_time);
    CFDictionarySetValue(cpd, CFSTR("bootstrap"), kCFBooleanTrue);
    CFDictionarySetValue(cpd, CFSTR("ckgen"),     kCFBooleanTrue);
    CFDictionarySetValue(cpd, CFSTR("capp"),      CFSTR("akd"));
    CFDictionarySetValue(cpd, CFSTR("loc"),       CFSTR("en_US"));
    CFDictionarySetValue(cpd, CFSTR("svct"),      CFSTR("iCloud"));
    return cpd;
}

/* ---------- HTTPS Helper (NSURLSession with genuine TLS 1.2) ---------- */

static void req_set_hdr(id req, const char *hdr, const char *val) {
    if (!req || !hdr || !val || !*val) return;
    id kh = nsstr(hdr);
    id kv = nsstr(val);
    if (kh && kv) MSG2(void, req, "setValue:forHTTPHeaderField:", id, kv, id, kh);
}

/*
 * Performs a synchronous HTTPS GET to `url_str` with Anisette + identity headers.
 * Returns HTTP status code (e.g. 200, 400, 401), or -1 on transport/TLS/timeout error.
 * Uses iOS 10.2.1 NSURLSession (genuine TLS 1.2 + TrustStore.sqlite3 validation).
 */
static int gsa_http_get(const char *url_str,
                        const struct anisette_headers *ani,
                        const char *identity_token_b64,
                        const char *security_code_or_null) {
    if (!O.getClass || !O.sel || !O.msg || !url_str || !ani || !identity_token_b64) return -1;

    Class nsurlCls = O.getClass("NSURL");
    Class reqCls   = O.getClass("NSMutableURLRequest");
    Class sessCls  = O.getClass("NSURLSession");
    Class httpCls  = O.getClass("NSHTTPURLResponse");
    if (!nsurlCls || !reqCls || !sessCls || !httpCls) return -1;

    id ustr = nsstr(url_str);
    id url  = MSG1(id, (id)nsurlCls, "URLWithString:", id, ustr);
    if (!url) return -1;

    id req = MSG1(id, (id)reqCls, "requestWithURL:", id, url);
    if (!req) return -1;

    MSG1(void, req, "setHTTPMethod:", id, nsstr("GET"));
    req_set_hdr(req, "X-Apple-Identity-Token", identity_token_b64);
    req_set_hdr(req, "X-Apple-I-MD",           ani->md);
    req_set_hdr(req, "X-Apple-I-MD-M",         ani->md_m);
    req_set_hdr(req, "X-Apple-I-MD-RINFO",     ani->md_rinfo);
    req_set_hdr(req, "X-Mme-Device-Id",        ani->device_id);
    req_set_hdr(req, "X-MMe-Client-Info",      ani->client_info);
    req_set_hdr(req, "X-Apple-I-Client-Time",  ani->client_time);
    req_set_hdr(req, "X-Apple-Locale",         "en_US");
    req_set_hdr(req, "Accept",                 "text/x-xml-plist");
    if (security_code_or_null && *security_code_or_null) {
        req_set_hdr(req, "security-code", security_code_or_null);
    }

    id session = MSG0(id, (id)sessCls, "sharedSession");
    if (!session) return -1;

    __block int status_code = -1;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    if (!sem) return -1;

    void (^handler)(id, id, id) = ^(id data, id resp, id err) {
        (void)data;
        if (!err && resp && MSG1(BOOL_, resp, "isKindOfClass:", Class, httpCls)) {
            long sc = MSG0(long, resp, "statusCode");
            status_code = (int)sc;
        }
        dispatch_semaphore_signal(sem);
    };

    id task = MSG2(id, session, "dataTaskWithRequest:completionHandler:",
                   id, req, void (^)(id, id, id), handler);
    if (!task) {
        dispatch_release(sem);
        return -1;
    }
    MSG0(void, task, "resume");

    dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, 12LL * NSEC_PER_SEC);
    if (dispatch_semaphore_wait(sem, deadline) != 0) {
        MSG0(void, task, "cancel");
        status_code = -1;
    }
    dispatch_release(sem);
    return status_code;
}

/* ---------- Helper: Extract strings/ints from CFDictionary ---------- */

static int cfdict_get_cstr(CFDictionaryRef d, CFStringRef key, char *out, size_t cap) {
    if (!d || !key || !out || cap == 0) return -1;
    CFTypeRef v = CFDictionaryGetValue(d, key);
    if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return -1;
    return CFStringGetCString((CFStringRef)v, out, (CFIndex)cap, kCFStringEncodingUTF8) ? 0 : -1;
}

static int cfdict_get_i64(CFDictionaryRef d, CFStringRef key, int64_t *out) {
    if (!d || !key || !out) return -1;
    CFTypeRef v = CFDictionaryGetValue(d, key);
    if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return -1;
    return CFNumberGetValue((CFNumberRef)v, kCFNumberSInt64Type, out) ? 0 : -1;
}

/*
 * Runs AppleIDAuthSupportCreate(false, opts, &err) + AppleIDAuthSupportAuthenticate(ctx, gsa_url, &err).
 * Caller owns returned AIASRef (must CFRelease). Returns NULL on failure.
 */
static AIASRef run_srp_auth(const char *user, const char *pass,
                            const struct anisette_headers *ani,
                            int64_t *out_ec, char *out_au, size_t out_au_cap) {
    if (out_ec) *out_ec = -1;
    if (out_au && out_au_cap) out_au[0] = '\0';

    if (!AIAS.Create || !AIAS.Authenticate || !AIAS.GetStatus ||
        !AIAS.kUsername || !AIAS.kPassword || !AIAS.kClientProvidedData || !AIAS.kClientInfo) {
        LOG("run_srp_auth: AppleIDAuthSupport symbols unavailable");
        return NULL;
    }

    CFMutableDictionaryRef cpd = build_cpd(ani);
    CFMutableDictionaryRef opts = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFURLRef url = CFURLCreateWithString(kCFAllocatorDefault, CFSTR(GSA_SERVICE_URL), NULL);
    if (!cpd || !opts || !url) {
        if (cpd) CFRelease(cpd);
        if (opts) CFRelease(opts);
        if (url) CFRelease(url);
        return NULL;
    }

    dict_set_cstr(opts, AIAS.kUsername,   user);
    dict_set_cstr(opts, AIAS.kPassword,   pass);
    dict_set_cstr(opts, AIAS.kClientInfo, ani->client_info);
    CFDictionarySetValue(opts, AIAS.kClientProvidedData, cpd);
    CFRelease(cpd);

    CFErrorRef err = NULL;
    AIASRef ctx = AIAS.Create(false, opts, &err);
    CFRelease(opts);
    if (!ctx) {
        if (err) CFRelease(err);
        CFRelease(url);
        return NULL;
    }

    Boolean ok = AIAS.Authenticate(ctx, url, &err);
    CFRelease(url);
    if (err) CFRelease(err);

    CFDictionaryRef st = AIAS.GetStatus(ctx); /* non-retained */
    if (st && CFGetTypeID(st) == CFDictionaryGetTypeID()) {
        int64_t ec = 0;
        if (cfdict_get_i64(st, CFSTR("ec"), &ec) == 0 && out_ec) *out_ec = ec;
        if (out_au && out_au_cap) cfdict_get_cstr(st, CFSTR("au"), out_au, out_au_cap);
    }

    if (!ok) {
        CFRelease((CFTypeRef)ctx);
        return NULL;
    }
    return ctx;
}

static int build_identity_token_b64(const char *adsid, const char *gs_tok,
                                    char *out_b64, size_t out_cap) {
    char raw[700];
    int n = snprintf(raw, sizeof raw, "%s:%s", adsid, gs_tok);
    if (n <= 0 || (size_t)n >= sizeof raw) {
        secure_zero(raw, sizeof raw);
        return -1;
    }
    size_t blen = base64_encode((const uint8_t *)raw, (size_t)n, out_b64, out_cap);
    secure_zero(raw, sizeof raw);
    return (blen > 0) ? 0 : -1;
}

/* ---------- GrandSlam SRP-6a Operations ---------- */

/* GSA_CMD_BEGIN:
 * 1. Fetch genuine Anisette headers via AuthKit -> akd -> com.apple.adid. */
static uint32_t handle_begin(const char *user, const char *pass, uint8_t out_sid[GSA_SID_LEN]) {
    struct anisette_headers ani;
    if (fetch_anisette_headers(&ani) != 0) {
        return GSA_STATUS_PASSTHROUGH;
    }

    if (!AIAS.CopyProvidedData || !AIAS.CopyToken) {
        LOG("handle_begin: AppleIDAuthSupport CopyProvidedData/CopyToken unavailable");
        return GSA_STATUS_PASSTHROUGH;
    }

    int64_t ec = -1;
    char au[64] = {0};
    AIASRef ctx = run_srp_auth(user, pass, &ani, &ec, au, sizeof au);
    if (!ctx) {
        return GSA_STATUS_PASSTHROUGH;
    }

    if (ec != 0 || strcmp(au, "trustedDeviceSecondaryAuth") != 0) {
        CFRelease((CFTypeRef)ctx);
        return GSA_STATUS_PASSTHROUGH;
    }

    char adsid[128] = {0}, gs_tok[512] = {0}, id_tok_b64[1024] = {0};
    CFDictionaryRef spd = AIAS.CopyProvidedData(ctx, true);
    if (spd && CFGetTypeID(spd) == CFDictionaryGetTypeID()) {
        if (AIAS.kAlternateDSID) cfdict_get_cstr(spd, AIAS.kAlternateDSID, adsid, sizeof adsid);
        if (!adsid[0]) cfdict_get_cstr(spd, CFSTR("adsid"), adsid, sizeof adsid);

        if (AIAS.kGsIdmsToken) cfdict_get_cstr(spd, AIAS.kGsIdmsToken, gs_tok, sizeof gs_tok);
        if (!gs_tok[0]) {
            /* Fallback: spd["t"]["com.apple.gs.idms.gs"]["token"] */
            CFTypeRef tmap = AIAS.kToken ? CFDictionaryGetValue(spd, AIAS.kToken) : NULL;
            if (tmap && CFGetTypeID(tmap) == CFDictionaryGetTypeID()) {
                CFTypeRef idms = CFDictionaryGetValue((CFDictionaryRef)tmap, CFSTR("com.apple.gs.idms.gs"));
                if (idms && CFGetTypeID(idms) == CFDictionaryGetTypeID()) {
                    cfdict_get_cstr((CFDictionaryRef)idms, CFSTR("token"), gs_tok, sizeof gs_tok);
                }
            }
        }
    }
    if (spd) CFRelease(spd);

    AIASTokenRef aias_tok = AIAS.CopyToken(ctx);
    CFRelease((CFTypeRef)ctx);

    if (!adsid[0] || !gs_tok[0] ||
        build_identity_token_b64(adsid, gs_tok, id_tok_b64, sizeof id_tok_b64) != 0) {
        if (aias_tok) CFRelease((CFTypeRef)aias_tok);
        secure_zero(adsid, sizeof adsid);
        secure_zero(gs_tok, sizeof gs_tok);
        secure_zero(id_tok_b64, sizeof id_tok_b64);
        return GSA_STATUS_PASSTHROUGH;
    }

    /* Trigger trusted-device push and strictly gate on HTTP 200 */
    int http_code = gsa_http_get("https://gsa.apple.com/auth/verify/trusteddevice",
                                 &ani, id_tok_b64, NULL);
    secure_zero(id_tok_b64, sizeof id_tok_b64);

    if (http_code != 200) {
        if (aias_tok) CFRelease((CFTypeRef)aias_tok);
        secure_zero(adsid, sizeof adsid);
        secure_zero(gs_tok, sizeof gs_tok);
        return GSA_STATUS_PASSTHROUGH;
    }

    arc4random_buf(out_sid, GSA_SID_LEN);
    pthread_mutex_lock(&g_sess_lock);
    struct gsa_session *s = session_alloc_locked(out_sid);
    strlcpy(s->username, user, sizeof s->username);
    strlcpy(s->password, pass, sizeof s->password);
    strlcpy(s->adsid, adsid, sizeof s->adsid);
    strlcpy(s->gs_idms_token, gs_tok, sizeof s->gs_idms_token);
    s->aias_token = aias_tok;
    pthread_mutex_unlock(&g_sess_lock);

    secure_zero(adsid, sizeof adsid);
    secure_zero(gs_tok, sizeof gs_tok);
    return GSA_STATUS_CODE_SENT;
}

/* GSA_CMD_SUBMIT:
 * 1. Look up pending session by 16-byte SID. */
static uint32_t handle_submit(const uint8_t sid[GSA_SID_LEN], const char *code6,
                              char *out_pet, size_t out_cap) {
    struct anisette_headers ani;
    if (fetch_anisette_headers(&ani) != 0) return GSA_STATUS_PASSTHROUGH;

    char user[256] = {0}, pass[256] = {0};
    char adsid[128] = {0}, gs_tok[512] = {0}, id_tok_b64[1024] = {0};
    AIASTokenRef saved_tok = NULL;

    pthread_mutex_lock(&g_sess_lock);
    struct gsa_session *s = session_find_locked(sid);
    if (!s) {
        pthread_mutex_unlock(&g_sess_lock);
        return GSA_STATUS_PASSTHROUGH;
    }
    strlcpy(user,  s->username,      sizeof user);
    strlcpy(pass,  s->password,      sizeof pass);
    strlcpy(adsid, s->adsid,         sizeof adsid);
    strlcpy(gs_tok, s->gs_idms_token, sizeof gs_tok);
    if (s->aias_token) saved_tok = (AIASTokenRef)CFRetain((CFTypeRef)s->aias_token);
    pthread_mutex_unlock(&g_sess_lock);

    int b64_ok = (build_identity_token_b64(adsid, gs_tok, id_tok_b64, sizeof id_tok_b64) == 0);
    secure_zero(adsid, sizeof adsid);
    secure_zero(gs_tok, sizeof gs_tok);
    if (!b64_ok) {
        if (saved_tok) CFRelease((CFTypeRef)saved_tok);
        secure_zero(user, sizeof user);
        secure_zero(pass, sizeof pass);
        return GSA_STATUS_PASSTHROUGH;
    }

    int http_code = gsa_http_get("https://gsa.apple.com/auth/verify/trusteddevice/securitycode",
                                 &ani, id_tok_b64, code6);
    secure_zero(id_tok_b64, sizeof id_tok_b64);

    if (http_code == 400) {
        if (saved_tok) CFRelease((CFTypeRef)saved_tok);
        secure_zero(user, sizeof user);
        secure_zero(pass, sizeof pass);
        return GSA_STATUS_BAD_CODE; /* mistyped code: let client re-prompt once */
    }
    if (http_code != 200) {
        if (saved_tok) CFRelease((CFTypeRef)saved_tok);
        secure_zero(user, sizeof user);
        secure_zero(pass, sizeof pass);
        pthread_mutex_lock(&g_sess_lock);
        struct gsa_session *s2 = session_find_locked(sid);
        if (s2) session_clear(s2);
        pthread_mutex_unlock(&g_sess_lock);
        return GSA_STATUS_PASSTHROUGH;
    }

    /* Request PET ("com.apple.gs.idms.pet") via AppleIDAuthSupportCopyAppTokensOptions */
    uint32_t ret = GSA_STATUS_PASSTHROUGH;
    if (AIAS.CopyAppTokensOptions && AIAS.CopyToken && AIAS.kClientProvidedData && AIAS.kClientInfo) {
        /* Refresh SRP master token after 2FA verification; fall back to saved_tok if needed */
        AIASTokenRef tok = NULL;
        struct anisette_headers ani2;
        if (fetch_anisette_headers(&ani2) == 0) {
            ani = ani2;
        }
        int64_t ec2 = -1;
        AIASRef ctx2 = run_srp_auth(user, pass, &ani, &ec2, NULL, 0);
        if (ctx2) {
            tok = AIAS.CopyToken(ctx2);
            CFRelease((CFTypeRef)ctx2);
        }
        if (!tok && saved_tok) {
            tok = (AIASTokenRef)CFRetain((CFTypeRef)saved_tok);
        }

        if (tok) {
            CFStringRef pet_app = CFSTR(GSA_PET_APP_ID);
            CFArrayRef apps = CFArrayCreate(kCFAllocatorDefault, (const void **)&pet_app,
                                            1, &kCFTypeArrayCallBacks);
            CFURLRef url = CFURLCreateWithString(kCFAllocatorDefault, CFSTR(GSA_SERVICE_URL), NULL);
            CFMutableDictionaryRef cpd = build_cpd(&ani);
            CFMutableDictionaryRef opts = CFDictionaryCreateMutable(
                kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

            if (apps && url && cpd && opts) {
                CFDictionarySetValue(opts, AIAS.kClientProvidedData, cpd);
                dict_set_cstr(opts, AIAS.kClientInfo, ani.client_info);

                CFErrorRef err = NULL;
                CFDictionaryRef tokens = AIAS.CopyAppTokensOptions(tok, url, apps, opts, &err);
                if (err) CFRelease(err);
                if (tokens && CFGetTypeID(tokens) == CFDictionaryGetTypeID()) {
                    CFTypeRef pet_dict = CFDictionaryGetValue(tokens, pet_app);
                    if (pet_dict && CFGetTypeID(pet_dict) == CFDictionaryGetTypeID()) {
                        if (cfdict_get_cstr((CFDictionaryRef)pet_dict, CFSTR("token"),
                                            out_pet, out_cap) == 0 && out_pet[0]) {
                            ret = GSA_STATUS_OK;
                        }
                    }
                }
                if (tokens) CFRelease(tokens);
            }
            if (apps) CFRelease(apps);
            if (url) CFRelease(url);
            if (cpd) CFRelease(cpd);
            if (opts) CFRelease(opts);
            CFRelease((CFTypeRef)tok);
        }
    }

    if (saved_tok) CFRelease((CFTypeRef)saved_tok);
    secure_zero(user, sizeof user);
    secure_zero(pass, sizeof pass);

    pthread_mutex_lock(&g_sess_lock);
    struct gsa_session *s3 = session_find_locked(sid);
    if (s3) session_clear(s3);
    pthread_mutex_unlock(&g_sess_lock);
    return ret;
}

static void handle_cancel(const uint8_t sid[GSA_SID_LEN]) {
    pthread_mutex_lock(&g_sess_lock);
    struct gsa_session *s = session_find_locked(sid);
    if (s) session_clear(s);
    pthread_mutex_unlock(&g_sess_lock);
}

/* ---------- Socket Framing & Connection Loop ---------- */

static int read_full(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    while (n) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    while (n) {
        ssize_t r = write(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int send_rsp(int fd, uint32_t status, const void *payload, uint32_t plen) {
    uint32_t hdr[3] = { GSA_MAGIC_RSP, status, plen };
    if (write_full(fd, hdr, sizeof hdr)) return -1;
    if (plen && write_full(fd, payload, plen)) return -1;
    return 0;
}

static void *conn_main(void *arg) {
    int fd = (int)(intptr_t)arg;
    void *pool = O.poolPush ? O.poolPush() : NULL;
    uint32_t h[6];
    if (read_full(fd, h, sizeof h) != 0) goto out;
    if (h[0] != GSA_MAGIC_REQ || h[1] != GSA_PROTO_VER ||
        h[4] > GSA_MAX_FIELD || h[5] > GSA_MAX_FIELD) {
        goto out;
    }

    char f1[GSA_MAX_FIELD + 1], f2[GSA_MAX_FIELD + 1];
    memset(f1, 0, sizeof f1);
    memset(f2, 0, sizeof f2);
    if ((h[4] && read_full(fd, f1, h[4]) != 0) ||
        (h[5] && read_full(fd, f2, h[5]) != 0)) {
        secure_zero(f1, sizeof f1);
        secure_zero(f2, sizeof f2);
        goto out;
    }

    uint32_t cmd = h[2];
    if (cmd == GSA_CMD_BEGIN) {
        uint8_t sid[GSA_SID_LEN];
        memset(sid, 0, sizeof sid);
        uint32_t st = handle_begin(f1, f2, sid);
        send_rsp(fd, st, (st == GSA_STATUS_CODE_SENT) ? sid : NULL,
                 (st == GSA_STATUS_CODE_SENT) ? GSA_SID_LEN : 0);
        secure_zero(sid, sizeof sid);
    } else if (cmd == GSA_CMD_SUBMIT && h[4] == GSA_SID_LEN && h[5] == 6u) {
        char pet[GSA_MAX_FIELD];
        memset(pet, 0, sizeof pet);
        uint32_t st = handle_submit((const uint8_t *)f1, f2, pet, sizeof pet);
        uint32_t plen = (st == GSA_STATUS_OK) ? (uint32_t)strlen(pet) : 0;
        send_rsp(fd, st, plen ? pet : NULL, plen);
        secure_zero(pet, sizeof pet);
    } else if (cmd == GSA_CMD_CANCEL && h[4] == GSA_SID_LEN) {
        handle_cancel((const uint8_t *)f1);
        send_rsp(fd, GSA_STATUS_PASSTHROUGH, NULL, 0);
    } else {
        send_rsp(fd, GSA_STATUS_PASSTHROUGH, NULL, 0);
    }

    secure_zero(f1, sizeof f1);
    secure_zero(f2, sizeof f2);
out:
    if (pool && O.poolPop) O.poolPop(pool);
    close(fd);
    return NULL;
}

static void load_frameworks(void) {
    void *aias = dlopen(AIAS_LIB, RTLD_LAZY);
    if (aias) {
        *(void **)&AIAS.Create               = dlsym(aias, "AppleIDAuthSupportCreate");
        *(void **)&AIAS.Authenticate         = dlsym(aias, "AppleIDAuthSupportAuthenticate");
        *(void **)&AIAS.Step                 = dlsym(aias, "AppleIDAuthSupportStep");
        *(void **)&AIAS.IsDone               = dlsym(aias, "AppleIDAuthSupportIsDone");
        *(void **)&AIAS.Success              = dlsym(aias, "AppleIDAuthSupportSuccess");
        *(void **)&AIAS.GetStatus            = dlsym(aias, "AppleIDAuthSupportGetStatus");
        *(void **)&AIAS.CopyProvidedData     = dlsym(aias, "AppleIDAuthSupportCopyProvidedData");
        *(void **)&AIAS.CopyToken            = dlsym(aias, "AppleIDAuthSupportCopyToken");
        *(void **)&AIAS.CopyAppTokensOptions = dlsym(aias, "AppleIDAuthSupportCopyAppTokensOptions");

        CFStringRef *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportUsername")))           AIAS.kUsername = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportPassword")))           AIAS.kPassword = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportClientProvidedData"))) AIAS.kClientProvidedData = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportClientInfo")))         AIAS.kClientInfo = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportStatus")))             AIAS.kStatus = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportAlternateDSID")))      AIAS.kAlternateDSID = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportGsIdmsToken")))        AIAS.kGsIdmsToken = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportGsIdmsSessionKey")))   AIAS.kGsIdmsSessionKey = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportApplication")))        AIAS.kApplication = *p;
        if ((p = (CFStringRef *)dlsym(aias, "kAppleIDAuthSupportToken")))              AIAS.kToken = *p;
    } else {
        LOG("dlopen %s failed: %s", AIAS_LIB, dlerror());
    }

    dlopen(FOUNDATION_LIB, RTLD_LAZY);
    dlopen(AUTHKIT_LIB, RTLD_LAZY);
    void *mg = dlopen(MG_LIB, RTLD_LAZY);
    if (mg) *(void **)&O.MGCopyAnswer = dlsym(mg, "MGCopyAnswer");

    *(void **)&O.getClass = dlsym(RTLD_DEFAULT, "objc_getClass");
    *(void **)&O.sel      = dlsym(RTLD_DEFAULT, "sel_registerName");
    O.msg                 = dlsym(RTLD_DEFAULT, "objc_msgSend");
    *(void **)&O.poolPush = dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPush");
    *(void **)&O.poolPop  = dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPop");
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IOLBF, 0);

    load_frameworks();

    /* Atomic 0600 socket creation in mobile-owned Caches dir (no chmod race window) */
    umask(0177);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strlcpy(sa.sun_path, SOCK_PATH, sizeof sa.sun_path);
    unlink(SOCK_PATH);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 16) < 0) {
        LOG("socket %s: %s", SOCK_PATH, strerror(errno));
        return 1;
    }
    LOG("ready on %s (uid=%u)", SOCK_PATH, (unsigned)getuid());

    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) {
            if (errno == EINTR) continue;
            LOG("accept: %s", strerror(errno));
            sleep(1);
            continue;
        }
        uid_t pu = (uid_t)-1;
        gid_t pg = (gid_t)-1;
        if (getpeereid(c, &pu, &pg) != 0 || (pu != 0 && pu != 501)) {
            LOG("rejected unauthorized peer uid=%u", (unsigned)pu);
            close(c);
            continue;
        }
        pthread_t t;
        if (pthread_create(&t, NULL, conn_main, (void *)(intptr_t)c) != 0) {
            close(c);
            continue;
        }
        pthread_detach(t);
    }
}
