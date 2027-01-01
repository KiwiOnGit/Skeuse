/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* libSkeuSECC10Shim: loaded into the iOS 10.2.1 CommCenter (skeuse_commcenter10, dyld64).
 * os_log goes nowhere under iOS 6, and the 32-bit ReportCrash can't read arm64 crashes:
 * this decodes os_log calls to /var/tmp/cc10.log and writes a backtrace there on a fatal signal. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/ucontext.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>

#define LOG_PATH "/private/var/tmp/cc10.log"
#define DYLD_INTERPOSE(_r, _e) \
    __attribute__((used)) static struct { const void *r; const void *e; } _interpose_##_e \
    __attribute__((section("__DATA,__interpose"))) = { (const void *)&_r, (const void *)&_e };

static int g_fd = -1;

static void out(const char *s, size_t n) {
    if (g_fd < 0) return;
    if (write(g_fd, s, n) > 0 && lseek(g_fd, 0, SEEK_CUR) > (16 << 20)) {  /* keep <= 2 x 16 MB */
        rename(LOG_PATH, LOG_PATH ".old");
        int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644), old = g_fd;
        g_fd = fd;
        close(old);
    }
}

static void outf(const char *fmt, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) out(b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}

/* --- os_log --- */
typedef const void *CFTypeRef;
extern void _os_log_impl(void *dso, void *log, uint8_t type, const char *fmt, uint8_t *buf, uint32_t size);

static void obj_desc(const void *o, char *d, size_t cap) {
    static CFTypeRef (*copyDesc)(CFTypeRef);
    static int (*getC)(CFTypeRef, char *, long, uint32_t);
    static void (*rel)(CFTypeRef);
    if (!copyDesc) {
        copyDesc = (CFTypeRef (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFCopyDescription");
        getC = (int (*)(CFTypeRef, char *, long, uint32_t))dlsym(RTLD_DEFAULT, "CFStringGetCString");
        rel = (void (*)(CFTypeRef))dlsym(RTLD_DEFAULT, "CFRelease");
    }
    snprintf(d, cap, "%p", o);
    if (!o || !copyDesc || !getC || !rel) return;
    CFTypeRef s = copyDesc(o);
    if (s) { if (!getC(s, d, (long)cap, 0x08000100)) snprintf(d, cap, "%p", o); rel(s); }
}

/* buf: [flags][count] then per arg [desc: type<<4 | flags][size][data] */
static void render(const char *tag, const char *fmt, const uint8_t *buf, uint32_t size) {
    char line[2048];
    size_t L = 0;
    const uint8_t *p = buf ? buf + 2 : 0, *end = buf ? buf + size : 0;
    int n = (buf && size >= 2) ? buf[1] : 0;
    L += (size_t)snprintf(line, sizeof line, "%s ", tag);
    for (const char *f = fmt ? fmt : "(null)"; *f && L < sizeof line - 64; f++) {
        if (*f != '%') { line[L++] = *f; continue; }
        if (f[1] == '%') { line[L++] = '%'; f++; continue; }
        f++;
        if (*f == '{') { while (*f && *f != '}') f++; if (*f) f++; }
        while (*f && strchr("-+ #0123456789.*hlqjztL", *f)) f++;
        char conv = *f ? *f : 's';
        if (!*f) f--;
        if (n <= 0 || !p || p + 2 > end) { L += (size_t)snprintf(line + L, sizeof line - L, "<?>"); continue; }
        uint8_t desc = p[0], sz = p[1];
        const uint8_t *d = p + 2;
        p += 2 + sz; n--;
        if (p > end) break;
        uint64_t v = 0;
        memcpy(&v, d, sz > 8 ? 8 : sz);
        char tmp[512];
        int type = desc >> 4;
        if (type == 2 && v)               snprintf(tmp, sizeof tmp, "%s", (const char *)(uintptr_t)v);
        else if (type == 4)               obj_desc((const void *)(uintptr_t)v, tmp, sizeof tmp);
        else if (conv == 'x' || conv == 'X' || conv == 'p') snprintf(tmp, sizeof tmp, "0x%llx", (unsigned long long)v);
        else if (conv == 'u')             snprintf(tmp, sizeof tmp, "%llu", (unsigned long long)v);
        else if (sz == 4)                 snprintf(tmp, sizeof tmp, "%d", (int32_t)v);
        else                              snprintf(tmp, sizeof tmp, "%lld", (long long)v);
        L += (size_t)snprintf(line + L, sizeof line - L, "%s", tmp);
        if (L >= sizeof line - 2) L = sizeof line - 2;
    }
    line[L++] = '\n';
    out(line, L);
}

static __thread int g_in_log;  /* CF description calls can log themselves */
static void my_os_log_impl(void *dso, void *log, uint8_t type, const char *fmt, uint8_t *buf, uint32_t size) {
    (void)dso; (void)log;
    if (g_in_log) return;
    g_in_log = 1;
    render(type == 0x10 ? "E" : type == 0x11 ? "F" : type == 2 ? "D" : type == 1 ? "i" : "I", fmt, buf, size);
    g_in_log = 0;
}
/* info/debug are off without logd: enable everything so ABM/baseband logging shows up */
extern _Bool os_log_type_enabled(void *log, uint8_t type);
static _Bool my_os_log_type_enabled(void *log, uint8_t type) { (void)log; (void)type; return 1; }
DYLD_INTERPOSE(my_os_log_type_enabled, os_log_type_enabled)

/* --- notify: log each result; a failed registration gets a placeholder token (no deliveries) --- */
typedef void *dispatch_queue_t;
extern uint32_t notify_register_dispatch(const char *name, int *tok, dispatch_queue_t q, void *handler);
extern uint32_t notify_register_check(const char *name, int *tok);
extern uint32_t notify_register_mach_port(const char *name, uint32_t *port, int flags, int *tok);
extern uint32_t notify_post(const char *name);
static int g_fake_tok = 0x7f000000;

static uint32_t my_notify_register_dispatch(const char *name, int *tok, dispatch_queue_t q, void *h) {
    uint32_t st = notify_register_dispatch(name, tok, q, h);
    outf("N register_dispatch %s -> %u%s\n", name, st, st ? " FALLBACK" : "");
    if (st && tok) { *tok = __sync_add_and_fetch(&g_fake_tok, 1); st = 0; }
    return st;
}
static uint32_t my_notify_register_check(const char *name, int *tok) {
    uint32_t st = notify_register_check(name, tok);
    outf("N register_check %s -> %u%s\n", name, st, st ? " FALLBACK" : "");
    if (st && tok) { *tok = __sync_add_and_fetch(&g_fake_tok, 1); st = 0; }
    return st;
}
static uint32_t my_notify_register_mach_port(const char *name, uint32_t *port, int flags, int *tok) {
    uint32_t st = notify_register_mach_port(name, port, flags, tok);
    outf("N register_mach_port %s -> %u\n", name, st);
    return st;
}
static uint32_t my_notify_post(const char *name) {
    uint32_t st = notify_post(name);
    outf("N post %s -> %u\n", name, st);
    return st;
}
DYLD_INTERPOSE(my_notify_register_dispatch, notify_register_dispatch)
DYLD_INTERPOSE(my_notify_register_check, notify_register_check)
DYLD_INTERPOSE(my_notify_register_mach_port, notify_register_mach_port)
DYLD_INTERPOSE(my_notify_post, notify_post)

#ifndef LOG_ONLY  /* -DLOG_ONLY (libSkeuSELog10): just the os_log capture, for other iOS 10 daemons */
/* --- carrier bundle signature check: log what CarrierBundleUtilities reports --- */
typedef void (*cb_log_fn)(const char *);
extern void _ZN19CBSignUtilityLogger14setLogFunctionEPFvPKcE(void *self, cb_log_fn fn);
extern int SecKeyRawVerify(const void *key, uint32_t pad, const uint8_t *signed_data, size_t signed_len,
                           const uint8_t *sig, size_t sig_len);
static void cb_log(const char *m) { outf("CB %s\n", m ? m : "(null)"); }
static void my_cb_set_log(void *self, cb_log_fn fn) {
    (void)fn;
    _ZN19CBSignUtilityLogger14setLogFunctionEPFvPKcE(self, cb_log);
}
static int my_SecKeyRawVerify(const void *key, uint32_t pad, const uint8_t *d, size_t dl, const uint8_t *sg, size_t sl) {
    int st = SecKeyRawVerify(key, pad, d, dl, sg, sl);
    outf("CB SecKeyRawVerify pad=%u dlen=%zu siglen=%zu -> %d\n", pad, dl, sl, st);
    return st;
}
DYLD_INTERPOSE(my_cb_set_log, _ZN19CBSignUtilityLogger14setLogFunctionEPFvPKcE)
DYLD_INTERPOSE(my_SecKeyRawVerify, SecKeyRawVerify)

/* --- iOS 6 CoreTelephony -> iOS 10 CommCenter request names (kRequest values) --- */
extern const char *xpc_string_get_string_ptr(void *str);
static const char *req_map[][2] = {
    { "kPostponemenGetStatus",    "kPostponementGetStatus" },   /* iOS 6 typo */
    { "kPostponementIssueTicket", "kPostponementSetTicket" },
};
static const char *my_xpc_string_get_string_ptr(void *str) {
    const char *v = xpc_string_get_string_ptr(str);
    if (!v) return v;
    if (!strncmp(v, "const kAudio", 12)) {
        outf("R %s -> %s\n", v, v + 6);
        return v + 6;
    }
    if (!strncmp(v, "const k", 7))
        outf("R_CONST %s\n", v);
    if (v[0] != 'k') return v;
    for (unsigned i = 0; i < sizeof req_map / sizeof req_map[0]; i++)
        if (!strcmp(v, req_map[i][0])) { outf("R %s -> %s\n", v, req_map[i][1]); return req_map[i][1]; }
    return v;
}
DYLD_INTERPOSE(my_xpc_string_get_string_ptr, xpc_string_get_string_ptr)

extern void *xpc_dictionary_get_value(void *dict, const char *key);
extern void xpc_dictionary_set_value(void *dict, const char *key, void *val);
static void *my_xpc_dictionary_get_value(void *dict, const char *key) {
    void *v = xpc_dictionary_get_value(dict, key);
    if (!v && dict && key && !strncmp(key, "kAudio", 6)) {
        char buf[96];
        snprintf(buf, sizeof buf, "const %s", key);
        v = xpc_dictionary_get_value(dict, buf);
        if (v) outf("K %s <- %s\n", key, buf);
    }
    return v;
}
static void my_xpc_dictionary_set_value(void *dict, const char *key, void *val) {
    xpc_dictionary_set_value(dict, key, val);
    if (val && dict && key && !strncmp(key, "kAudio", 6)) {
        char buf[96];
        snprintf(buf, sizeof buf, "const %s", key);
        xpc_dictionary_set_value(dict, buf, val);
        outf("K %s -> %s\n", key, buf);
    }
}
DYLD_INTERPOSE(my_xpc_dictionary_get_value, xpc_dictionary_get_value)
DYLD_INTERPOSE(my_xpc_dictionary_set_value, xpc_dictionary_set_value)

/* --- iOS 10 CallInfo::getLegacyFlags() -> iOS 6 CoreTelephony status_table[kCallFlags & 0xF] ---
 * iOS 10 low nibble: 0=Active, 1=Held, 2=WaitingToDial, 3=Dialing, 4=Incoming, 5=Disconnected, 6=Alerting.
 * iOS 6 status_table: [0]=1(Active), [1]=2(Held), [2]=3(Dialing), [3]=4(Incoming), [4]=5(Disconnected),
 *                     [5]=0x30000->3(Dialing), [6]=0x40000->4(Incoming).
 * Without translation, iOS 6 sees Dialing(3)/Alerting(6) as Incoming(4) (causing CTCallDisconnect to
 * send kCallModelSendToVoicemail), Disconnected(5) as Dialing(3) (freezing Call UI on hangup), and
 * Incoming(4) as Disconnected(5) (never ringing). */
extern uint32_t _ZNK8CallInfo14getLegacyFlagsEv(const void *self);
static uint32_t my_CallInfo_getLegacyFlags(const void *self) {
    uint32_t f = _ZNK8CallInfo14getLegacyFlagsEv(self);
    uint32_t st = f & 0xFu;
    uint32_t mapped = st;
    switch (st) {
        case 0: mapped = 0; break; /* Active        -> iOS 6 Active (1) */
        case 1: mapped = 1; break; /* Held          -> iOS 6 Held (2) */
        case 2: mapped = 5; break; /* WaitingToDial -> iOS 6 Dialing (0x30000 -> 3) */
        case 3: mapped = 2; break; /* Dialing       -> iOS 6 Dialing (3) */
        case 6: mapped = 2; break; /* Alerting      -> iOS 6 Dialing (3) */
        case 4: mapped = 3; break; /* Incoming      -> iOS 6 Incoming (4) */
        case 5: mapped = 4; break; /* Disconnected  -> iOS 6 Disconnected (5) */
        default: break;
    }
    return (f & ~0xFu) | mapped;
}
DYLD_INTERPOSE(my_CallInfo_getLegacyFlags, _ZNK8CallInfo14getLegacyFlagsEv)

/* --- iOS 10 XPC notifications -> iOS 6 CoreTelephony legacy notification envelope ---
 * iOS 6 CoreTelephony (XPC receiver) only dispatches CTTelephonyCenter / CTCallCreate notifications
 * (such as kCTCallStatusChangeNotification used by MobilePhone, SpringBoard, mediaserverd, and
 * CTCallCenter) when "kNotificationFlag"=true + kEvent/kUuid/kArgs/kStr1/kStr2 are present.
 * Populate these fields for call status notifications (kNotificationEvent == 1). */
extern void *xpc_get_type(void *obj);
extern const void *_xpc_type_dictionary;
extern const void *_xpc_type_string;
extern const void *_xpc_type_int64;
extern const void *_xpc_type_data;
extern void *xpc_dictionary_get_value(void *dict, const char *key);
extern const char *xpc_dictionary_get_string(void *dict, const char *key);
extern void xpc_dictionary_set_value(void *dict, const char *key, void *val);
extern void xpc_dictionary_set_string(void *dict, const char *key, const char *val);
extern void *xpc_bool_create(int val);
extern void *xpc_int64_create(int64_t val);
extern void *xpc_data_create(const void *bytes, size_t len);
extern const void *xpc_data_get_bytes_ptr(void *xdata);
extern size_t xpc_data_get_length(void *xdata);
extern void *xpc_array_create(void *const *objs, size_t count);
extern void xpc_array_append_value(void *arr, void *val);
extern void *xpc_dictionary_create(const char *const *keys, void *const *values, size_t count);
extern size_t xpc_dictionary_get_count(void *dict);
extern void *xpc_string_create(const char *string);
extern void xpc_release(void *obj);
extern void xpc_connection_send_message(void *conn, void *msg);
extern int xpc_connection_get_pid(void *conn);
extern void *xpc_connection_copy_entitlement_value(void *conn, const char *key);
extern void *xpc_copy_entitlement_for_token(const char *key, const void *token);
extern int proc_pidpath(int pid, void *buffer, uint32_t buffersize);

static int is_mediaserverd_pid(int pid) {
    char buf[1024];
    if (pid <= 0) return 0;
    int n = proc_pidpath(pid, buf, sizeof(buf));
    if (n > 0) return strcmp(buf, "/usr/sbin/mediaserverd") == 0;
    int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
    size_t sz = sizeof(buf);
    if (sysctl(mib, 3, buf, &sz, NULL, 0) == 0 && sz > sizeof(int)) {
        buf[sizeof(buf) - 1] = '\0';
        return strcmp(buf + sizeof(int), "/usr/sbin/mediaserverd") == 0;
    }
    return 0;
}

static void *make_mediaserverd_fine_grained(void) {
    static const char *const vals[] = { "spi", "phone", "voice", "notify-all" };
    void *arr = xpc_array_create(NULL, 0);
    if (!arr) return NULL;
    for (unsigned i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        void *s = xpc_string_create(vals[i]);
        if (s) {
            xpc_array_append_value(arr, s);
            xpc_release(s);
        }
    }
    return arr;
}

static void *my_xpc_copy_entitlement_for_token(const char *key, const void *token) {
    void *orig = xpc_copy_entitlement_for_token(key, token);
    int pid = token ? ((const int32_t *)token)[5] : 0;
    if (!is_mediaserverd_pid(pid)) return orig;

    if (!key) {
        if (!orig || xpc_get_type(orig) != &_xpc_type_dictionary) {
            if (orig) xpc_release(orig);
            orig = xpc_dictionary_create(NULL, NULL, 0);
        }
        if (orig && !xpc_dictionary_get_value(orig, "com.apple.CommCenter.fine-grained")) {
            void *fg = make_mediaserverd_fine_grained();
            if (fg) {
                xpc_dictionary_set_value(orig, "com.apple.CommCenter.fine-grained", fg);
                xpc_release(fg);
                outf("ENT granted fine-grained for mediaserverd pid=%d (count=%zu)\n",
                     pid, xpc_dictionary_get_count(orig));
            }
        }
    } else if (!orig && strcmp(key, "com.apple.CommCenter.fine-grained") == 0) {
        orig = make_mediaserverd_fine_grained();
        outf("ENT granted fine-grained key for mediaserverd pid=%d\n", pid);
    }
    return orig;
}
DYLD_INTERPOSE(my_xpc_copy_entitlement_for_token, xpc_copy_entitlement_for_token)

static void *my_xpc_connection_copy_entitlement_value(void *conn, const char *key) {
    void *orig = xpc_connection_copy_entitlement_value(conn, key);
    if (!orig && conn && key && strcmp(key, "com.apple.CommCenter.fine-grained") == 0) {
        int pid = xpc_connection_get_pid(conn);
        if (is_mediaserverd_pid(pid)) {
            orig = make_mediaserverd_fine_grained();
            outf("ENT granted conn fine-grained for mediaserverd pid=%d\n", pid);
        }
    }
    return orig;
}
DYLD_INTERPOSE(my_xpc_connection_copy_entitlement_value, xpc_connection_copy_entitlement_value)

static int parse_uuid_str(const char *s, uint8_t out16[16]) {
    if (!s) return 0;
    int idx = 0;
    for (; *s && idx < 32; s++) {
        uint8_t v;
        if (*s == '-') continue;
        if (*s >= '0' && *s <= '9') v = (uint8_t)(*s - '0');
        else if (*s >= 'a' && *s <= 'f') v = (uint8_t)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F') v = (uint8_t)(*s - 'A' + 10);
        else return 0;
        if ((idx & 1) == 0) out16[idx >> 1] = (uint8_t)(v << 4);
        else out16[idx >> 1] |= v;
        idx++;
    }
    return idx == 32;
}

static int64_t xpc_dict_get_i64_or(void *dict, const char *key, int64_t def) {
    static int64_t (*get_i64)(void *);
    if (!get_i64) get_i64 = (int64_t (*)(void *))dlsym(RTLD_DEFAULT, "xpc_int64_get_value");
    void *v = xpc_dictionary_get_value(dict, key);
    if (!v || xpc_get_type(v) != &_xpc_type_int64 || !get_i64) return def;
    return get_i64(v);
}

static void translate_call_notif(void *msg) {
    if (!msg || xpc_get_type(msg) != &_xpc_type_dictionary) return;
    if (xpc_dictionary_get_value(msg, "kNotificationFlag")) return;

    int64_t ev = xpc_dict_get_i64_or(msg, "kNotificationEvent", -1);
    if (ev >= 200) {
        static char *(*xpc_desc_fn)(void *);
        if (!xpc_desc_fn) xpc_desc_fn = (char *(*)(void *))dlsym(RTLD_DEFAULT, "xpc_copy_description");
        char *d = xpc_desc_fn ? xpc_desc_fn(msg) : NULL;
        if (d) { for (char *p = d; *p; p++) if (*p == '\n') *p = ' '; }
        outf("XPC ev=%lld %.220s\n", (long long)ev, d ? d : "");
        if (d) free(d);
    }
    if (ev != 1) return;

    void *add = xpc_dictionary_get_value(msg, "kNotificationAdditional");
    void *call = (add && xpc_get_type(add) == &_xpc_type_dictionary)
                 ? xpc_dictionary_get_value(add, "kCTCall") : NULL;
    if (!call || xpc_get_type(call) != &_xpc_type_dictionary) {
        outf("XPC ev=1 missing kCTCall (add=%p)\n", add);
        return;
    }

    static const uint8_t *(*uuid_bytes_fn)(void *);
    static const void *uuid_type;
    static int init_uuid;
    if (!init_uuid) {
        uuid_bytes_fn = (const uint8_t *(*)(void *))dlsym(RTLD_DEFAULT, "xpc_uuid_get_bytes");
        uuid_type = dlsym(RTLD_DEFAULT, "_xpc_type_uuid");
        init_uuid = 1;
    }

    uint8_t uuid[16] = {0};
    void *uobj = xpc_dictionary_get_value(call, "kUuid");
    if (uobj) {
        void *ut = xpc_get_type(uobj);
        if (ut == &_xpc_type_string) {
            parse_uuid_str(xpc_string_get_string_ptr(uobj), uuid);
        } else if (ut == &_xpc_type_data && xpc_data_get_length(uobj) == 16) {
            memcpy(uuid, xpc_data_get_bytes_ptr(uobj), 16);
        } else if (uuid_type && ut == uuid_type && uuid_bytes_fn) {
            const uint8_t *ub = uuid_bytes_fn(uobj);
            if (ub) memcpy(uuid, ub, 16);
        }
    }

    int64_t args[7] = {
        xpc_dict_get_i64_or(call, "kCallStartTime", 0),
        xpc_dict_get_i64_or(call, "kCallDuration", 0),
        xpc_dict_get_i64_or(call, "kCallCookie", -1),
        xpc_dict_get_i64_or(call, "kCallFlags", 0),
        xpc_dict_get_i64_or(call, "kExternalId", -1),
        0,
        xpc_dict_get_i64_or(call, "kCallSessionStart", 0),
    };

    void *btrue = xpc_bool_create(1);
    void *evnum = xpc_int64_create(1);
    void *udata = xpc_data_create(uuid, sizeof uuid);
    void *kargs = xpc_array_create(NULL, 0);
    for (int i = 0; i < 7; i++) {
        void *elem = xpc_int64_create(args[i]);
        if (elem) { xpc_array_append_value(kargs, elem); xpc_release(elem); }
    }

    if (btrue) { xpc_dictionary_set_value(msg, "kNotificationFlag", btrue); xpc_release(btrue); }
    if (evnum) { xpc_dictionary_set_value(msg, "kEvent", evnum); xpc_release(evnum); }
    if (udata) { xpc_dictionary_set_value(msg, "kUuid", udata); xpc_release(udata); }
    if (kargs) { xpc_dictionary_set_value(msg, "kArgs", kargs); xpc_release(kargs); }

    const char *num = xpc_dictionary_get_string(call, "kPhoneNumber");
    const char *name = xpc_dictionary_get_string(call, "kCallName");
    xpc_dictionary_set_string(msg, "kStr1", num ? num : "");
    xpc_dictionary_set_string(msg, "kStr2", name ? name : "");
    outf("XPC ev=1 flags=0x%llx st=%lld dur=%lld ext=%lld\n",
         (unsigned long long)args[3], (long long)args[0], (long long)args[1], (long long)args[4]);
}

static void translate_audio_reply(void *msg) {
    if (!msg || xpc_get_type(msg) != _xpc_type_dictionary) return;
    static const char *const keys[] = {
        "kAudioVocoderInfo", "kAudioMuteState", "kAudioCTMMode", "kAudioLoggingEnabled"
    };
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        void *v = xpc_dictionary_get_value(msg, keys[i]);
        if (v) {
            char buf[96];
            snprintf(buf, sizeof buf, "const %s", keys[i]);
            if (!xpc_dictionary_get_value(msg, buf)) {
                xpc_dictionary_set_value(msg, buf, v);
                outf("K %s -> %s\n", keys[i], buf);
            }
        }
    }
}

static void my_xpc_connection_send_message(void *conn, void *msg) {
    translate_call_notif(msg);
    translate_audio_reply(msg);
    xpc_connection_send_message(conn, msg);
}
DYLD_INTERPOSE(my_xpc_connection_send_message, xpc_connection_send_message)

/* --- SystemConfiguration: avoid iOS 6 SCHelper Permission denied on SCPreferencesLock --- */
extern const void *SCPreferencesCreate(const void *allocator, const void *name, const void *prefsID);
extern const void *SCPreferencesCreateWithAuthorization(const void *allocator, const void *name,
                                                        const void *prefsID, const void *authorization);
extern unsigned char SCPreferencesLock(const void *prefs, unsigned char wait);
extern unsigned char SCPreferencesCommitChanges(const void *prefs);
extern unsigned char SCPreferencesApplyChanges(const void *prefs);
extern unsigned char SCPreferencesUnlock(const void *prefs);
extern unsigned char SCNetworkServiceSetPrimaryRank(const void *service, int rank);
static const void *my_SCPreferencesCreateWithAuthorization(const void *allocator, const void *name,
                                                           const void *prefsID, const void *authorization) {
    (void)authorization;
    return SCPreferencesCreate(allocator, name, prefsID);
}
static unsigned char my_SCPreferencesLock(const void *prefs, unsigned char wait) {
    unsigned char ok = SCPreferencesLock(prefs, wait);
    if (!ok) {
        outf("SC SCPreferencesLock(%p, %u) -> 0 FALLBACK 1\n", prefs, wait);
        return 1;
    }
    return ok;
}
static unsigned char my_SCPreferencesCommitChanges(const void *prefs) {
    unsigned char ok = SCPreferencesCommitChanges(prefs);
    if (!ok) {
        outf("SC SCPreferencesCommitChanges(%p) -> 0 FALLBACK 1\n", prefs);
        return 1;
    }
    return ok;
}
static unsigned char my_SCPreferencesApplyChanges(const void *prefs) {
    unsigned char ok = SCPreferencesApplyChanges(prefs);
    if (!ok) {
        outf("SC SCPreferencesApplyChanges(%p) -> 0 FALLBACK 1\n", prefs);
        return 1;
    }
    return ok;
}
static unsigned char my_SCPreferencesUnlock(const void *prefs) {
    unsigned char ok = SCPreferencesUnlock(prefs);
    return ok ? ok : 1;
}
/* iOS 10 CommCenter marks pdp0 (ip1) PrimaryRank=Scoped/Never because NEPolicy/NWAgent isn't
 * present on iOS 6; iOS 6 configd IPMonitor then refuses to promote pdp_ip0 to Global/IPv4 +
 * default route when Wi-Fi disconnects. Keep ip1/pdp_ip0 at PrimaryRankDefault (0). */
static unsigned char my_SCNetworkServiceSetPrimaryRank(const void *service, int rank) {
    if (service && rank != 0) {
        static const void *(*get_iface)(const void *);
        static const void *(*get_bsd)(const void *);
        static int (*get_cstr)(const void *, char *, long, uint32_t);
        if (!get_iface) {
            get_iface = (const void *(*)(const void *))dlsym(RTLD_DEFAULT, "SCNetworkServiceGetInterface");
            get_bsd = (const void *(*)(const void *))dlsym(RTLD_DEFAULT, "SCNetworkInterfaceGetBSDName");
            get_cstr = (int (*)(const void *, char *, long, uint32_t))dlsym(RTLD_DEFAULT, "CFStringGetCString");
        }
        const void *iface = get_iface ? get_iface(service) : NULL;
        const void *bsd = (iface && get_bsd) ? get_bsd(iface) : NULL;
        char name[32] = {0};
        if (bsd && get_cstr && get_cstr(bsd, name, sizeof name, 0x08000100) &&
            (!strcmp(name, "ip1") || !strcmp(name, "pdp_ip0"))) {
            outf("SC SCNetworkServiceSetPrimaryRank(%s, %d -> 0)\n", name, rank);
            rank = 0;
        }
    }
    return SCNetworkServiceSetPrimaryRank(service, rank);
}
DYLD_INTERPOSE(my_SCPreferencesCreateWithAuthorization, SCPreferencesCreateWithAuthorization)
DYLD_INTERPOSE(my_SCPreferencesLock, SCPreferencesLock)
DYLD_INTERPOSE(my_SCPreferencesCommitChanges, SCPreferencesCommitChanges)
DYLD_INTERPOSE(my_SCPreferencesApplyChanges, SCPreferencesApplyChanges)
DYLD_INTERPOSE(my_SCPreferencesUnlock, SCPreferencesUnlock)
DYLD_INTERPOSE(my_SCNetworkServiceSetPrimaryRank, SCNetworkServiceSetPrimaryRank)

/* --- IPConfigurationService: iOS 6 configd configures SLAAC IPv6 into
 * State:/Network/Interface/<ifname>/IPv6 rather than iOS 10's IPConfigurationService
 * dynamic-store key, leaving IPConfigurationServiceCopyInformation() returning NULL and
 * CommCenter stuck in kTransitionalStateMaskIPv6. Map service -> ifname and bridge
 * GetNotificationKey / CopyInformation to State:/Network/Interface/<ifname>/IPv6. --- */
extern const void *IPConfigurationServiceCreate(const void *ifname, const void *options);
extern const void *IPConfigurationServiceGetNotificationKey(const void *service);
extern const void *IPConfigurationServiceCopyInformation(const void *service);

typedef struct {
    const void *service;
    char ifname[32];
    const void *notify_key; /* CFStringRef: State:/Network/Interface/<ifname>/IPv6 */
} ipcfg_entry_t;
static ipcfg_entry_t g_ipcfg_map[16];
static pthread_mutex_t g_ipcfg_mu = PTHREAD_MUTEX_INITIALIZER;

static const void *my_IPConfigurationServiceCreate(const void *ifname, const void *options) {
    const void *svc = IPConfigurationServiceCreate(ifname, options);
    if (svc && ifname) {
        static int (*get_cstr)(const void *, char *, long, uint32_t);
        static const void *(*str_create)(const void *, const char *, uint32_t);
        if (!get_cstr) {
            get_cstr = (int (*)(const void *, char *, long, uint32_t))dlsym(RTLD_DEFAULT, "CFStringGetCString");
            str_create = (const void *(*)(const void *, const char *, uint32_t))dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
        }
        char name[32] = {0};
        if (get_cstr && str_create && get_cstr(ifname, name, sizeof name, 0x08000100) && name[0]) {
            char keybuf[96];
            snprintf(keybuf, sizeof keybuf, "State:/Network/Interface/%s/IPv6", name);
            pthread_mutex_lock(&g_ipcfg_mu);
            int slot = -1;
            for (int i = 0; i < 16; i++) {
                if (g_ipcfg_map[i].ifname[0] && !strcmp(g_ipcfg_map[i].ifname, name)) { slot = i; break; }
                if (slot < 0 && !g_ipcfg_map[i].service) slot = i;
            }
            if (slot < 0) slot = 0;
            g_ipcfg_map[slot].service = svc;
            strlcpy(g_ipcfg_map[slot].ifname, name, sizeof g_ipcfg_map[slot].ifname);
            if (!g_ipcfg_map[slot].notify_key)
                g_ipcfg_map[slot].notify_key = str_create(NULL, keybuf, 0x08000100);
            pthread_mutex_unlock(&g_ipcfg_mu);
            outf("IPCFG Create(%s) -> %p key=%s\n", name, svc, keybuf);
        }
    }
    return svc;
}

static const void *my_IPConfigurationServiceGetNotificationKey(const void *service) {
    const void *key = NULL;
    pthread_mutex_lock(&g_ipcfg_mu);
    for (int i = 0; i < 16; i++) {
        if (g_ipcfg_map[i].service == service && g_ipcfg_map[i].notify_key) {
            key = g_ipcfg_map[i].notify_key;
            break;
        }
    }
    pthread_mutex_unlock(&g_ipcfg_mu);
    if (key) return key;
    return IPConfigurationServiceGetNotificationKey(service);
}

static const void *my_IPConfigurationServiceCopyInformation(const void *service) {
    const void *info = IPConfigurationServiceCopyInformation(service);
    if (info) return info;

    const void *key = NULL;
    char ifname[32] = {0};
    pthread_mutex_lock(&g_ipcfg_mu);
    for (int i = 0; i < 16; i++) {
        if (g_ipcfg_map[i].service == service && g_ipcfg_map[i].notify_key) {
            key = g_ipcfg_map[i].notify_key;
            strlcpy(ifname, g_ipcfg_map[i].ifname, sizeof ifname);
            break;
        }
    }
    pthread_mutex_unlock(&g_ipcfg_mu);
    if (!key) return NULL;

    typedef const void *CF;
    typedef long CFIndex;
    static CF (*sc_create)(CF, CF, void *, void *);
    static CF (*sc_copy)(CF, CF);
    static CF (*str_create)(CF, const char *, uint32_t);
    static int (*get_cstr)(CF, char *, long, uint32_t);
    static CF (*dict_create)(CF, CFIndex, const void *, const void *);
    static CF (*dict_get)(CF, CF);
    static void (*dict_set)(CF, CF, CF);
    static CF (*arr_create)(CF, CFIndex, const void *);
    static CFIndex (*arr_cnt)(CF);
    static CF (*arr_get)(CF, CFIndex);
    static void (*arr_app)(CF, CF);
    static void (*cf_rel)(CF);
    static const void *kDictKeyCB, *kDictValCB, *kArrCB;
    static CF g_store;
    if (!sc_create) {
        sc_create = dlsym(RTLD_DEFAULT, "SCDynamicStoreCreate");
        sc_copy = dlsym(RTLD_DEFAULT, "SCDynamicStoreCopyValue");
        str_create = dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
        get_cstr = dlsym(RTLD_DEFAULT, "CFStringGetCString");
        dict_create = dlsym(RTLD_DEFAULT, "CFDictionaryCreateMutable");
        dict_get = dlsym(RTLD_DEFAULT, "CFDictionaryGetValue");
        dict_set = dlsym(RTLD_DEFAULT, "CFDictionarySetValue");
        arr_create = dlsym(RTLD_DEFAULT, "CFArrayCreateMutable");
        arr_cnt = dlsym(RTLD_DEFAULT, "CFArrayGetCount");
        arr_get = dlsym(RTLD_DEFAULT, "CFArrayGetValueAtIndex");
        arr_app = dlsym(RTLD_DEFAULT, "CFArrayAppendValue");
        cf_rel = dlsym(RTLD_DEFAULT, "CFRelease");
        kDictKeyCB = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryKeyCallBacks");
        kDictValCB = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryValueCallBacks");
        kArrCB = dlsym(RTLD_DEFAULT, "kCFTypeArrayCallBacks");
    }
    if (!sc_create || !sc_copy || !str_create || !get_cstr || !dict_create || !dict_get || !dict_set ||
        !arr_create || !arr_cnt || !arr_get || !arr_app || !cf_rel)
        return NULL;
    if (!g_store) {
        CF nm = str_create(NULL, "cc10_ipcfg", 0x08000100);
        g_store = sc_create(NULL, nm, NULL, NULL);
        if (nm) cf_rel(nm);
    }
    if (!g_store) return NULL;
    CF v6raw = sc_copy(g_store, key);
    if (!v6raw) return NULL;

    CF k_addrs = str_create(NULL, "Addresses", 0x08000100);
    CF k_plen  = str_create(NULL, "PrefixLength", 0x08000100);
    CF k_flags = str_create(NULL, "Flags", 0x08000100);
    CF k_ifn   = str_create(NULL, "InterfaceName", 0x08000100);
    CF k_ipv6  = str_create(NULL, "IPv6", 0x08000100);
    CF raw_addrs = dict_get(v6raw, k_addrs);
    CF raw_plens = dict_get(v6raw, k_plen);
    CF raw_flags = dict_get(v6raw, k_flags);
    static int (*num_get)(CF, CFIndex, void *);
    if (!num_get) num_get = dlsym(RTLD_DEFAULT, "CFNumberGetValue");
    CF result = NULL;
    if (raw_addrs && arr_cnt(raw_addrs) > 0) {
        CF f_addrs = arr_create(NULL, 0, kArrCB);
        CF f_plens = arr_create(NULL, 0, kArrCB);
        CFIndex n = arr_cnt(raw_addrs);
        CFIndex np = raw_plens ? arr_cnt(raw_plens) : 0;
        CFIndex nf = raw_flags ? arr_cnt(raw_flags) : 0;
        /* XNU skips NS DAD for the EUI-64 global address (reuses link-local IID) and only sends
         * DAD for the RFC 4941 temporary address (Flags & 0x80), so QMI WdsDadComplete reports
         * the temporary address. Prefer the temporary global address so checkIPv6ConfigTimer matches. */
        int pass;
        for (pass = 0; pass < 2 && arr_cnt(f_addrs) == 0; pass++) {
            for (CFIndex i = 0; i < n; i++) {
                CF a = arr_get(raw_addrs, i);
                char abuf[64] = {0};
                if (!a || !get_cstr(a, abuf, sizeof abuf, 0x08000100)) continue;
                if (!strncasecmp(abuf, "fe80:", 5)) continue;
                int32_t fl = 0;
                if (num_get && i < nf) num_get(arr_get(raw_flags, i), 3 /* kCFNumberSInt32Type */, &fl);
                if (pass == 0 && !(fl & 0x80)) continue;
                arr_app(f_addrs, a);
                if (i < np) arr_app(f_plens, arr_get(raw_plens, i));
            }
        }
        if (arr_cnt(f_addrs) > 0) {
            CF v6dict = dict_create(NULL, 0, kDictKeyCB, kDictValCB);
            dict_set(v6dict, k_addrs, f_addrs);
            if (arr_cnt(f_plens) > 0) dict_set(v6dict, k_plen, f_plens);
            CF s_ifn = str_create(NULL, ifname, 0x08000100);
            if (s_ifn) { dict_set(v6dict, k_ifn, s_ifn); cf_rel(s_ifn); }
            result = dict_create(NULL, 0, kDictKeyCB, kDictValCB);
            dict_set(result, k_ipv6, v6dict);
            cf_rel(v6dict);
            outf("IPCFG CopyInfo(%s) -> %ld global IPv6 addr(s) (pass=%d)\n", ifname, (long)arr_cnt(f_addrs), pass);
        }
        cf_rel(f_addrs);
        cf_rel(f_plens);
    }
    cf_rel(k_addrs); cf_rel(k_plen); cf_rel(k_flags); cf_rel(k_ifn); cf_rel(k_ipv6);
    cf_rel(v6raw);
    return result;
}

DYLD_INTERPOSE(my_IPConfigurationServiceCreate, IPConfigurationServiceCreate)
DYLD_INTERPOSE(my_IPConfigurationServiceGetNotificationKey, IPConfigurationServiceGetNotificationKey)
DYLD_INTERPOSE(my_IPConfigurationServiceCopyInformation, IPConfigurationServiceCopyInformation)

/* --- MobileActivation: iOS 6 has no iOS 10 mobileactivationd; report activated so DATA.pkt enables PDP --- */
extern int MAGetActivationState(void);
extern int MAEGetBrickState(void);
static int my_MAGetActivationState(void) { return 1; }
static int my_MAEGetBrickState(void) { return 0; }
DYLD_INTERPOSE(my_MAGetActivationState, MAGetActivationState)
DYLD_INTERPOSE(my_MAEGetBrickState, MAEGetBrickState)

#endif

/* --- crash --- */
static void sym(const char *what, uint64_t a) {
    Dl_info i;
    if (a && dladdr((const void *)(uintptr_t)a, &i) && i.dli_fname) {
        const char *b = strrchr(i.dli_fname, '/');
        outf("  %s 0x%llx %s`%s+0x%llx (base 0x%llx)\n", what, (unsigned long long)a, b ? b + 1 : i.dli_fname,
             i.dli_sname ? i.dli_sname : "?", (unsigned long long)(a - (uint64_t)(uintptr_t)(i.dli_saddr ? i.dli_saddr : i.dli_fbase)),
             (unsigned long long)(uintptr_t)i.dli_fbase);
    } else {
        outf("  %s 0x%llx\n", what, (unsigned long long)a);
    }
}

static void crash(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *uc = (ucontext_t *)ctx;
    outf("CRASH sig=%d addr=%p thread=%p\n", sig, si ? si->si_addr : 0, (void *)pthread_self());
    if (uc && uc->uc_mcontext) {
        struct __darwin_arm_thread_state64 *ts = &uc->uc_mcontext->__ss;
        sym("pc", ts->__pc);
        sym("lr", ts->__lr);
        for (int r = 0; r < 4; r++) outf("  x%d=0x%llx\n", r, (unsigned long long)ts->__x[r]);
        uint64_t *fp = (uint64_t *)(uintptr_t)ts->__fp;
        for (int k = 0; k < 40 && fp && ((uintptr_t)fp & 7) == 0; k++) {
            sym("bt", fp[1]);
            uint64_t *nx = (uint64_t *)(uintptr_t)fp[0];
            if (nx <= fp) break;
            fp = nx;
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

/* Write code in a shared-cache page (private copy of the page). */
extern int vm_protect(uint32_t task, uint64_t addr, uint64_t size, int set_max, int prot);
extern uint32_t mach_task_self_;
extern void sys_icache_invalidate(void *start, size_t len);
static int poke(uint8_t *f, const void *bytes, size_t n) {
    uint64_t pg = (uint64_t)(uintptr_t)f & ~0x3fffULL;
    size_t len = ((uint64_t)(uintptr_t)f + n > pg + 0x4000) ? 0x8000 : 0x4000;
    int kr = vm_protect(mach_task_self_, pg, len, 0, 0x1 | 0x2 | 0x10 /* R|W|COPY */);
    if (kr) return kr;
    memcpy(f, bytes, n);
    vm_protect(mach_task_self_, pg, len, 0, 0x1 | 0x4 /* R|X */);
    sys_icache_invalidate(f, n);
    return 0;
}

#ifndef LOG_ONLY
extern const void *_dyld_get_image_header(uint32_t image_index);

static void patch_main(uint64_t offset, const char *name,
                       const uint8_t *old, const uint8_t *new_, size_t n) {
    uint8_t *f = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + offset;
    if (memcmp(f, old, n)) {
        outf("GATE %s: original bytes mismatch\n", name);
        return;
    }
    outf("GATE %s: poke -> %d\n", name, poke(f, new_, n));
}

__attribute__((visibility("hidden"))) uint64_t g_sia_resume;
__attribute__((naked)) static void my_setInterfaceAvailability(void) {
    __asm__ volatile(
        "cmp w2, #1\n"          /* kActivation == 1 */
        "b.ne 1f\n"
        "mov w1, #1\n"          /* force available = 1 */
        "1:\n"
        "stp x28, x27, [sp, #-96]!\n"
        "stp x26, x25, [sp, #16]\n"
        "stp x24, x23, [sp, #32]\n"
        "stp x22, x21, [sp, #48]\n"
        "adrp x16, _g_sia_resume@PAGE\n"
        "ldr x16, [x16, _g_sia_resume@PAGEOFF]\n"
        "br x16\n"
    );
}

/* setInterfaceRankDefault_sync(this, isDefault, store, svcId): force unit 0 (pdp_ip0) to
 * PrimaryRankDefault (w1=1) so iOS 6 configd promotes pdp_ip0 to Global/IPv4 + default route. */
__attribute__((visibility("hidden"))) uint64_t g_rank_resume;
__attribute__((naked)) static void my_setInterfaceRankDefault(void) {
    __asm__ volatile(
        "ldr w16, [x0, #0x90]\n" /* unit */
        "cbnz w16, 1f\n"
        "mov w1, #1\n"           /* PrimaryRankDefault */
        "1:\n"
        "stp x26, x25, [sp, #-80]!\n"
        "stp x24, x23, [sp, #16]\n"
        "stp x22, x21, [sp, #32]\n"
        "stp x20, x19, [sp, #48]\n"
        "adrp x16, _g_rank_resume@PAGE\n"
        "ldr x16, [x16, _g_rank_resume@PAGEOFF]\n"
        "br x16\n"
    );
}

/* RoamingHandler::computeIsInHomeCountry (0x8e81b4): on iOS 6 without iOS 10 home-country
 * lookup state, returns {isInHomeCountry=0, RoamingResult=0} even when baseband reports
 * kRegistrationStatusRegisteredHome (w1==4). That blocks IMS (iw5) with kIntlRoamingNotAllowed
 * and breaks 4G whenever Data Roaming is off. Update cached state, fire delegate notifications
 * (matching 0x8e8754..0x8e8928) so DATA.Connection:iw5 and QMIContext see inHomeCountry=1, and
 * return {true, kNotRoaming(1)}. */
__attribute__((used)) static uint64_t home_country_notify(void *self_ptr, uint32_t reg_status, uint32_t a2, uint32_t a3, uint64_t a4) {
    (void)reg_status; (void)a2; (void)a3;
    uint8_t *self = (uint8_t *)self_ptr;
    uint8_t old_def = self[801];
    uint32_t old_rat = *(uint32_t *)(self + 804);
    uint32_t new_rat = (uint32_t)a4;
    self[800] = 1;
    self[801] = 1;
    *(uint32_t *)(self + 804) = new_rat;
    void *delegate = *(void **)(self + 104);
    if (delegate) {
        void **vtbl = *(void ***)delegate;
        uint8_t sim_mode = self[80];
        if (old_def != 1 || old_rat != new_rat) {
            uint16_t home_pair = (uint16_t)((uint16_t)old_def | (1u << 8));
            uint64_t rat_pair = ((uint64_t)old_rat) | ((uint64_t)new_rat << 32);
            typedef void (*fn16_t)(void *, uint8_t, uint16_t *, uint64_t *);
            ((fn16_t)vtbl[2])(delegate, sim_mode, &home_pair, &rat_pair);
        }
        typedef void (*fn24_t)(void *, uint8_t, uint8_t);
        ((fn24_t)vtbl[3])(delegate, sim_mode, 1);
    }
    return (5ULL << 32) | 1ULL; /* {true, RoamingResult::kNotRoaming} */
}

__attribute__((visibility("hidden"))) uint64_t g_home_resume;
__attribute__((naked)) static void my_computeIsInHomeCountry(void) {
    __asm__ volatile(
        "cmp w1, #4\n"          /* kRegistrationStatusRegisteredHome */
        "b.ne 1f\n"
        "b _home_country_notify\n"
        "1:\n"
        "stp x28, x27, [sp, #-96]!\n"
        "stp x26, x25, [sp, #16]\n"
        "stp x24, x23, [sp, #32]\n"
        "stp x22, x21, [sp, #48]\n"
        "adrp x16, _g_home_resume@PAGE\n"
        "ldr x16, [x16, _g_home_resume@PAGEOFF]\n"
        "br x16\n"
    );
}

/* iOS 6 configd does not install an IFSCOPE default route for Secondary/Scoped pdp_ip<unit>
 * interfaces (e.g. pdp_ip2 for IMS/VoLTE), leaving NWPathEvaluator with status=2 (unsatisfied)
 * and QMIContext:2 stuck in probation. Install/remove a strictly scoped 0.0.0.0/0 [RTF_IFSCOPE]
 * route for unit != 0 so IMS/MMS traffic routes over its own PDN without affecting pdp_ip0/en0. */
static void pdp_scoped_route(const char *ifname, uint32_t gw_ip, int del) {
    unsigned int idx = if_nametoindex(ifname);
    if (!idx || !gw_ip) return;
    int s = socket(PF_ROUTE, SOCK_RAW, AF_INET);
    if (s < 0) return;
    struct {
        struct rt_msghdr rtm;
        struct sockaddr_in dst;
        struct sockaddr_in gw;
        struct sockaddr_in mask;
    } msg;
    memset(&msg, 0, sizeof msg);
    msg.rtm.rtm_msglen = sizeof msg;
    msg.rtm.rtm_version = RTM_VERSION;
    msg.rtm.rtm_type = del ? RTM_DELETE : RTM_ADD;
    msg.rtm.rtm_index = (unsigned short)idx;
    msg.rtm.rtm_flags = RTF_UP | RTF_STATIC | 0x1000000 /* RTF_IFSCOPE */;
    msg.rtm.rtm_addrs = RTA_DST | RTA_GATEWAY | RTA_NETMASK;
    msg.rtm.rtm_seq = 1;
    msg.dst.sin_len = sizeof msg.dst;
    msg.dst.sin_family = AF_INET;
    msg.gw.sin_len = sizeof msg.gw;
    msg.gw.sin_family = AF_INET;
    msg.gw.sin_addr.s_addr = gw_ip;
    msg.mask.sin_len = sizeof msg.mask;
    msg.mask.sin_family = AF_INET;
    ssize_t n = write(s, &msg, sizeof msg);
    outf("PDP %s %s scoped-default gw=0x%08x -> n=%zd errno=%d\n",
         ifname, del ? "DEL" : "ADD", gw_ip, n, n < 0 ? errno : 0);
    close(s);
}

/* iOS 6 CommCenterRootHelper doesn't speak iOS 10 MIG 0x583841; CommCenter runs as root,
 * so configure pdp_ip<unit> (IFF_POINTOPOINT) directly via BSD ioctl. */
static int my_roothelper_ipv4(uint32_t port, uint32_t unit, uint32_t ip, uint32_t dst, uint32_t mtu, uint8_t up) {
    (void)port;
    char ifname[IFNAMSIZ];
    snprintf(ifname, sizeof ifname, "pdp_ip%u", unit);
    uint32_t dst_addr = dst ? dst : ip;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        outf("PDP %s socket failed errno=%d\n", ifname, errno);
        return -1;
    }
    int rc = 0;
    if (up) {
        if (mtu >= 576 && mtu <= 1500) {
            struct ifreq ifr;
            memset(&ifr, 0, sizeof ifr);
            strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
            ifr.ifr_mtu = (int)mtu;
            if (ioctl(fd, SIOCSIFMTU, &ifr) < 0)
                outf("PDP %s SIOCSIFMTU(%u) errno=%d\n", ifname, mtu, errno);
        }
        struct ifreq ifr;
        memset(&ifr, 0, sizeof ifr);
        strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
        if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
            ifr.ifr_flags |= IFF_UP;
            if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0)
                outf("PDP %s SIOCSIFFLAGS(UP) errno=%d\n", ifname, errno);
        }
        if (ip) {
            /* Clear any stale IPv4 address from a previous session on this pdp_ip interface. */
            for (int tries = 0; tries < 4; tries++) {
                struct ifreq old;
                memset(&old, 0, sizeof old);
                strlcpy(old.ifr_name, ifname, sizeof old.ifr_name);
                if (ioctl(fd, SIOCGIFADDR, &old) < 0)
                    break;
                uint32_t old_ip = ((struct sockaddr_in *)&old.ifr_addr)->sin_addr.s_addr;
                if (old_ip == ip)
                    break;
                if (ioctl(fd, SIOCDIFADDR, &old) < 0)
                    break;
            }
            struct ifaliasreq ifra;
            memset(&ifra, 0, sizeof ifra);
            strlcpy(ifra.ifra_name, ifname, sizeof ifra.ifra_name);
            struct sockaddr_in *sa = (struct sockaddr_in *)&ifra.ifra_addr;
            sa->sin_len = sizeof(*sa);
            sa->sin_family = AF_INET;
            sa->sin_addr.s_addr = ip;
            struct sockaddr_in *sd = (struct sockaddr_in *)&ifra.ifra_broadaddr;
            sd->sin_len = sizeof(*sd);
            sd->sin_family = AF_INET;
            sd->sin_addr.s_addr = dst_addr;
            struct sockaddr_in *sm = (struct sockaddr_in *)&ifra.ifra_mask;
            sm->sin_len = sizeof(*sm);
            sm->sin_family = AF_INET;
            sm->sin_addr.s_addr = 0xffffffffu;
            if (ioctl(fd, SIOCAIFADDR, &ifra) < 0 && errno != EEXIST) {
                outf("PDP %s SIOCAIFADDR(ip=0x%08x dst=0x%08x) errno=%d\n", ifname, ip, dst_addr, errno);
                rc = -1;
            }
            if (rc == 0 && unit != 0)
                pdp_scoped_route(ifname, dst_addr, 0);
        }
        outf("PDP %s UP ip=0x%08x dst=0x%08x mtu=%u -> rc=%d\n", ifname, ip, dst_addr, mtu, rc);
    } else {
        if (unit != 0 && dst_addr)
            pdp_scoped_route(ifname, dst_addr, 1);
        if (ip) {
            struct ifreq ifr;
            memset(&ifr, 0, sizeof ifr);
            strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
            struct sockaddr_in *sa = (struct sockaddr_in *)&ifr.ifr_addr;
            sa->sin_len = sizeof(*sa);
            sa->sin_family = AF_INET;
            sa->sin_addr.s_addr = ip;
            (void)ioctl(fd, SIOCDIFADDR, &ifr);
        }
        struct ifreq ifr;
        memset(&ifr, 0, sizeof ifr);
        strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
        if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
            ifr.ifr_flags &= ~IFF_UP;
            (void)ioctl(fd, SIOCSIFFLAGS, &ifr);
        }
        outf("PDP %s DOWN ip=0x%08x -> rc=0\n", ifname, ip);
    }
    close(fd);
    return rc;
}

/* iOS 6 CommCenterMobileHelper doesn't speak iOS 10 MIG moveFile (0x316970); CommCenter runs as
 * root, so move the generated carrier bundle overlay plist directly and ensure 0644 (S_IROTH). */
/* Patch China Mobile (+4600) carrier overlay plist so the IMS APN uses lowercase "ims"
 * with IPv4v6 (AllowedProtocolMask=3, DefaultProtocolMask=3). */
static void patch_cmcc_ims_plist(const char *path) {
    int fd = open(path, O_RDWR);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 16 || st.st_size > 131072) { close(fd); return; }
    uint8_t *buf = (uint8_t *)malloc((size_t)st.st_size);
    if (!buf || read(fd, buf, (size_t)st.st_size) != st.st_size) { free(buf); close(fd); return; }

    typedef const void *CF;
    typedef long CFIndex;
    CF (*data_create)(CF, const uint8_t *, CFIndex) = dlsym(RTLD_DEFAULT, "CFDataCreate");
    CF (*plist_read)(CF, CF, unsigned long, unsigned long *, CF *) = dlsym(RTLD_DEFAULT, "CFPropertyListCreateWithData");
    CF (*plist_write)(CF, CF, unsigned long, unsigned long, CF *) = dlsym(RTLD_DEFAULT, "CFPropertyListCreateData");
    CF (*str_create)(CF, const char *, uint32_t) = dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
    CFIndex (*str_cmp)(CF, CF, unsigned long) = dlsym(RTLD_DEFAULT, "CFStringCompare");
    CF (*dict_get)(CF, CF) = dlsym(RTLD_DEFAULT, "CFDictionaryGetValue");
    void (*dict_set)(CF, CF, CF) = dlsym(RTLD_DEFAULT, "CFDictionarySetValue");
    CFIndex (*arr_cnt)(CF) = dlsym(RTLD_DEFAULT, "CFArrayGetCount");
    CF (*arr_get)(CF, CFIndex) = dlsym(RTLD_DEFAULT, "CFArrayGetValueAtIndex");
    CF (*num_create)(CF, CFIndex, const void *) = dlsym(RTLD_DEFAULT, "CFNumberCreate");
    const uint8_t *(*data_ptr)(CF) = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
    CFIndex (*data_len)(CF) = dlsym(RTLD_DEFAULT, "CFDataGetLength");
    void (*cf_rel)(CF) = dlsym(RTLD_DEFAULT, "CFRelease");
    if (!data_create || !plist_read || !plist_write || !str_create || !str_cmp ||
        !dict_get || !dict_set || !arr_cnt || !arr_get || !num_create || !data_ptr || !data_len || !cf_rel) {
        free(buf); close(fd); return;
    }

    CF raw = data_create(NULL, buf, (CFIndex)st.st_size);
    free(buf);
    unsigned long fmt = 200;
    CF root = raw ? plist_read(NULL, raw, 2 /* kCFPropertyListMutableContainersAndLeaves */, &fmt, NULL) : NULL;
    if (raw) cf_rel(raw);
    if (!root) { close(fd); return; }

    CF k_apns = str_create(NULL, "apns", 0x08000100);
    CF k_cfg  = str_create(NULL, "configuration", 0x08000100);
    CF k_apn  = str_create(NULL, "apn", 0x08000100);
    CF k_apm  = str_create(NULL, "AllowedProtocolMask", 0x08000100);
    CF k_dpm  = str_create(NULL, "DefaultProtocolMask", 0x08000100);
    CF s_ims  = str_create(NULL, "ims", 0x08000100);
    CF s_cmn  = str_create(NULL, "cmnet", 0x08000100);
    int32_t three = 3;
    CF n_three = num_create(NULL, 3 /* kCFNumberSInt32Type */, &three);

    int patched = 0;
    CF apns = dict_get(root, k_apns);
    if (apns) {
        CFIndex ng = arr_cnt(apns);
        for (CFIndex i = 0; i < ng; i++) {
            CF grp = arr_get(apns, i);
            CF cfgs = grp ? dict_get(grp, k_cfg) : NULL;
            if (!cfgs) continue;
            CFIndex nc = arr_cnt(cfgs);
            for (CFIndex j = 0; j < nc; j++) {
                CF c = arr_get(cfgs, j);
                CF a = c ? dict_get(c, k_apn) : NULL;
                if (a && str_cmp(a, s_ims, 1 /* kCFCompareCaseInsensitive */) == 0) {
                    dict_set(c, k_apn, s_ims);
                    dict_set(c, k_apm, n_three);
                    dict_set(c, k_dpm, n_three);
                    patched++;
                }
            }
        }
    }
    if (patched) {
        CF outd = plist_write(NULL, root, 200 /* kCFPropertyListBinaryFormat_v1_0 */, 0, NULL);
        if (outd) {
            CFIndex nlen = data_len(outd);
            const uint8_t *nptr = data_ptr(outd);
            if (nptr && nlen > 16) {
                lseek(fd, 0, SEEK_SET);
                if (ftruncate(fd, 0) == 0 && write(fd, nptr, (size_t)nlen) == nlen)
                    outf("MH patched %d ims APN -> ims/v4v6 (%ldB)\n", patched, (long)nlen);
            }
            cf_rel(outd);
        }
    }
    cf_rel(k_apns); cf_rel(k_cfg); cf_rel(k_apn); cf_rel(k_apm); cf_rel(k_dpm); cf_rel(s_ims); cf_rel(s_cmn); cf_rel(n_three);
    cf_rel(root);
    close(fd);
}

static int my_mobilehelper_establish_symlink(uint32_t port, const char *target_path,
                                             const char *link_path, const char *domain) {
    (void)port; (void)domain;
    if (!link_path || !link_path[0]) return -1;
    unlink(link_path);
    if (!target_path || !target_path[0]) return 0;
    int rc = symlink(target_path, link_path);
    outf("MH establish %s -> %s rc=%d errno=%d\n", link_path, target_path, rc, rc ? errno : 0);
    return rc == 0 ? 0 : -1;
}

static int my_mobilehelper_symlink(uint32_t port, const char *link_path, const char *target_path) {
    (void)port;
    if (!link_path || !link_path[0]) return -1;
    int rc = unlink(link_path);
    if (rc < 0 && errno != ENOENT)
        outf("MH unlink %s errno=%d\n", link_path, errno);
    if (target_path && target_path[0]) {
        rc = symlink(target_path, link_path);
        outf("MH symlink %s -> %s rc=%d errno=%d\n", link_path, target_path, rc, rc ? errno : 0);
        return rc == 0 ? 0 : -1;
    }
    outf("MH unlink %s rc=%d\n", link_path, rc);
    return 0;
}

static int my_mobilehelper_move(uint32_t port, const char *src_dir, const char *dst_dir,
                                const char *filename, uint8_t *ok) {
    (void)port;
    if (ok) *ok = 0;
    if (!src_dir || !dst_dir || !filename) return -1;
    char src[512], dst[512];
    snprintf(src, sizeof src, "%s/%s", src_dir, filename);
    snprintf(dst, sizeof dst, "%s/%s", dst_dir, filename);
    int rc = rename(src, dst);
    if (rc == 0) {
        if (strstr(filename, "+4600"))
            patch_cmcc_ims_plist(dst);
        (void)chmod(dst, 0644);
        if (ok) *ok = 1;
    }
    outf("MH move %s -> %s rc=%d errno=%d\n", src, dst, rc, rc ? errno : 0);
    return rc == 0 ? 0 : -1;
}

static void radio_stability(void) {
    static const uint8_t bt1_old[] = { 0x00, 0xf1, 0x44, 0xf9 };
    static const uint8_t bt2_old[] = { 0x20, 0xf3, 0x44, 0xf9 };
    static const uint8_t bt_new[] = { 0xe0, 0x03, 0x1f, 0xaa };
    static const uint8_t rat_old[] = { 0x42, 0x40, 0x36, 0x91 };
    static const uint8_t rat_new[] = { 0x42, 0x40, 0x34, 0x91 };
    static const uint8_t wd_old[] = { 0xfd, 0x7b, 0xbf, 0xa9 };
    static const uint8_t wd_new[] = { 0xc0, 0x03, 0x5f, 0xd6 };
    static const uint8_t wdtick_old[] = { 0xf8, 0x5f, 0xbc, 0xa9, 0xf6, 0x57, 0x01, 0xa9 };
    static const uint8_t wdtick_new[] = { 0x20, 0x00, 0x80, 0x52, 0xc0, 0x03, 0x5f, 0xd6 }; /* mov w0, #1; ret */
    static const uint8_t dsact_old[] = { 0xf4, 0x4f, 0xbe, 0xa9, 0xfd, 0x7b, 0x01, 0xa9 };
    static const uint8_t dsact_new[] = { 0x20, 0x00, 0x80, 0x52, 0xc0, 0x03, 0x5f, 0xd6 }; /* mov w0, #1; ret */
    static const uint8_t setpol_old[] = { 0xfc, 0x6f, 0xba, 0xa9, 0xfa, 0x67, 0x01, 0xa9 };
    static const uint8_t setpol_new[] = { 0x20, 0x00, 0x80, 0x52, 0xc0, 0x03, 0x5f, 0xd6 }; /* mov w0, #1; ret */
    static const uint8_t ipv6tmp_old[] = { 0xc8, 0x02, 0x38, 0x37 }; /* tbnz w8, #7, +0x58 */
    static const uint8_t ipv6tmp_new[] = { 0x1f, 0x20, 0x03, 0xd5 }; /* nop */
    static const uint8_t evall_old[]   = { 0xc0, 0x01, 0x00, 0x54 }; /* b.eq 0x1006dbecc */
    static const uint8_t evall_new[]   = { 0x0e, 0x00, 0x00, 0x14 }; /* b 0x1006dbecc */
    static const uint8_t callkey_old[8] = { 'k', 'C', 'T', 'C', 'a', 'l', 'l', 'P' };
    static const uint8_t callkey_new[8] = { 'k', 'C', 'T', 'C', 'a', 'l', 'l', 0 };
    static const uint8_t sia_old[16] = {
        0xfc, 0x6f, 0xba, 0xa9, 0xfa, 0x67, 0x01, 0xa9,
        0xf8, 0x5f, 0x02, 0xa9, 0xf6, 0x57, 0x03, 0xa9
    };
    static const uint8_t rank_old[16] = {
        0xfa, 0x67, 0xbb, 0xa9, 0xf8, 0x5f, 0x01, 0xa9,
        0xf6, 0x57, 0x02, 0xa9, 0xf4, 0x4f, 0x03, 0xa9
    };
    static const uint8_t rh_old[16] = {
        0xf4, 0x4f, 0xbe, 0xa9, 0xfd, 0x7b, 0x01, 0xa9,
        0xfd, 0x43, 0x00, 0x91, 0xff, 0x03, 0x01, 0xd1
    };
    static const uint8_t mh_move_old[16] = {
        0xfc, 0x6f, 0xbb, 0xa9, 0xf8, 0x5f, 0x01, 0xa9,
        0xf6, 0x57, 0x02, 0xa9, 0xf4, 0x4f, 0x03, 0xa9
    };
    static const uint8_t mh_sym_old[16] = {
        0xfc, 0x6f, 0xbc, 0xa9, 0xf6, 0x57, 0x01, 0xa9,
        0xf4, 0x4f, 0x02, 0xa9, 0xfd, 0x7b, 0x03, 0xa9
    };
    static const uint8_t mh_est_old[16] = {
        0xf8, 0x5f, 0xbc, 0xa9, 0xf6, 0x57, 0x01, 0xa9,
        0xf4, 0x4f, 0x02, 0xa9, 0xfd, 0x7b, 0x03, 0xa9
    };
    static const uint8_t home_old[16] = {
        0xfc, 0x6f, 0xba, 0xa9, 0xfa, 0x67, 0x01, 0xa9,
        0xf8, 0x5f, 0x02, 0xa9, 0xf6, 0x57, 0x03, 0xa9
    };
    patch_main(0x5c1ebc, "bluetooth-1", bt1_old, bt_new, 4);
    patch_main(0x5c3c60, "bluetooth-2", bt2_old, bt_new, 4);
    patch_main(0x5c3c88, "bluetooth-3", bt2_old, bt_new, 4);
    patch_main(0x7de478, "rat-1", rat_old, rat_new, 4);
    patch_main(0x7e261c, "rat-2", rat_old, rat_new, 4);
    patch_main(0x26750c, "watchdog", wd_old, wd_new, 4);
    patch_main(0x267828, "watchdog-tick", wdtick_old, wdtick_new, 8);
    patch_main(0x9641e8, "ds-activation", dsact_old, dsact_new, 8);
    patch_main(0x427cfc, "nepolicy-set", setpol_old, setpol_new, 8);
    patch_main(0x105b48, "ipv6-tempaddr", ipv6tmp_old, ipv6tmp_new, 4);
    patch_main(0x6dbe94, "ct-event-all", evall_old, evall_new, 4);
    patch_main(0xd10ee5, "ct-call-key", callkey_old, callkey_new, 8);
    uint8_t *sia = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x113e04;
    if (!memcmp(sia, sia_old, 16)) {
        g_sia_resume = (uint64_t)(uintptr_t)(sia + 16);
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_setInterfaceAvailability;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE sia-kActivation: poke -> %d\n", poke(sia, tramp, 16));
    } else {
        outf("GATE sia-kActivation: original bytes mismatch\n");
    }
    uint8_t *rk = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x11498c;
    if (!memcmp(rk, rank_old, 16)) {
        g_rank_resume = (uint64_t)(uintptr_t)(rk + 16);
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_setInterfaceRankDefault;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE rank-pdp0: poke -> %d\n", poke(rk, tramp, 16));
    } else {
        outf("GATE rank-pdp0: original bytes mismatch\n");
    }
    uint8_t *rh = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x30340c;
    if (!memcmp(rh, rh_old, 16)) {
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_roothelper_ipv4;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE roothelper-ipv4: poke -> %d\n", poke(rh, tramp, 16));
    } else {
        outf("GATE roothelper-ipv4: original bytes mismatch\n");
    }
    uint8_t *mhm = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x316970;
    if (!memcmp(mhm, mh_move_old, 16)) {
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_mobilehelper_move;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE mobilehelper-move: poke -> %d\n", poke(mhm, tramp, 16));
    } else {
        outf("GATE mobilehelper-move: original bytes mismatch\n");
    }
    uint8_t *mhs = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x316524;
    if (!memcmp(mhs, mh_sym_old, 16)) {
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_mobilehelper_symlink;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE mobilehelper-symlink: poke -> %d\n", poke(mhs, tramp, 16));
    } else {
        outf("GATE mobilehelper-symlink: original bytes mismatch\n");
    }
    uint8_t *mhe = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x316218;
    if (!memcmp(mhe, mh_est_old, 16)) {
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_mobilehelper_establish_symlink;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE mobilehelper-establish: poke -> %d\n", poke(mhe, tramp, 16));
    } else {
        outf("GATE mobilehelper-establish: original bytes mismatch\n");
    }
    uint8_t *hc = (uint8_t *)(uintptr_t)_dyld_get_image_header(0) + 0x8e81b4;
    if (!memcmp(hc, home_old, 16)) {
        g_home_resume = (uint64_t)(uintptr_t)(hc + 16);
        uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_computeIsInHomeCountry;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE home-country: poke -> %d\n", poke(hc, tramp, 16));
    } else {
        outf("GATE home-country: original bytes mismatch\n");
    }
}

/* iOS 6 has no iOS 10 identityservicesd: stop IDSDaemonController from looping on IDSDaemonRequestConnection. */
static uintptr_t ids_noop_zero(void *self, void *cmd, ...) { (void)self; (void)cmd; return 0; }
static void disable_ids(void) {
    void *(*get_cls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*reg_sel)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*get_meth)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*set_imp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!get_cls || !reg_sel || !get_meth || !set_imp) return;
    void *cls = get_cls("IDSDaemonController");
    if (!cls) { outf("IDS IDSDaemonController not found\n"); return; }
    static const char *sels[] = {
        "connectToDaemon",
        "connectToDaemonWithLaunch:",
        "connectToDaemonWithLaunch:services:commands:capabilities:",
        "_connectToDaemonWithLaunch:services:commands:capabilities:",
        "_makeConnectionWithLaunch:completionBlock:",
        "_noteDisconnected",
        "blockUntilConnected",
    };
    for (unsigned i = 0; i < sizeof sels / sizeof sels[0]; i++) {
        void *m = get_meth(cls, reg_sel(sels[i]));
        if (m) {
            set_imp(m, (void *)&ids_noop_zero);
            outf("IDS hooked -[IDSDaemonController %s]\n", sels[i]);
        }
    }
}

/* iOS 6 has no iOS 10 callservicesd (CallKit): com.apple.callkit.callsourcehost invalidates with
 * error 4099, firing -[TelephonyProviderDelegate providerDidReset:] which immediately ends every
 * active call via QMI_VOICE_END_CALL. Neutralize CallKit reset/unexpected-call handlers. */
static void disable_callkit(void) {
    void *(*get_cls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*reg_sel)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*get_meth)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*set_imp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!get_cls || !reg_sel || !get_meth || !set_imp) return;
    static const struct { const char *cls; const char *sel; } hooks[] = {
        { "TelephonyProviderDelegate", "providerDidReset:" },
        { "TelephonyProviderDelegate", "evaluateAndSendCallUpdateWithCallInfo:previousCallInfo:" },
        { "TelephonyController", "handleUnexpectedMODial:" },
        { "TelephonyController", "handleUnexpectedAnswer:" },
        { "TelephonyController", "handleUnexpectedHold:" },
    };
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; i++) {
        void *cls = get_cls(hooks[i].cls);
        void *m = cls ? get_meth(cls, reg_sel(hooks[i].sel)) : NULL;
        if (m) {
            set_imp(m, (void *)&ids_noop_zero);
            outf("CK hooked -[%s %s]\n", hooks[i].cls, hooks[i].sel);
        }
    }
}
#endif

/* Interposing misses calls made inside the shared cache (ABM, ctu loggers). Redirect _os_log_impl itself:
 * "ldr x16, #8; br x16; .quad my_os_log_impl" over its entry. */
static void hook_os_log_impl(void) {
    void *h = dlopen("/usr/lib/system/libsystem_trace.dylib", RTLD_NOW | RTLD_NOLOAD);
    uint8_t *f = h ? (uint8_t *)dlsym(h, "_os_log_impl") : 0;
    uint32_t tramp[4] = { 0x58000050 /* ldr x16, #8 */, 0xd61f0200 /* br x16 */ };
    uint64_t tgt = (uint64_t)(uintptr_t)&my_os_log_impl;
    memcpy(&tramp[2], &tgt, 8);
    outf("--- os_log hook: %p -> %d\n", f, f ? poke(f, tramp, 16) : -1);
}

/* Until the boot maps a cache patched by tools/patch_dsc64_xpc6.py: same libxpc wire-version fix in memory. */
static void xpc_accept_v3(void) {
    void *h = dlopen("/usr/lib/system/libxpc.dylib", RTLD_NOW | RTLD_NOLOAD);
    uint8_t *ref = h ? (uint8_t *)dlsym(h, "xpc_dictionary_set_date") : 0;  /* 0x18075200c unslid */
    if (!ref) return;
    uint8_t *f = ref - 0x18075200cULL + 0x1807469b4ULL;
    static const uint8_t old[4] = { 0x80, 0x09, 0x45, 0x7a }, new_[4] = { 0x80, 0x01, 0x4c, 0x7a };
    if (memcmp(f, old, 4)) return;
    outf("--- xpc wire v3: poke -> %d\n", poke(f, new_, 4));
}

#ifndef LOG_ONLY
/* Fix: iOS 10 NetworkExtension NEPFKeyOpen(sock=-1) asks nehelper over XPC for a PF_KEY socket,
 * which fails under iOS 6 (no nehelper). CommCenter runs as root so open PF_KEY directly. */
__attribute__((used)) static int open_pfkey_if_neg(int sock) {
    if (sock >= 0) return sock;
    int fd = socket(29 /* PF_KEY */, 3 /* SOCK_RAW */, 2 /* PF_KEY_V2 */);
    outf("IPSEC NEPFKeyOpen(sock=%d) -> PF_KEY fd=%d errno=%d\n", sock, fd, fd < 0 ? errno : 0);
    return fd;
}
__attribute__((visibility("hidden"))) uint64_t g_ne_pfkey_resume;
__attribute__((naked)) static void my_ne_pfkey(void) {
    __asm__ volatile(
        "stp x29, x30, [sp, #-64]!\n"
        "stp x0, x1, [sp, #16]\n"
        "stp x2, x3, [sp, #32]\n"
        "mov w0, w3\n"
        "bl _open_pfkey_if_neg\n"
        "mov w3, w0\n"
        "ldp x0, x1, [sp, #16]\n"
        "ldr x2, [sp, #32]\n"
        "ldp x29, x30, [sp], #64\n"
        "stp x24, x23, [sp, #-64]!\n"
        "stp x22, x21, [sp, #16]\n"
        "stp x20, x19, [sp, #32]\n"
        "stp x29, x30, [sp, #48]\n"
        "adrp x16, _g_ne_pfkey_resume@PAGE\n"
        "ldr x16, [x16, _g_ne_pfkey_resume@PAGEOFF]\n"
        "br x16\n"
    );
}
extern uint32_t _dyld_image_count(void);
extern const char *_dyld_get_image_name(uint32_t idx);
static void hook_ne_pfkey(void) {
    void *ne = dlopen("/System/Library/Frameworks/NetworkExtension.framework/NetworkExtension", RTLD_LAZY);
    if (!ne) return;
    uint8_t *ne_hdr = NULL;
    uint32_t cnt = _dyld_image_count();
    for (uint32_t i = 0; i < cnt; i++) {
        const char *nm = _dyld_get_image_name(i);
        if (nm && strstr(nm, "NetworkExtension.framework/NetworkExtension")) {
            ne_hdr = (uint8_t *)(uintptr_t)_dyld_get_image_header(i);
            break;
        }
    }
    static const uint8_t old_fn[16] = {
        0xf8, 0x5f, 0xbc, 0xa9, 0xf6, 0x57, 0x01, 0xa9,
        0xf4, 0x4f, 0x02, 0xa9, 0xfd, 0x7b, 0x03, 0xa9
    };
    uint8_t *pfk = ne_hdr ? (ne_hdr + 0x2852c) : NULL;
    if (pfk && !memcmp(pfk, old_fn, 16)) {
        g_ne_pfkey_resume = (uint64_t)(uintptr_t)(pfk + 16);
        uint32_t tramp[4] = { 0x58000050, 0xd61f0200 };
        uint64_t tgt = (uint64_t)(uintptr_t)&my_ne_pfkey;
        memcpy(&tramp[2], &tgt, 8);
        outf("GATE ne-pfkey: poke -> %d\n", poke(pfk, tramp, 16));
    }
}
#endif

__attribute__((constructor)) static void cc10_init(void) {
    const char *lp = getenv("SKEUSE_SHIM_LOG");
    g_fd = open(lp ? lp : LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    outf("--- cc10 start pid=%d\n", getpid());
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    int sigs[] = { SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGTRAP, SIGFPE };
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, 0);
    hook_os_log_impl();
    xpc_accept_v3();
#ifndef LOG_ONLY
    radio_stability();
    disable_ids();
    disable_callkit();
    hook_ne_pfkey();
#endif
}
