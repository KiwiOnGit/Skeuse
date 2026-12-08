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

/* gpu_games_camera_vtd.c — 64-bit arm64 Hardware H.264 VideoToolbox Daemon (AppleAVEH8 / AppleD5500)
 * Built, NOT verified on device (Round 21B Area F: gpu_games_camera). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include "gpu_games_camera_vtd_ipc.h"

#define LOG(...) do { fprintf(stderr, "gpu_games_camera_vtd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef const void *CFDictionaryRef;
typedef void *CFMutableDictionaryRef;
typedef const void *CFArrayRef;
typedef void *CFMutableArrayRef;
typedef const void *CFDataRef;
typedef const void *CFNumberRef;
typedef const void *CFBooleanRef;
typedef long CFIndex;
typedef int32_t OSStatus;

typedef struct {
    int64_t value;
    int32_t timescale;
    uint32_t flags;
    int64_t epoch;
} CMTime;

typedef struct {
    CMTime duration;
    CMTime presentationTimeStamp;
    CMTime decodeTimeStamp;
} CMSampleTimingInfo;

typedef struct {
    void (*decompressionOutputCallback)(void *decompressionOutputRefCon, void *sourceFrameRefCon,
                                        OSStatus status, uint32_t infoFlags, void *imageBuffer,
                                        CMTime pts, CMTime dur);
    void *decompressionOutputRefCon;
} VTDecompressionOutputCallbackRecord;

/* Dynamically resolved iOS 10.2.1 arm64 DSC symbols (52/52 verified in check_dsc_exports.py) */
static struct {
    CFAllocatorRef *kCFAllocatorDefault;
    CFAllocatorRef *kCFAllocatorNull;
    CFBooleanRef *kCFBooleanTrue;
    CFBooleanRef *kCFBooleanFalse;
    const void *kCFTypeDictionaryKeyCallBacks;
    const void *kCFTypeDictionaryValueCallBacks;
    const void *kCFTypeArrayCallBacks;

    CFStringRef (*CFStringCreateWithCString)(CFAllocatorRef, const char *, uint32_t);
    CFDataRef (*CFDataCreate)(CFAllocatorRef, const uint8_t *, CFIndex);
    const uint8_t *(*CFDataGetBytePtr)(CFDataRef);
    CFIndex (*CFDataGetLength)(CFDataRef);
    CFNumberRef (*CFNumberCreate)(CFAllocatorRef, int, const void *);
    CFMutableDictionaryRef (*CFDictionaryCreateMutable)(CFAllocatorRef, CFIndex, const void *, const void *);
    void (*CFDictionarySetValue)(CFMutableDictionaryRef, const void *, const void *);
    const void *(*CFDictionaryGetValue)(CFDictionaryRef, const void *);
    CFMutableArrayRef (*CFArrayCreateMutable)(CFAllocatorRef, CFIndex, const void *);
    void (*CFArrayAppendValue)(CFMutableArrayRef, const void *);
    CFIndex (*CFArrayGetCount)(CFArrayRef);
    const void *(*CFArrayGetValueAtIndex)(CFArrayRef, CFIndex);
    CFTypeRef (*CFRetain)(CFTypeRef);
    void (*CFRelease)(CFTypeRef);

    OSStatus (*VTCompressionSessionCreate)(CFAllocatorRef, int32_t, int32_t, uint32_t, CFDictionaryRef,
                                           CFDictionaryRef, CFAllocatorRef, void *, void *, void **);
    OSStatus (*VTCompressionSessionEncodeFrame)(void *, void *, CMTime, CMTime, CFDictionaryRef, void *, uint32_t *);
    OSStatus (*VTCompressionSessionCompleteFrames)(void *, CMTime);
    void (*VTCompressionSessionInvalidate)(void *);
    OSStatus (*VTSessionSetProperty)(void *, CFStringRef, CFTypeRef);
    CFStringRef *kVTCompressionPropertyKey_RealTime;
    CFStringRef *kVTCompressionPropertyKey_AverageBitRate;
    CFStringRef *kVTCompressionPropertyKey_MaxKeyFrameInterval;
    CFStringRef *kVTCompressionPropertyKey_AllowFrameReordering;
    CFStringRef *kVTCompressionPropertyKey_ProfileLevel;
    CFStringRef *kVTProfileLevel_H264_Baseline_AutoLevel;
    CFStringRef *kVTEncodeFrameOptionKey_ForceKeyFrame;

    OSStatus (*VTDecompressionSessionCreate)(CFAllocatorRef, void *, CFDictionaryRef, CFDictionaryRef,
                                             const VTDecompressionOutputCallbackRecord *, void **);
    OSStatus (*VTDecompressionSessionDecodeFrame)(void *, void *, uint32_t, void *, uint32_t *);
    OSStatus (*VTDecompressionSessionWaitForAsynchronousFrames)(void *);
    void (*VTDecompressionSessionInvalidate)(void *);

    OSStatus (*CMVideoFormatDescriptionCreate)(CFAllocatorRef, uint32_t, int32_t, int32_t, CFDictionaryRef, void **);
    CFDictionaryRef (*CMFormatDescriptionGetExtensions)(void *);
    CFStringRef *kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms;
    OSStatus (*CMBlockBufferCreateWithMemoryBlock)(CFAllocatorRef, void *, size_t, CFAllocatorRef,
                                                   const void *, size_t, size_t, uint32_t, void **);
    OSStatus (*CMBlockBufferGetDataPointer)(void *, size_t, size_t *, size_t *, char **);
    OSStatus (*CMSampleBufferCreate)(CFAllocatorRef, void *, uint8_t, void *, void *, void *,
                                     CFIndex, CFIndex, const CMSampleTimingInfo *, CFIndex, const size_t *, void **);
    void *(*CMSampleBufferGetDataBuffer)(void *);
    void *(*CMSampleBufferGetFormatDescription)(void *);
    CFArrayRef (*CMSampleBufferGetSampleAttachmentsArray)(void *, uint8_t);
    CFStringRef *kCMSampleAttachmentKey_NotSync;

    OSStatus (*CVPixelBufferCreateWithIOSurface)(CFAllocatorRef, void *, CFDictionaryRef, void **);
    void *(*CVPixelBufferGetIOSurface)(void *);
    size_t (*CVPixelBufferGetWidth)(void *);
    size_t (*CVPixelBufferGetHeight)(void *);
    CFStringRef *kCVPixelBufferPixelFormatTypeKey;
    CFStringRef *kCVPixelBufferIOSurfacePropertiesKey;

    void *(*IOSurfaceLookup)(uint32_t);
    uint32_t (*IOSurfaceGetID)(void *);
    void *(*IOSurfaceCreate)(CFDictionaryRef);
    int (*IOSurfaceLock)(void *, uint32_t, uint32_t *);
    int (*IOSurfaceUnlock)(void *, uint32_t, uint32_t *);
    void *(*IOSurfaceGetBaseAddressOfPlane)(void *, size_t);
    size_t (*IOSurfaceGetBytesPerRowOfPlane)(void *, size_t);
    CFStringRef *kIOSurfaceIsGlobal;
    CFStringRef *kIOSurfaceWidth;
    CFStringRef *kIOSurfaceHeight;
    CFStringRef *kIOSurfacePixelFormat;
    CFStringRef *kIOSurfacePlaneInfo;
    CFStringRef *kIOSurfacePlaneWidth;
    CFStringRef *kIOSurfacePlaneHeight;
    CFStringRef *kIOSurfacePlaneBytesPerRow;
    CFStringRef *kIOSurfacePlaneOffset;
    CFStringRef *kIOSurfacePlaneSize;
    CFStringRef *kIOSurfacePlaneBytesPerElement;
    CFStringRef *kIOSurfaceAllocSize;
} A;

#define SYM(h, f) do { A.f = dlsym(h, #f); if (!A.f) { LOG("missing symbol %s", #f); return -1; } } while (0)

static int load_frameworks(void) {
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    void *hVT = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW);
    void *hCM = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_NOW);
    void *hCV = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_NOW);
    void *hIO = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW);
    if (!hCF || !hVT || !hCM || !hCV || !hIO) {
        LOG("dlopen failed: %s", dlerror());
        return -1;
    }

    SYM(hCF, kCFAllocatorDefault); SYM(hCF, kCFAllocatorNull);
    SYM(hCF, kCFBooleanTrue); SYM(hCF, kCFBooleanFalse);
    A.kCFTypeDictionaryKeyCallBacks = dlsym(hCF, "kCFTypeDictionaryKeyCallBacks");
    A.kCFTypeDictionaryValueCallBacks = dlsym(hCF, "kCFTypeDictionaryValueCallBacks");
    A.kCFTypeArrayCallBacks = dlsym(hCF, "kCFTypeArrayCallBacks");
    SYM(hCF, CFStringCreateWithCString); SYM(hCF, CFDataCreate);
    SYM(hCF, CFDataGetBytePtr); SYM(hCF, CFDataGetLength);
    SYM(hCF, CFNumberCreate); SYM(hCF, CFDictionaryCreateMutable);
    SYM(hCF, CFDictionarySetValue); SYM(hCF, CFDictionaryGetValue);
    SYM(hCF, CFArrayCreateMutable); SYM(hCF, CFArrayAppendValue);
    SYM(hCF, CFArrayGetCount); SYM(hCF, CFArrayGetValueAtIndex);
    SYM(hCF, CFRetain); SYM(hCF, CFRelease);

    SYM(hVT, VTCompressionSessionCreate); SYM(hVT, VTCompressionSessionEncodeFrame);
    SYM(hVT, VTCompressionSessionCompleteFrames); SYM(hVT, VTCompressionSessionInvalidate);
    SYM(hVT, VTSessionSetProperty);
    SYM(hVT, kVTCompressionPropertyKey_RealTime);
    SYM(hVT, kVTCompressionPropertyKey_AverageBitRate);
    SYM(hVT, kVTCompressionPropertyKey_MaxKeyFrameInterval);
    SYM(hVT, kVTCompressionPropertyKey_AllowFrameReordering);
    SYM(hVT, kVTCompressionPropertyKey_ProfileLevel);
    SYM(hVT, kVTProfileLevel_H264_Baseline_AutoLevel);
    SYM(hVT, kVTEncodeFrameOptionKey_ForceKeyFrame);

    SYM(hVT, VTDecompressionSessionCreate); SYM(hVT, VTDecompressionSessionDecodeFrame);
    SYM(hVT, VTDecompressionSessionWaitForAsynchronousFrames);
    SYM(hVT, VTDecompressionSessionInvalidate);

    SYM(hCM, CMVideoFormatDescriptionCreate); SYM(hCM, CMFormatDescriptionGetExtensions);
    SYM(hCM, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    SYM(hCM, CMBlockBufferCreateWithMemoryBlock); SYM(hCM, CMBlockBufferGetDataPointer);
    SYM(hCM, CMSampleBufferCreate); SYM(hCM, CMSampleBufferGetDataBuffer);
    SYM(hCM, CMSampleBufferGetFormatDescription); SYM(hCM, CMSampleBufferGetSampleAttachmentsArray);
    SYM(hCM, kCMSampleAttachmentKey_NotSync);

    SYM(hCV, CVPixelBufferCreateWithIOSurface); SYM(hCV, CVPixelBufferGetIOSurface);
    SYM(hCV, CVPixelBufferGetWidth); SYM(hCV, CVPixelBufferGetHeight);
    SYM(hCV, kCVPixelBufferPixelFormatTypeKey); SYM(hCV, kCVPixelBufferIOSurfacePropertiesKey);

    SYM(hIO, IOSurfaceLookup); SYM(hIO, IOSurfaceGetID); SYM(hIO, IOSurfaceCreate);
    SYM(hIO, IOSurfaceLock); SYM(hIO, IOSurfaceUnlock);
    SYM(hIO, IOSurfaceGetBaseAddressOfPlane); SYM(hIO, IOSurfaceGetBytesPerRowOfPlane);
    SYM(hIO, kIOSurfaceIsGlobal); SYM(hIO, kIOSurfaceWidth); SYM(hIO, kIOSurfaceHeight);
    SYM(hIO, kIOSurfacePixelFormat); SYM(hIO, kIOSurfacePlaneInfo);
    SYM(hIO, kIOSurfacePlaneWidth); SYM(hIO, kIOSurfacePlaneHeight);
    SYM(hIO, kIOSurfacePlaneBytesPerRow); SYM(hIO, kIOSurfacePlaneOffset);
    SYM(hIO, kIOSurfacePlaneSize); SYM(hIO, kIOSurfacePlaneBytesPerElement);
    SYM(hIO, kIOSurfaceAllocSize);
    return 0;
}

/* ---------------- Per-Session State ---------------- */
#define MAX_SESSIONS  16
#define MAX_HELD_SURF 16

typedef struct {
    int in_use;
    int is_enc;
    uint32_t id;
    uint32_t width;
    uint32_t height;
    void *vt_sess;
    void *fmt_desc;
    pthread_mutex_t lock;

    /* Sync encode output capture */
    OSStatus enc_status;
    uint32_t enc_keyframe;
    uint8_t *enc_avcc;
    uint32_t enc_avcc_len;
    uint8_t *enc_nal;
    uint32_t enc_nal_len;
    int enc_got_frame;

    /* Sync decode output capture + held surfaces */
    OSStatus dec_status;
    uint32_t dec_surf_id;
    uint32_t dec_w;
    uint32_t dec_h;
    int dec_got_frame;
    struct { uint32_t surf_id; void *pb; } held[MAX_HELD_SURF];
} VtdSession;

static VtdSession g_sessions[MAX_SESSIONS];
static pthread_mutex_t g_sess_tbl_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_next_id = 1;

static void enc_output_cb(void *refCon, void *sourceFrameRefCon, OSStatus status,
                          uint32_t infoFlags, void *sbuf) {
    (void)sourceFrameRefCon; (void)infoFlags;
    VtdSession *s = (VtdSession *)refCon;
    if (!s) return;
    s->enc_status = status;
    s->enc_got_frame = 1;
    free(s->enc_avcc); s->enc_avcc = NULL; s->enc_avcc_len = 0;
    free(s->enc_nal);  s->enc_nal  = NULL; s->enc_nal_len  = 0;
    s->enc_keyframe = 1;
    if (status != 0 || !sbuf) return;

    CFArrayRef att = A.CMSampleBufferGetSampleAttachmentsArray(sbuf, 0);
    if (att && A.CFArrayGetCount(att) > 0) {
        CFDictionaryRef d = (CFDictionaryRef)A.CFArrayGetValueAtIndex(att, 0);
        if (d && A.CFDictionaryGetValue(d, *A.kCMSampleAttachmentKey_NotSync) == *A.kCFBooleanTrue) {
            s->enc_keyframe = 0;
        }
    }

    if (s->enc_keyframe) {
        void *fdesc = A.CMSampleBufferGetFormatDescription(sbuf);
        CFDictionaryRef exts = fdesc ? A.CMFormatDescriptionGetExtensions(fdesc) : NULL;
        CFDictionaryRef atoms = exts ? (CFDictionaryRef)A.CFDictionaryGetValue(
            exts, *A.kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms) : NULL;
        CFStringRef kAvcC = A.CFStringCreateWithCString(*A.kCFAllocatorDefault, "avcC", 0x08000100);
        CFDataRef avcc = (atoms && kAvcC) ? (CFDataRef)A.CFDictionaryGetValue(atoms, kAvcC) : NULL;
        if (kAvcC) A.CFRelease(kAvcC);
        if (avcc) {
            CFIndex alen = A.CFDataGetLength(avcc);
            const uint8_t *aptr = A.CFDataGetBytePtr(avcc);
            if (alen > 0 && (size_t)alen <= SKEUSE_VTD_MAX_AVCC && aptr) {
                s->enc_avcc = (uint8_t *)malloc((size_t)alen);
                if (s->enc_avcc) {
                    memcpy(s->enc_avcc, aptr, (size_t)alen);
                    s->enc_avcc_len = (uint32_t)alen;
                }
            }
        }
    }

    void *bb = A.CMSampleBufferGetDataBuffer(sbuf);
    char *ptr = NULL;
    size_t len = 0, total = 0;
    if (bb && A.CMBlockBufferGetDataPointer(bb, 0, &len, &total, &ptr) == 0 &&
        ptr && total > 0 && total <= SKEUSE_VTD_MAX_PAYLOAD - s->enc_avcc_len) {
        s->enc_nal = (uint8_t *)malloc(total);
        if (s->enc_nal) {
            memcpy(s->enc_nal, ptr, total);
            s->enc_nal_len = (uint32_t)total;
        }
    }
}

static void dec_output_cb(void *refCon, void *sourceFrameRefCon, OSStatus status,
                          uint32_t infoFlags, void *imageBuffer, CMTime pts, CMTime dur) {
    (void)sourceFrameRefCon; (void)infoFlags; (void)pts; (void)dur;
    VtdSession *s = (VtdSession *)refCon;
    if (!s) return;
    s->dec_status = status;
    s->dec_got_frame = 1;
    s->dec_surf_id = 0;
    s->dec_w = 0;
    s->dec_h = 0;
    if (status != 0 || !imageBuffer) return;

    void *surf = A.CVPixelBufferGetIOSurface(imageBuffer);
    if (!surf) { s->dec_status = -12902; return; }
    uint32_t sid = A.IOSurfaceGetID(surf);
    if (sid == 0) { s->dec_status = -12902; return; }

    /* Hold pixelBuffer until client releases surf_id (or replace oldest slot) */
    int slot = -1;
    for (int i = 0; i < MAX_HELD_SURF; i++) {
        if (s->held[i].pb == NULL) { slot = i; break; }
    }
    if (slot < 0) {
        slot = 0;
        A.CFRelease(s->held[0].pb);
    }
    A.CFRetain(imageBuffer);
    s->held[slot].surf_id = sid;
    s->held[slot].pb = imageBuffer;
    s->dec_surf_id = sid;
    s->dec_w = (uint32_t)A.CVPixelBufferGetWidth(imageBuffer);
    s->dec_h = (uint32_t)A.CVPixelBufferGetHeight(imageBuffer);
}

static VtdSession *alloc_session(int is_enc) {
    pthread_mutex_lock(&g_sess_tbl_lock);
    VtdSession *out = NULL;
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (!g_sessions[i].in_use) {
            memset(&g_sessions[i], 0, sizeof(g_sessions[i]));
            g_sessions[i].in_use = 1;
            g_sessions[i].is_enc = is_enc;
            g_sessions[i].id = g_next_id++;
            if (g_next_id == 0) g_next_id = 1;
            pthread_mutex_init(&g_sessions[i].lock, NULL);
            out = &g_sessions[i];
            break;
        }
    }
    pthread_mutex_unlock(&g_sess_tbl_lock);
    return out;
}

static VtdSession *find_session(uint32_t id, int is_enc) {
    if (id == 0) return NULL;
    pthread_mutex_lock(&g_sess_tbl_lock);
    VtdSession *out = NULL;
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (g_sessions[i].in_use && g_sessions[i].id == id && g_sessions[i].is_enc == is_enc) {
            out = &g_sessions[i];
            break;
        }
    }
    pthread_mutex_unlock(&g_sess_tbl_lock);
    return out;
}

static void destroy_session(VtdSession *s) {
    if (!s) return;
    pthread_mutex_lock(&s->lock);
    if (s->vt_sess) {
        if (s->is_enc) A.VTCompressionSessionInvalidate(s->vt_sess);
        else           A.VTDecompressionSessionInvalidate(s->vt_sess);
        A.CFRelease(s->vt_sess);
        s->vt_sess = NULL;
    }
    if (s->fmt_desc) { A.CFRelease(s->fmt_desc); s->fmt_desc = NULL; }
    free(s->enc_avcc); s->enc_avcc = NULL;
    free(s->enc_nal);  s->enc_nal  = NULL;
    for (int i = 0; i < MAX_HELD_SURF; i++) {
        if (s->held[i].pb) { A.CFRelease(s->held[i].pb); s->held[i].pb = NULL; s->held[i].surf_id = 0; }
    }
    pthread_mutex_unlock(&s->lock);
    pthread_mutex_lock(&g_sess_tbl_lock);
    s->in_use = 0;
    s->id = 0;
    pthread_mutex_unlock(&g_sess_tbl_lock);
}

static OSStatus create_enc_session(uint32_t w, uint32_t h, uint32_t bitrate_kbps, VtdSession **out_s) {
    VtdSession *s = alloc_session(1);
    if (!s) return -12902;
    s->width = w;
    s->height = h;
    OSStatus err = A.VTCompressionSessionCreate(
        *A.kCFAllocatorDefault, (int32_t)w, (int32_t)h, 0x61766331u /* 'avc1' */,
        NULL, NULL, NULL, (void *)enc_output_cb, s, &s->vt_sess);
    if (err != 0 || !s->vt_sess) {
        destroy_session(s);
        return err ? err : -12902;
    }
    A.VTSessionSetProperty(s->vt_sess, *A.kVTCompressionPropertyKey_RealTime, *A.kCFBooleanTrue);
    A.VTSessionSetProperty(s->vt_sess, *A.kVTCompressionPropertyKey_AllowFrameReordering, *A.kCFBooleanFalse);
    A.VTSessionSetProperty(s->vt_sess, *A.kVTCompressionPropertyKey_ProfileLevel, *A.kVTProfileLevel_H264_Baseline_AutoLevel);
    int32_t bps = (int32_t)((bitrate_kbps ? bitrate_kbps : 4000u) * 1000u);
    CFNumberRef nBps = A.CFNumberCreate(*A.kCFAllocatorDefault, 3 /* kCFNumberSInt32Type */, &bps);
    if (nBps) {
        A.VTSessionSetProperty(s->vt_sess, *A.kVTCompressionPropertyKey_AverageBitRate, nBps);
        A.CFRelease(nBps);
    }
    int32_t gop = 30;
    CFNumberRef nGop = A.CFNumberCreate(*A.kCFAllocatorDefault, 3, &gop);
    if (nGop) {
        A.VTSessionSetProperty(s->vt_sess, *A.kVTCompressionPropertyKey_MaxKeyFrameInterval, nGop);
        A.CFRelease(nGop);
    }
    *out_s = s;
    return 0;
}

static OSStatus create_dec_session(uint32_t w, uint32_t h, const uint8_t *avcc, uint32_t avcc_len, VtdSession **out_s) {
    VtdSession *s = alloc_session(0);
    if (!s) return -12902;
    s->width = w;
    s->height = h;

    CFDataRef avccData = A.CFDataCreate(*A.kCFAllocatorDefault, avcc, (CFIndex)avcc_len);
    CFStringRef kAvcC = A.CFStringCreateWithCString(*A.kCFAllocatorDefault, "avcC", 0x08000100);
    CFMutableDictionaryRef atoms = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 1, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef exts = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 1, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    if (!avccData || !kAvcC || !atoms || !exts) {
        if (exts) A.CFRelease(exts); if (atoms) A.CFRelease(atoms);
        if (kAvcC) A.CFRelease(kAvcC); if (avccData) A.CFRelease(avccData);
        destroy_session(s);
        return -12902;
    }
    A.CFDictionarySetValue(atoms, kAvcC, avccData);
    A.CFDictionarySetValue(exts, *A.kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms);
    OSStatus err = A.CMVideoFormatDescriptionCreate(
        *A.kCFAllocatorDefault, 0x61766331u, (int32_t)w, (int32_t)h, exts, &s->fmt_desc);
    A.CFRelease(exts); A.CFRelease(atoms); A.CFRelease(kAvcC); A.CFRelease(avccData);
    if (err != 0 || !s->fmt_desc) {
        destroy_session(s);
        return err ? err : -12902;
    }

    CFMutableDictionaryRef ioProps = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 1, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef pbAttrs = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 2, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    uint32_t fmt = 0x34323076u; /* '420v' */
    CFNumberRef nFmt = A.CFNumberCreate(*A.kCFAllocatorDefault, 3, &fmt);
    if (ioProps && pbAttrs && nFmt) {
        A.CFDictionarySetValue(ioProps, *A.kIOSurfaceIsGlobal, *A.kCFBooleanTrue);
        A.CFDictionarySetValue(pbAttrs, *A.kCVPixelBufferPixelFormatTypeKey, nFmt);
        A.CFDictionarySetValue(pbAttrs, *A.kCVPixelBufferIOSurfacePropertiesKey, ioProps);
    }
    VTDecompressionOutputCallbackRecord rec = { dec_output_cb, s };
    err = A.VTDecompressionSessionCreate(*A.kCFAllocatorDefault, s->fmt_desc, NULL, pbAttrs, &rec, &s->vt_sess);
    if (nFmt) A.CFRelease(nFmt);
    if (pbAttrs) A.CFRelease(pbAttrs);
    if (ioProps) A.CFRelease(ioProps);
    if (err != 0 || !s->vt_sess) {
        destroy_session(s);
        return err ? err : -12902;
    }
    *out_s = s;
    return 0;
}

static int send_rsp(int fd, int32_t status, uint32_t sid, uint32_t arg0, uint32_t arg1,
                    const void *p1, uint32_t l1, const void *p2, uint32_t l2) {
    VtdRspHdr r = { SKEUSE_VTD_MAGIC_RSP, status, sid, arg0, arg1, l1 + l2 };
    if (vtd_write_full(fd, &r, sizeof(r))) return -1;
    if (l1 && vtd_write_full(fd, p1, l1)) return -1;
    if (l2 && vtd_write_full(fd, p2, l2)) return -1;
    return 0;
}

static int handle_one(int fd) {
    VtdReqHdr h;
    if (vtd_read_full(fd, &h, sizeof(h))) return -1;
    if (vtd_validate_req_hdr(&h) != 0) {
        LOG("invalid request header cmd=%u len=%u", h.cmd, h.payload_len);
        return -1;
    }
    uint8_t *payload = NULL;
    if (h.payload_len > 0) {
        payload = (uint8_t *)malloc(h.payload_len);
        if (!payload || vtd_read_full(fd, payload, h.payload_len)) {
            free(payload);
            return -1;
        }
    }

    int rc = 0;
    switch (h.cmd) {
    case VTD_CMD_PING:
        rc = send_rsp(fd, 0, 0, 1, 0, NULL, 0, NULL, 0);
        break;

    case VTD_CMD_ENC_CREATE: {
        uint32_t w = 0, ht = 0;
        vtd_unpack_dims(h.arg0, &w, &ht);
        VtdSession *s = NULL;
        OSStatus err = create_enc_session(w, ht, h.arg1, &s);
        rc = send_rsp(fd, err, s ? s->id : 0, 0, 0, NULL, 0, NULL, 0);
        break;
    }

    case VTD_CMD_ENC_FRAME: {
        VtdSession *s = find_session(h.session_id, 1);
        if (!s) { rc = send_rsp(fd, -12902, h.session_id, 0, 0, NULL, 0, NULL, 0); break; }
        void *surf = A.IOSurfaceLookup(h.arg0);
        if (!surf) { rc = send_rsp(fd, -12902, h.session_id, 0, 0, NULL, 0, NULL, 0); break; }
        void *pb = NULL;
        OSStatus err = A.CVPixelBufferCreateWithIOSurface(*A.kCFAllocatorDefault, surf, NULL, &pb);
        A.CFRelease(surf);
        if (err != 0 || !pb) {
            rc = send_rsp(fd, err ? err : -12902, h.session_id, 0, 0, NULL, 0, NULL, 0);
            break;
        }
        pthread_mutex_lock(&s->lock);
        s->enc_got_frame = 0;
        s->enc_status = -12902;
        CMTime pts = { (int64_t)(h.arg1 >> 1), 1000, 1, 0 };
        CMTime dur = { 33, 1000, 1, 0 };
        CFMutableDictionaryRef fprops = NULL;
        if (h.arg1 & 1u) {
            fprops = A.CFDictionaryCreateMutable(
                *A.kCFAllocatorDefault, 1, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
            if (fprops) A.CFDictionarySetValue(fprops, *A.kVTEncodeFrameOptionKey_ForceKeyFrame, *A.kCFBooleanTrue);
        }
        uint32_t flags = 0;
        err = A.VTCompressionSessionEncodeFrame(s->vt_sess, pb, pts, dur, fprops, NULL, &flags);
        if (fprops) A.CFRelease(fprops);
        A.CFRelease(pb);
        if (err == 0) {
            CMTime invalid = { 0, 0, 0, 0 };
            (void)A.VTCompressionSessionCompleteFrames(s->vt_sess, invalid);
        }
        if (err == 0 && s->enc_got_frame && s->enc_status == 0 && s->enc_nal && s->enc_nal_len > 0) {
            rc = send_rsp(fd, 0, s->id, s->enc_keyframe, s->enc_avcc_len,
                          s->enc_avcc, s->enc_avcc_len, s->enc_nal, s->enc_nal_len);
        } else {
            rc = send_rsp(fd, err ? err : s->enc_status, s->id, 0, 0, NULL, 0, NULL, 0);
        }
        pthread_mutex_unlock(&s->lock);
        break;
    }

    case VTD_CMD_ENC_DESTROY: {
        VtdSession *s = find_session(h.session_id, 1);
        destroy_session(s);
        rc = send_rsp(fd, 0, h.session_id, 0, 0, NULL, 0, NULL, 0);
        break;
    }

    case VTD_CMD_DEC_CREATE: {
        if (vtd_validate_avcc(payload, h.payload_len, NULL, NULL) != 0) {
            rc = send_rsp(fd, -12902, 0, 0, 0, NULL, 0, NULL, 0);
            break;
        }
        VtdSession *s = NULL;
        OSStatus err = create_dec_session(h.arg0, h.arg1, payload, h.payload_len, &s);
        rc = send_rsp(fd, err, s ? s->id : 0, 0, 0, NULL, 0, NULL, 0);
        break;
    }

    case VTD_CMD_DEC_FRAME: {
        VtdSession *s = find_session(h.session_id, 0);
        if (!s) { rc = send_rsp(fd, -12902, h.session_id, 0, 0, NULL, 0, NULL, 0); break; }
        void *bb = NULL;
        OSStatus err = A.CMBlockBufferCreateWithMemoryBlock(
            *A.kCFAllocatorDefault, payload, h.payload_len, *A.kCFAllocatorNull,
            NULL, 0, h.payload_len, 0, &bb);
        if (err != 0 || !bb) {
            rc = send_rsp(fd, err ? err : -12902, s->id, 0, 0, NULL, 0, NULL, 0);
            break;
        }
        CMSampleTimingInfo ti = { { 33, 1000, 1, 0 }, { (int64_t)h.arg0, 1000, 1, 0 }, { (int64_t)h.arg0, 1000, 1, 0 } };
        size_t sz = h.payload_len;
        void *sbuf = NULL;
        err = A.CMSampleBufferCreate(*A.kCFAllocatorDefault, bb, 1, NULL, NULL, s->fmt_desc, 1, 1, &ti, 1, &sz, &sbuf);
        A.CFRelease(bb);
        if (err != 0 || !sbuf) {
            rc = send_rsp(fd, err ? err : -12902, s->id, 0, 0, NULL, 0, NULL, 0);
            break;
        }
        pthread_mutex_lock(&s->lock);
        s->dec_got_frame = 0;
        s->dec_status = -12902;
        uint32_t outFlags = 0;
        err = A.VTDecompressionSessionDecodeFrame(s->vt_sess, sbuf, 0, NULL, &outFlags);
        A.CFRelease(sbuf);
        if (err == 0) (void)A.VTDecompressionSessionWaitForAsynchronousFrames(s->vt_sess);
        if (err == 0 && s->dec_got_frame && s->dec_status == 0 && s->dec_surf_id != 0) {
            rc = send_rsp(fd, 0, s->id, s->dec_surf_id, vtd_pack_dims(s->dec_w, s->dec_h), NULL, 0, NULL, 0);
        } else {
            rc = send_rsp(fd, err ? err : s->dec_status, s->id, 0, 0, NULL, 0, NULL, 0);
        }
        pthread_mutex_unlock(&s->lock);
        break;
    }

    case VTD_CMD_DEC_RELEASE_SURF: {
        VtdSession *s = find_session(h.session_id, 0);
        if (s) {
            pthread_mutex_lock(&s->lock);
            for (int i = 0; i < MAX_HELD_SURF; i++) {
                if (s->held[i].pb && s->held[i].surf_id == h.arg0) {
                    A.CFRelease(s->held[i].pb);
                    s->held[i].pb = NULL;
                    s->held[i].surf_id = 0;
                    break;
                }
            }
            pthread_mutex_unlock(&s->lock);
        }
        rc = send_rsp(fd, 0, h.session_id, 0, 0, NULL, 0, NULL, 0);
        break;
    }

    case VTD_CMD_DEC_DESTROY: {
        VtdSession *s = find_session(h.session_id, 0);
        destroy_session(s);
        rc = send_rsp(fd, 0, h.session_id, 0, 0, NULL, 0, NULL, 0);
        break;
    }

    default:
        rc = -1;
        break;
    }

    free(payload);
    return rc;
}

static void *conn_main(void *arg) {
    int fd = (int)(intptr_t)arg;
    while (handle_one(fd) == 0) {}
    close(fd);
    return NULL;
}

/* ---------------- Built-in --selftest (AppleAVEDriver + AppleD5500) ---------------- */
static void *create_nv12_global_surface(uint32_t w, uint32_t h) {
    uint32_t y_bpr = (w + 63u) & ~63u;
    uint32_t y_sz  = y_bpr * h;
    uint32_t uv_bpr = (w + 63u) & ~63u;
    uint32_t uv_h   = h / 2u;
    uint32_t uv_sz  = uv_bpr * uv_h;
    uint32_t total  = y_sz + uv_sz;
    uint32_t fmt    = 0x34323076u; /* '420v' */
    uint32_t zero = 0, one = 1, two = 2, half_w = w / 2u;

    CFMutableDictionaryRef p0 = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 6, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef p1 = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 6, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    CFMutableArrayRef planes = A.CFArrayCreateMutable(*A.kCFAllocatorDefault, 2, A.kCFTypeArrayCallBacks);
    CFMutableDictionaryRef props = A.CFDictionaryCreateMutable(
        *A.kCFAllocatorDefault, 6, A.kCFTypeDictionaryKeyCallBacks, A.kCFTypeDictionaryValueCallBacks);
    if (!p0 || !p1 || !planes || !props) {
        if (p0) A.CFRelease(p0);
        if (p1) A.CFRelease(p1);
        if (planes) A.CFRelease(planes);
        if (props) A.CFRelease(props);
        return NULL;
    }

#define SET_I32(d, k, v) do { CFNumberRef _n = A.CFNumberCreate(*A.kCFAllocatorDefault, 3, &(v)); \
    if (_n) { A.CFDictionarySetValue((d), *(k), _n); A.CFRelease(_n); } } while (0)

    SET_I32(p0, A.kIOSurfacePlaneWidth, w);
    SET_I32(p0, A.kIOSurfacePlaneHeight, h);
    SET_I32(p0, A.kIOSurfacePlaneBytesPerRow, y_bpr);
    SET_I32(p0, A.kIOSurfacePlaneOffset, zero);
    SET_I32(p0, A.kIOSurfacePlaneSize, y_sz);
    SET_I32(p0, A.kIOSurfacePlaneBytesPerElement, one);

    SET_I32(p1, A.kIOSurfacePlaneWidth, half_w);
    SET_I32(p1, A.kIOSurfacePlaneHeight, uv_h);
    SET_I32(p1, A.kIOSurfacePlaneBytesPerRow, uv_bpr);
    SET_I32(p1, A.kIOSurfacePlaneOffset, y_sz);
    SET_I32(p1, A.kIOSurfacePlaneSize, uv_sz);
    SET_I32(p1, A.kIOSurfacePlaneBytesPerElement, two);

    A.CFArrayAppendValue(planes, p0);
    A.CFArrayAppendValue(planes, p1);
    SET_I32(props, A.kIOSurfaceWidth, w);
    SET_I32(props, A.kIOSurfaceHeight, h);
    SET_I32(props, A.kIOSurfacePixelFormat, fmt);
    SET_I32(props, A.kIOSurfaceAllocSize, total);
    A.CFDictionarySetValue(props, *A.kIOSurfacePlaneInfo, planes);
    A.CFDictionarySetValue(props, *A.kIOSurfaceIsGlobal, *A.kCFBooleanTrue);
#undef SET_I32

    void *surf = A.IOSurfaceCreate(props);
    A.CFRelease(p0); A.CFRelease(p1); A.CFRelease(planes); A.CFRelease(props);
    return surf;
}

static int run_selftest(void) {
    printf("=== gpu_games_camera_vtd --selftest (arm64 AppleAVEDriver + AppleD5500) ===\n");
    const uint32_t W = 320, H = 240;
    void *surf = create_nv12_global_surface(W, H);
    if (!surf) { printf("FAIL: IOSurfaceCreate('420v', 320x240) returned NULL\n"); return 1; }
    uint32_t sid = A.IOSurfaceGetID(surf);
    printf("[1] Created global NV12 IOSurface id=%u\n", sid);

    A.IOSurfaceLock(surf, 0, NULL);
    uint8_t *y = (uint8_t *)A.IOSurfaceGetBaseAddressOfPlane(surf, 0);
    size_t ybpr = A.IOSurfaceGetBytesPerRowOfPlane(surf, 0);
    uint8_t *uv = (uint8_t *)A.IOSurfaceGetBaseAddressOfPlane(surf, 1);
    size_t uvbpr = A.IOSurfaceGetBytesPerRowOfPlane(surf, 1);
    for (uint32_t r = 0; r < H; r++)
        for (uint32_t c = 0; c < W; c++) y[r * ybpr + c] = (uint8_t)(16 + ((r + c) & 0x7f));
    for (uint32_t r = 0; r < H / 2; r++)
        for (uint32_t c = 0; c < W; c += 2) { uv[r * uvbpr + c] = 128; uv[r * uvbpr + c + 1] = 160; }
    A.IOSurfaceUnlock(surf, 0, NULL);

    VtdSession *enc = NULL;
    OSStatus err = create_enc_session(W, H, 1500, &enc);
    printf("[2] VTCompressionSessionCreate('avc1', 320x240) -> err=%d\n", (int)err);
    if (err != 0 || !enc) { A.CFRelease(surf); return 1; }

    void *pb = NULL;
    err = A.CVPixelBufferCreateWithIOSurface(*A.kCFAllocatorDefault, surf, NULL, &pb);
    if (err != 0 || !pb) { destroy_session(enc); A.CFRelease(surf); return 1; }

    VtdSession *dec = NULL;
    int enc_ok = 0, dec_ok = 0;
    for (int i = 0; i < 5; i++) {
        enc->enc_got_frame = 0;
        CMTime pts = { i * 33, 1000, 1, 0 }, dur = { 33, 1000, 1, 0 };
        uint32_t fl = 0;
        err = A.VTCompressionSessionEncodeFrame(enc->vt_sess, pb, pts, dur, NULL, NULL, &fl);
        CMTime inv = { 0, 0, 0, 0 };
        (void)A.VTCompressionSessionCompleteFrames(enc->vt_sess, inv);
        printf("    enc frame #%d: err=%d status=%d kf=%u avcc=%u nal=%u B\n",
               i + 1, (int)err, (int)enc->enc_status, enc->enc_keyframe, enc->enc_avcc_len, enc->enc_nal_len);
        if (err != 0 || !enc->enc_got_frame || enc->enc_status != 0 || enc->enc_nal_len == 0) continue;
        enc_ok++;

        if (!dec && enc->enc_avcc && enc->enc_avcc_len > 0) {
            OSStatus derr = create_dec_session(W, H, enc->enc_avcc, enc->enc_avcc_len, &dec);
            printf("[3] VTDecompressionSessionCreate(avcC=%u B) -> err=%d\n", enc->enc_avcc_len, (int)derr);
        }
        if (dec) {
            void *bb = NULL;
            size_t sz = enc->enc_nal_len;
            if (A.CMBlockBufferCreateWithMemoryBlock(*A.kCFAllocatorDefault, enc->enc_nal, sz,
                                                     *A.kCFAllocatorNull, NULL, 0, sz, 0, &bb) == 0 && bb) {
                CMSampleTimingInfo ti = { dur, pts, pts };
                void *sbuf = NULL;
                if (A.CMSampleBufferCreate(*A.kCFAllocatorDefault, bb, 1, NULL, NULL, dec->fmt_desc,
                                           1, 1, &ti, 1, &sz, &sbuf) == 0 && sbuf) {
                    dec->dec_got_frame = 0;
                    uint32_t dfl = 0;
                    OSStatus derr = A.VTDecompressionSessionDecodeFrame(dec->vt_sess, sbuf, 0, NULL, &dfl);
                    (void)A.VTDecompressionSessionWaitForAsynchronousFrames(dec->vt_sess);
                    printf("    dec frame #%d: err=%d status=%d surfID=%u %ux%u\n",
                           i + 1, (int)derr, (int)dec->dec_status, dec->dec_surf_id, dec->dec_w, dec->dec_h);
                    if (derr == 0 && dec->dec_got_frame && dec->dec_status == 0 &&
                        dec->dec_w == W && dec->dec_h == H) dec_ok++;
                    A.CFRelease(sbuf);
                }
                A.CFRelease(bb);
            }
        }
    }

    A.CFRelease(pb);
    A.CFRelease(surf);
    destroy_session(dec);
    destroy_session(enc);
    printf("=== VTD SELFTEST RESULT: %s (enc=%d/5 dec=%d/5) ===\n",
           (enc_ok == 5 && dec_ok == 5) ? "PASS" : "FAIL", enc_ok, dec_ok);
    return (enc_ok == 5 && dec_ok == 5) ? 0 : 1;
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IOLBF, 0);

    if (load_frameworks() != 0) return 1;
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) {
        return run_selftest();
    }

    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, SKEUSE_VTD_SOCK_PATH, sizeof(sa.sun_path) - 1);
    unlink(SKEUSE_VTD_SOCK_PATH);
    if (s < 0 || bind(s, (struct sockaddr *)&sa, sizeof(sa)) ||
        chmod(SKEUSE_VTD_SOCK_PATH, 0600) || listen(s, 16)) {
        LOG("socket %s: %s", SKEUSE_VTD_SOCK_PATH, strerror(errno));
        return 1;
    }
    LOG("ready on %s (VideoToolbox arm64 loaded)", SKEUSE_VTD_SOCK_PATH);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) { if (errno == EINTR) continue; LOG("accept: %s", strerror(errno)); sleep(1); continue; }
        uid_t pu; gid_t pg;
        if (getpeereid(c, &pu, &pg) || (pu != 0 && pu != 501)) { close(c); continue; }
        int one = 1;
        (void)setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        pthread_t t;
        if (pthread_create(&t, NULL, conn_main, (void *)(intptr_t)c)) { close(c); continue; }
        pthread_detach(t);
    }
}
