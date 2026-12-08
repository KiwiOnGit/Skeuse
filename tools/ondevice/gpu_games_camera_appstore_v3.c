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

/* gpu_games_camera_appstore_v3.c — Enhanced native iOS 6 App Store compat module (v3)
 * Built, NOT verified on device (Round 21B Area F: gpu_games_camera). */
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
#include <syslog.h>
#include <mach-o/dyld.h>
#include <CoreFoundation/CoreFoundation.h>

#define OFF_PATH "/private/var/tmp/skeuse_no_appstore"

typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef void *Method;
typedef void *Ivar;
typedef void (*IMP)(void);
typedef signed char BOOL_;   /* ObjC BOOL ('c') */

static struct {
    Class (*getClass)(const char *);
    SEL (*sel)(const char *);
    Method (*inst)(Class, SEL);
    IMP (*getImp)(Method);
    IMP (*setImp)(Method, IMP);
    Class (*allocPair)(Class, const char *, size_t);
    void (*regPair)(Class);
    BOOL_ (*addMethod)(Class, SEL, IMP, const char *);
    Class (*metaClass)(const char *);
    Ivar (*getIvar)(Class, const char *);
    ptrdiff_t (*ivarOffset)(Ivar);
    void *msg;                                   /* objc_msgSend, cast per call */
    int (*trustEval)(void *, uint32_t *);        /* SecTrustEvaluate */
    int (*trustSetDate)(void *, CFDateRef);      /* SecTrustSetVerifyDate */
    unsigned char *(*sha256)(const void *, uint32_t, unsigned char *);   /* CC_SHA256 */
} R;

static struct {
    Boolean (*Equal)(CFTypeRef, CFTypeRef);
    CFComparisonResult (*StringCompare)(CFStringRef, CFStringRef, CFStringCompareFlags);
    CFMutableStringRef (*StringCreateMutableCopy)(CFAllocatorRef, CFIndex, CFStringRef);
    CFStringRef (*StringCreateWithFormat)(CFAllocatorRef, CFDictionaryRef, CFStringRef, ...);
    CFRange (*StringFind)(CFStringRef, CFStringRef, CFStringCompareFlags);
    CFIndex (*StringGetLength)(CFStringRef);
    UniChar (*StringGetCharacterAtIndex)(CFStringRef, CFIndex);
    void (*StringReplace)(CFMutableStringRef, CFRange, CFStringRef);
    CFTypeID (*StringGetTypeID)(void);
    CFStringRef (*StringCreateWithCString)(CFAllocatorRef, const char *, CFStringEncoding);
    CFURLRef (*URLCreateWithString)(CFAllocatorRef, CFStringRef, CFURLRef);
    CFTypeID (*ArrayGetTypeID)(void);
    CFIndex (*ArrayGetCount)(CFArrayRef);
    const void *(*ArrayGetValueAtIndex)(CFArrayRef, CFIndex);
    CFArrayRef (*ArrayCreate)(CFAllocatorRef, const void **, CFIndex, const CFArrayCallBacks *);
    CFTypeID (*DataGetTypeID)(void);
    CFIndex (*DataGetLength)(CFDataRef);
    const UInt8 *(*DataGetBytePtr)(CFDataRef);
    CFDataRef (*DataCreateWithBytesNoCopy)(CFAllocatorRef, const UInt8 *, CFIndex, CFAllocatorRef);
    CFDateRef (*DateCreate)(CFAllocatorRef, CFAbsoluteTime);
    CFTypeID (*DictGetTypeID)(void);
    CFIndex (*DictGetCount)(CFDictionaryRef);
    void (*DictGetKeysAndValues)(CFDictionaryRef, const void **, const void **);
    CFMutableDictionaryRef (*DictCreateMutableCopy)(CFAllocatorRef, CFIndex, CFDictionaryRef);
    void (*DictSetValue)(CFMutableDictionaryRef, const void *, const void *);
    CFDictionaryRef (*DictCreate)(CFAllocatorRef, const void **, const void **, CFIndex,
                                  const CFDictionaryKeyCallBacks *, const CFDictionaryValueCallBacks *);
    const CFArrayCallBacks *ArrayCallBacks;
    const CFDictionaryKeyCallBacks *DictKeyCallBacks;
    const CFDictionaryValueCallBacks *DictValCallBacks;
    CFAllocatorRef AllocatorNull;
} C;

enum {
    S_SF22, S_SF16, S_AX, S_PHOBOS, S_INIT, S_BAGXML, S_MZINIT, S_AUTH, S_SEARCHKEY, S_MZSTORE, S_MZSEARCH,
    S_SLASHFMT, S_BUY, S_POST, S_CT, S_FORM, S_SFHDR, S_DV6, S_DV7, S_K6, S_K7, S_SEARCHHOST, S_URLERR,
    S_SFIDKEY, S_SF_DEFAULT, S_SF_FMT, S_REDEEM, S_UA, S_REDEEM_UA, S_HTTP11, S_LOCATION, S_COUNT
};
static const char *const kStr[S_COUNT] = {
    ",22", ",16", "://ax.init.itunes.apple.com/", "://phobos.apple.com/", "://init.itunes.apple.com/",
    "/bag.xml", "/WebObjects/MZInit.woa/", "authenticateAccount", "p2-panda-search", "/MZStore.woa/wa/search",
    "/MZSearch.woa/wa/search", "%@/", "/buyProduct", "POST", "Content-Type", "application/x-www-form-urlencoded",
    "X-Apple-Store-Front", "dv6-storefront-p6bootstrap.js", "dv7-storefront-p7bootstrap.js",
    "k6-storefront-p6bootstrap.js", "k7-storefront-p7bootstrap.js",
    "://search.itunes.apple.com/", "NSURLErrorDomain",
    "storeFrontId", "143441-1,16", "%@,16", "/freeProductCodeWizard", "User-Agent",
    "iTunes/12.6.2 (Macintosh; OS X 10.9.5) AppleWebKit/625.2.8.11.9.1", "HTTP/1.1", "Location",
};
static CFStringRef S[S_COUNT];

/* Pinned bag-signing cert (work/team/r18b_1_bag_signing_cert.der, 842 bytes) */
static const uint8_t kBagCert[] = {
#include "../skeuse_bag_cert.inc"
};
static const uint8_t kBagCertSHA256[32] = {
    0xab, 0xb1, 0xce, 0x9e, 0xca, 0xc0, 0x1e, 0x2c, 0x17, 0x1b, 0x18, 0x97, 0x97, 0x8c, 0xdd, 0xa8,
    0x50, 0x11, 0xe3, 0xb1, 0x94, 0xf6, 0x82, 0x07, 0x03, 0x31, 0x5b, 0xe3, 0x0e, 0x2f, 0xe7, 0x72 };
static const uint8_t kMangledSHA256[32] = {
    0xc5, 0xb5, 0x11, 0x10, 0xc9, 0x49, 0xbf, 0x24, 0x51, 0x9c, 0x1a, 0x81, 0x67, 0x7a, 0x79, 0x2e,
    0xe3, 0xaf, 0x71, 0x2d, 0x3f, 0x91, 0x3e, 0x06, 0xcc, 0xab, 0xb0, 0x96, 0x5b, 0x69, 0x1b, 0x29 };
#define MANGLED_LEN 1263
static CFDateRef g_bag_date;   /* 2017-01-01T00:00:00Z */

/* Signed-out storefront fallback remembered from bag's storeFrontId */
static volatile uint32_t g_sf_lock;
static CFStringRef g_bag_sf_fallback; /* +1 retained under g_sf_lock */

#define SELN(s) R.sel(s)
#define MSG0(r, o, s) ((r (*)(id, SEL))R.msg)((o), SELN(s))
#define MSG1(r, o, s, t1, a1) ((r (*)(id, SEL, t1))R.msg)((o), SELN(s), (a1))
#define MSG2(r, o, s, t1, a1, t2, a2) ((r (*)(id, SEL, t1, t2))R.msg)((o), SELN(s), (a1), (a2))

static int is_str(CFTypeRef s) { return s && CFGetTypeID(s) == C.StringGetTypeID(); }
static id autorel(CFTypeRef o) { return o ? MSG0(id, (id)o, "autorelease") : NULL; }

static void sf_lock(void)   { while (__sync_lock_test_and_set(&g_sf_lock, 1U)) __asm__ volatile("yield"); }
static void sf_unlock(void) { __sync_lock_release(&g_sf_lock); }

static void remember_bag_sf(CFStringRef val) {
    if (!is_str(val) || C.StringGetLength(val) <= 0) return;
    CFStringRef formatted = C.StringCreateWithFormat(NULL, NULL, S[S_SF_FMT], val);
    if (!formatted) return;
    sf_lock();
    CFStringRef old = g_bag_sf_fallback;
    g_bag_sf_fallback = formatted;
    sf_unlock();
    if (old) CFRelease(old);
}

static CFStringRef copy_fallback_sf_c(void) {
    sf_lock();
    CFStringRef v = g_bag_sf_fallback;
    if (v) v = C.StringCreateMutableCopy(NULL, 0, v);
    sf_unlock();
    if (!v) v = C.StringCreateMutableCopy(NULL, 0, S[S_SF_DEFAULT]);
    return v;
}

static CFStringRef str_replace_c(CFStringRef s, CFStringRef from, CFStringRef to, CFStringCompareFlags fl) {
    if (!is_str(s)) return NULL;
    CFRange r = C.StringFind(s, from, fl);
    if (r.location == kCFNotFound) return NULL;
    CFMutableStringRef m = C.StringCreateMutableCopy(NULL, 0, s);
    if (m) C.StringReplace(m, r, to);
    return m;
}

static CFStringRef fix_storefront_c(CFStringRef s, int allow_fallback) {
    if (!is_str(s) || C.StringGetLength(s) == 0) {
        return allow_fallback ? copy_fallback_sf_c() : NULL;
    }
    CFRange r = C.StringFind(s, S[S_SF22], 0);
    if (r.location == kCFNotFound) return NULL;
    CFIndex end = r.location + 3;
    if (end < C.StringGetLength(s)) {
        UniChar c = C.StringGetCharacterAtIndex(s, end);
        if (c >= '0' && c <= '9') return NULL;
    }
    CFMutableStringRef m = C.StringCreateMutableCopy(NULL, 0, s);
    if (m) C.StringReplace(m, CFRangeMake(r.location, 3), S[S_SF16]);
    return m;
}

static CFStringRef url_string(id url) { return url ? (CFStringRef)MSG0(id, url, "absoluteString") : NULL; }

/* 1. dead bag hosts (+1 or NULL) */
static CFStringRef fix_host_c(CFStringRef s) {
    if (!is_str(s)) return NULL;
    const int dead[] = { S_AX, S_PHOBOS };
    for (unsigned i = 0; i < 2; i++) {
        if (C.StringFind(s, S[dead[i]], kCFCompareCaseInsensitive).location == kCFNotFound) continue;
        if (C.StringFind(s, S[S_BAGXML], 0).location == kCFNotFound &&
            C.StringFind(s, S[S_MZINIT], 0).location == kCFNotFound) return NULL;
        return str_replace_c(s, S[dead[i]], S[S_INIT], kCFCompareCaseInsensitive);
    }
    return NULL;
}

/* 2. bag keys (+1 or NULL) */
static CFStringRef fix_bag_value_c(CFStringRef key, CFStringRef v) {
    if (!is_str(key) || !is_str(v)) return NULL;
    if (C.Equal(key, S[S_SFIDKEY])) {
        remember_bag_sf(v);
        return NULL;
    }
    if (C.Equal(key, S[S_AUTH])) {
        CFIndex n = C.StringGetLength(v);
        if (n && C.StringGetCharacterAtIndex(v, n - 1) != '/') return C.StringCreateWithFormat(NULL, NULL, S[S_SLASHFMT], v);
    } else if (C.Equal(key, S[S_SEARCHKEY])) {
        return str_replace_c(v, S[S_MZSTORE], S[S_MZSEARCH], 0);
    }
    return NULL;
}

static id (*o_bag_value)(id, SEL, CFStringRef);
static id w_bag_value(id self, SEL _cmd, CFStringRef key) {
    id v = o_bag_value(self, _cmd, key);
    CFStringRef f = fix_bag_value_c(key, (CFStringRef)v);
    return f ? autorel(f) : v;
}
static id (*o_bag_url)(id, SEL, CFStringRef);
static id w_bag_url(id self, SEL _cmd, CFStringRef key) {
    id u = o_bag_url(self, _cmd, key);
    CFStringRef f = fix_bag_value_c(key, url_string(u));
    if (!f) return u;
    CFURLRef nu = C.URLCreateWithString(NULL, f, NULL);
    CFRelease(f);
    return nu ? autorel(nu) : u;
}

/* 1 + 4. request construction & _runRequestWithURL: */
static id (*o_urlop_req)(id, SEL, id);
static id w_urlop_req(id self, SEL _cmd, id url) {
    CFStringRef f = fix_host_c(url_string(url));
    CFURLRef nu = f ? C.URLCreateWithString(NULL, f, NULL) : NULL;
    if (f) CFRelease(f);
    id req = o_urlop_req(self, _cmd, nu ? (id)nu : url);
    if (nu) CFRelease(nu);
    return req;
}
static BOOL_ (*o_urlop_run)(id, SEL, id);
static BOOL_ w_urlop_run(id self, SEL _cmd, id url) {
    CFStringRef f = fix_host_c(url_string(url));
    CFURLRef nu = f ? C.URLCreateWithString(NULL, f, NULL) : NULL;
    if (f) CFRelease(f);
    BOOL_ rc = o_urlop_run(self, _cmd, nu ? (id)nu : url);
    if (nu) CFRelease(nu);
    return rc;
}
static id (*o_storeop_req)(id, SEL, id);
static id w_storeop_req(id self, SEL _cmd, id url) {
    id req = o_storeop_req(self, _cmd, url);
    CFStringRef s = url_string(url);
    if (req && is_str(s) && MSG1(BOOL_, req, "respondsToSelector:", SEL, SELN("setValue:forHTTPHeaderField:"))) {
        if (C.StringFind(s, S[S_BUY], 0).location != kCFNotFound) {
            CFStringRef method = (CFStringRef)MSG0(id, req, "HTTPMethod");
            id ct = MSG1(id, req, "valueForHTTPHeaderField:", CFStringRef, S[S_CT]);
            if (is_str(method) && C.Equal(method, S[S_POST]) && !ct)
                MSG2(void, req, "setValue:forHTTPHeaderField:", CFStringRef, S[S_FORM], CFStringRef, S[S_CT]);
        } else if (C.StringFind(s, S[S_REDEEM], 0).location != kCFNotFound) {
            MSG2(void, req, "setValue:forHTTPHeaderField:", CFStringRef, S[S_REDEEM_UA], CFStringRef, S[S_UA]);
        }
    }
    return req;
}

/* 3. storefront */
static id (*o_dev_sf)(id, SEL);
static id w_dev_sf(id self, SEL _cmd) {
    id v = o_dev_sf(self, _cmd);
    CFStringRef f = fix_storefront_c((CFStringRef)v, 1);
    return f ? autorel(f) : v;
}
static id (*o_acct_sf)(id, SEL);
static id w_acct_sf(id self, SEL _cmd) {
    id v = o_acct_sf(self, _cmd);
    CFStringRef f = fix_storefront_c((CFStringRef)v, 0);
    return f ? autorel(f) : v;
}
static void (*o_acct_set_sf)(id, SEL, CFStringRef);
static void w_acct_set_sf(id self, SEL _cmd, CFStringRef sf) {
    CFStringRef f = fix_storefront_c(sf, 0);
    o_acct_set_sf(self, _cmd, f ? f : sf);
    if (f) CFRelease(f);
}
static int is_sf_header(CFStringRef field) {
    return is_str(field) && C.StringCompare(field, S[S_SFHDR], kCFCompareCaseInsensitive) == kCFCompareEqualTo;
}
static void (*o_set_hdr)(id, SEL, CFStringRef, CFStringRef);
static void w_set_hdr(id self, SEL _cmd, CFStringRef value, CFStringRef field) {
    CFStringRef f = is_sf_header(field) ? fix_storefront_c(value, 0) : NULL;
    o_set_hdr(self, _cmd, f ? f : value, field);
    if (f) CFRelease(f);
}
static void (*o_add_hdr)(id, SEL, CFStringRef, CFStringRef);
static void w_add_hdr(id self, SEL _cmd, CFStringRef value, CFStringRef field) {
    CFStringRef f = is_sf_header(field) ? fix_storefront_c(value, 0) : NULL;
    o_add_hdr(self, _cmd, f ? f : value, field);
    if (f) CFRelease(f);
}
static void (*o_set_all_hdr)(id, SEL, CFDictionaryRef);
static void w_set_all_hdr(id self, SEL _cmd, CFDictionaryRef dict) {
    if (!dict || CFGetTypeID(dict) != C.DictGetTypeID()) {
        o_set_all_hdr(self, _cmd, dict);
        return;
    }
    CFIndex n = C.DictGetCount(dict);
    if (n <= 0 || n > 64) {
        o_set_all_hdr(self, _cmd, dict);
        return;
    }
    const void *keys[64], *vals[64];
    C.DictGetKeysAndValues(dict, keys, vals);
    CFMutableDictionaryRef copy = NULL;
    for (CFIndex i = 0; i < n; i++) {
        if (is_sf_header((CFStringRef)keys[i])) {
            CFStringRef f = fix_storefront_c((CFStringRef)vals[i], 0);
            if (f) {
                if (!copy) copy = C.DictCreateMutableCopy(NULL, n, dict);
                if (copy) C.DictSetValue(copy, keys[i], f);
                CFRelease(f);
            }
        }
    }
    o_set_all_hdr(self, _cmd, copy ? copy : dict);
    if (copy) CFRelease(copy);
}

/* 5. EV check -> normal chain evaluation */
static BOOL_ (*o_ev)(id, SEL, void *);
static BOOL_ w_ev(id self, SEL _cmd, void *trust) {
    (void)self; (void)_cmd;
    uint32_t result = 0;
    if (!trust || !R.trustEval || R.trustEval(trust, &result)) return 0;
    return result == 1 || result == 4;
}

/* 6. capability check */
static BOOL_ (*o_caps)(id, SEL, id, id *);
static BOOL_ w_caps(id self, SEL _cmd, id caps, id *mismatches) {
    (void)self; (void)_cmd; (void)caps;
    if (mismatches) *mismatches = NULL;
    return 1;
}

/* 8. bag-signing cert pin */
static int is_bag_cert(CFTypeRef d) {
    if (!d || CFGetTypeID(d) != C.DataGetTypeID()) return 0;
    CFIndex n = C.DataGetLength((CFDataRef)d);
    if (n != (CFIndex)sizeof kBagCert && n != MANGLED_LEN) return 0;
    const UInt8 *p = C.DataGetBytePtr((CFDataRef)d);
    if (!p) return 0;
    unsigned char h[32];
    R.sha256(p, (uint32_t)n, h);
    return !memcmp(h, n == MANGLED_LEN ? kMangledSHA256 : kBagCertSHA256, 32);
}
static void (*o_set_cert)(id, SEL, CFArrayRef);
static void w_set_cert(id self, SEL _cmd, CFArrayRef certs) {
    if (!certs || CFGetTypeID(certs) != C.ArrayGetTypeID() || C.ArrayGetCount(certs) != 1 ||
        !is_bag_cert(C.ArrayGetValueAtIndex(certs, 0))) {
        o_set_cert(self, _cmd, certs);
        return;
    }
    CFDataRef pin = C.DataCreateWithBytesNoCopy(NULL, kBagCert, sizeof kBagCert, C.AllocatorNull);
    CFArrayRef arr = pin ? C.ArrayCreate(NULL, (const void **)&pin, 1, C.ArrayCallBacks) : NULL;
    o_set_cert(self, _cmd, arr ? arr : certs);
    if (arr) CFRelease(arr);
    if (pin) CFRelease(pin);
    Ivar iv = R.getIvar(R.getClass("ISCertificate"), "_trust");
    void *trust = iv ? *(void **)((char *)self + R.ivarOffset(iv)) : NULL;
    if (arr && trust) R.trustSetDate(trust, g_bag_date);
}

/* 7. storefront JS redirect (dv6->dv7, k6->k7, NSHTTPURLResponse 302) */
static int js_wants(id request) {
    CFStringRef s = url_string(request ? MSG0(id, request, "URL") : NULL);
    if (!is_str(s)) return 0;
    if (C.StringFind(s, S[S_DV6], 0).location == kCFNotFound &&
        C.StringFind(s, S[S_K6], 0).location == kCFNotFound) return 0;
    return C.StringFind(s, S[S_SEARCHHOST], kCFCompareCaseInsensitive).location == kCFNotFound;
}
static BOOL_ p_canInit(id cls, SEL _cmd, id request) { (void)cls; (void)_cmd; return (BOOL_)js_wants(request); }
static id p_canonical(id cls, SEL _cmd, id request) { (void)cls; (void)_cmd; return request; }
static void p_start(id self, SEL _cmd) {
    (void)_cmd;
    id req = MSG0(id, self, "request");
    id client = MSG0(id, self, "client");
    id oldurl = MSG0(id, req, "URL");
    CFStringRef olds = url_string(oldurl);
    CFStringRef f = str_replace_c(olds, S[S_DV6], S[S_DV7], 0);
    if (!f) f = str_replace_c(olds, S[S_K6], S[S_K7], 0);
    CFURLRef nurl = f ? C.URLCreateWithString(NULL, f, NULL) : NULL;
    if (!nurl) {
        if (f) CFRelease(f);
        id err = ((id (*)(id, SEL, CFStringRef, long, id))R.msg)(R.getClass("NSError"),
                     SELN("errorWithDomain:code:userInfo:"), S[S_URLERR], -1000, NULL);
        MSG2(void, client, "URLProtocol:didFailWithError:", id, self, id, err);
        return;
    }
    id nreq = autorel(MSG0(id, req, "mutableCopy"));
    MSG1(void, nreq, "setURL:", id, (id)nurl);
    CFRelease(nurl);

    id resp = NULL;
    Class httpCls = R.getClass("NSHTTPURLResponse");
    if (httpCls && C.DictCreate && C.DictKeyCallBacks && C.DictValCallBacks) {
        const void *k = S[S_LOCATION], *v = f;
        CFDictionaryRef hdrs = C.DictCreate(NULL, &k, &v, 1, C.DictKeyCallBacks, C.DictValCallBacks);
        id raw = MSG0(id, httpCls, "alloc");
        resp = autorel(((id (*)(id, SEL, id, long, CFStringRef, CFDictionaryRef))R.msg)(
            raw, SELN("initWithURL:statusCode:HTTPVersion:headerFields:"), oldurl, 302L, S[S_HTTP11], hdrs));
        if (hdrs) CFRelease(hdrs);
    }
    if (f) CFRelease(f);
    if (!resp) {
        id raw = MSG0(id, R.getClass("NSURLResponse"), "alloc");
        resp = autorel(((id (*)(id, SEL, id, id, long, id))R.msg)(raw,
                   SELN("initWithURL:MIMEType:expectedContentLength:textEncodingName:"), oldurl, NULL, 0, NULL));
    }
    ((void (*)(id, SEL, id, id, id))R.msg)(client, SELN("URLProtocol:wasRedirectedToRequest:redirectResponse:"),
                                          self, nreq, resp);
}
static void p_stop(id self, SEL _cmd) { (void)self; (void)_cmd; }

static int g_done_store, g_done_proto, g_is_ui;

static int hook(const char *cls, const char *sel, IMP w, void *orig) {
    Class c = R.getClass(cls);
    Method m = c ? R.inst(c, SELN(sel)) : NULL;
    if (!m) return 0;
    *(IMP *)orig = R.getImp(m);
    R.setImp(m, w);
    return 1;
}

static void try_install(void) {
    if (!R.trustEval) *(void **)&R.trustEval = dlsym(RTLD_DEFAULT, "SecTrustEvaluate");
    if (!R.trustSetDate) *(void **)&R.trustSetDate = dlsym(RTLD_DEFAULT, "SecTrustSetVerifyDate");
    if (!R.sha256) *(void **)&R.sha256 = dlsym(RTLD_DEFAULT, "CC_SHA256");
    if (!g_done_store && R.getClass("ISURLBag") && R.getClass("SSDevice") && R.trustEval) {
        int n = 0;
        n += hook("ISURLBag", "valueForKey:", (IMP)w_bag_value, &o_bag_value);
        n += hook("ISURLBag", "urlForKey:", (IMP)w_bag_url, &o_bag_url);
        n += hook("ISURLOperation", "newRequestWithURL:", (IMP)w_urlop_req, &o_urlop_req);
        n += hook("ISURLOperation", "_runRequestWithURL:", (IMP)w_urlop_run, &o_urlop_run);
        n += hook("ISStoreURLOperation", "newRequestWithURL:", (IMP)w_storeop_req, &o_storeop_req);
        n += hook("SSDevice", "storeFrontIdentifier", (IMP)w_dev_sf, &o_dev_sf);
        n += hook("SSAccount", "storeFrontIdentifier", (IMP)w_acct_sf, &o_acct_sf);
        n += hook("SSAccount", "setStoreFrontIdentifier:", (IMP)w_acct_set_sf, &o_acct_set_sf);
        n += hook("NSMutableURLRequest", "setValue:forHTTPHeaderField:", (IMP)w_set_hdr, &o_set_hdr);
        n += hook("NSMutableURLRequest", "addValue:forHTTPHeaderField:", (IMP)w_add_hdr, &o_add_hdr);
        n += hook("NSMutableURLRequest", "setAllHTTPHeaderFields:", (IMP)w_set_all_hdr, &o_set_all_hdr);
        n += hook("ISURLOperation", "_isTrustExtendedValidation:", (IMP)w_ev, &o_ev);
        n += hook("ISDevice", "checkCapabilities:withMismatches:", (IMP)w_caps, &o_caps);
        if (R.trustSetDate && R.sha256 && g_bag_date)
            n += hook("ISCertificate", "setCertificateData:", (IMP)w_set_cert, &o_set_cert);
        g_done_store = 1;
        syslog(LOG_NOTICE, "skeuse_appstore_v3: %d of 14 store hooks installed", n);
    }
    if (g_is_ui && !g_done_proto && R.getClass("NSURLProtocol")) {
        Class base = R.getClass("NSURLProtocol");
        Class c = R.allocPair(base, "SkeuSEStorefrontProtocolV3", 0);
        if (c) {
            R.addMethod(c, SELN("startLoading"), (IMP)p_start, "v@:");
            R.addMethod(c, SELN("stopLoading"), (IMP)p_stop, "v@:");
            R.regPair(c);
            Class meta = R.metaClass("SkeuSEStorefrontProtocolV3");
            if (meta) {
                R.addMethod(meta, SELN("canInitWithRequest:"), (IMP)p_canInit, "c@:@");
                R.addMethod(meta, SELN("canonicalRequestForRequest:"), (IMP)p_canonical, "@@:@");
                MSG1(BOOL_, base, "registerClass:", Class, c);
                syslog(LOG_NOTICE, "skeuse_appstore_v3: storefront JS protocol registered");
            }
        }
        g_done_proto = 1;
    }
}

static void on_add_image(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    if (!g_done_store || (g_is_ui && !g_done_proto)) try_install();
}

__attribute__((constructor))
static void skeuse_appstore_v3_init(void) {
    const char *(*getprogname_)(void) = (const char *(*)(void))dlsym(RTLD_DEFAULT, "getprogname");
    const char *me = getprogname_ ? getprogname_() : NULL;
    if (!me) return;
    int ui = !strcmp(me, "AppStore") || !strcmp(me, "MobileStore");
    if (!ui && strcmp(me, "itunesstored")) return;
    int (*access_)(const char *, int) = (int (*)(const char *, int))dlsym(RTLD_DEFAULT, "access");
    if (access_ && access_(OFF_PATH, F_OK) == 0) return;

    static const struct { void **p; const char *n; } sym[] = {
        { (void **)&R.getClass, "objc_getClass" }, { (void **)&R.sel, "sel_registerName" },
        { (void **)&R.inst, "class_getInstanceMethod" }, { (void **)&R.setImp, "method_setImplementation" },
        { (void **)&R.getImp, "method_getImplementation" },
        { (void **)&R.allocPair, "objc_allocateClassPair" }, { (void **)&R.regPair, "objc_registerClassPair" },
        { (void **)&R.addMethod, "class_addMethod" }, { (void **)&R.metaClass, "objc_getMetaClass" },
        { (void **)&R.getIvar, "class_getInstanceVariable" }, { (void **)&R.ivarOffset, "ivar_getOffset" },
        { (void **)&R.msg, "objc_msgSend" },
        { (void **)&C.Equal, "CFEqual" }, { (void **)&C.StringCompare, "CFStringCompare" },
        { (void **)&C.StringCreateMutableCopy, "CFStringCreateMutableCopy" },
        { (void **)&C.StringCreateWithFormat, "CFStringCreateWithFormat" }, { (void **)&C.StringFind, "CFStringFind" },
        { (void **)&C.StringGetLength, "CFStringGetLength" },
        { (void **)&C.StringGetCharacterAtIndex, "CFStringGetCharacterAtIndex" },
        { (void **)&C.StringReplace, "CFStringReplace" }, { (void **)&C.StringGetTypeID, "CFStringGetTypeID" },
        { (void **)&C.StringCreateWithCString, "CFStringCreateWithCString" },
        { (void **)&C.URLCreateWithString, "CFURLCreateWithString" },
        { (void **)&C.ArrayGetTypeID, "CFArrayGetTypeID" }, { (void **)&C.ArrayGetCount, "CFArrayGetCount" },
        { (void **)&C.ArrayGetValueAtIndex, "CFArrayGetValueAtIndex" }, { (void **)&C.ArrayCreate, "CFArrayCreate" },
        { (void **)&C.DataGetTypeID, "CFDataGetTypeID" }, { (void **)&C.DataGetLength, "CFDataGetLength" },
        { (void **)&C.DataGetBytePtr, "CFDataGetBytePtr" },
        { (void **)&C.DataCreateWithBytesNoCopy, "CFDataCreateWithBytesNoCopy" },
        { (void **)&C.DateCreate, "CFDateCreate" },
        { (void **)&C.DictGetTypeID, "CFDictionaryGetTypeID" },
        { (void **)&C.DictGetCount, "CFDictionaryGetCount" },
        { (void **)&C.DictGetKeysAndValues, "CFDictionaryGetKeysAndValues" },
        { (void **)&C.DictCreateMutableCopy, "CFDictionaryCreateMutableCopy" },
        { (void **)&C.DictSetValue, "CFDictionarySetValue" },
        { (void **)&C.DictCreate, "CFDictionaryCreate" },
        { (void **)&C.ArrayCallBacks, "kCFTypeArrayCallBacks" },
        { (void **)&C.DictKeyCallBacks, "kCFTypeDictionaryKeyCallBacks" },
        { (void **)&C.DictValCallBacks, "kCFTypeDictionaryValueCallBacks" },
    };
    for (unsigned i = 0; i < sizeof sym / sizeof *sym; i++)
        if (!(*sym[i].p = dlsym(RTLD_DEFAULT, sym[i].n))) return;
    CFAllocatorRef *anull = (CFAllocatorRef *)dlsym(RTLD_DEFAULT, "kCFAllocatorNull");
    if (!anull) return;
    C.AllocatorNull = *anull;
    for (int i = 0; i < S_COUNT; i++)
        if (!(S[i] = C.StringCreateWithCString(NULL, kStr[i], kCFStringEncodingUTF8))) return;
    g_bag_date = C.DateCreate(NULL, 504921600.0);
    g_is_ui = ui;
    try_install();
    _dyld_register_func_for_add_image(on_add_image);
}
