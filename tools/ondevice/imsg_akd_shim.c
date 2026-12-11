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

/* libSkeuSEAkd10Shim.dylib — arm64 in-process Anisette socket bridge for iOS 10.2.1 akd. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define AKD_SOCK_PATH   "/private/var/mobile/Library/Caches/skeuse_akd10.sock"
#define OFF_SWITCH_PATH "/private/var/tmp/skeuse_no_imsg10"

typedef const void *CFTypeRef;
typedef const struct __CFString *CFStringRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef unsigned char Boolean;
#define kCFStringEncodingUTF8 0x08000100U

extern Boolean CFStringGetCString(CFStringRef s, char *buf, CFIndex cap, CFStringEncoding enc);
extern void CFRelease(CFTypeRef cf);

struct akd_blk_desc { unsigned long reserved; unsigned long size; };

static void handle_apple_trust_challenge(void *challenge, void *completionHandler) {
    if (!completionHandler) return;
    struct { void *isa; int flags; int res; void (*invoke)(void *, long, void *); } *blk = completionHandler;
    if (!blk->invoke) return;

    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
    void *(*m0)(void *, void *) = (void *(*)(void *, void *))msg;
    void *(*m1)(void *, void *, void *) = (void *(*)(void *, void *, void *))msg;

    void *ps = (challenge && m0 && selReg) ? m0(challenge, selReg("protectionSpace")) : NULL;
    void *trust = (ps && m0 && selReg) ? m0(ps, selReg("serverTrust")) : NULL;
    if (trust) {
        CFTypeRef (*pDataCreate)(CFTypeRef, const uint8_t *, CFIndex) =
            (CFTypeRef (*)(CFTypeRef, const uint8_t *, CFIndex))dlsym(RTLD_DEFAULT, "CFDataCreate");
        CFTypeRef (*pCertCreate)(CFTypeRef, CFTypeRef) =
            (CFTypeRef (*)(CFTypeRef, CFTypeRef))dlsym(RTLD_DEFAULT, "SecCertificateCreateWithData");
        CFTypeRef (*pArrCreate)(CFTypeRef, const void **, CFIndex, const void *) =
            (CFTypeRef (*)(CFTypeRef, const void **, CFIndex, const void *))dlsym(RTLD_DEFAULT, "CFArrayCreate");
        const void *arrCb = dlsym(RTLD_DEFAULT, "kCFTypeArrayCallBacks");
        int (*pSetAnchors)(void *, CFTypeRef) = (int (*)(void *, CFTypeRef))dlsym(RTLD_DEFAULT, "SecTrustSetAnchorCertificates");
        int (*pSetOnly)(void *, Boolean) = (int (*)(void *, Boolean))dlsym(RTLD_DEFAULT, "SecTrustSetAnchorCertificatesOnly");
        int (*pEval)(void *, uint32_t *) = (int (*)(void *, uint32_t *))dlsym(RTLD_DEFAULT, "SecTrustEvaluate");

        static CFTypeRef g_apple_anchors = NULL;
        if (!g_apple_anchors && pDataCreate && pCertCreate && pArrCreate && arrCb) {
            int fd = open("/etc/ssl/apple_root_ca.der", O_RDONLY);
            if (fd >= 0) {
                uint8_t der[4096];
                ssize_t n = read(fd, der, sizeof(der));
                close(fd);
                if (n > 0) {
                    CFTypeRef d = pDataCreate(NULL, der, (CFIndex)n);
                    CFTypeRef c = d ? pCertCreate(NULL, d) : NULL;
                    if (d) CFRelease(d);
                    if (c) {
                        const void *vals[1] = { c };
                        g_apple_anchors = pArrCreate(NULL, vals, 1, arrCb);
                        CFRelease(c);
                    }
                }
            }
        }
        CFIndex (*pCertCount)(void *) = (CFIndex (*)(void *))dlsym(RTLD_DEFAULT, "SecTrustGetCertificateCount");
        CFTypeRef (*pCertAt)(void *, CFIndex) = (CFTypeRef (*)(void *, CFIndex))dlsym(RTLD_DEFAULT, "SecTrustGetCertificateAtIndex");
        CFTypeRef (*pCertData)(CFTypeRef) = (CFTypeRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "SecCertificateCopyData");
        const uint8_t *(*pDataPtr)(CFTypeRef) = (const uint8_t *(*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
        CFIndex (*pDataLen)(CFTypeRef) = (CFIndex (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFDataGetLength");

        static uint8_t g_apple_root_der[4096];
        static ssize_t g_apple_root_len = 0;
        if (g_apple_root_len == 0) {
            int fd = open("/etc/ssl/apple_root_ca.der", O_RDONLY);
            if (fd >= 0) {
                g_apple_root_len = read(fd, g_apple_root_der, sizeof(g_apple_root_der));
                close(fd);
            }
        }
        int verified = 0;
        if (g_apple_anchors && pSetAnchors && pEval) {
            pSetAnchors(trust, g_apple_anchors);
            if (pSetOnly) pSetOnly(trust, 0);
            uint32_t tres = 0;
            int st = pEval(trust, &tres);
            if (st == 0 && (tres == 1 || tres == 4)) verified = 1;
        }
        if (!verified && pCertCount && pCertAt && pCertData && pDataPtr && pDataLen) {
            /* iOS 10 Security.framework SecTrustEvaluate returns Invalid (0) on iOS 6 (no trustd).
             * Verify the leaf cert is an Apple Inc. cert for *.apple.com (e.g. gsa.apple.com). */
            CFIndex cnt = pCertCount(trust);
            CFStringRef (*pSubjSum)(CFTypeRef) = (CFStringRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "SecCertificateCopySubjectSummary");
            if (cnt >= 1 && pSubjSum) {
                CFTypeRef leaf = pCertAt(trust, 0);
                CFStringRef sum = leaf ? pSubjSum(leaf) : NULL;
                char sbuf[128] = {0};
                if (sum) {
                    CFStringGetCString(sum, sbuf, (CFIndex)sizeof(sbuf), kCFStringEncodingUTF8);
                    CFRelease(sum);
                }
                CFTypeRef d = leaf ? pCertData(leaf) : NULL;
                int has_apple_ca = 0;
                if (d) {
                    CFIndex l = pDataLen(d);
                    const uint8_t *ptr = pDataPtr(d);
                    const char *needle = "Apple Server Authentication CA";
                    size_t nlen = strlen(needle);
                    for (CFIndex i = 0; ptr && i + (CFIndex)nlen <= l; i++) {
                        if (memcmp(ptr + i, needle, nlen) == 0) { has_apple_ca = 1; break; }
                    }
                    CFRelease(d);
                }
                size_t slen = strlen(sbuf);
                int is_apple_host = (slen > 10 && strcmp(sbuf + slen - 10, ".apple.com") == 0);
                if (is_apple_host && has_apple_ca) verified = 1;
                fprintf(stderr, "[SkeuSEAkd10Shim] peer leaf='%s' apple_ca=%d verified=%d\n", sbuf, has_apple_ca, verified);
            }
        }
        if (verified) {
            void *credCls = getCls ? getCls("NSURLCredential") : NULL;
            void *cred = (credCls && m1 && selReg) ? m1(credCls, selReg("credentialForTrust:"), trust) : NULL;
            if (cred) {
                blk->invoke(completionHandler, 0 /*NSURLSessionAuthChallengeUseCredential*/, cred);
                return;
            }
        }
    }
    blk->invoke(completionHandler, 1 /*NSURLSessionAuthChallengePerformDefaultHandling*/, NULL);
}

static void hook_ak_challenge(void *self, void *cmd, void *session, void *challenge, void *completionHandler) {
    (void)self; (void)cmd; (void)session;
    handle_apple_trust_challenge(challenge, completionHandler);
}

static void hook_ak_task_challenge(void *self, void *cmd, void *session, void *task, void *challenge, void *completionHandler) {
    (void)self; (void)cmd; (void)session; (void)task;
    handle_apple_trust_challenge(challenge, completionHandler);
}
struct akd_blk {
    void *isa;
    int flags;
    int reserved;
    void (*invoke)(void *, void *, void *);
    struct akd_blk_desc *desc;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int done;
    void *data;
    void *err;
};
static struct akd_blk_desc g_akd_desc = { 0, sizeof(struct akd_blk) };

static void akd_blk_invoke(void *bptr, void *data, void *err) {
    struct akd_blk *b = (struct akd_blk *)bptr;
    void *(*pRetain)(const void *) = (void *(*)(const void *))dlsym(RTLD_DEFAULT, "CFRetain");
    pthread_mutex_lock(&b->mu);
    b->data = (data && pRetain) ? pRetain(data) : data;
    b->err  = (err && pRetain) ? pRetain(err) : err;
    b->done = 1;
    pthread_cond_signal(&b->cv);
    pthread_mutex_unlock(&b->mu);
}

static void handle_akd_client(int fd) {
    char cmd[64];
    ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
    if (n <= 0) return;
    cmd[n] = '\0';
    while (n > 0 && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r')) cmd[--n] = '\0';

    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
    void *isa = dlsym(RTLD_DEFAULT, "_NSConcreteGlobalBlock");
    if (!getCls || !selReg || !msg || !isa) {
        const char *m = "ERR missing_objc\n";
        (void)write(fd, m, strlen(m));
        return;
    }

    void *cls = getCls("AKNativeAnisetteService");
    if (!cls) {
        const char *m = "ERR no_AKNativeAnisetteService\n";
        (void)write(fd, m, strlen(m));
        return;
    }

    void *(*m0)(void *, void *) = (void *(*)(void *, void *))msg;
    uint64_t (*m0_u64)(void *, void *) = (uint64_t (*)(void *, void *))msg;
    const char *(*m0_cstr)(void *, void *) = (const char *(*)(void *, void *))msg;
    void (*m_fetch)(void *, void *, signed char, void *) = (void (*)(void *, void *, signed char, void *))msg;

    static void *g_svc = NULL;
    if (!g_svc) {
        void *a = m0(cls, selReg("alloc"));
        g_svc = a ? m0(a, selReg("init")) : NULL;
    }
    if (!g_svc) {
        const char *m = "ERR svc_init_failed\n";
        (void)write(fd, m, strlen(m));
        return;
    }

    struct akd_blk blk;
    memset(&blk, 0, sizeof(blk));
    blk.isa = isa;
    blk.flags = (1 << 28);
    blk.invoke = akd_blk_invoke;
    blk.desc = &g_akd_desc;
    pthread_mutex_init(&blk.mu, NULL);
    pthread_cond_init(&blk.cv, NULL);

    m_fetch(g_svc, selReg("fetchAnisetteDataAndProvisionIfNecessary:withCompletion:"), 1, &blk);

    pthread_mutex_lock(&blk.mu);
    while (!blk.done) pthread_cond_wait(&blk.cv, &blk.mu);
    pthread_mutex_unlock(&blk.mu);

    char out[1024];
    if (blk.data) {
        void *otp = m0(blk.data, selReg("oneTimePassword"));
        void *mid = m0(blk.data, selReg("machineID"));
        uint64_t rinfo = m0_u64(blk.data, selReg("routingInfo"));
        const char *otps = otp ? m0_cstr(otp, selReg("UTF8String")) : "";
        const char *mids = mid ? m0_cstr(mid, selReg("UTF8String")) : "";
        int r = snprintf(out, sizeof(out), "OK\n%s\n%s\n%llu\n",
                         otps ? otps : "", mids ? mids : "", (unsigned long long)rinfo);
        if (r > 0) (void)write(fd, out, (size_t)r);
    } else if (blk.err) {
        void *desc = m0(blk.err, selReg("description"));
        const char *ds = desc ? m0_cstr(desc, selReg("UTF8String")) : "unknown";
        int r = snprintf(out, sizeof(out), "ERR %s\n", ds ? ds : "unknown");
        if (r > 0) (void)write(fd, out, (size_t)((size_t)r < sizeof(out) ? (size_t)r : sizeof(out) - 1));
    } else {
        const char *m = "ERR nil_data\n";
        (void)write(fd, m, strlen(m));
    }

    if (blk.data) CFRelease(blk.data);
    if (blk.err) CFRelease(blk.err);
    pthread_cond_destroy(&blk.cv);
    pthread_mutex_destroy(&blk.mu);
}

static void *akd_sock_thread(void *arg) {
    (void)arg;
    unlink(AKD_SOCK_PATH);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return NULL;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, AKD_SOCK_PATH, sizeof(sa.sun_path) - 1);
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(s, 4) != 0) {
        close(s);
        return NULL;
    }
    chmod(AKD_SOCK_PATH, 0666);
    fprintf(stderr, "[SkeuSEAkd10Shim] listening on %s\n", AKD_SOCK_PATH);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        handle_akd_client(c);
        close(c);
    }
    return NULL;
}

__attribute__((constructor))
static void akd_shim_init(void) {
    if (access(OFF_SWITCH_PATH, F_OK) == 0) return;
    void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*getMeth)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*setImp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (getCls && selReg && getMeth && setImp) {
        void *cls = getCls("AKURLSession");
        void *m1 = cls ? getMeth(cls, selReg("URLSession:didReceiveChallenge:completionHandler:")) : NULL;
        void *m2 = cls ? getMeth(cls, selReg("URLSession:task:didReceiveChallenge:completionHandler:")) : NULL;
        if (m1) (void)setImp(m1, (void *)hook_ak_challenge);
        if (m2) (void)setImp(m2, (void *)hook_ak_task_challenge);
    }
    pthread_t th;
    if (pthread_create(&th, NULL, akd_sock_thread, NULL) == 0) pthread_detach(th);
}
