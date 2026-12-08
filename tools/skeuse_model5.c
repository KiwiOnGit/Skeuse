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

/* libSkeuSECompat draft: per-app iPhone 5 identity for third-party apps (TODO.md r17 P3).
 * Why: some iOS 6-era 3D games and apps pick graphics presets or feature flags from a */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
#include <syslog.h>
#include <errno.h>
#include <sys/utsname.h>
#include <CoreFoundation/CoreFoundation.h>

struct mach_header;
extern uint32_t _dyld_image_count(void);
extern const struct mach_header *_dyld_get_image_header(uint32_t i);
extern const char *_dyld_get_image_name(uint32_t i);
extern void _dyld_register_func_for_add_image(void (*f)(const struct mach_header *, intptr_t));

#define OFF_PATH             "/private/var/tmp/skeuse_no_model5"
#define APP_PREFIX_1         "/var/mobile/Applications/"
#define APP_PREFIX_2         "/private/var/mobile/Applications/"

/* iPhone5,1 / N41AP matches SkeuSE's 10B350 N41 rootfs capabilities 1:1.
 * Swap to "iPhone5,2" / "N42AP" if CDMA/Global iPhone 5 identity is preferred. */
#define SKEUSE_SPOOF_MACHINE "iPhone5,1"
#define SKEUSE_SPOOF_MODEL   "N41AP"

#define SKEUSE_CTL_HW        6
#define SKEUSE_HW_MACHINE    1
#define SKEUSE_HW_MODEL      2

/* ---- Real function pointers (resolved once in constructor before any rebinding) ---- */
static int (*g_real_sysctlbyname)(const char *, void *, size_t *, void *, size_t);
static int (*g_real_sysctl)(int *, unsigned int, void *, size_t *, void *, size_t);
static int (*g_real_uname)(struct utsname *);
static CFTypeRef (*g_real_MGCopyAnswer)(CFStringRef);
static CFTypeRef (*g_real_MGCopyAnswerWithError)(CFStringRef, int *);
static CFDictionaryRef (*g_real_MGCopyMultipleAnswers)(CFArrayRef, int);
static void *(*g_real_dlsym)(void *, const char *);

/* ---- CoreFoundation helpers (resolved via dlsym: zero new CoreFoundation.tbd imports) ---- */
static struct {
    CFTypeID (*StringGetTypeID)(void);
    CFStringRef (*StringCreateWithCString)(CFAllocatorRef, const char *, CFStringEncoding);
    Boolean (*Equal)(CFTypeRef, CFTypeRef);
    CFTypeRef (*Retain)(CFTypeRef);
    CFTypeID (*DictGetTypeID)(void);
    Boolean (*DictContainsKey)(CFDictionaryRef, const void *);
    CFMutableDictionaryRef (*DictCreateMutableCopy)(CFAllocatorRef, CFIndex, CFDictionaryRef);
    void (*DictSetValue)(CFMutableDictionaryRef, const void *, const void *);
} C;

/* Read-only CFStringRef constants initialized once in the single-threaded constructor */
static CFStringRef g_kProductType;     /* "ProductType" (libMobileGestalt 0x3871f112) */
static CFStringRef g_kHWModelStr;      /* "HWModelStr"  (libMobileGestalt 0x3871eeb5, iOS 6 key) */
static CFStringRef g_kHardwareModel;   /* "HardwareModel" (iOS 7+ alias) */
static CFStringRef g_vMachine;         /* SKEUSE_SPOOF_MACHINE */
static CFStringRef g_vModel;           /* SKEUSE_SPOOF_MODEL */

/* ---- Path gating helpers ---- */
static int is_third_party_app_path(const char *path) {
    if (!path) return 0;
    int ok = (!strncmp(path, APP_PREFIX_1, sizeof(APP_PREFIX_1) - 1) ||
              !strncmp(path, APP_PREFIX_2, sizeof(APP_PREFIX_2) - 1));
    if (!ok) return 0;
    /* Reject any path traversal component */
    if (strstr(path, "/../")) return 0;
    size_t len = strlen(path);
    if (len >= 3 && !strcmp(path + len - 3, "/..")) return 0;
    return 1;
}

/* ---- BSD sysctl string-copy helper ---- */
static int return_sysctl_str(const char *val, size_t val_len_with_nul, void *oldp, size_t *oldlenp) {
    if (!oldlenp) {
        errno = EFAULT;
        return -1;
    }
    if (!oldp) {
        *oldlenp = val_len_with_nul;
        return 0;
    }
    size_t cap = *oldlenp;
    *oldlenp = val_len_with_nul;
    if (cap < val_len_with_nul) {
        if (cap > 0) memcpy(oldp, val, cap);
        errno = ENOMEM;
        return -1;
    }
    memcpy(oldp, val, val_len_with_nul);
    return 0;
}

/* ---- Hooked wrappers ---- */
static int w_sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *newp, size_t newlen) {
    if (name && !newp && newlen == 0) {
        if (!strcmp(name, "hw.machine"))
            return return_sysctl_str(SKEUSE_SPOOF_MACHINE, sizeof(SKEUSE_SPOOF_MACHINE), oldp, oldlenp);
        if (!strcmp(name, "hw.model"))
            return return_sysctl_str(SKEUSE_SPOOF_MODEL, sizeof(SKEUSE_SPOOF_MODEL), oldp, oldlenp);
    }
    return g_real_sysctlbyname ? g_real_sysctlbyname(name, oldp, oldlenp, newp, newlen) : -1;
}

static int w_sysctl(int *name, unsigned int namelen, void *oldp, size_t *oldlenp, void *newp, size_t newlen) {
    if (name && namelen == 2 && name[0] == SKEUSE_CTL_HW && !newp && newlen == 0) {
        if (name[1] == SKEUSE_HW_MACHINE)
            return return_sysctl_str(SKEUSE_SPOOF_MACHINE, sizeof(SKEUSE_SPOOF_MACHINE), oldp, oldlenp);
        if (name[1] == SKEUSE_HW_MODEL)
            return return_sysctl_str(SKEUSE_SPOOF_MODEL, sizeof(SKEUSE_SPOOF_MODEL), oldp, oldlenp);
    }
    return g_real_sysctl ? g_real_sysctl(name, namelen, oldp, oldlenp, newp, newlen) : -1;
}

static int w_uname(struct utsname *u) {
    if (!g_real_uname) return -1;
    int r = g_real_uname(u);
    if (r == 0 && u) {
        strlcpy(u->machine, SKEUSE_SPOOF_MACHINE, sizeof(u->machine));
    }
    return r;
}

static CFTypeRef match_mg_key(CFStringRef prop) {
    if (!prop || CFGetTypeID(prop) != C.StringGetTypeID()) return NULL;
    if (C.Equal(prop, g_kProductType))
        return C.Retain(g_vMachine);
    if (C.Equal(prop, g_kHWModelStr) || C.Equal(prop, g_kHardwareModel))
        return C.Retain(g_vModel);
    return NULL;
}

static CFTypeRef w_MGCopyAnswer(CFStringRef prop) {
    CFTypeRef spoof = match_mg_key(prop);
    if (spoof) return spoof;
    return g_real_MGCopyAnswer ? g_real_MGCopyAnswer(prop) : NULL;
}

static CFTypeRef w_MGCopyAnswerWithError(CFStringRef prop, int *err) {
    CFTypeRef spoof = match_mg_key(prop);
    if (spoof) {
        if (err) *err = 0;
        return spoof;
    }
    return g_real_MGCopyAnswerWithError ? g_real_MGCopyAnswerWithError(prop, err) : NULL;
}

static CFDictionaryRef w_MGCopyMultipleAnswers(CFArrayRef props, int flags) {
    if (!g_real_MGCopyMultipleAnswers) return NULL;
    CFDictionaryRef orig = g_real_MGCopyMultipleAnswers(props, flags);
    if (!orig || CFGetTypeID(orig) != C.DictGetTypeID()) return orig;
    int has_pt = C.DictContainsKey(orig, g_kProductType);
    int has_hw = C.DictContainsKey(orig, g_kHWModelStr);
    int has_hm = C.DictContainsKey(orig, g_kHardwareModel);
    if (!has_pt && !has_hw && !has_hm) return orig;
    CFMutableDictionaryRef mut = C.DictCreateMutableCopy(NULL, 0, orig);
    if (!mut) return orig;
    if (has_pt) C.DictSetValue(mut, g_kProductType, g_vMachine);
    if (has_hw) C.DictSetValue(mut, g_kHWModelStr, g_vModel);
    if (has_hm) C.DictSetValue(mut, g_kHardwareModel, g_vModel);
    CFRelease(orig);
    return mut;
}

static void *w_dlsym(void *handle, const char *symbol) {
    if (symbol) {
        if (!strcmp(symbol, "sysctlbyname"))          return (void *)w_sysctlbyname;
        if (!strcmp(symbol, "sysctl"))                return (void *)w_sysctl;
        if (!strcmp(symbol, "uname"))                 return (void *)w_uname;
        if (!strcmp(symbol, "MGCopyAnswer"))          return (void *)w_MGCopyAnswer;
        if (!strcmp(symbol, "MGCopyAnswerWithError")) return (void *)w_MGCopyAnswerWithError;
        if (!strcmp(symbol, "MGCopyMultipleAnswers")) return (void *)w_MGCopyMultipleAnswers;
    }
    return g_real_dlsym ? g_real_dlsym(handle, symbol) : NULL;
}

/* ---- Per-image Mach-O __nl_symbol_ptr / __la_symbol_ptr rebinding (32-bit armv7s) ---- */
static const struct {
    const char *sym;
    void *replacement;
} kRebinds[] = {
    { "_sysctlbyname",          (void *)w_sysctlbyname },
    { "_sysctl",                (void *)w_sysctl },
    { "_uname",                 (void *)w_uname },
    { "_MGCopyAnswer",          (void *)w_MGCopyAnswer },
    { "_MGCopyAnswerWithError", (void *)w_MGCopyAnswerWithError },
    { "_MGCopyMultipleAnswers", (void *)w_MGCopyMultipleAnswers },
    { "_dlsym",                 (void *)w_dlsym },
};

static unsigned rebind_image(const struct mach_header *mh, intptr_t slide) {
    const uint8_t *p = (const uint8_t *)mh;
    if (!p || ((const uint32_t *)p)[0] != 0xfeedfaceu) return 0;   /* 32-bit MH_MAGIC only */
    uint32_t ncmds = ((const uint32_t *)p)[4];
    const uint8_t *c = p + 28;
    const uint32_t *symtab = NULL, *dysym = NULL;
    uint32_t le_vm = 0, le_fo = 0;
    int have_le = 0;
    for (uint32_t i = 0; i < ncmds; i++, c += ((const uint32_t *)c)[1]) {
        const uint32_t *w = (const uint32_t *)c;
        if (w[0] == 2) symtab = w;                                 /* LC_SYMTAB */
        else if (w[0] == 0xb) dysym = w;                           /* LC_DYSYMTAB */
        else if (w[0] == 1 && !memcmp(c + 8, "__LINKEDIT", 11)) {
            le_vm = w[6]; le_fo = w[8]; have_le = 1;
        }
    }
    if (!symtab || !dysym || !have_le) return 0;
    uintptr_t le = (uintptr_t)le_vm + (uintptr_t)slide - le_fo;
    const uint32_t *ind = (const uint32_t *)(le + dysym[14]);
    uint32_t nind = dysym[15], nsyms = symtab[3];
    const uint8_t *nl = (const uint8_t *)(le + symtab[2]);
    const char *str = (const char *)(le + symtab[4]);
    unsigned count = 0;
    c = p + 28;
    for (uint32_t i = 0; i < ncmds; i++, c += ((const uint32_t *)c)[1]) {
        const uint32_t *w = (const uint32_t *)c;
        if (w[0] != 1) continue;                                   /* LC_SEGMENT */
        const uint32_t *sec = w + 14;                              /* 56-byte segment_command */
        for (uint32_t k = 0; k < w[12]; k++, sec += 17) {          /* 68-byte section */
            uint32_t type = sec[14] & 0xffu;
            if (type != 6u && type != 7u) continue;                /* NON_LAZY / LAZY_SYMBOL_POINTERS */
            volatile uint32_t *slots = (volatile uint32_t *)((uintptr_t)sec[8] + (uintptr_t)slide);
            for (uint32_t j = 0; j < sec[9] / 4u; j++) {
                uint32_t si = sec[15] + j;
                if (si >= nind) break;
                uint32_t idx = ind[si];
                if ((idx & 0xc0000000u) || idx >= nsyms) continue; /* LOCAL / ABS */
                const char *name = str + *(const uint32_t *)(nl + 12u * idx);
                for (unsigned r = 0; r < sizeof(kRebinds) / sizeof(kRebinds[0]); r++) {
                    if (!strcmp(name, kRebinds[r].sym)) {
                        slots[j] = (uint32_t)(uintptr_t)kRebinds[r].replacement;
                        count++;
                        break;
                    }
                }
            }
        }
    }
    return count;
}

static const char *image_name_for_header(const struct mach_header *mh) {
    for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++) {
        if (_dyld_get_image_header(i) == mh)
            return _dyld_get_image_name(i);
    }
    return NULL;
}

static void on_add_image(const struct mach_header *mh, intptr_t slide) {
    const char *nm = image_name_for_header(mh);
    if (!is_third_party_app_path(nm)) return;
    unsigned n = rebind_image(mh, slide);
    if (n > 0) {
        syslog(LOG_NOTICE, "skeuse_model5: rebound %u slot(s) in %s -> %s/%s",
               n, nm, SKEUSE_SPOOF_MACHINE, SKEUSE_SPOOF_MODEL);
    }
}

__attribute__((constructor))
static void skeuse_model5_init(void) {
    /* 1. STRICT process gate: main executable (image 0, MH_EXECUTE) must be under
     *    /var/mobile/Applications/ or /private/var/mobile/Applications/.
     *    Every Apple app (/Applications/) and system daemon (/System/, /usr/)
     *    returns immediately here with zero side effects. */
    if (_dyld_image_count() == 0) return;
    const struct mach_header *mh0 = _dyld_get_image_header(0);
    if (!mh0 || ((const uint32_t *)mh0)[0] != 0xfeedfaceu || ((const uint32_t *)mh0)[3] != 2u)
        return;                                                    /* MH_MAGIC + MH_EXECUTE */
    const char *exe = _dyld_get_image_name(0);
    if (!is_third_party_app_path(exe)) return;

    /* 2. Opt-out switch: /private/var/tmp/skeuse_no_model5 (open/close: zero new imports) */
    int (*open_)(const char *, int, ...) = (int (*)(const char *, int, ...))dlsym(RTLD_DEFAULT, "open");
    if (open_) {
        int off = open_(OFF_PATH, 0);
        if (off >= 0) {
            close(off);
            return;
        }
    }

    /* 3. Resolve real functions and CF helpers before installing any hooks */
    g_real_dlsym = dlsym;
    g_real_sysctlbyname = (int (*)(const char *, void *, size_t *, void *, size_t))dlsym(RTLD_DEFAULT, "sysctlbyname");
    g_real_sysctl = (int (*)(int *, unsigned int, void *, size_t *, void *, size_t))dlsym(RTLD_DEFAULT, "sysctl");
    g_real_uname = (int (*)(struct utsname *))dlsym(RTLD_DEFAULT, "uname");
    g_real_MGCopyAnswer = (CFTypeRef (*)(CFStringRef))dlsym(RTLD_DEFAULT, "MGCopyAnswer");
    g_real_MGCopyAnswerWithError = (CFTypeRef (*)(CFStringRef, int *))dlsym(RTLD_DEFAULT, "MGCopyAnswerWithError");
    g_real_MGCopyMultipleAnswers = (CFDictionaryRef (*)(CFArrayRef, int))dlsym(RTLD_DEFAULT, "MGCopyMultipleAnswers");

    static const struct { void **p; const char *n; } cf_syms[] = {
        { (void **)&C.StringGetTypeID,         "CFStringGetTypeID" },
        { (void **)&C.StringCreateWithCString, "CFStringCreateWithCString" },
        { (void **)&C.Equal,                   "CFEqual" },
        { (void **)&C.Retain,                  "CFRetain" },
        { (void **)&C.DictGetTypeID,           "CFDictionaryGetTypeID" },
        { (void **)&C.DictContainsKey,         "CFDictionaryContainsKey" },
        { (void **)&C.DictCreateMutableCopy,   "CFDictionaryCreateMutableCopy" },
        { (void **)&C.DictSetValue,            "CFDictionarySetValue" },
    };
    for (unsigned i = 0; i < sizeof(cf_syms) / sizeof(cf_syms[0]); i++) {
        if (!(*cf_syms[i].p = dlsym(RTLD_DEFAULT, cf_syms[i].n))) return;
    }

    g_kProductType   = C.StringCreateWithCString(NULL, "ProductType", kCFStringEncodingUTF8);
    g_kHWModelStr    = C.StringCreateWithCString(NULL, "HWModelStr", kCFStringEncodingUTF8);
    g_kHardwareModel = C.StringCreateWithCString(NULL, "HardwareModel", kCFStringEncodingUTF8);
    g_vMachine       = C.StringCreateWithCString(NULL, SKEUSE_SPOOF_MACHINE, kCFStringEncodingUTF8);
    g_vModel         = C.StringCreateWithCString(NULL, SKEUSE_SPOOF_MODEL, kCFStringEncodingUTF8);
    if (!g_kProductType || !g_kHWModelStr || !g_kHardwareModel || !g_vMachine || !g_vModel)
        return;

    /* 4. Rebind all existing and future app-bundle Mach-O images */
    _dyld_register_func_for_add_image(on_add_image);
}
