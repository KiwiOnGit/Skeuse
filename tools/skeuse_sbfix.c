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

/* SpringBoard: LBGetApplicationDocumentUsageInformation (tap X on an icon) never calls its completion block here and the
 * caller waits on a semaphore forever. Call the block immediately with a nil result. Off switch: /private/var/tmp/skeuse_no_sbfix.
 */
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
extern const char *getprogname(void);

static void *(*o_aa_clientInfo_c)(void *, void *) = NULL;
static void *(*o_aa_clientInfo_i)(void *, void *) = NULL;
static void *(*o_aa_resp_init)(void *, void *, void *, void *) = NULL;
static void *(*o_aa_urlreq)(void *, void *) = NULL;
static int g_aa_hooked = 0;

static void icloud_diag_log(const char *msg) {
    int (*pOpen)(const char *, int, ...) = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    int fd = pOpen ? pOpen("/private/var/tmp/skeuse_icloud_diag.log", O_WRONLY | O_CREAT | O_APPEND, 0666) : -1;
    if (fd >= 0) {
        (void)write(fd, msg, strlen(msg));
        (void)write(fd, "\n", 1);
        close(fd);
    }
}

static void *rewrite_client_info(void *nsstr) {
    if (!nsstr) return nsstr;
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
    if (!selReg || !getCls || !msg) return nsstr;
    const char *(*m_utf8)(void *, void *) = (const char *(*)(void *, void *))msg;
    void *(*m_str)(void *, void *, const char *) = (void *(*)(void *, void *, const char *))msg;
    const char *s = m_utf8(nsstr, selReg("UTF8String"));
    if (!s) return nsstr;
    const char *hit = strstr(s, "iPhone8,4");
    if (!hit) return nsstr;
    char buf[256];
    size_t pre = (size_t)(hit - s);
    if (pre + 9 + strlen(hit + 9) + 1 >= sizeof(buf)) return nsstr;
    memcpy(buf, s, pre);
    memcpy(buf + pre, "iPhone5,1", 9);
    memcpy(buf + pre + 9, hit + 9, strlen(hit + 9) + 1);
    icloud_diag_log(buf);
    void *nsCls = getCls("NSString");
    return nsCls ? m_str(nsCls, selReg("stringWithUTF8String:"), buf) : nsstr;
}

static void *w_aa_clientInfo_c(void *self, void *cmd) {
    void *res = o_aa_clientInfo_c ? o_aa_clientInfo_c(self, cmd) : NULL;
    return rewrite_client_info(res);
}

static void *w_aa_clientInfo_i(void *self, void *cmd) {
    void *res = o_aa_clientInfo_i ? o_aa_clientInfo_i(self, cmd) : NULL;
    return rewrite_client_info(res);
}

static void *(*o_nsurlconn_init)(void *, void *, void *, void *) = NULL;
static void *w_nsurlconn_init(void *self, void *cmd, void *req, void *del) {
    if (req) {
        void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
        void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
        if (selReg && msg) {
            void *(*m0)(void *, void *) = (void *(*)(void *, void *))msg;
            void *(*m1)(void *, void *, void *) = (void *(*)(void *, void *, void *))msg;
            const char *(*m_utf8)(void *, void *) = (const char *(*)(void *, void *))msg;
            unsigned long (*m_len)(void *, void *) = (unsigned long (*)(void *, void *))msg;
            void *url = m0(req, selReg("URL"));
            void *abs = url ? m0(url, selReg("absoluteString")) : NULL;
            const char *us = abs ? m_utf8(abs, selReg("UTF8String")) : "";
            if (us && strstr(us, "login_or_create")) {
                void *meth = m0(req, selReg("HTTPMethod"));
                const char *ms = meth ? m_utf8(meth, selReg("UTF8String")) : "?";
                void *body = m0(req, selReg("HTTPBody"));
                unsigned long blen = body ? m_len(body, selReg("length")) : 0;
                void *hdrs = m0(req, selReg("allHTTPHeaderFields"));
                void *keys = hdrs ? m0(hdrs, selReg("allKeys")) : NULL;
                void *kdesc = keys ? m0(keys, selReg("description")) : NULL;
                const char *ks = kdesc ? m_utf8(kdesc, selReg("UTF8String")) : "(null)";
                void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
                void *nsCls = getCls ? getCls("NSString") : NULL;
                void *(*m_str)(void *, void *, const char *) = (void *(*)(void *, void *, const char *))msg;
                void *ak = nsCls ? m_str(nsCls, selReg("stringWithUTF8String:"), "Authorization") : NULL;
                void *av = (hdrs && ak) ? m1(hdrs, selReg("objectForKey:"), ak) : NULL;
                unsigned long alen = av ? m_len(av, selReg("length")) : 0;
                const char *as = av ? m_utf8(av, selReg("UTF8String")) : "";
                void *nk = nsCls ? m_str(nsCls, selReg("stringWithUTF8String:"), "X-Mme-Nas-Qualify") : NULL;
                void *nv = (hdrs && nk) ? m1(hdrs, selReg("objectForKey:"), nk) : NULL;
                const char *ns = nv ? m_utf8(nv, selReg("UTF8String")) : "(null)";
                if (ns && !strcmp(ns, "LTQyMDUy")) {
                    /* LTQyMDUy = base64("-42052"): FairPlay/Absinthe error string, not a valid token.
                     * Strip the broken error header so setup.icloud.com doesn't immediately 401. */
                    void *mreq = m0(req, selReg("mutableCopy"));
                    if (mreq) {
                        void (*m_setv)(void *, void *, void *, void *) = (void (*)(void *, void *, void *, void *))msg;
                        m_setv(mreq, selReg("setValue:forHTTPHeaderField:"), NULL, nk);
                        req = mreq;
                        ns = "(stripped-42052)";
                    }
                }
                char lbuf[1024];
                snprintf(lbuf, sizeof(lbuf), "WIRE %s %s body_len=%lu auth_len=%lu auth_pfx=%.6s nas_qual=%.80s",
                         ms ? ms : "?", us, blen, alen, as ? as : "", ns ? ns : "(null)");
                icloud_diag_log(lbuf);
                if (body && blen > 0) {
                    const char *(*m_bytes)(void *, void *) = (const char *(*)(void *, void *))msg;
                    const char *bb = m_bytes(body, selReg("bytes"));
                    if (bb && !strstr(bb, "password")) {
                        char bbuf[600];
                        size_t cp = blen < sizeof(bbuf) - 1 ? (size_t)blen : sizeof(bbuf) - 1;
                        memcpy(bbuf, bb, cp); bbuf[cp] = '\0';
                        icloud_diag_log(bbuf);
                    }
                }
            }
        }
    }
    return o_nsurlconn_init ? o_nsurlconn_init(self, cmd, req, del) : self;
}

static void *w_aa_urlreq(void *self, void *cmd) {
    void *req = o_aa_urlreq ? o_aa_urlreq(self, cmd) : NULL;
    if (req) {
        void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
        void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
        if (selReg && msg) {
            void *(*m0)(void *, void *) = (void *(*)(void *, void *))msg;
            const char *(*m_utf8)(void *, void *) = (const char *(*)(void *, void *))msg;
            unsigned long (*m_len)(void *, void *) = (unsigned long (*)(void *, void *))msg;
            void *url = m0(req, selReg("URL"));
            void *abs = url ? m0(url, selReg("absoluteString")) : NULL;
            const char *us = abs ? m_utf8(abs, selReg("UTF8String")) : "";
            if (us && strstr(us, "login_or_create")) {
                void *body = m0(req, selReg("HTTPBody"));
                unsigned long blen = body ? m_len(body, selReg("length")) : 0;
                void *hdrs = m0(req, selReg("allHTTPHeaderFields"));
                void *keys = hdrs ? m0(hdrs, selReg("allKeys")) : NULL;
                void *kdesc = keys ? m0(keys, selReg("description")) : NULL;
                const char *ks = kdesc ? m_utf8(kdesc, selReg("UTF8String")) : "(null)";
                void *(*m1)(void *, void *, void *) = (void *(*)(void *, void *, void *))msg;
                void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
                void *nsCls = getCls ? getCls("NSString") : NULL;
                void *(*m_str)(void *, void *, const char *) = (void *(*)(void *, void *, const char *))msg;
                void *ak = nsCls ? m_str(nsCls, selReg("stringWithUTF8String:"), "Authorization") : NULL;
                void *av = (hdrs && ak) ? m1(hdrs, selReg("objectForKey:"), ak) : NULL;
                unsigned long alen = av ? m_len(av, selReg("length")) : 0;
                void *ck = nsCls ? m_str(nsCls, selReg("stringWithUTF8String:"), "X-MMe-Client-Info") : NULL;
                void *cv = (hdrs && ck) ? m1(hdrs, selReg("objectForKey:"), ck) : NULL;
                const char *cs = cv ? m_utf8(cv, selReg("UTF8String")) : "(null)";
                char lbuf[768];
                snprintf(lbuf, sizeof(lbuf), "REQ url=%s body_len=%lu auth_len=%lu client_info=%s keys=%.300s",
                         us, blen, alen, cs ? cs : "(null)", ks ? ks : "(null)");
                icloud_diag_log(lbuf);
            }
        }
    }
    return req;
}

static void *w_aa_resp_init(void *self, void *cmd, void *httpResp, void *data) {
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
    if (httpResp && selReg && msg) {
        long (*m_status)(void *, void *) = (long (*)(void *, void *))msg;
        void *(*m0)(void *, void *) = (void *(*)(void *, void *))msg;
        const char *(*m_utf8)(void *, void *) = (const char *(*)(void *, void *))msg;
        long st = m_status(httpResp, selReg("statusCode"));
        void *url = m0(httpResp, selReg("URL"));
        void *abs = url ? m0(url, selReg("absoluteString")) : NULL;
        const char *us = abs ? m_utf8(abs, selReg("UTF8String")) : "(null)";
        char line[320];
        snprintf(line, sizeof(line), "AAResponse status=%ld url=%s data=%p", st, us ? us : "(null)", data);
        icloud_diag_log(line);
        if (st != 200) {
            void *hdrs = m0(httpResp, selReg("allHeaderFields"));
            void *hdesc = hdrs ? m0(hdrs, selReg("description")) : NULL;
            const char *hs = hdesc ? m_utf8(hdesc, selReg("UTF8String")) : NULL;
            if (hs) {
                char hbuf[2048];
                snprintf(hbuf, sizeof(hbuf), "RESP_HDRS: %.1980s", hs);
                icloud_diag_log(hbuf);
            }
            void *devCls = ((void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass"))("AADeviceInfo");
            if (devCls) {
                void *udid = m0(devCls, selReg("udid"));
                void *ser  = m0(devCls, selReg("serialNumber"));
                const char *us2 = udid ? m_utf8(udid, selReg("UTF8String")) : "(null)";
                const char *ss2 = ser  ? m_utf8(ser,  selReg("UTF8String")) : "(null)";
                char dbuf[256];
                snprintf(dbuf, sizeof(dbuf), "AADeviceInfo udid=%s serial=%s", us2 ? us2 : "(null)", ss2 ? ss2 : "(null)");
                icloud_diag_log(dbuf);
            }
        }
    }
    return o_aa_resp_init ? o_aa_resp_init(self, cmd, httpResp, data) : self;
}

static void try_hook_appleaccount(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    if (g_aa_hooked) return;
    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*getInst)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*getClsM)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getClassMethod");
    void *(*setImp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!getCls || !selReg || !getInst || !getClsM || !setImp) return;
    void *devCls = getCls("AADeviceInfo");
    if (!devCls) return;
    g_aa_hooked = 1;
    void *mc = getClsM(devCls, selReg("clientInfoHeader"));
    if (mc) o_aa_clientInfo_c = (void *(*)(void *, void *))setImp(mc, (void *)w_aa_clientInfo_c);
    void *mi = getInst(devCls, selReg("clientInfoHeader"));
    if (mi) o_aa_clientInfo_i = (void *(*)(void *, void *))setImp(mi, (void *)w_aa_clientInfo_i);
    void *respCls = getCls("AAResponse");
    void *mr = respCls ? getInst(respCls, selReg("initWithHTTPResponse:data:")) : NULL;
    if (mr) o_aa_resp_init = (void *(*)(void *, void *, void *, void *))setImp(mr, (void *)w_aa_resp_init);
    const char *reqClasses[] = { "AARequest", "AASetupAssistantLoginDelegatesRequest", "AAAuthenticateRequest", NULL };
    for (int i = 0; reqClasses[i]; i++) {
        void *rc = getCls(reqClasses[i]);
        void *mq = rc ? getInst(rc, selReg("urlRequest")) : NULL;
        if (mq && !o_aa_urlreq) o_aa_urlreq = (void *(*)(void *, void *))setImp(mq, (void *)w_aa_urlreq);
    }
    void *connCls = getCls("NSURLConnection");
    void *mconn = connCls ? getInst(connCls, selReg("initWithRequest:delegate:")) : NULL;
    if (mconn && !o_nsurlconn_init) o_nsurlconn_init = (void *(*)(void *, void *, void *, void *))setImp(mconn, (void *)w_nsurlconn_init);
    icloud_diag_log("AppleAccount hooks installed");
}

struct sk_blk { void *isa; int flags; int reserved; void (*invoke)(void *, void *, void *); };

static void my_LBGetApplicationDocumentUsageInformation(void *app, void *queue, void *block) {
    (void)app; (void)queue;
    if (block) {
        struct sk_blk *b = (struct sk_blk *)block;
        b->invoke(block, NULL, NULL);
    }
}

static int (*orig_MKBGetDeviceLockState)(void *) = NULL;
extern int skeuse_sep_lock_state(void);   /* skeuse_akslock.c: the SEP's own lock state */
static int my_MKBGetDeviceLockState(void *opts) {
    int st = skeuse_sep_lock_state();
    return st >= 0 ? st : orig_MKBGetDeviceLockState ? orig_MKBGetDeviceLockState(opts) : -1;
}

/* iOS 6 asks these from MKBGetDeviceLockState inside the shared cache, where the import hook above can't reach. */
static signed char my_passcode_set(void *self, void *cmd) {
    (void)self; (void)cmd;
    int st = skeuse_sep_lock_state();
    return st >= 0 && st != 3;
}

static signed char my_passcode_locked(void *self, void *cmd) {
    (void)self; (void)cmd;
    return skeuse_sep_lock_state() == 1;
}

static void hook_passcode_objc(void) {
    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*getMeth)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*setImp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!getCls || !selReg || !getMeth || !setImp) return;
    const struct { const char *cls, *sel; void *imp; } hooks[] = {
        { "MCProfileConnection", "isPasscodeSet", (void *)my_passcode_set },
        { "SBDeviceLockController", "isPasswordProtected", (void *)my_passcode_set },
        { "SBDeviceLockController", "isPasscodeLocked", (void *)my_passcode_locked },
        { "SBDeviceLockController", "deviceIsPasscodeLocked", (void *)my_passcode_locked },
        { "SBDeviceLockController", "isPasscodeLockedOrBlocked", (void *)my_passcode_locked },
    };
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; i++) {
        void *c = getCls(hooks[i].cls);
        void *m = c ? getMeth(c, selReg(hooks[i].sel)) : NULL;
        if (m) setImp(m, hooks[i].imp);
    }
}

static void fp_trace_log(const char *msg) {
    int (*pOpen)(const char *, int, ...) = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    int fd = pOpen ? pOpen("/private/var/tmp/skeuse_fp_trace.log", O_WRONLY | O_CREAT | O_APPEND, 0666) : -1;
    if (fd >= 0) {
        char buf[512];
        int n = snprintf(buf, sizeof(buf), "[%s:%d] %s\n", getprogname() ? getprogname() : "?", (int)getpid(), msg);
        if (n > 0) (void)write(fd, buf, (size_t)n);
        close(fd);
    }
}

static uint32_t (*o_io_from_path)(uint32_t, const char *) = NULL;
static void *(*o_io_create_prop)(uint32_t, void *, void *, uint32_t) = NULL;
static void *(*o_io_matching)(const char *) = NULL;
static int (*o_io_open)(uint32_t, uint32_t, uint32_t, uint32_t *) = NULL;
static int (*o_io_call_struct)(uint32_t, uint32_t, const void *, size_t, void *, size_t *) = NULL;
static void *(*o_mg_copy)(void *) = NULL;

static void cfstr_to_c(void *cf, char *out, size_t cap) {
    out[0] = '\0';
    if (!cf) { strncpy(out, "(null)", cap - 1); return; }
    int (*f_cstr)(void *, char *, long, uint32_t) =
        (int (*)(void *, char *, long, uint32_t))dlsym(RTLD_DEFAULT, "CFStringGetCString");
    uint32_t (*f_tid)(void *) = (uint32_t (*)(void *))dlsym(RTLD_DEFAULT, "CFGetTypeID");
    uint32_t (*f_stid)(void) = (uint32_t (*)(void))dlsym(RTLD_DEFAULT, "CFStringGetTypeID");
    if (f_cstr && f_tid && f_stid && f_tid(cf) == f_stid()) {
        f_cstr(cf, out, (long)cap, 0x08000100);
    } else {
        snprintf(out, cap, "cf=%p", cf);
    }
}

static uint32_t w_io_from_path(uint32_t mp, const char *path) {
    uint32_t r = o_io_from_path ? o_io_from_path(mp, path) : 0;
    char b[256];
    snprintf(b, sizeof(b), "IORegistryEntryFromPath(%s) -> 0x%x", path ? path : "(null)", r);
    fp_trace_log(b);
    return r;
}

static void *w_io_create_prop(uint32_t entry, void *key, void *alloc, uint32_t opts) {
    char kbuf[128], b[256];
    cfstr_to_c(key, kbuf, sizeof(kbuf));
    void *r = o_io_create_prop ? o_io_create_prop(entry, key, alloc, opts) : NULL;
    snprintf(b, sizeof(b), "IORegistryEntryCreateCFProperty(0x%x, %s) -> %p", entry, kbuf, r);
    fp_trace_log(b);
    return r;
}

static void *w_io_matching(const char *name) {
    void *r = o_io_matching ? o_io_matching(name) : NULL;
    char b[256];
    snprintf(b, sizeof(b), "IOServiceMatching(%s) -> %p", name ? name : "(null)", r);
    fp_trace_log(b);
    return r;
}

static int w_io_open(uint32_t svc, uint32_t task, uint32_t type, uint32_t *conn) {
    int kr = o_io_open ? o_io_open(svc, task, type, conn) : -1;
    char b[256];
    snprintf(b, sizeof(b), "IOServiceOpen(svc=0x%x, type=%u) -> kr=0x%x conn=0x%x", svc, type, kr, conn ? *conn : 0);
    fp_trace_log(b);
    return kr;
}

static int w_io_call_struct(uint32_t conn, uint32_t sel, const void *inS, size_t inSz, void *outS, size_t *outSz) {
    size_t reqOut = outSz ? *outSz : 0;
    int kr = o_io_call_struct ? o_io_call_struct(conn, sel, inS, inSz, outS, outSz) : -1;
    char b[256];
    snprintf(b, sizeof(b), "IOConnectCallStructMethod(conn=0x%x, sel=%u, inSz=%zu, outSz=%zu->%zu) -> kr=0x%x",
             conn, sel, inSz, reqOut, outSz ? *outSz : 0, kr);
    fp_trace_log(b);
    return kr;
}

static void *w_mg_copy(void *key) {
    void *r = o_mg_copy ? o_mg_copy(key) : NULL;
    char kbuf[128], vbuf[128], b[320];
    cfstr_to_c(key, kbuf, sizeof(kbuf));
    cfstr_to_c(r, vbuf, sizeof(vbuf));
    snprintf(b, sizeof(b), "MGCopyAnswer(%s) -> %s", kbuf, vbuf);
    fp_trace_log(b);
    return r;
}

static int (*o_fp_open)(const char *, int, ...) = NULL;
static int (*o_fp_lstat)(const char *, void *) = NULL;
static int (*o_fp_sysctl)(int *, unsigned int, void *, size_t *, void *, size_t) = NULL;

static int w_fp_open(const char *path, int flags, int mode) {
    int r = o_fp_open ? o_fp_open(path, flags, mode) : -1;
    char b[320];
    snprintf(b, sizeof(b), "open(%s, 0x%x) -> %d", path ? path : "(null)", flags, r);
    fp_trace_log(b);
    return r;
}

static int w_fp_lstat(const char *path, void *st) {
    int r = o_fp_lstat ? o_fp_lstat(path, st) : -1;
    char b[320];
    snprintf(b, sizeof(b), "lstat(%s) -> %d", path ? path : "(null)", r);
    fp_trace_log(b);
    return r;
}

static int w_fp_sysctl(int *mib, unsigned int miblen, void *oldp, size_t *oldlenp, void *newp, size_t newlen) {
    int r = o_fp_sysctl ? o_fp_sysctl(mib, miblen, oldp, oldlenp, newp, newlen) : -1;
    char b[256];
    snprintf(b, sizeof(b), "sysctl(mib=[%d,%d,%d], len=%u) -> %d (oldlen=%zu)",
             miblen > 0 ? mib[0] : -1, miblen > 1 ? mib[1] : -1, miblen > 2 ? mib[2] : -1,
             miblen, r, oldlenp ? *oldlenp : 0);
    fp_trace_log(b);
    if (r == -1 && miblen == 3 && mib[0] == 1 && mib[1] == 49 && oldp && oldlenp && *oldlenp >= 64) {
        /* On iOS 10 kernel, mobile(501) cannot query KERN_PROCARGS2 for root(0) lockdownd. */
        static const char ldpath[] = "/usr/libexec/lockdownd";
        memset(oldp, 0, 64);
        *(int *)oldp = 1; /* argc = 1 */
        memcpy((char *)oldp + sizeof(int), ldpath, sizeof(ldpath));
        *oldlenp = sizeof(int) + sizeof(ldpath) + 4;
        fp_trace_log("sysctl(KERN_PROCARGS2) -> supplied /usr/libexec/lockdownd");
        return 0;
    }
    return r;
}

static void patch_addend_slot(intptr_t slide, uint32_t vmaddr, uint32_t addend, void *orig_fn, void *new_fn, int *hooked) {
    if (!orig_fn || !new_fn) return;
    uint32_t *slot = (uint32_t *)((uintptr_t)slide + (uintptr_t)vmaddr);
    uint32_t expected = (uint32_t)(uintptr_t)orig_fn + addend;
    if (*slot == expected) {
        *slot = (uint32_t)(uintptr_t)new_fn + addend;
        (*hooked)++;
    }
}

static void hook_fp_trace(void) {
    const struct mach_header *(*fn_hdr)(uint32_t) =
        (const struct mach_header *(*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_header");
    intptr_t (*fn_slide)(uint32_t) =
        (intptr_t (*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_vmaddr_slide");
    if (!fn_hdr || !fn_slide) return;
    const struct mach_header *mh = fn_hdr(0);
    intptr_t slide = fn_slide(0);
    if (!mh || mh->magic != MH_MAGIC) return;

    const struct segment_command *linkedit = NULL, *data_seg = NULL;
    const struct symtab_command *symtab = NULL;
    const struct dysymtab_command *dysymtab = NULL;
    const uint8_t *p = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *lc = (const struct load_command *)p;
        if (lc->cmd == LC_SEGMENT) {
            const struct segment_command *sg = (const struct segment_command *)lc;
            if (!strcmp(sg->segname, SEG_LINKEDIT)) linkedit = sg;
            else if (!strcmp(sg->segname, SEG_DATA)) data_seg = sg;
        } else if (lc->cmd == LC_SYMTAB) symtab = (const struct symtab_command *)lc;
        else if (lc->cmd == LC_DYSYMTAB) dysymtab = (const struct dysymtab_command *)lc;
        p += lc->cmdsize;
    }
    if (!linkedit || !data_seg || !symtab || !dysymtab) return;
    uintptr_t le_base = (uintptr_t)slide + linkedit->vmaddr - linkedit->fileoff;
    const struct nlist *syms = (const struct nlist *)(le_base + symtab->symoff);
    const char *strs = (const char *)(le_base + symtab->stroff);
    const uint32_t *ind = (const uint32_t *)(le_base + dysymtab->indirectsymoff);

    o_io_from_path = (uint32_t (*)(uint32_t, const char *))dlsym(RTLD_DEFAULT, "IORegistryEntryFromPath");
    o_io_create_prop = (void *(*)(uint32_t, void *, void *, uint32_t))dlsym(RTLD_DEFAULT, "IORegistryEntryCreateCFProperty");
    o_io_matching = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "IOServiceMatching");
    o_io_open = (int (*)(uint32_t, uint32_t, uint32_t, uint32_t *))dlsym(RTLD_DEFAULT, "IOServiceOpen");
    o_io_call_struct = (int (*)(uint32_t, uint32_t, const void *, size_t, void *, size_t *))dlsym(RTLD_DEFAULT, "IOConnectCallStructMethod");
    o_mg_copy = (void *(*)(void *))dlsym(RTLD_DEFAULT, "MGCopyAnswer");
    o_fp_open = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    o_fp_lstat = (int (*)(const char *, void *))dlsym(RTLD_DEFAULT, "lstat");
    o_fp_sysctl = (int (*)(int *, unsigned int, void *, size_t *, void *, size_t))dlsym(RTLD_DEFAULT, "sysctl");

    const struct section *sects = (const struct section *)(data_seg + 1);
    int hooked = 0;
    for (uint32_t i = 0; i < data_seg->nsects; i++) {
        uint32_t t = sects[i].flags & SECTION_TYPE;
        if (t != S_LAZY_SYMBOL_POINTERS && t != S_NON_LAZY_SYMBOL_POINTERS) continue;
        void **ptrs = (void **)((uintptr_t)slide + sects[i].addr);
        uint32_t cnt = sects[i].size / sizeof(void *);
        uint32_t base = sects[i].reserved1;
        for (uint32_t j = 0; j < cnt; j++) {
            uint32_t idx = ind[base + j];
            if (idx == INDIRECT_SYMBOL_ABS || idx == INDIRECT_SYMBOL_LOCAL || idx >= symtab->nsyms) continue;
            const char *name = strs + syms[idx].n_un.n_strx;
            if (!strcmp(name, "_IORegistryEntryFromPath")) { ptrs[j] = (void *)w_io_from_path; hooked++; }
            else if (!strcmp(name, "_IORegistryEntryCreateCFProperty")) { ptrs[j] = (void *)w_io_create_prop; hooked++; }
            else if (!strcmp(name, "_IOServiceMatching")) { ptrs[j] = (void *)w_io_matching; hooked++; }
            else if (!strcmp(name, "_IOServiceOpen")) { ptrs[j] = (void *)w_io_open; hooked++; }
            else if (!strcmp(name, "_IOConnectCallStructMethod")) { ptrs[j] = (void *)w_io_call_struct; hooked++; }
            else if (!strcmp(name, "_MGCopyAnswer")) { ptrs[j] = (void *)w_mg_copy; hooked++; }
        }
    }
    if (getprogname() && !strcmp(getprogname(), "fairplayd.N41")) {
        patch_addend_slot(slide, 0x009360A8u, 0x792DF01Eu, (void *)o_io_call_struct, (void *)w_io_call_struct, &hooked);
        patch_addend_slot(slide, 0x00935EA8u, 0x36B5129Eu, (void *)o_io_matching,    (void *)w_io_matching,    &hooked);
        patch_addend_slot(slide, 0x00935E18u, 0x68031452u, (void *)o_io_open,        (void *)w_io_open,        &hooked);
        patch_addend_slot(slide, 0x00935F18u, 0x493F8312u, (void *)o_mg_copy,        (void *)w_mg_copy,        &hooked);
        patch_addend_slot(slide, 0x00935F78u, 0x7DB62C9Au, (void *)o_fp_open,        (void *)w_fp_open,        &hooked);
        patch_addend_slot(slide, 0x00935EF4u, 0x1593037Eu, (void *)o_fp_lstat,       (void *)w_fp_lstat,       &hooked);
        patch_addend_slot(slide, 0x00935DACu, 0x4CFD959Au, (void *)o_fp_sysctl,      (void *)w_fp_sysctl,      &hooked);
    }
    char b[128];
    snprintf(b, sizeof(b), "hook_fp_trace installed (%d symbols)", hooked);
    fp_trace_log(b);
}

__attribute__((constructor))
static void skeuse_sbfix_init(void) {
    const char *n = getprogname();
    if (!n || access("/private/var/tmp/skeuse_no_sbfix", F_OK) == 0)
        return;
    if (strcmp(n, "absinthed") == 0 || strcmp(n, "fairplayd.N41") == 0) {
        hook_fp_trace();
        return;
    }
    if (strcmp(n, "Preferences") == 0 || strcmp(n, "Setup") == 0 || strcmp(n, "accountsd") == 0) {
        void (*regAdd)(void (*)(const struct mach_header *, intptr_t)) =
            (void (*)(void (*)(const struct mach_header *, intptr_t)))dlsym(RTLD_DEFAULT, "_dyld_register_func_for_add_image");
        if (regAdd) regAdd(try_hook_appleaccount);
        try_hook_appleaccount(NULL, 0);
        return;
    }
    if (strcmp(n, "SpringBoard") != 0)
        return;
    const struct mach_header *(*fn_hdr)(uint32_t) =
        (const struct mach_header *(*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_header");
    intptr_t (*fn_slide)(uint32_t) =
        (intptr_t (*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_vmaddr_slide");
    if (!fn_hdr || !fn_slide) return;
    const struct mach_header *mh = fn_hdr(0);
    intptr_t slide = fn_slide(0);
    if (!mh || mh->magic != MH_MAGIC) return;

    const struct segment_command *linkedit = NULL, *data_seg = NULL;
    const struct symtab_command *symtab = NULL;
    const struct dysymtab_command *dysymtab = NULL;
    const uint8_t *p = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *lc = (const struct load_command *)p;
        if (lc->cmd == LC_SEGMENT) {
            const struct segment_command *sg = (const struct segment_command *)lc;
            if (!strcmp(sg->segname, SEG_LINKEDIT)) linkedit = sg;
            else if (!strcmp(sg->segname, SEG_DATA)) data_seg = sg;
        } else if (lc->cmd == LC_SYMTAB) symtab = (const struct symtab_command *)lc;
        else if (lc->cmd == LC_DYSYMTAB) dysymtab = (const struct dysymtab_command *)lc;
        p += lc->cmdsize;
    }
    if (!linkedit || !data_seg || !symtab || !dysymtab) return;
    uintptr_t le_base = (uintptr_t)slide + linkedit->vmaddr - linkedit->fileoff;
    const struct nlist *syms = (const struct nlist *)(le_base + symtab->symoff);
    const char *strs = (const char *)(le_base + symtab->stroff);
    const uint32_t *ind = (const uint32_t *)(le_base + dysymtab->indirectsymoff);

    const struct section *sects = (const struct section *)(data_seg + 1);
    for (uint32_t i = 0; i < data_seg->nsects; i++) {
        uint32_t t = sects[i].flags & SECTION_TYPE;
        if (t != S_LAZY_SYMBOL_POINTERS && t != S_NON_LAZY_SYMBOL_POINTERS) continue;
        void **ptrs = (void **)((uintptr_t)slide + sects[i].addr);
        uint32_t cnt = sects[i].size / sizeof(void *);
        uint32_t base = sects[i].reserved1;
        for (uint32_t j = 0; j < cnt; j++) {
            uint32_t idx = ind[base + j];
            if (idx == INDIRECT_SYMBOL_ABS || idx == INDIRECT_SYMBOL_LOCAL || idx >= symtab->nsyms) continue;
            const char *name = strs + syms[idx].n_un.n_strx;
            if (!strcmp(name, "_LBGetApplicationDocumentUsageInformation"))
                ptrs[j] = (void *)my_LBGetApplicationDocumentUsageInformation;
            else if (!strcmp(name, "_MKBGetDeviceLockState")) {
                if (!orig_MKBGetDeviceLockState)
                    orig_MKBGetDeviceLockState = (int (*)(void *))dlsym(RTLD_DEFAULT, "MKBGetDeviceLockState");
                ptrs[j] = (void *)my_MKBGetDeviceLockState;
            }
        }
    }
    hook_passcode_objc();
}
