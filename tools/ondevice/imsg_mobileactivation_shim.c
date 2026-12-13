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

/* libSkeuSEMobileActivation10Shim.dylib — arm64 shim for iOS 10.2.1 mobileactivationd on SkeuSE.
 * Runs under skeuse_xpc6launch; CoreTelephony and MobileGestalt answers come from CommCenter10.
 * - container_system_* -> /private/var/mobile/Library/Caches/com.apple.mobileactivationd
 * - keychain: AlwaysThisDeviceOnlyPrivate -> AlwaysThisDeviceOnly; ProductVersion/BuildVersion 10.2.1/14D27 (override via skeuse_mad_osver)
 * - control socket MAD_SOCK_PATH: state | info | tunnel1 | activate <plist>; nothing here talks to the network */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>

#define MAD_CONTAINER_BASE   "/private/var/mobile/Library/Caches/com.apple.mobileactivationd"
#define MAD_SOCK_PATH        "/private/var/tmp/skeuse_mad10.sock"
#define MAD_INFO_OUT_PATH    "/private/var/tmp/skeuse_act_info.plist"
#define OFF_SWITCH_PATH      "/private/var/tmp/skeuse_no_imsg10"
#define CONTAINER_ERROR_NONE 1ULL

typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef unsigned char Boolean;
typedef int32_t OSStatus;

#define kCFStringEncodingUTF8 0x08000100U

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef theString, char *buffer, CFIndex bufferSize, CFStringEncoding encoding);
extern CFMutableDictionaryRef CFDictionaryCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFDictionaryRef theDict);
extern const void *CFDictionaryGetValue(CFDictionaryRef theDict, const void *key);
extern void CFDictionarySetValue(CFMutableDictionaryRef theDict, const void *key, const void *value);
extern Boolean CFEqual(CFTypeRef cf1, CFTypeRef cf2);
extern void CFRelease(CFTypeRef cf);

extern const CFStringRef kSecAttrAccessible;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnly;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate;

extern OSStatus SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result);
extern OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result);
extern OSStatus SecItemDelete(CFDictionaryRef query);

extern CFTypeRef MGCopyAnswer(CFStringRef prop);
extern char *container_system_path_for_identifier(const char *identifier, uint64_t *error_out);
extern char *container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out);

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static const struct { \
        const void *replacement; \
        const void *replacee; \
    } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(uintptr_t)&_replacement, \
        (const void *)(uintptr_t)&_replacee \
    }

static int shim_disabled(void) {
    return access(OFF_SWITCH_PATH, F_OK) == 0;
}

static int ensure_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    return (mkdir(path, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int valid_group_id(const char *s) {
    if (!s || !*s) return 0;
    size_t len = 0;
    for (const char *p = s; *p; p++, len++) {
        if (len >= 96) return 0;
        char c = *p;
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
        if (c == '.' && p[1] == '.') return 0;
    }
    if (s[0] == '.') return 0;
    return 1;
}

static char *shim_container_system_path_for_identifier(const char *identifier, uint64_t *error_out) {
    if (shim_disabled()) {
        return container_system_path_for_identifier(identifier, error_out);
    }
    (void)identifier;
    if (ensure_dir(MAD_CONTAINER_BASE) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    ensure_dir(MAD_CONTAINER_BASE "/Library");
    char *res = strdup(MAD_CONTAINER_BASE);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_path_for_identifier, container_system_path_for_identifier);

static char *shim_container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out) {
    if (shim_disabled()) {
        return container_system_group_path_for_identifier(reserved, group_id, error_out);
    }
    (void)reserved;
    if (!valid_group_id(group_id) || ensure_dir(MAD_CONTAINER_BASE) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s", MAD_CONTAINER_BASE, group_id);
    if (n <= 0 || (size_t)n >= sizeof(path) || ensure_dir(path) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char lib_path[300];
    if (snprintf(lib_path, sizeof(lib_path), "%s/Library", path) > 0)
        ensure_dir(lib_path);
    char *res = strdup(path);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_group_path_for_identifier, container_system_group_path_for_identifier);

static CFDictionaryRef rewrite_sec_accessible(CFDictionaryRef dict, int *did_copy) {
    *did_copy = 0;
    if (!dict || shim_disabled()) return dict;
    const void *val = CFDictionaryGetValue(dict, kSecAttrAccessible);
    if (!val || !CFEqual(val, kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate)) {
        return dict;
    }
    CFMutableDictionaryRef mut = CFDictionaryCreateMutableCopy(NULL, 0, dict);
    if (!mut) return dict;
    CFDictionarySetValue(mut, kSecAttrAccessible, kSecAttrAccessibleAlwaysThisDeviceOnly);
    *did_copy = 1;
    return mut;
}

static OSStatus shim_SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(attributes, &copied);
    OSStatus st = SecItemAdd(eff, result);
    if (st) fprintf(stderr, "[SkeuSEMobileActivation10Shim] SecItemAdd -> %d\n", (int)st);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemAdd, SecItemAdd);

static OSStatus shim_SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(query, &copied);
    OSStatus st = SecItemCopyMatching(eff, result);
    if (st) fprintf(stderr, "[SkeuSEMobileActivation10Shim] SecItemCopyMatching -> %d\n", (int)st);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemCopyMatching, SecItemCopyMatching);

static OSStatus shim_SecItemDelete(CFDictionaryRef query) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(query, &copied);
    OSStatus st = SecItemDelete(eff);
    if (st) fprintf(stderr, "[SkeuSEMobileActivation10Shim] SecItemDelete -> %d\n", (int)st);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemDelete, SecItemDelete);

static volatile int g_trace_tunnel1 = 0;

static CFTypeRef shim_MGCopyAnswer(CFStringRef prop) {
    if (!shim_disabled() && prop) {
        char key[64];
        if (CFStringGetCString(prop, key, (CFIndex)sizeof(key), kCFStringEncodingUTF8)) {
            /* Default 10.2.1/14D27 (matches this image's mobileactivationd). Tested declaring the
             * SEP/baseband IM4M build 15.8.8/19H422 instead (turdus_merula's selection), on the
             * theory that Apple's "install the latest version of iOS" meant the declared build
             * contradicted the hardware attestation -- but deviceActivation returned the identical
             * "Activation Error" for both builds, so the declared version is NOT the cause.
             * Overridable via skeuse_mad_osver ("<product> <build>") for A/B tests without a rebuild. */
            if (strcmp(key, "ProductVersion") == 0 || strcmp(key, "BuildVersion") == 0) {
                static char prod[32] = "10.2.1", build[32] = "14D27";
                static int loaded = 0;
                if (!loaded) {
                    loaded = 1;
                    FILE *vf = fopen("/private/var/tmp/skeuse_mad_osver", "r");
                    if (vf) { char p[32], b[32]; if (fscanf(vf, "%31s %31s", p, b) == 2) { strcpy(prod, p); strcpy(build, b); } fclose(vf); }
                }
                return CFStringCreateWithCString(NULL, key[0] == 'P' ? prod : build, kCFStringEncodingUTF8);
            }
            CFTypeRef ans = MGCopyAnswer(prop);
            if (g_trace_tunnel1) {
                char abuf[128] = "(null)";
                if (ans) {
                    CFStringRef (*pDesc)(CFTypeRef) = (CFStringRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFCopyDescription");
                    CFStringRef d = pDesc ? pDesc(ans) : NULL;
                    if (d) { CFStringGetCString(d, abuf, (CFIndex)sizeof(abuf), kCFStringEncodingUTF8); CFRelease(d); }
                }
                fprintf(stderr, "[T1] MGCopyAnswer(%s) -> %.100s\n", key, abuf);
            } else if (!ans) {
                fprintf(stderr, "[SkeuSEMobileActivation10Shim] MGCopyAnswer(%s) -> NULL\n", key);
            }
            return ans;
        }
    }
    return MGCopyAnswer(prop);
}
DYLD_INTERPOSE(shim_MGCopyAnswer, MGCopyAnswer);

static void *g_mad_daemon = NULL;
static void *(*orig_mad_init)(void *, void *, void *, void *) = NULL;
#ifdef SKEUSE_SIGNIN_TRACE
static Boolean (*orig_handle_session_resp)(void *, void *, void *, void **) = NULL;
#endif

static void *hook_mad_init(void *self, void *cmd, void *ctx, void *q) {
    void *res = orig_mad_init ? orig_mad_init(self, cmd, ctx, q) : self;
    if (res) g_mad_daemon = res;
    return res;
}

#ifdef SKEUSE_SIGNIN_TRACE
static Boolean hook_handle_session_resp(void *self, void *cmd, void *data, void **err_out) {
    Boolean ok = orig_handle_session_resp ? orig_handle_session_resp(self, cmd, data, err_out) : 0;
    char ebuf[1024] = "(none)";
    if (err_out && *err_out) {
        CFStringRef (*pDesc)(CFTypeRef) = (CFStringRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFCopyDescription");
        CFStringRef d = pDesc ? pDesc(*err_out) : NULL;
        if (d) { CFStringGetCString(d, ebuf, (CFIndex)sizeof(ebuf), kCFStringEncodingUTF8); CFRelease(d); }
    }
    fprintf(stderr, "[SkeuSEMobileActivation10Shim] handleSessionResponse -> %d err=%s\n", (int)ok, ebuf);
    return ok;
}
#endif

struct mad_blk_desc { unsigned long reserved; unsigned long size; };
struct mad_blk {
    void *isa;
    int flags;
    int reserved;
    void (*invoke)(void *, void *, void *);
    struct mad_blk_desc *desc;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int done;
    int raw_result;  /* first block arg is a BOOL, not an object */
    void *result;
    void *error;
};
static struct mad_blk_desc g_blk_desc = { 0, sizeof(struct mad_blk) };

static void mad_blk_invoke(void *bptr, void *res, void *err) {
    struct mad_blk *b = (struct mad_blk *)bptr;
    void *(*pCFRetain)(const void *) = (void *(*)(const void *))dlsym(RTLD_DEFAULT, "CFRetain");
    pthread_mutex_lock(&b->mu);
    b->result = (res && pCFRetain && !b->raw_result) ? pCFRetain(res) : res;
    b->error  = (err && pCFRetain) ? pCFRetain(err) : err;
    b->done = 1;
    pthread_cond_signal(&b->cv);
    pthread_mutex_unlock(&b->mu);
}

static void cf_to_cstr(const void *obj, char *buf, size_t cap) {
    buf[0] = '\0';
    if (!obj) { snprintf(buf, cap, "(null)"); return; }
    CFStringRef (*pDesc)(CFTypeRef) = (CFStringRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFCopyDescription");
    if (!pDesc) { snprintf(buf, cap, "%p", obj); return; }
    CFStringRef d = pDesc(obj);
    if (!d) { snprintf(buf, cap, "%p", obj); return; }
    if (!CFStringGetCString(d, buf, (CFIndex)cap, kCFStringEncodingUTF8)) {
        typedef struct { CFIndex loc; CFIndex len; } skeuse_cfrange_t;
        CFIndex (*pLen)(CFStringRef) = (CFIndex (*)(CFStringRef))dlsym(RTLD_DEFAULT, "CFStringGetLength");
        skeuse_cfrange_t rng = { 0, pLen ? pLen(d) : 0 };
        CFIndex (*pGetBytes)(CFStringRef, skeuse_cfrange_t, CFStringEncoding, uint8_t, Boolean, uint8_t *, CFIndex, CFIndex *) =
            (CFIndex (*)(CFStringRef, skeuse_cfrange_t, CFStringEncoding, uint8_t, Boolean, uint8_t *, CFIndex, CFIndex *))dlsym(RTLD_DEFAULT, "CFStringGetBytes");
        CFIndex used = 0;
        if (pGetBytes && rng.len > 0) {
            pGetBytes(d, rng, kCFStringEncodingUTF8, '?', 0, (uint8_t *)buf, (CFIndex)(cap - 1), &used);
            buf[used] = '\0';
        }
    }
    CFRelease(d);
}

static CFTypeRef load_data(const char *path) {
    int ifd = open(path, O_RDONLY);
    if (ifd < 0) return NULL;
    struct stat st;
    fstat(ifd, &st);
    size_t sz = (size_t)st.st_size;
    uint8_t *buf = (uint8_t *)malloc(sz + 1);
    ssize_t nr = buf ? read(ifd, buf, sz) : -1;
    close(ifd);
    CFTypeRef (*pDataCreate)(CFAllocatorRef, const uint8_t *, CFIndex) =
        (CFTypeRef (*)(CFAllocatorRef, const uint8_t *, CFIndex))dlsym(RTLD_DEFAULT, "CFDataCreate");
    CFTypeRef cfdata = (nr > 0 && pDataCreate) ? pDataCreate(NULL, buf, (CFIndex)nr) : NULL;
    free(buf);
    return cfdata;
}

static CFTypeRef load_plist(const char *path) {
    CFTypeRef (*pPlistFromData)(CFAllocatorRef, CFTypeRef, unsigned long, long *, CFTypeRef *) =
        (CFTypeRef (*)(CFAllocatorRef, CFTypeRef, unsigned long, long *, CFTypeRef *))dlsym(RTLD_DEFAULT, "CFPropertyListCreateWithData");
    CFTypeRef cfdata = load_data(path);
    CFTypeRef plist = (cfdata && pPlistFromData) ? pPlistFromData(NULL, cfdata, 0, NULL, NULL) : NULL;
    if (cfdata) CFRelease(cfdata);
    return plist;
}

static void handle_mad_cmd(int fd, const char *cmd) {
    char reply[2048];
    if (!g_mad_daemon) {
        int n = snprintf(reply, sizeof(reply), "ERR no_daemon_instance\n");
        if (n > 0) (void)write(fd, reply, (size_t)n);
        return;
    }
    void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void (*msgSend1)(void *, void *, void *) = (void (*)(void *, void *, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
    void *isa = dlsym(RTLD_DEFAULT, "_NSConcreteGlobalBlock");
    if (!selReg || !msgSend1 || !isa) {
        const char *m = "ERR missing_objc_syms\n";
        (void)write(fd, m, strlen(m));
        return;
    }

    struct mad_blk blk;
    memset(&blk, 0, sizeof(blk));
    blk.isa = isa;
    blk.flags = (1 << 28);
    blk.invoke = mad_blk_invoke;
    blk.desc = &g_blk_desc;
    pthread_mutex_init(&blk.mu, NULL);
    pthread_cond_init(&blk.cv, NULL);

    if (strcmp(cmd, "state") == 0) {
        msgSend1(g_mad_daemon, selReg("getActivationStateWithCompletionBlock:"), &blk);
    } else if (strcmp(cmd, "info") == 0) {
        msgSend1(g_mad_daemon, selReg("createActivationInfoWithCompletionBlock:"), &blk);
    } else if (strcmp(cmd, "tunnel1") == 0) {
        g_trace_tunnel1 = 1;
        msgSend1(g_mad_daemon, selReg("createTunnel1SessionInfoWithCompletionBlock:"), &blk);
    } else if (strcmp(cmd, "unbrick") == 0) {  /* the daemon's own end-to-end flow; requests go through the send gate */
        blk.raw_result = 1;
        msgSend1(g_mad_daemon, selReg("unbrickDeviceWithCompletionBlock:"), &blk);
    } else if (strncmp(cmd, "activate ", 9) == 0 || strncmp(cmd, "tunnel1act ", 11) == 0) {
        int act = cmd[0] == 'a';
        /* handleActivationInfo: takes the parsed response, createTunnel1ActivationInfo: the raw handshake reply */
        CFTypeRef plist = act ? load_plist(strchr(cmd, ' ') + 1) : load_data(strchr(cmd, ' ') + 1);
        void (*msgSend2)(void *, void *, void *, void *) = (void (*)(void *, void *, void *, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
        if (!plist || !msgSend2) {
            if (plist) CFRelease(plist);
            const char *m = "ERR parse_plist_failed\n";
            (void)write(fd, m, strlen(m));
            pthread_cond_destroy(&blk.cv);
            pthread_mutex_destroy(&blk.mu);
            return;
        }
        msgSend2(g_mad_daemon, selReg(act ? "handleActivationInfo:withCompletionBlock:" : "createTunnel1ActivationInfo:withCompletionBlock:"),
                 (void *)plist, &blk);
        CFRelease(plist);
    } else {
        const char *m = "ERR unknown_cmd\n";
        (void)write(fd, m, strlen(m));
        pthread_cond_destroy(&blk.cv);
        pthread_mutex_destroy(&blk.mu);
        return;
    }

    pthread_mutex_lock(&blk.mu);
    while (!blk.done) pthread_cond_wait(&blk.cv, &blk.mu);
    pthread_mutex_unlock(&blk.mu);
    if (access("/private/var/tmp/skeuse_trace_all", F_OK) != 0) g_trace_tunnel1 = 0;

    if (blk.error) {
        char ebuf[2048];
        cf_to_cstr(blk.error, ebuf, sizeof(ebuf));
        int n = snprintf(reply, sizeof(reply), "ERR %s\n", ebuf);
        if (n > 0) (void)write(fd, reply, (size_t)((size_t)n < sizeof(reply) ? (size_t)n : sizeof(reply) - 1));
    } else if (strcmp(cmd, "state") == 0) {
        char sbuf[384];
        cf_to_cstr(blk.result, sbuf, sizeof(sbuf));
        int n = snprintf(reply, sizeof(reply), "OK %s\n", sbuf);
        if (n > 0) (void)write(fd, reply, (size_t)n);
    } else if (strcmp(cmd, "unbrick") == 0) {
        int n = snprintf(reply, sizeof(reply), "OK unbrick -> %d\n", (int)(uintptr_t)blk.result);
        if (n > 0) (void)write(fd, reply, (size_t)n);
    } else if ((strcmp(cmd, "info") == 0 || strcmp(cmd, "tunnel1") == 0 || strncmp(cmd, "tunnel1act ", 11) == 0) && blk.result) {
        const char *out_path = (strcmp(cmd, "tunnel1") == 0) ? "/private/var/tmp/skeuse_tunnel1.plist" : MAD_INFO_OUT_PATH;
        CFTypeRef (*pCreateData)(CFAllocatorRef, CFTypeRef, long, unsigned long, CFTypeRef *) =
            (CFTypeRef (*)(CFAllocatorRef, CFTypeRef, long, unsigned long, CFTypeRef *))dlsym(RTLD_DEFAULT, "CFPropertyListCreateData");
        const uint8_t *(*pGetPtr)(CFTypeRef) = (const uint8_t *(*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
        long (*pGetLen)(CFTypeRef) = (long (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFDataGetLength");
        CFTypeRef perr = NULL;
        CFTypeRef data = (pCreateData && pGetPtr && pGetLen) ? pCreateData(NULL, blk.result, 100, 0, &perr) : NULL;
        if (data) {
            long len = pGetLen(data);
            const uint8_t *ptr = pGetPtr(data);
            int ofd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (ofd >= 0 && ptr && len > 0) {
                (void)write(ofd, ptr, (size_t)len);
                close(ofd);
                int n = snprintf(reply, sizeof(reply), "OK written=%ld path=%s\n", len, out_path);
                if (n > 0) (void)write(fd, reply, (size_t)n);
            } else {
                if (ofd >= 0) close(ofd);
                const char *m = "ERR write_failed\n";
                (void)write(fd, m, strlen(m));
            }
            CFRelease(data);
        } else {
            char sbuf[384];
            cf_to_cstr(perr ? perr : blk.result, sbuf, sizeof(sbuf));
            int n = snprintf(reply, sizeof(reply), "ERR plist_serialize %s\n", sbuf);
            if (n > 0) (void)write(fd, reply, (size_t)n);
            if (perr) CFRelease(perr);
        }
    } else {
        const char *m = "OK (null)\n";
        (void)write(fd, m, strlen(m));
    }

    if (blk.result && !blk.raw_result) CFRelease(blk.result);
    if (blk.error) CFRelease(blk.error);
    pthread_cond_destroy(&blk.cv);
    pthread_mutex_destroy(&blk.mu);
}

static void *mad_sock_thread(void *arg) {
    (void)arg;
    unlink(MAD_SOCK_PATH);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return NULL;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, MAD_SOCK_PATH, sizeof(sa.sun_path) - 1);
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(s, 4) != 0) {
        close(s);
        return NULL;
    }
    chmod(MAD_SOCK_PATH, 0666);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        char buf[128];
        ssize_t n = read(c, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
            handle_mad_cmd(c, buf);
        }
        close(c);
    }
    return NULL;
}

extern void *IOServiceMatching(const char *name);
extern int IOServiceOpen(uint32_t svc, uint32_t task, uint32_t type, uint32_t *conn);
extern int IOConnectCallMethod(uint32_t conn, uint32_t sel, const uint64_t *inS, uint32_t inC, const void *inB, size_t inSz, uint64_t *outS, uint32_t *outC, void *outB, size_t *outSz);
extern int IOConnectCallStructMethod(uint32_t conn, uint32_t sel, const void *inB, size_t inSz, void *outB, size_t *outSz);
extern uint32_t IORegistryEntryFromPath(uint32_t mp, const char *path);

static void *tr_IOServiceMatching(const char *name) {
    void *r = IOServiceMatching(name);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] IOServiceMatching(%s) -> %p\n", name ? name : "?", r);
    return r;
}
DYLD_INTERPOSE(tr_IOServiceMatching, IOServiceMatching);

static int tr_IOServiceOpen(uint32_t svc, uint32_t task, uint32_t type, uint32_t *conn) {
    int kr = IOServiceOpen(svc, task, type, conn);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] IOServiceOpen(svc=0x%x, type=%u) -> kr=0x%x conn=0x%x\n", svc, type, kr, conn ? *conn : 0);
    return kr;
}
DYLD_INTERPOSE(tr_IOServiceOpen, IOServiceOpen);

static int tr_IOConnectCallMethod(uint32_t conn, uint32_t sel, const uint64_t *inS, uint32_t inC, const void *inB, size_t inSz, uint64_t *outS, uint32_t *outC, void *outB, size_t *outSz) {
    int kr = IOConnectCallMethod(conn, sel, inS, inC, inB, inSz, outS, outC, outB, outSz);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] IOConnectCallMethod(conn=0x%x, sel=%u, inC=%u, inSz=%zu) -> kr=0x%x\n", conn, sel, inC, inSz, kr);
    return kr;
}
DYLD_INTERPOSE(tr_IOConnectCallMethod, IOConnectCallMethod);

static int tr_IOConnectCallStructMethod(uint32_t conn, uint32_t sel, const void *inB, size_t inSz, void *outB, size_t *outSz) {
    int kr = IOConnectCallStructMethod(conn, sel, inB, inSz, outB, outSz);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] IOConnectCallStructMethod(conn=0x%x, sel=%u, inSz=%zu) -> kr=0x%x\n", conn, sel, inSz, kr);
    return kr;
}
DYLD_INTERPOSE(tr_IOConnectCallStructMethod, IOConnectCallStructMethod);

static uint32_t tr_IORegistryEntryFromPath(uint32_t mp, const char *path) {
    uint32_t r = IORegistryEntryFromPath(mp, path);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] IORegistryEntryFromPath(%s) -> 0x%x\n", path ? path : "?", r);
    return r;
}
DYLD_INTERPOSE(tr_IORegistryEntryFromPath, IORegistryEntryFromPath);

static int tr_open(const char *path, int oflag, ...) {
    int mode = 0;
    if (oflag & O_CREAT) {
        __builtin_va_list ap;
        __builtin_va_start(ap, oflag);
        mode = __builtin_va_arg(ap, int);
        __builtin_va_end(ap);
    }
    int r = open(path, oflag, mode);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] open(%s, 0x%x) -> %d (errno=%d)\n", path ? path : "?", oflag, r, r < 0 ? errno : 0);
    return r;
}
DYLD_INTERPOSE(tr_open, open);

static int tr_stat(const char *path, struct stat *st) {
    int r = stat(path, st);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] stat(%s) -> %d\n", path ? path : "?", r);
    return r;
}
DYLD_INTERPOSE(tr_stat, stat);

static int tr_lstat(const char *path, struct stat *st) {
    int r = lstat(path, st);
    if (g_trace_tunnel1) fprintf(stderr, "[T1] lstat(%s) -> %d\n", path ? path : "?", r);
    return r;
}
DYLD_INTERPOSE(tr_lstat, lstat);

static kern_return_t tr_mach_msg(mach_msg_header_t *msg, mach_msg_option_t opt, mach_msg_size_t send_sz, mach_msg_size_t rcv_sz, mach_port_name_t rcv_name, mach_msg_timeout_t timeout, mach_port_name_t notify) {
    mach_msg_id_t sid = msg ? msg->msgh_id : 0;
    mach_port_t rport = msg ? msg->msgh_remote_port : 0;
    kern_return_t kr = mach_msg(msg, opt, send_sz, rcv_sz, rcv_name, timeout, notify);
    if (g_trace_tunnel1) {
        fprintf(stderr, "[T1] mach_msg(id=%d, rport=0x%x, opt=0x%x, ssz=%u) -> kr=0x%x rep_id=%d\n",
                sid, rport, opt, send_sz, kr, msg ? msg->msgh_id : 0);
    }
    return kr;
}
DYLD_INTERPOSE(tr_mach_msg, mach_msg);

/* Send gate (docs/activation_test_plan.md gate 4): every NSURLSession request is dumped to
 * /var/tmp/skeuse_mad_req.<n>.{txt,body}. Without ALLOW_PATH it goes to a dead local port instead, so nothing
 * reaches Apple unreviewed. With it, the request is sent unchanged and the response saved as .resp.{txt,body}. */
#define ALLOW_PATH "/private/var/tmp/skeuse_mad_allow"
typedef void *id;
typedef id (*dataTask_fn)(id, void *, id, id);
static dataTask_fn orig_dataTask, orig_dataTask_local;
static int g_req_n;

static void *sel(const char *n) { return ((void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName"))(n); }
static id msg0(id o, const char *n) { return ((id (*)(id, void *))dlsym(RTLD_DEFAULT, "objc_msgSend"))(o, sel(n)); }
static id cls(const char *n) { return ((id (*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass"))(n); }

static void dump_file(const char *path, const void *p, size_t n) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { if (p && n) (void)write(fd, p, n); close(fd); }
}
static void dump_desc(int fd, const char *label, id obj) {
    char b[4096];
    cf_to_cstr(obj, b, sizeof b);
    dprintf(fd, "%s: %s\n", label, b);
}
static void dump_data(const char *path, id data) {
    const void *(*bytes)(id, void *) = (const void *(*)(id, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
    unsigned long (*len)(id, void *) = (unsigned long (*)(id, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
    dump_file(path, data ? bytes(data, sel("bytes")) : NULL, data ? len(data, sel("length")) : 0);
}

static id gate_common(dataTask_fn orig_dataTask, id self, void *cmd, id req, id handler) {
    int n = __sync_add_and_fetch(&g_req_n, 1), allow = access(ALLOW_PATH, F_OK) == 0;
    char path[96];
    snprintf(path, sizeof path, "/private/var/tmp/skeuse_mad_req.%d.txt", n);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dprintf(fd, "%s\n", allow ? "SENT" : "BLOCKED");
        dump_desc(fd, "url", msg0(msg0(req, "URL"), "absoluteString"));
        dump_desc(fd, "method", msg0(req, "HTTPMethod"));
        dump_desc(fd, "headers", msg0(req, "allHTTPHeaderFields"));
        close(fd);
    }
    snprintf(path, sizeof path, "/private/var/tmp/skeuse_mad_req.%d.body", n);
    dump_data(path, msg0(req, "HTTPBody"));
    fprintf(stderr, "[gate] request %d %s\n", n, allow ? "SENT" : "BLOCKED");
    if (!allow) {
        id (*urlWith)(id, void *, id) = (id (*)(id, void *, id))dlsym(RTLD_DEFAULT, "objc_msgSend");
        id (*str)(id, void *, const char *) = (id (*)(id, void *, const char *))dlsym(RTLD_DEFAULT, "objc_msgSend");
        id u = urlWith(cls("NSURL"), sel("URLWithString:"), str(cls("NSString"), sel("stringWithUTF8String:"), "http://127.0.0.1:9/"));
        return orig_dataTask(self, cmd, urlWith(cls("NSURLRequest"), sel("requestWithURL:"), u), handler);
    }
    void (^orig)(id, id, id) = (void (^)(id, id, id))handler;
    void (^wrap)(id, id, id) = ^(id data, id resp, id err) {
        char p2[96];
        snprintf(p2, sizeof p2, "/private/var/tmp/skeuse_mad_req.%d.resp.txt", n);
        int f2 = open(p2, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (f2 >= 0) {
            long (*code)(id, void *) = (long (*)(id, void *))dlsym(RTLD_DEFAULT, "objc_msgSend");
            dprintf(f2, "status: %ld\n", resp ? code(resp, sel("statusCode")) : -1L);
            if (resp) dump_desc(f2, "headers", msg0(resp, "allHeaderFields"));
            if (err) dump_desc(f2, "error", err);
            close(f2);
        }
        snprintf(p2, sizeof p2, "/private/var/tmp/skeuse_mad_req.%d.resp.body", n);
        dump_data(p2, data);
        if (orig) orig(data, resp, err);
    };
    return orig_dataTask(self, cmd, req, (id)wrap);
}

static id gate_dataTask(id self, void *cmd, id req, id h) { return gate_common(orig_dataTask, self, cmd, req, h); }
static id gate_dataTask_local(id self, void *cmd, id req, id h) { return gate_common(orig_dataTask_local, self, cmd, req, h); }

static void install_send_gate(void) {
    void *(*getMeth)(id, void *) = (void *(*)(id, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*setImp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    void *m = getMeth(cls("NSURLSession"), sel("dataTaskWithRequest:completionHandler:"));
    if (m) orig_dataTask = (dataTask_fn)setImp(m, (void *)gate_dataTask);
    void *m2 = getMeth(cls("__NSURLSessionLocal"), sel("dataTaskWithRequest:completionHandler:"));
    if (m2 && m2 != m) orig_dataTask_local = (dataTask_fn)setImp(m2, (void *)gate_dataTask_local);
    fprintf(stderr, "[gate] send gate %s (allow file %s)\n", m ? "installed" : "NOT INSTALLED", access(ALLOW_PATH, F_OK) ? "absent" : "present");
}

/* The FairPlay-obfuscated PSC blob in mobileactivationd 10.2.1 allow-lists the calling process by
 * __progname ("mobactivationd", "mobileactivationd", "findmydeviced", ...) and otherwise returns
 * -42902 ("Failed to create handshake request message").  The staged daemon is named
 * skeuse_mobileactivationd10 on SkeuSE, so present the genuine name. (Found with tools/emu_psc.py.) */
extern const char *__progname;

__attribute__((constructor))
static void mad_shim_init(void) {
    if (!shim_disabled()) {
        __progname = "mobileactivationd";
        (void)ensure_dir(MAD_CONTAINER_BASE);
        (void)ensure_dir(MAD_CONTAINER_BASE "/Library");
        fprintf(stderr, "[SkeuSEMobileActivation10Shim] active (os=10.2.1/14D27, base=%s)\n", MAD_CONTAINER_BASE);
        if (access("/private/var/tmp/skeuse_trace_all", F_OK) == 0) g_trace_tunnel1 = 1;
        void *(*getCls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
        void *(*selReg)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
        void *(*getMeth)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
        void *(*setImp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
        if (getCls && selReg && getMeth && setImp) {
            void *cls = getCls("MobileActivationDaemon");
            void *m = cls ? getMeth(cls, selReg("initWithContext:Queue:")) : NULL;
            if (m) orig_mad_init = (void *(*)(void *, void *, void *, void *))setImp(m, (void *)hook_mad_init);
#ifdef SKEUSE_SIGNIN_TRACE
            void *mh = cls ? getMeth(cls, selReg("handleSessionResponse:withError:")) : NULL;
            if (mh) orig_handle_session_resp = (Boolean (*)(void *, void *, void *, void **))setImp(mh, (void *)hook_handle_session_resp);
#endif
        }
        install_send_gate();
        pthread_t th;
        if (pthread_create(&th, NULL, mad_sock_thread, NULL) == 0) pthread_detach(th);
    }
}
