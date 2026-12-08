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

/* cyberkit_compat.c — iOS 10.2.1 DSC64 compatibility shim for CyberKit 616.1.12
 * Exports all 33 strong symbols (plus 2 C++17 aligned new/delete symbols) that */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/time.h>
#include <CoreFoundation/CoreFoundation.h>

typedef void *CGColorRef;
typedef void *CGColorSpaceRef;
typedef void *CGContextRef;
typedef void *CGGradientRef;
typedef void *CGMutablePathRef;
typedef void *CGShadingRef;
typedef void *CGFunctionRef;
typedef void *CGImageSourceRef;
typedef void *CTFontRef;
typedef void *CTFontDescriptorRef;
typedef void *SecTrustRef;
typedef void *os_log_t;

typedef struct { double x; double y; } CGPoint64;
typedef struct { double width; double height; } CGSize64;
typedef struct { CGPoint64 origin; CGSize64 size; } CGRect64;
typedef struct { double a, b, c, d, tx, ty; } CGAffineTransform64;

/* ---------- Verified iOS 10.2.1 DSC64 imports ---------- */

extern const CFStringRef kCGColorSpaceSRGB;
extern const CFStringRef kCGColorSpaceExtendedSRGB;
extern CGColorSpaceRef CGColorSpaceCreateWithName(CFStringRef name);
extern CGColorSpaceRef CGColorSpaceRetain(CGColorSpaceRef space);
extern void CGColorSpaceRelease(CGColorSpaceRef space);
extern CFStringRef CGColorSpaceCopyName(CGColorSpaceRef space);
extern CGColorRef CGColorCreate(CGColorSpaceRef space, const double *components);
extern void CGPathAddRect(CGMutablePathRef path, const CGAffineTransform64 *m, CGRect64 rect);

extern CTFontDescriptorRef CTFontDescriptorCreateWithNameAndSize(CFStringRef name, double size);
extern CTFontDescriptorRef CTFontDescriptorCreateWithAttributes(CFDictionaryRef attributes);
extern CTFontDescriptorRef CTFontManagerCreateFontDescriptorFromData(CFDataRef data);

extern int32_t SecTrustEvaluate(SecTrustRef trust, uint32_t *result);

/* ==========================================================================
 * 1. CoreFoundation (1 symbol)
 * ========================================================================== */

void _CFRunLoopSetPerCalloutAutoreleasepoolEnabled(CFRunLoopRef rl, Boolean enabled) {
    (void)rl;
    (void)enabled;
}

/* ==========================================================================
 * 2. CoreGraphics (6 symbols)
 * ========================================================================== */

CGColorRef CGColorCreateSRGB(double r, double g, double b, double a) {
    static CGColorSpaceRef s_srgb = NULL;
    if (!s_srgb) {
        s_srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    }
    if (!s_srgb) return NULL;
    double comps[4] = { r, g, b, a };
    return CGColorCreate(s_srgb, comps);
}

CGColorSpaceRef CGColorSpaceCreateExtended(CGColorSpaceRef cs) {
    if (cs) return CGColorSpaceRetain(cs);
    return CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
}

CFStringRef CGColorSpaceGetName(CGColorSpaceRef cs) {
    if (!cs) return NULL;
    CFStringRef name = CGColorSpaceCopyName(cs);
    if (!name) return NULL;
    /* Map common names to immortal constants so callers expecting Get-rule don't leak */
    if (kCGColorSpaceSRGB && CFEqual(name, kCGColorSpaceSRGB)) {
        CFRelease(name);
        return kCGColorSpaceSRGB;
    }
    if (kCGColorSpaceExtendedSRGB && CFEqual(name, kCGColorSpaceExtendedSRGB)) {
        CFRelease(name);
        return kCGColorSpaceExtendedSRGB;
    }
    /* Rare custom colorspace: return retained (small bounded set of named spaces) */
    return name;
}

void CGContextDrawConicGradient(CGContextRef ctx, CGGradientRef grad, CGPoint64 center, double angle) {
    (void)ctx; (void)grad; (void)center; (void)angle;
}

void CGPathAddUnevenCornersRoundedRect(CGMutablePathRef path, const CGAffineTransform64 *m,
                                       CGRect64 rect, const CGSize64 *radii) {
    (void)radii;
    if (path) CGPathAddRect(path, m, rect);
}

CGShadingRef CGShadingCreateConic(CGColorSpaceRef cs, CGPoint64 center, double angle,
                                  CGFunctionRef fn, bool ext_start, bool ext_end) {
    (void)cs; (void)center; (void)angle; (void)fn; (void)ext_start; (void)ext_end;
    return NULL;
}

/* ==========================================================================
 * 3. CoreText (13 symbols: 7 functions + 6 CFStringRef constants)
 * ========================================================================== */

const CFStringRef kCTFontCSSWidthAttribute       = CFSTR("NSCTFontCSSWidthAttribute");
const CFStringRef kCTFontFallbackOptionAttribute = CFSTR("NSCTFontFallbackOptionAttribute");
const CFStringRef kCTFontPaletteAttribute        = CFSTR("NSCTFontPaletteAttribute");
const CFStringRef kCTFontPaletteColorsAttribute  = CFSTR("NSCTFontPaletteColorsAttribute");
const CFStringRef kCTFontUserInstalledAttribute  = CFSTR("NSCTFontUserInstalledAttribute");
const CFStringRef kCTUIFontTextStyleTitle0       = CFSTR("UICTFontTextStyleTitle0");

CTFontDescriptorRef CTFontDescriptorCreateLastResort(void) {
    CTFontDescriptorRef d = CTFontDescriptorCreateWithNameAndSize(CFSTR(".LastResort"), 0.0);
    if (!d) d = CTFontDescriptorCreateWithNameAndSize(CFSTR("Helvetica"), 0.0);
    return d;
}

CTFontDescriptorRef CTFontDescriptorCreateWithTextStyleAndAttributes(
    CFStringRef style, CFStringRef contentSize, CFDictionaryRef attributes) {
    (void)style; (void)contentSize;
    if (attributes) return CTFontDescriptorCreateWithAttributes(attributes);
    return CTFontDescriptorCreateWithNameAndSize(CFSTR("Helvetica"), 16.0);
}

uint32_t CTFontDescriptorGetOptions(CTFontDescriptorRef descriptor) {
    (void)descriptor;
    return 0;
}

double CTFontDescriptorGetTextStyleSize(CFStringRef style, CFStringRef contentSize, int32_t *outStatus) {
    (void)style; (void)contentSize;
    if (outStatus) *outStatus = 0;
    return 16.0;
}

double CTFontGetAccessibilityBoldWeightOfWeight(double weight) {
    return weight;
}

CGSize64 CTFontGetSbixImageSizeForGlyphAndContentsScale(CTFontRef font, uint16_t glyph, double scale) {
    (void)font; (void)glyph; (void)scale;
    CGSize64 z = { 0.0, 0.0 };
    return z;
}

CFArrayRef CTFontManagerCreateFontDescriptorsFromData(CFDataRef data) {
    if (!data) return NULL;
    CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(data);
    if (!desc) return NULL;
    const void *vals[1] = { desc };
    CFArrayRef arr = CFArrayCreate(NULL, vals, 1, &kCFTypeArrayCallBacks);
    CFRelease(desc);
    return arr;
}

/* ==========================================================================
 * 4. ImageIO (1 symbol)
 * ========================================================================== */

size_t CGImageSourceGetPrimaryImageIndex(CGImageSourceRef isrc) {
    (void)isrc;
    return 0;
}

/* ==========================================================================
 * 5. Security (1 symbol)
 * ========================================================================== */

bool SecTrustEvaluateWithError(SecTrustRef trust, CFErrorRef *error) {
    if (error) *error = NULL;
    if (!trust) return false;
    uint32_t res = 0;
    int32_t st = SecTrustEvaluate(trust, &res);
    /* kSecTrustResultProceed (1) | kSecTrustResultUnspecified (4) */
    return (st == 0 && (res == 1u || res == 4u));
}

/* ==========================================================================
 * 6. libSystem / CommonCrypto / os_log (11 symbols)
 * ========================================================================== */

void _os_log_error_impl(void *dso, os_log_t log, uint8_t type,
                        const char *format, uint8_t *buf, uint32_t size) {
    (void)dso; (void)log; (void)type; (void)format; (void)buf; (void)size;
}

void _os_log_fault_impl(void *dso, os_log_t log, uint8_t type,
                        const char *format, uint8_t *buf, uint32_t size) {
    (void)dso; (void)log; (void)type; (void)format; (void)buf; (void)size;
}

bool os_variant_allows_internal_security_policies(const char *subsystem) {
    (void)subsystem;
    return false;
}

int utimensat(int dirfd, const char *path, const struct timespec times[2], int flags) {
    (void)flags;
    if (!path) { errno = EINVAL; return -1; }
    if (dirfd != AT_FDCWD && path[0] != '/') { errno = ENOTSUP; return -1; }
    if (!times) return utimes(path, NULL);
    struct timeval tv[2];
    for (int i = 0; i < 2; i++) {
        tv[i].tv_sec = times[i].tv_sec;
        tv[i].tv_usec = (int)(times[i].tv_nsec / 1000L);
    }
    return utimes(path, tv);
}

/* WebCrypto / CommonCrypto iOS 11–16 additions (return kCCUnimplemented = -4305) */
int32_t CCCryptorGCMOneshotDecrypt(uint32_t alg, const void *key, size_t keyLen,
                                   const void *iv, size_t ivLen,
                                   const void *aData, size_t aDataLen,
                                   const void *dataIn, size_t dataInLen,
                                   void *dataOut, const void *tagIn, size_t tagLen) {
    (void)alg; (void)key; (void)keyLen; (void)iv; (void)ivLen;
    (void)aData; (void)aDataLen; (void)dataIn; (void)dataInLen;
    (void)dataOut; (void)tagIn; (void)tagLen;
    return -4305;
}

int32_t CCDeriveKey(const void *params, uint32_t digest, const void *key, size_t keyLen,
                    void *derivedKey, size_t derivedKeyLen) {
    (void)params; (void)digest; (void)key; (void)keyLen;
    (void)derivedKey; (void)derivedKeyLen;
    return -4305;
}

int32_t CCKDFParametersCreateHkdf(void **params, const void *salt, size_t saltLen,
                                  const void *ctx, size_t ctxLen) {
    (void)salt; (void)saltLen; (void)ctx; (void)ctxLen;
    if (params) *params = NULL;
    return -4305;
}

void CCKDFParametersDestroy(void *params) {
    (void)params;
}

int32_t CCRSAGetCRTComponents(const void *rsaKey, void *dp, size_t dpSize,
                              void *dq, size_t dqSize, void *qinv, size_t qinvSize) {
    (void)rsaKey; (void)dp; (void)dpSize; (void)dq; (void)dqSize; (void)qinv; (void)qinvSize;
    return -4305;
}

int32_t CCRSAGetCRTComponentsSizes(const void *rsaKey, size_t *dpSize, size_t *dqSize, size_t *qinvSize) {
    (void)rsaKey;
    if (dpSize) *dpSize = 0;
    if (dqSize) *dqSize = 0;
    if (qinvSize) *qinvSize = 0;
    return -4305;
}

void cced25519_make_pub(const void *di, void *pk, const void *sk) {
    (void)di; (void)sk;
    if (pk) memset(pk, 0, 32);
}

/* ==========================================================================
 * 7. C++17 aligned operator new/delete (2 weak symbols in CyberScriptCore)
 * ========================================================================== */

void *skeuse_aligned_new(size_t sz, size_t align) __asm__("__ZnwmSt11align_val_t");
void *skeuse_aligned_new(size_t sz, size_t align) {
    if (align < sizeof(void *)) align = sizeof(void *);
    if (sz == 0) sz = 1;
    void *p = NULL;
    if (posix_memalign(&p, align, sz) != 0) return NULL;
    return p;
}

void skeuse_aligned_delete(void *p, size_t align) __asm__("__ZdlPvSt11align_val_t");
void skeuse_aligned_delete(void *p, size_t align) {
    (void)align;
    free(p);
}

/* ==========================================================================
 * 8. arm64 stack probe helper (____chkstk_darwin, iOS 11+ compiler-rt)
 *    ABI: size in x9; must preserve x9 and all other GPRs + flags.
 * ========================================================================== */
__asm__(
    ".globl ____chkstk_darwin\n"
    ".p2align 2\n"
    "____chkstk_darwin:\n"
    "  stp x10, x11, [sp, #-16]!\n"
    "  mov x10, sp\n"
    "  sub x11, x10, x9\n"
    "1:\n"
    "  sub x10, x10, #4096\n"
    "  cmp x10, x11\n"
    "  b.lo 2f\n"
    "  ldr xzr, [x10]\n"
    "  b 1b\n"
    "2:\n"
    "  ldp x10, x11, [sp], #16\n"
    "  ret\n"
);
