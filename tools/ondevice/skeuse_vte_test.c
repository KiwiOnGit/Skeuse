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

/*
 * skeuse_vte_test.c — On-device VideoToolbox H.264 encoder verifier
 * Tests VTCompressionSessionCreate('avc1') -> EncodeFrame('BGRA') -> CompleteFrames
 * and writes an Annex-B .h264 file (/tmp/skeuse_vte_test.h264) for verification.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>

typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef const void *CFDictionaryRef;
typedef const void *CFDataRef;
typedef int32_t OSStatus;
typedef long CFIndex;

typedef struct {
    int64_t value;
    int32_t timescale;
    uint32_t flags;
    int64_t epoch;
} CMTime;

static void *(*p_CMSampleBufferGetDataBuffer)(void *);
static void *(*p_CMSampleBufferGetFormatDescription)(void *);
static OSStatus (*p_CMBlockBufferGetDataPointer)(void *, size_t, size_t *, size_t *, char **);
static CFDictionaryRef (*p_CMFormatDescriptionGetExtensions)(void *);
static const void *(*p_CFDictionaryGetValue)(CFDictionaryRef, const void *);
static const uint8_t *(*p_CFDataGetBytePtr)(CFDataRef);
static CFIndex (*p_CFDataGetLength)(CFDataRef);
static CFStringRef (*p_CFStringCreateWithCString)(CFAllocatorRef, const char *, uint32_t);
static void (*p_CFRelease)(CFTypeRef);

static CFStringRef *p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms;

static int g_emitted = 0;
static size_t g_last_bytes = 0;
static int g_out_fd = -1;

static void write_startcode(int fd) {
    static const uint8_t sc[4] = {0, 0, 0, 1};
    (void)write(fd, sc, 4);
}

static void on_encoded(void *refCon, void *sourceFrameRefCon, OSStatus status,
                       uint32_t infoFlags, void *sbuf) {
    (void)refCon; (void)sourceFrameRefCon; (void)infoFlags;
    if (status != 0 || !sbuf) {
        printf("CALLBACK ERROR: status=%d sbuf=%p\n", (int)status, sbuf);
        return;
    }
    if (g_emitted == 0 && g_out_fd >= 0) {
        void *fdesc = p_CMSampleBufferGetFormatDescription(sbuf);
        CFDictionaryRef exts = fdesc ? p_CMFormatDescriptionGetExtensions(fdesc) : NULL;
        CFDictionaryRef atoms = exts ? p_CFDictionaryGetValue(exts, *p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms) : NULL;
        CFStringRef kAvcC = p_CFStringCreateWithCString(NULL, "avcC", 0x08000100);
        CFDataRef avcc = atoms ? p_CFDictionaryGetValue(atoms, kAvcC) : NULL;
        p_CFRelease(kAvcC);
        if (avcc) {
            const uint8_t *b = p_CFDataGetBytePtr(avcc);
            CFIndex len = p_CFDataGetLength(avcc);
            printf("avcC length=%ld\n", len);
            if (len > 10) {
                size_t p = 6;
                uint16_t sps_len = (uint16_t)((b[p] << 8) | b[p + 1]); p += 2;
                write_startcode(g_out_fd);
                (void)write(g_out_fd, b + p, sps_len);
                p += sps_len;
                p += 1; /* numPPS */
                uint16_t pps_len = (uint16_t)((b[p] << 8) | b[p + 1]); p += 2;
                write_startcode(g_out_fd);
                (void)write(g_out_fd, b + p, pps_len);
            }
        }
    }
    void *bb = p_CMSampleBufferGetDataBuffer(sbuf);
    char *ptr = NULL;
    size_t len = 0, total = 0;
    if (bb && p_CMBlockBufferGetDataPointer(bb, 0, &len, &total, &ptr) == 0 && ptr && total > 4) {
        g_last_bytes = total;
        if (g_out_fd >= 0) {
            uint32_t nlen = ((uint8_t)ptr[0] << 24) | ((uint8_t)ptr[1] << 16) |
                            ((uint8_t)ptr[2] << 8) | (uint8_t)ptr[3];
            if (4 + nlen <= total) {
                write_startcode(g_out_fd);
                (void)write(g_out_fd, ptr + 4, nlen);
            }
        }
    }
    g_emitted++;
    printf("CALLBACK OK: frame #%d total_bytes=%zu\n", g_emitted, g_last_bytes);
}

int main(void) {
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *hCM = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_LAZY);
    void *hCV = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    void *hVT = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_LAZY);
    if (!hCF || !hCM || !hCV || !hVT) {
        printf("FAIL: dlopen error\n");
        return 1;
    }

    p_CMSampleBufferGetDataBuffer = dlsym(hCM, "CMSampleBufferGetDataBuffer");
    p_CMSampleBufferGetFormatDescription = dlsym(hCM, "CMSampleBufferGetFormatDescription");
    p_CMBlockBufferGetDataPointer = dlsym(hCM, "CMBlockBufferGetDataPointer");
    p_CMFormatDescriptionGetExtensions = dlsym(hCM, "CMFormatDescriptionGetExtensions");
    p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms = dlsym(hCM, "kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms");

    p_CFDictionaryGetValue = dlsym(hCF, "CFDictionaryGetValue");
    p_CFDataGetBytePtr = dlsym(hCF, "CFDataGetBytePtr");
    p_CFDataGetLength = dlsym(hCF, "CFDataGetLength");
    p_CFStringCreateWithCString = dlsym(hCF, "CFStringCreateWithCString");
    p_CFRelease = dlsym(hCF, "CFRelease");

    typedef OSStatus (*fn_Create)(CFAllocatorRef, int32_t, int32_t, uint32_t, CFDictionaryRef, CFDictionaryRef, CFAllocatorRef, void *, void *, void **);
    typedef OSStatus (*fn_Encode)(void *, void *, CMTime, CMTime, CFDictionaryRef, void *, uint32_t *);
    typedef OSStatus (*fn_Complete)(void *, CMTime);
    typedef void (*fn_Invalidate)(void *);
    typedef OSStatus (*fn_CVPBCreate)(CFAllocatorRef, size_t, size_t, uint32_t, CFDictionaryRef, void **);
    typedef OSStatus (*fn_CVPBLock)(void *, uint32_t);
    typedef OSStatus (*fn_CVPBUnlock)(void *, uint32_t);
    typedef void *(*fn_CVPBBase)(void *);
    typedef size_t (*fn_CVPBBpr)(void *);

    fn_Create pCreate = dlsym(hVT, "VTCompressionSessionCreate");
    fn_Encode pEncode = dlsym(hVT, "VTCompressionSessionEncodeFrame");
    fn_Complete pComplete = dlsym(hVT, "VTCompressionSessionCompleteFrames");
    fn_Invalidate pInvalidate = dlsym(hVT, "VTCompressionSessionInvalidate");

    fn_CVPBCreate pPBCreate = dlsym(hCV, "CVPixelBufferCreate");
    fn_CVPBLock pPBLock = dlsym(hCV, "CVPixelBufferLockBaseAddress");
    fn_CVPBUnlock pPBUnlock = dlsym(hCV, "CVPixelBufferUnlockBaseAddress");
    fn_CVPBBase pPBBase = dlsym(hCV, "CVPixelBufferGetBaseAddress");
    fn_CVPBBpr pPBBpr = dlsym(hCV, "CVPixelBufferGetBytesPerRow");

    void *sess = NULL;
    OSStatus err = pCreate(NULL, 320, 240, 0x61766331 /* 'avc1' */, NULL, NULL, NULL, (void *)on_encoded, NULL, &sess);
    printf("1. VTCompressionSessionCreate('avc1', 320x240): err=%d sess=%p\n", (int)err, sess);
    if (err != 0 || !sess) return 1;

    void *pb = NULL;
    err = pPBCreate(NULL, 320, 240, 0x42475241 /* 'BGRA' */, NULL, &pb);
    printf("2. CVPixelBufferCreate('BGRA', 320x240): err=%d pb=%p\n", (int)err, pb);
    if (err != 0 || !pb) return 1;

    /* Draw a color gradient test pattern */
    pPBLock(pb, 0);
    uint8_t *base = (uint8_t *)pPBBase(pb);
    size_t bpr = pPBBpr(pb);
    for (int y = 0; y < 240; y++) {
        uint8_t *row = base + (size_t)y * bpr;
        for (int x = 0; x < 320; x++) {
            row[x * 4 + 0] = (uint8_t)(x & 0xff);         /* B */
            row[x * 4 + 1] = (uint8_t)(y & 0xff);         /* G */
            row[x * 4 + 2] = (uint8_t)((x + y) & 0xff);   /* R */
            row[x * 4 + 3] = 255;                         /* A */
        }
    }
    pPBUnlock(pb, 0);

    g_out_fd = open("/tmp/skeuse_vte_test.h264", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    for (int i = 0; i < 3; i++) {
        CMTime pts = { i * 1000, 30000, 1, 0 };
        CMTime dur = { 1000, 30000, 1, 0 };
        uint32_t flags = 0;
        err = pEncode(sess, pb, pts, dur, NULL, NULL, &flags);
        printf("3. EncodeFrame #%d: err=%d flags=%u\n", i + 1, (int)err, flags);
    }
    CMTime invalid = { 0, 0, 0, 0 };
    pComplete(sess, invalid);
    pInvalidate(sess);
    p_CFRelease(sess);
    p_CFRelease(pb);
    if (g_out_fd >= 0) close(g_out_fd);

    printf("=== VTE H264 RESULT: %s (emitted=%d) ===\n", g_emitted == 3 ? "PASS" : "FAIL", g_emitted);
    return g_emitted == 3 ? 0 : 1;
}
