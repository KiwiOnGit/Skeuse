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

/* h264h2_videoencoder.c — Pure 32-bit armv7s VideoToolbox H.264 encoder plugin
 * for Project SkeuSE (iOS 6.1.4 on iPhone SE / A9). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>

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

typedef struct {
    int32_t width;
    int32_t height;
} CMVideoDimensions;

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
static CFTypeRef (*p_CFRetain)(CFTypeRef);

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

static uint32_t (*p_VTVideoEncoderGetClassID)(void);
static OSStatus (*p_VTRegisterVideoEncoder)(CMVideoCodecType, OSStatus (*)(CMVideoCodecType, CFAllocatorRef, void **));
static OSStatus (*p_VTEncoderSessionSetPixelBufferAttributes)(void *, CFDictionaryRef);
static OSStatus (*p_VTEncoderSessionCreateVideoFormatDescription)(void *, CMVideoCodecType, int32_t, int32_t, CFDictionaryRef, void **);
static OSStatus (*p_VTEncoderSessionEmitEncodedFrame)(void *, void *, OSStatus, uint32_t, void *);

static CFStringRef *p_kCVPixelBufferPixelFormatTypeKey;
static CFStringRef *p_kCVPixelBufferWidthKey;
static CFStringRef *p_kCVPixelBufferHeightKey;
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
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)n);
        close(fd);
    }
}

#define LOAD_SYM(h, name) do { \
    p_##name = dlsym(h, #name); \
    if (!p_##name) { h264log("[h264sw] missing sym %s\n", #name); return -1; } \
} while (0)

static int resolve_symbols(void) {
    if (g_syms_ready) return 0;
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *hCM = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_LAZY);
    void *hCV = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    void *hVT = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_LAZY);
    if (!hCF || !hCM || !hCV || !hVT) return -1;

    LOAD_SYM(hCF, kCFAllocatorDefault);
    LOAD_SYM(hCF, kCFAllocatorMalloc);
    LOAD_SYM(hCF, kCFBooleanTrue);
    LOAD_SYM(hCF, kCFBooleanFalse);
    p_kCFTypeDictionaryKeyCallBacks = dlsym(hCF, "kCFTypeDictionaryKeyCallBacks");
    p_kCFTypeDictionaryValueCallBacks = dlsym(hCF, "kCFTypeDictionaryValueCallBacks");
    LOAD_SYM(hCF, CFStringCreateWithCString);
    LOAD_SYM(hCF, CFDataCreate);
    LOAD_SYM(hCF, CFNumberCreate);
    LOAD_SYM(hCF, CFDictionaryCreateMutable);
    LOAD_SYM(hCF, CFDictionarySetValue);
    LOAD_SYM(hCF, CFArrayGetValueAtIndex);
    LOAD_SYM(hCF, CFArrayGetCount);
    LOAD_SYM(hCF, CFRelease);
    LOAD_SYM(hCF, CFRetain);

    LOAD_SYM(hCM, CMDerivedObjectCreate);
    LOAD_SYM(hCM, CMBaseObjectGetDerivedStorage);
    LOAD_SYM(hCM, CMBlockBufferCreateWithMemoryBlock);
    LOAD_SYM(hCM, CMSampleBufferCreate);
    LOAD_SYM(hCM, CMSampleBufferGetSampleAttachmentsArray);
    LOAD_SYM(hCM, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    LOAD_SYM(hCM, kCMSampleAttachmentKey_NotSync);

    LOAD_SYM(hCV, CVPixelBufferGetPixelFormatType);
    LOAD_SYM(hCV, CVPixelBufferGetWidth);
    LOAD_SYM(hCV, CVPixelBufferGetHeight);
    LOAD_SYM(hCV, CVPixelBufferLockBaseAddress);
    LOAD_SYM(hCV, CVPixelBufferUnlockBaseAddress);
    LOAD_SYM(hCV, CVPixelBufferGetBaseAddress);
    LOAD_SYM(hCV, CVPixelBufferGetBytesPerRow);
    LOAD_SYM(hCV, CVPixelBufferGetBaseAddressOfPlane);
    LOAD_SYM(hCV, CVPixelBufferGetBytesPerRowOfPlane);
    LOAD_SYM(hCV, kCVPixelBufferPixelFormatTypeKey);
    LOAD_SYM(hCV, kCVPixelBufferWidthKey);
    LOAD_SYM(hCV, kCVPixelBufferHeightKey);

    LOAD_SYM(hVT, VTVideoEncoderGetClassID);
    LOAD_SYM(hVT, VTRegisterVideoEncoder);
    LOAD_SYM(hVT, VTEncoderSessionSetPixelBufferAttributes);
    LOAD_SYM(hVT, VTEncoderSessionCreateVideoFormatDescription);
    LOAD_SYM(hVT, VTEncoderSessionEmitEncodedFrame);

    g_syms_ready = 1;
    return 0;
}

/* ---------------- Bitstream Writer (MSB-first) ---------------- */
typedef struct {
    uint8_t *buf;
    size_t pos;
    uint32_t bitbuf;
    int bitcnt;
} BitWriter;

static void bw_init(BitWriter *bw, uint8_t *buf) {
    bw->buf = buf;
    bw->pos = 0;
    bw->bitbuf = 0;
    bw->bitcnt = 0;
}

static inline void bw_put_bits(BitWriter *bw, uint32_t val, int n) {
    bw->bitbuf = (bw->bitbuf << n) | (val & ((1U << n) - 1U));
    bw->bitcnt += n;
    while (bw->bitcnt >= 8) {
        bw->bitcnt -= 8;
        bw->buf[bw->pos++] = (uint8_t)((bw->bitbuf >> bw->bitcnt) & 0xff);
    }
}

static void bw_put_ue(BitWriter *bw, uint32_t v) {
    uint32_t code = v + 1;
    int bits = 0;
    uint32_t tmp = code;
    while (tmp > 1) { tmp >>= 1; bits++; }
    if (bits > 0) bw_put_bits(bw, 0, bits);
    bw_put_bits(bw, code, bits + 1);
}

static void bw_put_se(BitWriter *bw, int32_t v) {
    uint32_t code = (v <= 0) ? (uint32_t)(-2 * v) : (uint32_t)(2 * v - 1);
    bw_put_ue(bw, code);
}

static void bw_align_zero(BitWriter *bw) {
    if (bw->bitcnt > 0) {
        bw_put_bits(bw, 0, 8 - bw->bitcnt);
    }
}

static void bw_rbsp_trailing(BitWriter *bw) {
    bw_put_bits(bw, 1, 1);
    bw_align_zero(bw);
}

/* Add H.264 emulation prevention (0x00 0x00 0x00..0x03 -> insert 0x03) for short header NALUs */
static size_t rbsp_to_ebsp(const uint8_t *in, size_t in_len, uint8_t *out) {
    size_t j = 0;
    int zeros = 0;
    for (size_t i = 0; i < in_len; i++) {
        uint8_t b = in[i];
        if (zeros == 2 && b <= 3) {
            out[j++] = 0x03;
            zeros = 0;
        }
        out[j++] = b;
        zeros = (b == 0) ? (zeros + 1) : 0;
    }
    return j;
}

/* Build Baseline Profile Level 3.1 SPS NALU */
static size_t build_sps(uint8_t *out, int width, int height) {
    int mb_w = (width + 15) >> 4;
    int mb_h = (height + 15) >> 4;
    int crop_r = (mb_w * 16 - width) >> 1;
    int crop_b = (mb_h * 16 - height) >> 1;
    uint8_t rbsp[64];
    BitWriter bw;
    bw_init(&bw, rbsp);
    bw_put_bits(&bw, 66, 8);          /* profile_idc = 66 (Baseline) */
    bw_put_bits(&bw, 0xc0, 8);        /* constraint_set0_flag=1, set1_flag=1 */
    bw_put_bits(&bw, 31, 8);          /* level_idc = 31 (3.1) */
    bw_put_ue(&bw, 0);                /* seq_parameter_set_id = 0 */
    bw_put_ue(&bw, 0);                /* log2_max_frame_num_minus4 = 0 (max=16) */
    bw_put_ue(&bw, 2);                /* pic_order_cnt_type = 2 */
    bw_put_ue(&bw, 0);                /* max_num_ref_frames = 0 (all IDR) */
    bw_put_bits(&bw, 0, 1);           /* gaps_in_frame_num_value_allowed_flag = 0 */
    bw_put_ue(&bw, (uint32_t)(mb_w - 1));
    bw_put_ue(&bw, (uint32_t)(mb_h - 1));
    bw_put_bits(&bw, 1, 1);           /* frame_mbs_only_flag = 1 */
    bw_put_bits(&bw, 0, 1);           /* direct_8x8_inference_flag = 0 */
    if (crop_r > 0 || crop_b > 0) {
        bw_put_bits(&bw, 1, 1);       /* frame_cropping_flag = 1 */
        bw_put_ue(&bw, 0);
        bw_put_ue(&bw, (uint32_t)crop_r);
        bw_put_ue(&bw, 0);
        bw_put_ue(&bw, (uint32_t)crop_b);
    } else {
        bw_put_bits(&bw, 0, 1);       /* frame_cropping_flag = 0 */
    }
    bw_put_bits(&bw, 0, 1);           /* vui_parameters_present_flag = 0 */
    bw_rbsp_trailing(&bw);

    out[0] = 0x67; /* nal_ref_idc=3, nal_unit_type=7 (SPS) */
    return 1 + rbsp_to_ebsp(rbsp, bw.pos, out + 1);
}

/* Build Baseline PPS NALU */
static size_t build_pps(uint8_t *out) {
    uint8_t rbsp[32];
    BitWriter bw;
    bw_init(&bw, rbsp);
    bw_put_ue(&bw, 0);                /* pic_parameter_set_id = 0 */
    bw_put_ue(&bw, 0);                /* seq_parameter_set_id = 0 */
    bw_put_bits(&bw, 0, 1);           /* entropy_coding_mode_flag = 0 (CAVLC) */
    bw_put_bits(&bw, 0, 1);           /* bottom_field_pic_order_in_frame_present_flag = 0 */
    bw_put_ue(&bw, 0);                /* num_slice_groups_minus1 = 0 */
    bw_put_ue(&bw, 0);                /* num_ref_idx_l0_default_active_minus1 = 0 */
    bw_put_ue(&bw, 0);                /* num_ref_idx_l1_default_active_minus1 = 0 */
    bw_put_bits(&bw, 0, 1);           /* weighted_pred_flag = 0 */
    bw_put_bits(&bw, 0, 2);           /* weighted_bipred_idc = 0 */
    bw_put_se(&bw, 0);                /* pic_init_qp_minus26 = 0 */
    bw_put_se(&bw, 0);                /* pic_init_qs_minus26 = 0 */
    bw_put_se(&bw, 0);                /* chroma_qp_index_offset = 0 */
    bw_put_bits(&bw, 0, 1);           /* deblocking_filter_control_present_flag = 0 */
    bw_put_bits(&bw, 0, 1);           /* constrained_intra_pred_flag = 0 */
    bw_put_bits(&bw, 0, 1);           /* redundant_pic_cnt_present_flag = 0 */
    bw_rbsp_trailing(&bw);

    out[0] = 0x68; /* nal_ref_idc=3, nal_unit_type=8 (PPS) */
    return 1 + rbsp_to_ebsp(rbsp, bw.pos, out + 1);
}

static inline uint8_t clamp_non_zero(int v) {
    if (v < 1) return 1;
    if (v > 254) return 254;
    return (uint8_t)v;
}

/* ---------------- Encoder Instance State ---------------- */
typedef struct {
    void *session;
    void *fmtDesc;
    int32_t width;
    int32_t height;
    uint32_t idr_pic_id;
    uint32_t frame_count;
} H264SWEncoder;

/* CMBaseClass callbacks */
static void h264sw_finalize(void *obj) {
    H264SWEncoder *enc = (H264SWEncoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (enc) {
        h264log("[h264sw] Finalize (frames=%u)\n", enc->frame_count);
        if (enc->fmtDesc) {
            p_CFRelease(enc->fmtDesc);
            enc->fmtDesc = NULL;
        }
    }
}

static CFStringRef h264sw_copy_debug_desc(void *obj) {
    (void)obj;
    return p_CFStringCreateWithCString(*p_kCFAllocatorDefault, "SkeuSE H264SW VideoEncoder", 0x08000100);
}

static OSStatus h264sw_copy_property(void *obj, CFStringRef key, CFAllocatorRef alloc, void *valueOut) {
    (void)obj; (void)key; (void)alloc;
    if (valueOut) *(void **)valueOut = NULL;
    return -12784; /* kCMBaseObjectError_PropertyNotFound */
}

static OSStatus h264sw_set_property(void *obj, CFStringRef key, const void *value) {
    (void)obj; (void)key; (void)value;
    return 0; /* Accept all encoder tuning properties silently */
}

/* VTVideoEncoder callbacks */
static OSStatus h264sw_start_session(void *obj, void *session, CMVideoDimensions dims, CFAllocatorRef alloc) {
    (void)alloc;
    H264SWEncoder *enc = (H264SWEncoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (!enc) return -12902;

    enc->session = session;
    enc->width = dims.width > 0 ? dims.width : 640;
    enc->height = dims.height > 0 ? dims.height : 480;
    enc->idr_pic_id = 0;
    enc->frame_count = 0;

    h264log("[h264sw] StartSession %dx%d session=%p\n", enc->width, enc->height, session);

    /* Advertise 'BGRA' pixel buffer attributes matching H6ISP.mediacapture */
    CFMutableDictionaryRef attrs = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 4, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    if (attrs) {
        uint32_t fmt = 0x42475241; /* 'BGRA' */
        CFNumberRef nFmt = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &fmt);
        CFNumberRef nW = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &enc->width);
        CFNumberRef nH = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &enc->height);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferPixelFormatTypeKey, nFmt);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferWidthKey, nW);
        p_CFDictionarySetValue(attrs, *p_kCVPixelBufferHeightKey, nH);
        p_VTEncoderSessionSetPixelBufferAttributes(session, attrs);
        p_CFRelease(nFmt); p_CFRelease(nW); p_CFRelease(nH); p_CFRelease(attrs);
    }

    /* Build SPS, PPS, and ISO 14496-15 avcC box */
    uint8_t sps[64], pps[32], avcc[128];
    size_t sps_len = build_sps(sps, enc->width, enc->height);
    size_t pps_len = build_pps(pps);
    size_t p = 0;
    avcc[p++] = 1;                /* configurationVersion */
    avcc[p++] = sps[1];           /* AVCProfileIndication */
    avcc[p++] = sps[2];           /* profile_compatibility */
    avcc[p++] = sps[3];           /* AVCLevelIndication */
    avcc[p++] = 0xff;             /* 6 bits reserved + lengthSizeMinusOne=3 (4 bytes) */
    avcc[p++] = 0xe1;             /* 3 bits reserved + numOfSPS=1 */
    avcc[p++] = (uint8_t)(sps_len >> 8);
    avcc[p++] = (uint8_t)(sps_len & 0xff);
    memcpy(avcc + p, sps, sps_len); p += sps_len;
    avcc[p++] = 1;                /* numOfPPS=1 */
    avcc[p++] = (uint8_t)(pps_len >> 8);
    avcc[p++] = (uint8_t)(pps_len & 0xff);
    memcpy(avcc + p, pps, pps_len); p += pps_len;

    CFDataRef avccData = p_CFDataCreate(*p_kCFAllocatorDefault, avcc, (CFIndex)p);
    CFStringRef kAvcC = p_CFStringCreateWithCString(*p_kCFAllocatorDefault, "avcC", 0x08000100);
    CFMutableDictionaryRef atoms = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 1, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    p_CFDictionarySetValue(atoms, kAvcC, avccData);
    CFMutableDictionaryRef exts = p_CFDictionaryCreateMutable(
        *p_kCFAllocatorDefault, 1, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    p_CFDictionarySetValue(exts, *p_kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms);

    OSStatus err = p_VTEncoderSessionCreateVideoFormatDescription(
        session, 0x61766331 /* 'avc1' */, enc->width, enc->height, exts, &enc->fmtDesc);
    h264log("[h264sw] CreateVideoFormatDescription err=%d fmtDesc=%p\n", (int)err, enc->fmtDesc);

    p_CFRelease(exts); p_CFRelease(atoms); p_CFRelease(kAvcC); p_CFRelease(avccData);
    return err;
}

static OSStatus h264sw_encode_frame(void *obj, void *frame, void *pixelBuffer,
                                    CMTime pts, CMTime dur, CFDictionaryRef frameProps,
                                    unsigned long *infoFlagsOut) {
    (void)frameProps;
    H264SWEncoder *enc = (H264SWEncoder *)p_CMBaseObjectGetDerivedStorage(obj);
    if (!enc || !enc->session || !enc->fmtDesc || !pixelBuffer) return -12902;

    int w = enc->width;
    int h = enc->height;
    int mb_w = (w + 15) >> 4;
    int mb_h = (h + 15) >> 4;
    int num_mbs = mb_w * mb_h;

    /* Max size: 4-byte AVCC len + 16-byte slice hdr + num_mbs * (2 + 256 + 64 + 64) + 16 */
    size_t cap = 64 + (size_t)num_mbs * 390;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) return -12902;

    if (p_CVPixelBufferLockBaseAddress(pixelBuffer, 1 /* ReadOnly */) != 0) {
        free(out);
        return -12902;
    }

    uint32_t fmt = p_CVPixelBufferGetPixelFormatType(pixelBuffer);
    size_t pb_w = p_CVPixelBufferGetWidth(pixelBuffer);
    size_t pb_h = p_CVPixelBufferGetHeight(pixelBuffer);
    int src_w = (int)pb_w;
    int src_h = (int)pb_h;

    const uint8_t *bgra = NULL;
    size_t bgra_bpr = 0;
    const uint8_t *y_plane = NULL, *uv_plane = NULL;
    size_t y_bpr = 0, uv_bpr = 0;

    if (fmt == 0x42475241 /* 'BGRA' */) {
        bgra = (const uint8_t *)p_CVPixelBufferGetBaseAddress(pixelBuffer);
        bgra_bpr = p_CVPixelBufferGetBytesPerRow(pixelBuffer);
    } else {
        /* '420f' or '420v' biplanar NV12 */
        y_plane = (const uint8_t *)p_CVPixelBufferGetBaseAddressOfPlane(pixelBuffer, 0);
        y_bpr = p_CVPixelBufferGetBytesPerRowOfPlane(pixelBuffer, 0);
        uv_plane = (const uint8_t *)p_CVPixelBufferGetBaseAddressOfPlane(pixelBuffer, 1);
        uv_bpr = p_CVPixelBufferGetBytesPerRowOfPlane(pixelBuffer, 1);
    }

    /* Leave 4 bytes for big-endian AVCC NALU length */
    uint8_t *nalu = out + 4;
    nalu[0] = 0x65; /* nal_ref_idc=3, nal_unit_type=5 (IDR slice) */

    BitWriter bw;
    bw_init(&bw, nalu + 1);
    /* Slice header (IDR, I-slice) */
    bw_put_ue(&bw, 0);                   /* first_mb_in_slice = 0 */
    bw_put_ue(&bw, 7);                   /* slice_type = 7 (I slice) */
    bw_put_ue(&bw, 0);                   /* pic_parameter_set_id = 0 */
    bw_put_bits(&bw, 0, 4);              /* frame_num = 0 (IDR) */
    bw_put_ue(&bw, enc->idr_pic_id & 1); /* idr_pic_id */
    enc->idr_pic_id ^= 1;
    bw_put_bits(&bw, 0, 1);              /* no_output_of_prior_pics_flag = 0 */
    bw_put_bits(&bw, 0, 1);              /* long_term_reference_flag = 0 */
    bw_put_se(&bw, 0);                   /* slice_qp_delta = 0 */

    /* Write each 16x16 macroblock as I_PCM (mb_type = 25 -> ue(25)) */
    for (int mby = 0; mby < mb_h; mby++) {
        for (int mbx = 0; mbx < mb_w; mbx++) {
            bw_put_ue(&bw, 25);          /* I_PCM */
            bw_align_zero(&bw);          /* pcm_alignment_zero_bit */
            uint8_t *dstY = bw.buf + bw.pos;
            uint8_t *dstCb = dstY + 256;
            uint8_t *dstCr = dstCb + 64;
            int x0 = mbx * 16;
            int y0 = mby * 16;

            if (bgra) {
                for (int r = 0; r < 16; r++) {
                    int sy = y0 + r; if (sy >= src_h) sy = src_h - 1;
                    const uint8_t *row = bgra + (size_t)sy * bgra_bpr;
                    for (int c = 0; c < 16; c++) {
                        int sx = x0 + c; if (sx >= src_w) sx = src_w - 1;
                        int B = row[sx * 4 + 0];
                        int G = row[sx * 4 + 1];
                        int R = row[sx * 4 + 2];
                        int Y = ((77 * R + 150 * G + 29 * B) >> 8);
                        dstY[r * 16 + c] = clamp_non_zero(Y);
                        if (((r | c) & 1) == 0) {
                            int Cb = ((-43 * R - 85 * G + 128 * B) >> 8) + 128;
                            int Cr = ((128 * R - 107 * G - 21 * B) >> 8) + 128;
                            int ci = (r >> 1) * 8 + (c >> 1);
                            dstCb[ci] = clamp_non_zero(Cb);
                            dstCr[ci] = clamp_non_zero(Cr);
                        }
                    }
                }
            } else if (y_plane && uv_plane) {
                for (int r = 0; r < 16; r++) {
                    int sy = y0 + r; if (sy >= src_h) sy = src_h - 1;
                    const uint8_t *yr = y_plane + (size_t)sy * y_bpr;
                    for (int c = 0; c < 16; c++) {
                        int sx = x0 + c; if (sx >= src_w) sx = src_w - 1;
                        uint8_t yv = yr[sx];
                        dstY[r * 16 + c] = yv ? yv : 1;
                    }
                }
                for (int r = 0; r < 8; r++) {
                    int sy = (y0 >> 1) + r; if (sy >= (src_h >> 1)) sy = (src_h >> 1) - 1;
                    const uint8_t *uvr = uv_plane + (size_t)sy * uv_bpr;
                    for (int c = 0; c < 8; c++) {
                        int sx = (x0 >> 1) + c; if (sx >= (src_w >> 1)) sx = (src_w >> 1) - 1;
                        uint8_t cb = uvr[sx * 2 + 0];
                        uint8_t cr = uvr[sx * 2 + 1];
                        dstCb[r * 8 + c] = cb ? cb : 1;
                        dstCr[r * 8 + c] = cr ? cr : 1;
                    }
                }
            } else {
                memset(dstY, 16, 256);
                memset(dstCb, 128, 64);
                memset(dstCr, 128, 64);
            }
            bw.pos += 384;
        }
    }
    bw_rbsp_trailing(&bw);
    p_CVPixelBufferUnlockBaseAddress(pixelBuffer, 1);

    size_t nalu_len = 1 + bw.pos;
    out[0] = (uint8_t)((nalu_len >> 24) & 0xff);
    out[1] = (uint8_t)((nalu_len >> 16) & 0xff);
    out[2] = (uint8_t)((nalu_len >> 8) & 0xff);
    out[3] = (uint8_t)(nalu_len & 0xff);
    size_t total_len = 4 + nalu_len;

    void *blockBuf = NULL;
    OSStatus err = p_CMBlockBufferCreateWithMemoryBlock(
        *p_kCFAllocatorDefault, out, total_len, *p_kCFAllocatorMalloc,
        NULL, 0, total_len, 0, &blockBuf);
    if (err != 0 || !blockBuf) {
        free(out);
        return err ? err : -12902;
    }

    CMSampleTimingInfo timing;
    timing.duration = dur;
    timing.presentationTimeStamp = pts;
    timing.decodeTimeStamp = pts;

    void *sbuf = NULL;
    err = p_CMSampleBufferCreate(
        *p_kCFAllocatorDefault, blockBuf, 1, NULL, NULL, enc->fmtDesc,
        1, 1, &timing, 1, &total_len, &sbuf);
    p_CFRelease(blockBuf);
    if (err != 0 || !sbuf) {
        return err ? err : -12902;
    }

    CFArrayRef attArr = p_CMSampleBufferGetSampleAttachmentsArray(sbuf, 1);
    if (attArr && p_CFArrayGetCount(attArr) > 0) {
        CFMutableDictionaryRef dict = (CFMutableDictionaryRef)p_CFArrayGetValueAtIndex(attArr, 0);
        if (dict) p_CFDictionarySetValue(dict, *p_kCMSampleAttachmentKey_NotSync, *p_kCFBooleanFalse);
    }

    if (infoFlagsOut) *infoFlagsOut = 0;
    enc->frame_count++;
    if (enc->frame_count == 1 || (enc->frame_count % 30) == 0) {
        h264log("[h264sw] EmitFrame #%u len=%zu fmt=0x%08x\n", enc->frame_count, total_len, fmt);
    }
    err = p_VTEncoderSessionEmitEncodedFrame(enc->session, frame, 0, 0, sbuf);
    p_CFRelease(sbuf);
    return err;
}

static OSStatus h264sw_complete_frames(void *obj, CMTime untilPTS) {
    (void)obj; (void)untilPTS;
    return 0;
}

static OSStatus h264sw_copy_supported_props(void *obj, CFDictionaryRef *outDict) {
    (void)obj;
    if (outDict) {
        *outDict = p_CFDictionaryCreateMutable(
            *p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    }
    return 0;
}

static OSStatus h264sw_set_properties(void *obj, CFDictionaryRef props) {
    (void)obj; (void)props;
    return 0;
}

static OSStatus h264sw_copy_serializable_props(void *obj, CFAllocatorRef alloc, CFDictionaryRef *outDict) {
    (void)obj;
    if (outDict) {
        *outDict = p_CFDictionaryCreateMutable(
            alloc ? alloc : *p_kCFAllocatorDefault, 0,
            p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    }
    return 0;
}

/* Exact iOS 6 VTVideoEncoder vtable layout (verified from stock H264H2.videoencoder) */
static const struct {
    size_t version;
    size_t storageSize;
    void *equal;
    void *copyFormattingDesc;
    void (*finalize)(void *);
    CFStringRef (*copyDebugDesc)(void *);
    OSStatus (*copyProperty)(void *, CFStringRef, CFAllocatorRef, void *);
    OSStatus (*setProperty)(void *, CFStringRef, const void *);
    void *reserved;
} kH264SWBaseClass = {
    1,
    sizeof(H264SWEncoder),
    NULL,
    NULL,
    h264sw_finalize,
    h264sw_copy_debug_desc,
    h264sw_copy_property,
    h264sw_set_property,
    NULL
};

static const struct {
    size_t version;
    OSStatus (*startSession)(void *, void *, CMVideoDimensions, CFAllocatorRef);
    OSStatus (*encodeFrame)(void *, void *, void *, CMTime, CMTime, CFDictionaryRef, unsigned long *);
    OSStatus (*completeFrames)(void *, CMTime);
    OSStatus (*copySupportedProps)(void *, CFDictionaryRef *);
    OSStatus (*setProperties)(void *, CFDictionaryRef);
    OSStatus (*copySerializableProps)(void *, CFAllocatorRef, CFDictionaryRef *);
} kH264SWVideoEncoderClass = {
    1,
    h264sw_start_session,
    h264sw_encode_frame,
    h264sw_complete_frames,
    h264sw_copy_supported_props,
    h264sw_set_properties,
    h264sw_copy_serializable_props
};

static const struct {
    size_t version;
    const void *baseClass;
    const void *videoEncoderClass;
} kH264SWVTable = {
    0,
    &kH264SWBaseClass,
    &kH264SWVideoEncoderClass
};

static OSStatus h264sw_create_instance(CMVideoCodecType codecType, CFAllocatorRef alloc, void **outEncoder) {
    if (codecType != 0x61766331 /* 'avc1' */) return -12902;
    if (!outEncoder) return -12902;
    *outEncoder = NULL;
    uint32_t classID = p_VTVideoEncoderGetClassID();
    OSStatus err = p_CMDerivedObjectCreate(alloc, &kH264SWVTable, classID, outEncoder);
    h264log("[h264sw] CreateInstance err=%d enc=%p\n", (int)err, *outEncoder);
    return err;
}

__attribute__((visibility("default")))
void H264H2EncoderRegister(void) {
    if (resolve_symbols() != 0) {
        h264log("[h264sw] H264H2EncoderRegister: symbol resolution failed\n");
        return;
    }
    OSStatus err = p_VTRegisterVideoEncoder(0x61766331 /* 'avc1' */, h264sw_create_instance);
    h264log("[h264sw] H264H2EncoderRegister: VTRegisterVideoEncoder('avc1') -> %d\n", (int)err);
}
