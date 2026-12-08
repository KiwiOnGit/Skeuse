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

/* skeuse_cam_e2e.c — End-to-end on-device verifier for H6ISP.mediacapture
 * Tests: */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>

typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef const void *CFArrayRef;
typedef const void *CFDictionaryRef;
typedef const void *CFNumberRef;
typedef long CFIndex;
typedef int32_t OSStatus;

typedef int32_t (*fn_CreateDev)(CFAllocatorRef, CFDictionaryRef, void **);
typedef OSStatus (*fn_CMBaseCopyProp)(void *, CFStringRef, CFAllocatorRef, CFTypeRef *);
typedef OSStatus (*fn_CMBaseSetProp)(void *, CFStringRef, CFTypeRef);
typedef OSStatus (*fn_StreamStart)(void *);
typedef OSStatus (*fn_StreamStop)(void *);

typedef CFIndex (*fn_CFArrayGetCount)(CFArrayRef);
typedef const void *(*fn_CFArrayGetValueAtIndex)(CFArrayRef, CFIndex);
typedef CFDictionaryRef (*fn_CFDictionaryCreate)(CFAllocatorRef, const void **, const void **, CFIndex, const void *, const void *);
typedef const void *(*fn_CFDictionaryGetValue)(CFDictionaryRef, const void *);
typedef int (*fn_CFNumberGetValue)(CFNumberRef, int, void *);
typedef void (*fn_CFRelease)(CFTypeRef);
typedef CFStringRef (*fn_CFStringCreateWithCString)(CFAllocatorRef, const char *, uint32_t);
typedef uint32_t (*fn_CFGetTypeID)(CFTypeRef);
typedef uint32_t (*fn_CFNumberGetTypeID)(void);

typedef void *(*fn_CMBufferQueueDequeueAndRetain)(void *);
typedef CFIndex (*fn_CMBufferQueueGetBufferCount)(void *);
typedef void *(*fn_CMSampleBufferGetImageBuffer)(void *);
typedef CFDictionaryRef (*fn_CMGetAttachment)(void *, CFStringRef, uint32_t *);

typedef uint32_t (*fn_CVPixelBufferGetPixelFormatType)(void *);
typedef size_t (*fn_CVPixelBufferGetWidth)(void *);
typedef size_t (*fn_CVPixelBufferGetHeight)(void *);
typedef void *(*fn_CVPixelBufferGetIOSurface)(void *);

typedef int (*fn_IOSurfaceLock)(void *, uint32_t, uint32_t *);
typedef int (*fn_IOSurfaceUnlock)(void *, uint32_t, uint32_t *);
typedef void *(*fn_IOSurfaceGetBaseAddress)(void *);
typedef size_t (*fn_IOSurfaceGetBytesPerRow)(void *);

/* CMBaseObject vtable layout on iOS 6 */
typedef struct {
    size_t version;
    const void *(*getBaseClass)(void);
    void (*finalize)(void *);
    void *equal;
    void *copyFormattingDesc;
    void *copyDebugDesc;
    fn_CMBaseCopyProp copyProperty;
    fn_CMBaseSetProp setProperty;
} CMBaseVTable;

typedef struct {
    size_t version;
    fn_StreamStart start;
    fn_StreamStop stop;
    void *reserved;
} FigCaptureStreamVTable;

typedef struct {
    void *isa;
    uint32_t cfinfo;
    const void *derivedStorage;
    const struct {
        size_t version;
        const CMBaseVTable *baseClass;
        const FigCaptureStreamVTable *stream;
    } *vtable;
} CMObjHeader;

static void *must_sym(void *h, const char *name) {
    void *s = dlsym(h, name);
    if (!s) {
        printf("FAIL: missing symbol %s\n", name);
        return NULL;
    }
    return s;
}

int main(void) {
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *hCM = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_LAZY);
    void *hCV = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    void *hMT = dlopen("/System/Library/Frameworks/MediaToolbox.framework/MediaToolbox", RTLD_LAZY);
    void *hIS = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_LAZY);
    void *hH6 = dlopen("/System/Library/MediaCapture/H6ISP.mediacapture", RTLD_NOW);
    if (!hCF || !hCM || !hCV || !hMT || !hIS || !hH6) {
        printf("FAIL: dlopen error: %s\n", dlerror());
        return 1;
    }

    fn_CreateDev pCreateDev = (fn_CreateDev)must_sym(hH6, "H6ISPCaptureDeviceCreate");
    fn_CFArrayGetCount pArrayCount = (fn_CFArrayGetCount)must_sym(hCF, "CFArrayGetCount");
    fn_CFArrayGetValueAtIndex pArrayAt = (fn_CFArrayGetValueAtIndex)must_sym(hCF, "CFArrayGetValueAtIndex");
    fn_CFDictionaryCreate pDictCreate = (fn_CFDictionaryCreate)must_sym(hCF, "CFDictionaryCreate");
    fn_CFDictionaryGetValue pDictGet = (fn_CFDictionaryGetValue)must_sym(hCF, "CFDictionaryGetValue");
    fn_CFNumberGetValue pNumGet = (fn_CFNumberGetValue)must_sym(hCF, "CFNumberGetValue");
    fn_CFRelease pRelease = (fn_CFRelease)must_sym(hCF, "CFRelease");
    fn_CFStringCreateWithCString pStrCreate = (fn_CFStringCreateWithCString)must_sym(hCF, "CFStringCreateWithCString");
    fn_CFGetTypeID pGetTypeID = (fn_CFGetTypeID)must_sym(hCF, "CFGetTypeID");
    fn_CFNumberGetTypeID pNumTypeID = (fn_CFNumberGetTypeID)must_sym(hCF, "CFNumberGetTypeID");

    fn_CMBufferQueueDequeueAndRetain pQDequeue = (fn_CMBufferQueueDequeueAndRetain)must_sym(hCM, "CMBufferQueueDequeueAndRetain");
    fn_CMBufferQueueGetBufferCount pQCount = (fn_CMBufferQueueGetBufferCount)must_sym(hCM, "CMBufferQueueGetBufferCount");
    fn_CMSampleBufferGetImageBuffer pSBGetIB = (fn_CMSampleBufferGetImageBuffer)must_sym(hCM, "CMSampleBufferGetImageBuffer");
    fn_CMGetAttachment pGetAttach = (fn_CMGetAttachment)must_sym(hCM, "CMGetAttachment");

    fn_CVPixelBufferGetPixelFormatType pPBGetFmt = (fn_CVPixelBufferGetPixelFormatType)must_sym(hCV, "CVPixelBufferGetPixelFormatType");
    fn_CVPixelBufferGetWidth pPBGetW = (fn_CVPixelBufferGetWidth)must_sym(hCV, "CVPixelBufferGetWidth");
    fn_CVPixelBufferGetHeight pPBGetH = (fn_CVPixelBufferGetHeight)must_sym(hCV, "CVPixelBufferGetHeight");
    fn_CVPixelBufferGetIOSurface pPBGetSurf = (fn_CVPixelBufferGetIOSurface)must_sym(hCV, "CVPixelBufferGetIOSurface");

    fn_IOSurfaceLock pISLock = (fn_IOSurfaceLock)must_sym(hIS, "IOSurfaceLock");
    fn_IOSurfaceUnlock pISUnlock = (fn_IOSurfaceUnlock)must_sym(hIS, "IOSurfaceUnlock");
    fn_IOSurfaceGetBaseAddress pISBase = (fn_IOSurfaceGetBaseAddress)must_sym(hIS, "IOSurfaceGetBaseAddress");
    fn_IOSurfaceGetBytesPerRow pISBpr = (fn_IOSurfaceGetBytesPerRow)must_sym(hIS, "IOSurfaceGetBytesPerRow");

    CFStringRef kStreamArray = *(CFStringRef *)must_sym(hMT, "kFigCaptureDeviceProperty_StreamArray");
    CFStringRef kBufferQueue = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamProperty_BufferQueue");
    CFStringRef kStillQueue = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamProperty_StillImageBufferQueue");
    CFStringRef kStillNow = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamProperty_StillImageCaptureNow");
    CFStringRef kMetaKey = *(CFStringRef *)must_sym(hMT, "kFigCaptureSampleBufferAttachmentKey_MetadataDictionary");

    CFStringRef kAEStable = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamMetadata_AEStable");
    CFStringRef kAWBStable = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamMetadata_AWBStable");
    CFStringRef kAFStable = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamMetadata_AFStable");
    CFStringRef kAFStatus = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamMetadata_AFStatus");
    CFStringRef kAELimits = *(CFStringRef *)must_sym(hMT, "kFigCaptureStreamMetadata_AELimitsReached");

    void *dev = NULL;
    OSStatus err = pCreateDev(NULL, NULL, &dev);
    printf("1. H6ISPCaptureDeviceCreate: err=%d dev=%p\n", (int)err, dev);
    if (err || !dev) return 1;

    /* Use CMBaseObjectGetVTable from CoreMedia */
    typedef const void *(*fn_GetVT)(void *);
    fn_GetVT pGetVT = (fn_GetVT)must_sym(hCM, "CMBaseObjectGetVTable");
    typedef OSStatus (*fn_CopyPropWrap)(void *, CFStringRef, CFAllocatorRef, CFTypeRef *);
    const struct { size_t v; const CMBaseVTable *base; const FigCaptureStreamVTable *st; } *dvt = pGetVT(dev);

    CFArrayRef streams = NULL;
    err = dvt->base->copyProperty(dev, kStreamArray, NULL, (CFTypeRef *)&streams);
    printf("2. StreamArray: err=%d count=%ld\n", (int)err, streams ? pArrayCount(streams) : -1);
    if (err || !streams || pArrayCount(streams) < 1) return 1;

    void *rear = (void *)pArrayAt(streams, 0);
    const struct { size_t v; const CMBaseVTable *base; const FigCaptureStreamVTable *st; } *svt = pGetVT(rear);

    void *prevQ = NULL, *stillQ = NULL;
    svt->base->copyProperty(rear, kBufferQueue, NULL, (CFTypeRef *)&prevQ);
    svt->base->copyProperty(rear, kStillQueue, NULL, (CFTypeRef *)&stillQ);
    printf("3. Queues: previewQ=%p stillQ=%p\n", prevQ, stillQ);
    if (!prevQ || !stillQ) return 1;

    err = svt->st->start(rear);
    printf("4. StreamStart(rear): err=%d\n", (int)err);
    if (err) return 1;

    /* Wait up to 2.0s for frames to stream & AE to settle */
    int preview_frames = 0;
    void *last_sb = NULL;
    for (int i = 0; i < 40; i++) {
        usleep(50000);
        while (pQCount(prevQ) > 0) {
            void *sb = pQDequeue(prevQ);
            if (sb) {
                preview_frames++;
                if (last_sb) pRelease(last_sb);
                last_sb = sb;
            }
        }
        if (preview_frames >= 15) break;
    }
    printf("5. Preview frames received: %d\n", preview_frames);
    if (!last_sb) {
        printf("FAIL: no preview frames!\n");
        svt->st->stop(rear);
        return 1;
    }

    /* Check pixel format, dimensions, non-zero BGRA pixels, and CFNumber 3A metadata */
    void *pb = pSBGetIB(last_sb);
    uint32_t fmt = pPBGetFmt(pb);
    size_t w = pPBGetW(pb), h = pPBGetH(pb);
    printf("   Preview pixelbuf: %zux%zu fmt=0x%08x ('%c%c%c%c')\n",
           w, h, fmt, (fmt>>24)&0xff, (fmt>>16)&0xff, (fmt>>8)&0xff, fmt&0xff);

    void *surf = pPBGetSurf(pb);
    int nonzero_px = 0;
    uint32_t sumR = 0, sumG = 0, sumB = 0;
    uint8_t maxR = 0, maxG = 0, maxB = 0;
    if (surf && pISLock(surf, 1, NULL) == 0) {
        const uint8_t *base = (const uint8_t *)pISBase(surf);
        size_t bpr = pISBpr(surf);
        for (size_t y = 0; y < h; y++) {
            const uint8_t *row = base + y * bpr;
            for (size_t x = 0; x < w; x++) {
                uint8_t b = row[x*4 + 0], g = row[x*4 + 1], r = row[x*4 + 2];
                if (r || g || b) nonzero_px++;
                sumR += r; sumG += g; sumB += b;
                if (r > maxR) maxR = r;
                if (g > maxG) maxG = g;
                if (b > maxB) maxB = b;
            }
        }
        pISUnlock(surf, 1, NULL);
    }
    uint32_t total_px = (uint32_t)(w * h);
    printf("   Preview BGRA stats: nonzero=%d/%u (%u%%) mean=(%u,%u,%u) max=(%u,%u,%u)\n",
           nonzero_px, total_px, total_px ? (uint32_t)((nonzero_px * 100U) / total_px) : 0U,
           total_px ? sumR/total_px : 0U, total_px ? sumG/total_px : 0U, total_px ? sumB/total_px : 0U,
           maxR, maxG, maxB);

    CFDictionaryRef meta = pGetAttach(last_sb, kMetaKey, NULL);
    uint32_t numTid = pNumTypeID();
    int32_t vAE = -1, vAWB = -1, vAF = -1, vAFSt = -1, vLim = -1;
    int okAE = 0, okAWB = 0, okAF = 0, okAFSt = 0, okLim = 0;
    if (meta) {
        CFTypeRef x;
        if ((x = pDictGet(meta, kAEStable)) && pGetTypeID(x) == numTid) okAE = pNumGet(x, 3, &vAE);
        if ((x = pDictGet(meta, kAWBStable)) && pGetTypeID(x) == numTid) okAWB = pNumGet(x, 3, &vAWB);
        if ((x = pDictGet(meta, kAFStable)) && pGetTypeID(x) == numTid) okAF = pNumGet(x, 3, &vAF);
        if ((x = pDictGet(meta, kAFStatus)) && pGetTypeID(x) == numTid) okAFSt = pNumGet(x, 3, &vAFSt);
        if ((x = pDictGet(meta, kAELimits)) && pGetTypeID(x) == numTid) okLim = pNumGet(x, 3, &vLim);
    }
    printf("   3A CFNumber metadata: AEStable=%d(ok=%d) AWBStable=%d(ok=%d) AFStable=%d(ok=%d) AFStatus=%d(ok=%d) AELimits=%d(ok=%d)\n",
           vAE, okAE, vAWB, okAWB, vAF, okAF, vAFSt, okAFSt, vLim, okLim);
    pRelease(last_sb);

    /* 6. Trigger StillImageCaptureNow */
    CFDictionaryRef opts = pDictCreate(NULL, NULL, NULL, 0, NULL, NULL);
    err = svt->base->setProperty(rear, kStillNow, opts);
    pRelease(opts);
    printf("6. SetProperty(StillImageCaptureNow): err=%d\n", (int)err);

    void *still_sb = NULL;
    for (int i = 0; i < 40; i++) {
        usleep(50000);
        /* keep draining previewQ so ring never stalls */
        while (pQCount(prevQ) > 0) {
            void *tmp = pQDequeue(prevQ);
            if (tmp) pRelease(tmp);
        }
        if (pQCount(stillQ) > 0) {
            still_sb = pQDequeue(stillQ);
            break;
        }
    }
    if (still_sb) {
        void *spb = pSBGetIB(still_sb);
        uint32_t sfmt = pPBGetFmt(spb);
        printf("7. StillImageBufferQueue DELIVERED! %zux%zu fmt=0x%08x ('%c%c%c%c')\n",
               pPBGetW(spb), pPBGetH(spb), sfmt,
               (sfmt>>24)&0xff, (sfmt>>16)&0xff, (sfmt>>8)&0xff, sfmt&0xff);
        pRelease(still_sb);
    } else {
        printf("7. FAIL: StillImageBufferQueue empty after 2.0s!\n");
    }

    svt->st->stop(rear);
    pRelease(streams);
    pRelease(dev);

    int pass = (fmt == 0x42475241 && nonzero_px > 0 && okAE && vAE == 1 && okAFSt && vAFSt == 4 && still_sb != NULL);
    printf("=== H6ISP E2E RESULT: %s ===\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
