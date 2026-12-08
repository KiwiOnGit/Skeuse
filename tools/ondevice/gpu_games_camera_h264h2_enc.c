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

/* gpu_games_camera_h264h2_enc.c — 32-bit armv7s H264H2.videoencoder with AppleAVEH8 HW bridge
 * + seamless I_PCM SW fallback. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>

#include "gpu_games_camera_vtd_ipc.h"

typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef const void *CFDictionaryRef;
typedef void *CFMutableDictionaryRef;
typedef const void *CFArrayRef;
typedef const void *CFDataRef;
typedef const void *CFNumberRef;
typedef const void *CFBooleanRef;
typedef long CFIndex;
typedef int32_t OSStatus;
typedef uint32_t CMVideoCodecType;

typedef struct { int32_t width; int32_t height; } CMVideoDimensions;
typedef struct { int64_t value; int32_t timescale; uint32_t flags; int64_t epoch; } CMTime;
typedef struct { CMTime duration; CMTime presentationTimeStamp; CMTime decodeTimeStamp; } CMSampleTimingInfo;

/* Dynamic function pointers */
static CFAllocatorRef *p_kCFAllocatorDefault;
static CFAllocatorRef *p_kCFAllocatorMalloc;
static CFBooleanRef *p_kCFBooleanTrue;
static CFBooleanRef *p_kCFBooleanFalse;
static const void *p_kCFTypeDictionaryKeyCallBacks;
static const void *p_kCFTypeDictionaryValueCallBacks;

static CFStringRef (*p_CFStringCreateWithCString)(CFAllocatorRef, const char *, uint32_t);
static CFDataRef (*p_CFDataCreate)(CFAllocatorRef, const uint8_t *, CFIndex);
static CFNumberRef (*p_CFNumberCreate)(CFAllocatorRef, int, const void *);
static CFMutableDictionaryRef (*p_CFDictionaryCreateMutable)(CFAllocatorRef, CFIndex, const void *, const void *);
static void (*p_CFDictionarySetValue)(CFMutableDictionaryRef, const void *, const void *);
static const void *(*p_CFArrayGetValueAtIndex)(CFArrayRef, CFIndex);
static CFIndex (*p_CFArrayGetCount)(CFArrayRef);
static void (*p_CFRelease)(CFTypeRef);

static OSStatus (*p_CMDerivedObjectCreate)(CFAllocatorRef, const void *, uint32_t, void **);
static void *(*p_CMBaseObjectGetDerivedStorage)(void *);
static OSStatus (*p_CMBlockBufferCreateWithMemoryBlock)(CFAllocatorRef, void *, size_t, CFAllocatorRef, const void *, size_t, size_t, uint32_t, void **);
static OSStatus (*p_CMSampleBufferCreate)(CFAllocatorRef, void *, uint8_t, void *, void *, void *, CFIndex, CFIndex, const CMSampleTimingInfo *, CFIndex, const size_t *, void **);
static CFArrayRef (*p_CMSampleBufferGetSampleAttachmentsArray)(void *, uint8_t);

static uint32_t (*p_CVPixelBufferGetPixelFormatType)(void *);
static size_t (*p_CVPixelBufferGetWidth)(void *);
static size_t (*p_CVPixelBufferGetHeight)(void *);
static OSStatus (*p_CVPixelBufferLockBaseAddress)(void *, uint32_t);
static OSStatus (*p_CVPixelBufferUnlockBaseAddress)(void *, uint32_t);
static void *(*p_CVPixelBufferGetBaseAddress)(void *);
static size_t (*p_CVPixelBufferGetBytesPerRow)(void *);
static void *(*p_CVPixelBufferGetBaseAddressOfPlane)(void *, size_t);
static size_t (*p_CVPixelBufferGetBytesPerRowOfPlane)(void *, size_t);
static void *(*p_CVPixelBufferGetIOSurface)(void *);

static uint32_t (*p_IOSurfaceGetID)(void *);
static CFStringRef *p_kIOSurfaceIsGlobal;

static uint32_t (*p_VTVideoEncoderGetClassID)(void);
static OSStatus (*p_VTRegisterVideoEncoder)(CMVideoCodecType, OSStatus (*)(CMVideoCodecType, CFAllocatorRef, void **));
static OSStatus (*p_VTEncoderSessionSetPixelBufferAttributes)(void *, CFDictionaryRef);
static OSStatus (*p_VTEncoderSessionCreateVideoFormatDescription)(void *, CMVideoCodecType, int32_t, int32_t, CFDictionaryRef, void **);
static OSStatus (*p_VTEncoderSessionEmitEncodedFrame)(void *, void *, OSStatus, uint32_t, void *);

static CFStringRef *p_kCVPixelBufferPixelFormatTypeKey;
static CFStringRef *p_kCVPixelBufferWidthKey;
static CFStringRef *p_kCVPixelBufferHeightKey;
static CFStringRef *p_kCVPixelBufferIOSurfacePropertiesKey;
static CFStringRef *p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms;
static CFStringRef *p_kCMSampleAttachmentKey_NotSync;

static int g_syms_ready = 0;

static void h264log(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    int fd = open("/var/log/skeuse_h264enc.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { (void)write(fd, buf, (size_t)n); close(fd); }
}

#define LOAD_SYM(h, name) do { \
    p_##name = dlsym(h, #name); \
    if (!p_##name) { h264log("[h264hw] missing sym %s\n", #name); return -1; } \
} while (0)

static int resolve_symbols(void) {
    if (g_syms_ready) return 0;
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *hCM = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_LAZY);
    void *hCV = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    void *hVT = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_LAZY);
    void *hIO = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_LAZY);
    if (!hCF || !hCM || !hCV || !hVT) return -1;

    LOAD_SYM(hCF, kCFAllocatorDefault); LOAD_SYM(hCF, kCFAllocatorMalloc);
    LOAD_SYM(hCF, kCFBooleanTrue); LOAD_SYM(hCF, kCFBooleanFalse);
    p_kCFTypeDictionaryKeyCallBacks = dlsym(hCF, "kCFTypeDictionaryKeyCallBacks");
    p_kCFTypeDictionaryValueCallBacks = dlsym(hCF, "kCFTypeDictionaryValueCallBacks");
    LOAD_SYM(hCF, CFStringCreateWithCString); LOAD_SYM(hCF, CFDataCreate);
    LOAD_SYM(hCF, CFNumberCreate); LOAD_SYM(hCF, CFDictionaryCreateMutable);
    LOAD_SYM(hCF, CFDictionarySetValue); LOAD_SYM(hCF, CFArrayGetValueAtIndex);
    LOAD_SYM(hCF, CFArrayGetCount); LOAD_SYM(hCF, CFRelease);

    LOAD_SYM(hCM, CMDerivedObjectCreate); LOAD_SYM(hCM, CMBaseObjectGetDerivedStorage);
    LOAD_SYM(hCM, CMBlockBufferCreateWithMemoryBlock); LOAD_SYM(hCM, CMSampleBufferCreate);
    LOAD_SYM(hCM, CMSampleBufferGetSampleAttachmentsArray);
    LOAD_SYM(hCM, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    LOAD_SYM(hCM, kCMSampleAttachmentKey_NotSync);

    LOAD_SYM(hCV, CVPixelBufferGetPixelFormatType); LOAD_SYM(hCV, CVPixelBufferGetWidth);
    LOAD_SYM(hCV, CVPixelBufferGetHeight); LOAD_SYM(hCV, CVPixelBufferLockBaseAddress);
    LOAD_SYM(hCV, CVPixelBufferUnlockBaseAddress); LOAD_SYM(hCV, CVPixelBufferGetBaseAddress);
    LOAD_SYM(hCV, CVPixelBufferGetBytesPerRow); LOAD_SYM(hCV, CVPixelBufferGetBaseAddressOfPlane);
    LOAD_SYM(hCV, CVPixelBufferGetBytesPerRowOfPlane);
    LOAD_SYM(hCV, kCVPixelBufferPixelFormatTypeKey); LOAD_SYM(hCV, kCVPixelBufferWidthKey);
    LOAD_SYM(hCV, kCVPixelBufferHeightKey);
    p_CVPixelBufferGetIOSurface = dlsym(hCV, "CVPixelBufferGetIOSurface");
    p_kCVPixelBufferIOSurfacePropertiesKey = dlsym(hCV, "kCVPixelBufferIOSurfacePropertiesKey");
    if (hIO) {
        p_IOSurfaceGetID = dlsym(hIO, "IOSurfaceGetID");
        p_kIOSurfaceIsGlobal = dlsym(hIO, "kIOSurfaceIsGlobal");
    }

    LOAD_SYM(hVT, VTVideoEncoderGetClassID); LOAD_SYM(hVT, VTRegisterVideoEncoder);
    LOAD_SYM(hVT, VTEncoderSessionSetPixelBufferAttributes);
    LOAD_SYM(hVT, VTEncoderSessionCreateVideoFormatDescription);
    LOAD_SYM(hVT, VTEncoderSessionEmitEncodedFrame);

    g_syms_ready = 1;
    return 0;
}

/* ---------------- Bitstream Writer (I_PCM SW fallback) ---------------- */
typedef struct { uint8_t *buf; size_t pos; uint32_t bitbuf; int bitcnt; } BitWriter;
static void bw_init(BitWriter *bw, uint8_t *buf) { bw->buf = buf; bw->pos = 0; bw->bitbuf = 0; bw->bitcnt = 0; }
static inline void bw_put_bits(BitWriter *bw, uint32_t val, int n) {
    bw->bitbuf = (bw->bitbuf << n) | (val & ((1U << n) - 1U));
    bw->bitcnt += n;
    while (bw->bitcnt >= 8) { bw->bitcnt -= 8; bw->buf[bw->pos++] = (uint8_t)((bw->bitbuf >> bw->bitcnt) & 0xff); }
}
static void bw_put_ue(BitWriter *bw, uint32_t v) {
    uint32_t code = v + 1, tmp = code; int bits = 0;
    while (tmp > 1) { tmp >>= 1; bits++; }
    if (bits > 0) bw_put_bits(bw, 0, bits);
    bw_put_bits(bw, code, bits + 1);
}
static void bw_put_se(BitWriter *bw, int32_t v) { bw_put_ue(bw, (v <= 0) ? (uint32_t)(-2 * v) : (uint32_t)(2 * v - 1)); }
static void bw_align_zero(BitWriter *bw) { if (bw->bitcnt > 0) bw_put_bits(bw, 0, 8 - bw->bitcnt); }
static void bw_rbsp_trailing(BitWriter *bw) { bw_put_bits(bw, 1, 1); bw_align_zero(bw); }
static size_t rbsp_to_ebsp(const uint8_t *in, size_t in_len, uint8_t *out) {
    size_t j = 0; int zeros = 0;
    for (size_t i = 0; i < in_len; i++) {
        uint8_t b = in[i];
        if (zeros == 2 && b <= 3) { out[j++] = 0x03; zeros = 0; }
        out[j++] = b;
        zeros = (b == 0) ? (zeros + 1) : 0;
    }
    return j;
}
static size_t build_sps(uint8_t *out, int width, int height) {
    int mb_w = (width + 15) >> 4, mb_h = (height + 15) >> 4;
    int crop_r = (mb_w * 16 - width) >> 1, crop_b = (mb_h * 16 - height) >> 1;
    uint8_t rbsp[64]; BitWriter bw; bw_init(&bw, rbsp);
    bw_put_bits(&bw, 66, 8); bw_put_bits(&bw, 0xc0, 8); bw_put_bits(&bw, 31, 8);
    bw_put_ue(&bw, 0); bw_put_ue(&bw, 0); bw_put_ue(&bw, 2); bw_put_ue(&bw, 0);
    bw_put_bits(&bw, 0, 1); bw_put_ue(&bw, (uint32_t)(mb_w - 1)); bw_put_ue(&bw, (uint32_t)(mb_h - 1));
    bw_put_bits(&bw, 1, 1); bw_put_bits(&bw, 0, 1);
    if (crop_r > 0 || crop_b > 0) {
        bw_put_bits(&bw, 1, 1); bw_put_ue(&bw, 0); bw_put_ue(&bw, (uint32_t)crop_r);
        bw_put_ue(&bw, 0); bw_put_ue(&bw, (uint32_t)crop_b);
    } else bw_put_bits(&bw, 0, 1);
    bw_put_bits(&bw, 0, 1); bw_rbsp_trailing(&bw);
    out[0] = 0x67; return 1 + rbsp_to_ebsp(rbsp, bw.pos, out + 1);
}
static size_t build_pps(uint8_t *out) {
    uint8_t rbsp[32]; BitWriter bw; bw_init(&bw, rbsp);
    bw_put_ue(&bw, 0); bw_put_ue(&bw, 0); bw_put_bits(&bw, 0, 1); bw_put_bits(&bw, 0, 1);
    bw_put_ue(&bw, 0); bw_put_ue(&bw, 0); bw_put_ue(&bw, 0); bw_put_bits(&bw, 0, 1);
    bw_put_bits(&bw, 0, 2); bw_put_se(&bw, 0); bw_put_se(&bw, 0); bw_put_se(&bw, 0);
    bw_put_bits(&bw, 0, 1); bw_put_bits(&bw, 0, 1); bw_put_bits(&bw, 0, 1); bw_rbsp_trailing(&bw);
    out[0] = 0x68; return 1 + rbsp_to_ebsp(rbsp, bw.pos, out + 1);
}
static inline uint8_t clamp_non_zero(int v) { return v < 1 ? 1 : (v > 254 ? 254 : (uint8_t)v); }

/* ---------------- Encoder Instance State ---------------- */
typedef struct {
    void *session;
    void *fmtDesc;
    void *hwFmtDesc;
    int32_t width;
    int32_t height;
    uint32_t idr_pic_id;
    uint32_t frame_count;
    int vtd_fd;
    uint32_t vtd_sid;
} H264Encoder;

static int vtd_connect(void) {
    if (access(SKEUSE_VTD_OFF_PATH, F_OK) == 0) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    struct timeval tv = { 2, 0 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, SKEUSE_VTD_SOCK_PATH, sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void vtd_close_session(H264Encoder *enc) {
    if (enc->vtd_fd >= 0) {
        if (enc->vtd_sid != 0) {
            VtdReqHdr req = { SKEUSE_VTD_MAGIC_REQ, VTD_CMD_ENC_DESTROY, enc->vtd_sid, 0, 0, 0 };
            VtdRspHdr rsp;
            if (vtd_write_full(enc->vtd_fd, &req, sizeof(req)) == 0)
                (void)vtd_read_full(enc->vtd_fd, &rsp, sizeof(rsp));
        }
        close(enc->vtd_fd);
        enc->vtd_fd = -1;
        enc->vtd_sid = 0;
    }
}

static OSStatus make_fmt_desc_from_avcc(H264Encoder *enc, const uint8_t *avcc, size_t len, void **outDesc) {
    CFDataRef avccData = p_CFDataCreate(*p_kCFAllocatorDefault, avcc, (CFIndex)len);
    CFStringRef kAvcC = p_CFStringCreateWithCString(*p_kCFAllocatorDefault, "avcC", 0x08000100);
    CFMutableDictionaryRef atoms = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 1, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    CFMutableDictionaryRef exts = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 1, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    if (!avccData || !kAvcC || !atoms || !exts) {
        if (exts) p_CFRelease(exts); if (atoms) p_CFRelease(atoms);
        if (kAvcC) p_CFRelease(kAvcC); if (avccData) p_CFRelease(avccData);
        return -12902;
    }
    p_CFDictionarySetValue(atoms, kAvcC, avccData);
    p_CFDictionarySetValue(exts, *p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms);
    OSStatus err = p_VTEncoderSessionCreateVideoFormatDescription(
        enc->session, 0x61766331u, enc->width, enc->height, exts, outDesc);
    p_CFRelease(exts); p_CFRelease(atoms); p_CFRelease(kAvcC); p_CFRelease(avccData);
    return err;
}

static void h264_finalize(void *obj) {
    H264Encoder *enc = (H264Encoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (enc) {
        h264log("[h264hw] Finalize (frames=%u hw=%d)\n", enc->frame_count, enc->vtd_fd >= 0 ? 1 : 0);
        vtd_close_session(enc);
        if (enc->hwFmtDesc) { p_CFRelease(enc->hwFmtDesc); enc->hwFmtDesc = NULL; }
        if (enc->fmtDesc)   { p_CFRelease(enc->fmtDesc);   enc->fmtDesc = NULL; }
    }
}

static CFStringRef h264_copy_debug_desc(void *obj) {
    (void)obj;
    return p_CFStringCreateWithCString(*p_kCFAllocatorDefault, "SkeuSE H264H2 HW/SW VideoEncoder", 0x08000100);
}
static OSStatus h264_copy_property(void *obj, CFStringRef key, CFAllocatorRef alloc, void *valueOut) {
    (void)obj; (void)key; (void)alloc;
    if (valueOut) *(void **)valueOut = NULL;
    return -12784;
}
static OSStatus h264_set_property(void *obj, CFStringRef key, const void *value) {
    (void)obj; (void)key; (void)value;
    return 0;
}

static OSStatus h264_start_session(void *obj, void *session, CMVideoDimensions dims, CFAllocatorRef alloc) {
    (void)alloc;
    H264Encoder *enc = (H264Encoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (!enc) return -12902;

    enc->session = session;
    enc->width = dims.width > 0 ? dims.width : 640;
    enc->height = dims.height > 0 ? dims.height : 480;
    enc->idr_pic_id = 0;
    enc->frame_count = 0;
    enc->vtd_fd = -1;
    enc->vtd_sid = 0;

    /* Try opening arm64 AppleAVEH8 hardware session first */
    if (p_CVPixelBufferGetIOSurface && p_IOSurfaceGetID) {
        int fd = vtd_connect();
        if (fd >= 0) {
            VtdReqHdr req = {
                SKEUSE_VTD_MAGIC_REQ, VTD_CMD_ENC_CREATE, 0,
                vtd_pack_dims((uint32_t)enc->width, (uint32_t)enc->height), 4000u, 0
            };
            VtdRspHdr rsp;
            if (vtd_write_full(fd, &req, sizeof(req)) == 0 &&
                vtd_read_full(fd, &rsp, sizeof(rsp)) == 0 &&
                vtd_validate_rsp_hdr(&rsp) == 0 && rsp.status == 0 && rsp.session_id != 0) {
                enc->vtd_fd = fd;
                enc->vtd_sid = rsp.session_id;
                h264log("[h264hw] HW AppleAVEH8 session #%u active (%dx%d)\n", enc->vtd_sid, enc->width, enc->height);
            } else {
                close(fd);
            }
        }
    }

    CFMutableDictionaryRef attrs = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 4, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    if (attrs) {
        uint32_t fmt = (enc->vtd_fd >= 0) ? 0x34323076u /* '420v' */ : 0x42475241u /* 'BGRA' */;
        CFNumberRef nFmt = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &fmt);
        CFNumberRef nW = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &enc->width);
        CFNumberRef nH = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &enc->height);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferPixelFormatTypeKey, nFmt);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferWidthKey, nW);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferHeightKey, nH);
        if (enc->vtd_fd >= 0 && p_kCVPixelBufferIOSurfacePropertiesKey && p_kIOSurfaceIsGlobal) {
            CFMutableDictionaryRef ioP = p_CFDictionaryCreateMutable(
                *p_kCFAllocatorDefault, 1, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
            if (ioP) {
                p_CFDictionarySetValue(ioP, *p_kIOSurfaceIsGlobal, *p_kCFBooleanTrue);
                p_CFDictionarySetValue(attrs, *p_kCVPixelBufferIOSurfacePropertiesKey, ioP);
                p_CFRelease(ioP);
            }
        }
        p_VTEncoderSessionSetPixelBufferAttributes(session, attrs);
        p_CFRelease(nFmt); p_CFRelease(nW); p_CFRelease(nH); p_CFRelease(attrs);
    }

    /* Always prepare SW fallback format description */
    uint8_t sps[64], pps[32], avcc[128];
    size_t sps_len = build_sps(sps, enc->width, enc->height);
    size_t pps_len = build_pps(pps);
    size_t p = 0;
    avcc[p++] = 1; avcc[p++] = sps[1]; avcc[p++] = sps[2]; avcc[p++] = sps[3];
    avcc[p++] = 0xff; avcc[p++] = 0xe1;
    avcc[p++] = (uint8_t)(sps_len >> 8); avcc[p++] = (uint8_t)(sps_len & 0xff);
    memcpy(avcc + p, sps, sps_len); p += sps_len;
    avcc[p++] = 1;
    avcc[p++] = (uint8_t)(pps_len >> 8); avcc[p++] = (uint8_t)(pps_len & 0xff);
    memcpy(avcc + p, pps, pps_len); p += pps_len;

    return make_fmt_desc_from_avcc(enc, avcc, p, &enc->fmtDesc);
}

static OSStatus emit_buffer(H264Encoder *enc, void *frame, void *fmtDesc,
                            uint8_t *buf_malloced, size_t len, int is_keyframe,
                            CMTime pts, CMTime dur, unsigned long *infoFlagsOut) {
    void *blockBuf = NULL;
    OSStatus err = p_CMBlockBufferCreateWithMemoryBlock(
        *p_kCFAllocatorDefault, buf_malloced, len, *p_kCFAllocatorMalloc,
        NULL, 0, len, 0, &blockBuf);
    if (err != 0 || !blockBuf) { free(buf_malloced); return err ? err : -12902; }

    CMSampleTimingInfo timing = { dur, pts, pts };
    void *sbuf = NULL;
    err = p_CMSampleBufferCreate(
        *p_kCFAllocatorDefault, blockBuf, 1, NULL, NULL, fmtDesc,
        1, 1, &timing, 1, &len, &sbuf);
    p_CFRelease(blockBuf);
    if (err != 0 || !sbuf) return err ? err : -12902;

    CFArrayRef attArr = p_CMSampleBufferGetSampleAttachmentsArray(sbuf, 1);
    if (attArr && p_CFArrayGetCount(attArr) > 0) {
        CFMutableDictionaryRef dict = (CFMutableDictionaryRef)p_CFArrayGetValueAtIndex(attArr, 0);
        if (dict) p_CFDictionarySetValue(dict, *p_kCMSampleAttachmentKey_NotSync,
                                         is_keyframe ? *p_kCFBooleanFalse : *p_kCFBooleanTrue);
    }
    if (infoFlagsOut) *infoFlagsOut = 0;
    enc->frame_count++;
    err = p_VTEncoderSessionEmitEncodedFrame(enc->session, frame, 0, 0, sbuf);
    p_CFRelease(sbuf);
    return err;
}

static int try_hw_encode(H264Encoder *enc, void *frame, void *pixelBuffer,
                         CMTime pts, CMTime dur, unsigned long *infoFlagsOut, OSStatus *err_out) {
    if (enc->vtd_fd < 0 || enc->vtd_sid == 0 || !p_CVPixelBufferGetIOSurface || !p_IOSurfaceGetID)
        return 0;
    uint32_t fmt = p_CVPixelBufferGetPixelFormatType(pixelBuffer);
    if (fmt != 0x34323076u /* '420v' */ && fmt != 0x34323066u /* '420f' */)
        return 0;
    void *surf = p_CVPixelBufferGetIOSurface(pixelBuffer);
    if (!surf) return 0;
    uint32_t sid = p_IOSurfaceGetID(surf);
    if (sid == 0) return 0;

    uint32_t pts_ms = (pts.timescale > 0) ? (uint32_t)((pts.value * 1000) / pts.timescale) : enc->frame_count * 33u;
    uint32_t force_kf = (enc->frame_count == 0) ? 1u : 0u;
    VtdReqHdr req = { SKEUSE_VTD_MAGIC_REQ, VTD_CMD_ENC_FRAME, enc->vtd_sid, sid, (pts_ms << 1) | force_kf, 0 };
    VtdRspHdr rsp;
    if (vtd_write_full(enc->vtd_fd, &req, sizeof(req)) != 0 ||
        vtd_read_full(enc->vtd_fd, &rsp, sizeof(rsp)) != 0 ||
        vtd_validate_rsp_hdr(&rsp) != 0 || rsp.status != 0 || rsp.payload_len == 0 ||
        rsp.arg1 > rsp.payload_len) {
        h264log("[h264hw] vtd error (falling back to SW I_PCM)\n");
        vtd_close_session(enc);
        return 0;
    }

    uint32_t avcc_len = rsp.arg1;
    uint32_t nal_len  = rsp.payload_len - avcc_len;
    if (nal_len == 0) { vtd_close_session(enc); return 0; }

    if (avcc_len > 0) {
        uint8_t *avcc_buf = (uint8_t *)malloc(avcc_len);
        if (!avcc_buf || vtd_read_full(enc->vtd_fd, avcc_buf, avcc_len) != 0) {
            free(avcc_buf);
            vtd_close_session(enc);
            return 0;
        }
        if (!enc->hwFmtDesc && vtd_validate_avcc(avcc_buf, avcc_len, NULL, NULL) == 0) {
            (void)make_fmt_desc_from_avcc(enc, avcc_buf, avcc_len, &enc->hwFmtDesc);
        }
        free(avcc_buf);
    }

    uint8_t *nal = (uint8_t *)malloc(nal_len);
    if (!nal || vtd_read_full(enc->vtd_fd, nal, nal_len) != 0) {
        free(nal);
        vtd_close_session(enc);
        return 0;
    }

    if (!enc->hwFmtDesc) { free(nal); return 0; }
    *err_out = emit_buffer(enc, frame, enc->hwFmtDesc, nal, nal_len, rsp.arg0 != 0, pts, dur, infoFlagsOut);
    return 1;
}

static OSStatus h264_encode_frame(void *obj, void *frame, void *pixelBuffer,
                                  CMTime pts, CMTime dur, CFDictionaryRef frameProps,
                                  unsigned long *infoFlagsOut) {
    (void)frameProps;
    H264Encoder *enc = (H264Encoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (!enc || !enc->session || !enc->fmtDesc || !pixelBuffer) return -12902;

    OSStatus hwErr = 0;
    if (try_hw_encode(enc, frame, pixelBuffer, pts, dur, infoFlagsOut, &hwErr)) {
        return hwErr;
    }

    /* Fallback: proven ITU-T H.264 Baseline I_PCM SW encoder */
    int w = enc->width, h = enc->height;
    int mb_w = (w + 15) >> 4, mb_h = (h + 15) >> 4;
    size_t cap = 64 + (size_t)(mb_w * mb_h) * 390;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) return -12902;
    if (p_CVPixelBufferLockBaseAddress(pixelBuffer, 1) != 0) { free(out); return -12902; }

    uint32_t fmt = p_CVPixelBufferGetPixelFormatType(pixelBuffer);
    int src_w = (int)p_CVPixelBufferGetWidth(pixelBuffer);
    int src_h = (int)p_CVPixelBufferGetHeight(pixelBuffer);
    const uint8_t *bgra = NULL, *y_plane = NULL, *uv_plane = NULL;
    size_t bgra_bpr = 0, y_bpr = 0, uv_bpr = 0;
    if (fmt == 0x42475241u) {
        bgra = (const uint8_t *)p_CVPixelBufferGetBaseAddress(pixelBuffer);
        bgra_bpr = p_CVPixelBufferGetBytesPerRow(pixelBuffer);
    } else {
        y_plane = (const uint8_t *)p_CVPixelBufferGetBaseAddressOfPlane(pixelBuffer, 0);
        y_bpr = p_CVPixelBufferGetBytesPerRowOfPlane(pixelBuffer, 0);
        uv_plane = (const uint8_t *)p_CVPixelBufferGetBaseAddressOfPlane(pixelBuffer, 1);
        uv_bpr = p_CVPixelBufferGetBytesPerRowOfPlane(pixelBuffer, 1);
    }

    uint8_t *nalu = out + 4;
    nalu[0] = 0x65;
    BitWriter bw; bw_init(&bw, nalu + 1);
    bw_put_ue(&bw, 0); bw_put_ue(&bw, 7); bw_put_ue(&bw, 0); bw_put_bits(&bw, 0, 4);
    bw_put_ue(&bw, enc->idr_pic_id & 1); enc->idr_pic_id ^= 1;
    bw_put_bits(&bw, 0, 1); bw_put_bits(&bw, 0, 1); bw_put_se(&bw, 0);

    for (int mby = 0; mby < mb_h; mby++) {
        for (int mbx = 0; mbx < mb_w; mbx++) {
            bw_put_ue(&bw, 25); bw_align_zero(&bw);
            uint8_t *dstY = bw.buf + bw.pos, *dstCb = dstY + 256, *dstCr = dstCb + 64;
            int x0 = mbx * 16, y0 = mby * 16;
            if (bgra) {
                for (int r = 0; r < 16; r++) {
                    int sy = y0 + r; if (sy >= src_h) sy = src_h - 1;
                    const uint8_t *row = bgra + (size_t)sy * bgra_bpr;
                    for (int c = 0; c < 16; c++) {
                        int sx = x0 + c; if (sx >= src_w) sx = src_w - 1;
                        int B = row[sx * 4], G = row[sx * 4 + 1], R = row[sx * 4 + 2];
                        dstY[r * 16 + c] = clamp_non_zero((77 * R + 150 * G + 29 * B) >> 8);
                        if (((r | c) & 1) == 0) {
                            int ci = (r >> 1) * 8 + (c >> 1);
                            dstCb[ci] = clamp_non_zero(((-43 * R - 85 * G + 128 * B) >> 8) + 128);
                            dstCr[ci] = clamp_non_zero(((128 * R - 107 * G - 21 * B) >> 8) + 128);
                        }
                    }
                }
            } else if (y_plane && uv_plane) {
                for (int r = 0; r < 16; r++) {
                    int sy = y0 + r; if (sy >= src_h) sy = src_h - 1;
                    const uint8_t *yr = y_plane + (size_t)sy * y_bpr;
                    for (int c = 0; c < 16; c++) {
                        int sx = x0 + c; if (sx >= src_w) sx = src_w - 1;
                        uint8_t yv = yr[sx]; dstY[r * 16 + c] = yv ? yv : 1;
                    }
                }
                for (int r = 0; r < 8; r++) {
                    int sy = (y0 >> 1) + r; if (sy >= (src_h >> 1)) sy = (src_h >> 1) - 1;
                    const uint8_t *uvr = uv_plane + (size_t)sy * uv_bpr;
                    for (int c = 0; c < 8; c++) {
                        int sx = (x0 >> 1) + c; if (sx >= (src_w >> 1)) sx = (src_w >> 1) - 1;
                        uint8_t cb = uvr[sx * 2], cr = uvr[sx * 2 + 1];
                        dstCb[r * 8 + c] = cb ? cb : 1; dstCr[r * 8 + c] = cr ? cr : 1;
                    }
                }
            } else {
                memset(dstY, 16, 256); memset(dstCb, 128, 64); memset(dstCr, 128, 64);
            }
            bw.pos += 384;
        }
    }
    bw_rbsp_trailing(&bw);
    p_CVPixelBufferUnlockBaseAddress(pixelBuffer, 1);

    size_t nalu_len = 1 + bw.pos;
    out[0] = (uint8_t)((nalu_len >> 24) & 0xff); out[1] = (uint8_t)((nalu_len >> 16) & 0xff);
    out[2] = (uint8_t)((nalu_len >> 8) & 0xff);  out[3] = (uint8_t)(nalu_len & 0xff);
    return emit_buffer(enc, frame, enc->fmtDesc, out, 4 + nalu_len, 1, pts, dur, infoFlagsOut);
}

static OSStatus h264_complete_frames(void *obj, CMTime untilPTS) { (void)obj; (void)untilPTS; return 0; }
static OSStatus h264_copy_supported_props(void *obj, CFDictionaryRef *outDict) {
    (void)obj;
    if (outDict) *outDict = p_CFDictionaryCreateMutable(*p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    return 0;
}
static OSStatus h264_set_properties(void *obj, CFDictionaryRef props) { (void)obj; (void)props; return 0; }
static OSStatus h264_copy_serializable_props(void *obj, CFAllocatorRef alloc, CFDictionaryRef *outDict) {
    (void)obj;
    if (outDict) *outDict = p_CFDictionaryCreateMutable(alloc ? alloc : *p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    return 0;
}

static const struct {
    size_t version; size_t storageSize; void *equal; void *copyFormattingDesc;
    void (*finalize)(void *); CFStringRef (*copyDebugDesc)(void *);
    OSStatus (*copyProperty)(void *, CFStringRef, CFAllocatorRef, void *);
    OSStatus (*setProperty)(void *, CFStringRef, const void *); void *reserved;
} kBaseClass = { 1, sizeof(H264Encoder), NULL, NULL, h264_finalize, h264_copy_debug_desc, h264_copy_property, h264_set_property, NULL };

static const struct {
    size_t version;
    OSStatus (*startSession)(void *, void *, CMVideoDimensions, CFAllocatorRef);
    OSStatus (*encodeFrame)(void *, void *, void *, CMTime, CMTime, CFDictionaryRef, unsigned long *);
    OSStatus (*completeFrames)(void *, CMTime);
    OSStatus (*copySupportedProps)(void *, CFDictionaryRef *);
    OSStatus (*setProperties)(void *, CFDictionaryRef);
    OSStatus (*copySerializableProps)(void *, CFAllocatorRef, CFDictionaryRef *);
} kEncClass = { 1, h264_start_session, h264_encode_frame, h264_complete_frames, h264_copy_supported_props, h264_set_properties, h264_copy_serializable_props };

static const struct { size_t version; const void *baseClass; const void *encClass; } kVTable = { 0, &kBaseClass, &kEncClass };

static OSStatus h264_create_instance(CMVideoCodecType codecType, CFAllocatorRef alloc, void **outEncoder) {
    if (codecType != 0x61766331u || !outEncoder) return -12902;
    *outEncoder = NULL;
    return p_CMDerivedObjectCreate(alloc, &kVTable, p_VTVideoEncoderGetClassID(), outEncoder);
}

__attribute__((visibility("default")))
void H264H2EncoderRegister(void) {
    if (resolve_symbols() != 0) return;
    OSStatus err = p_VTRegisterVideoEncoder(0x61766331u, h264_create_instance);
    h264log("[h264hw] H264H2EncoderRegister -> %d\n", (int)err);
}
