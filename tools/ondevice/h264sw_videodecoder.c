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
/* h264sw_videodecoder.c: software H.264 VideoToolbox decoder (ffmpeg libavcodec) for iPhone SE under iOS 6.1.4.
 * Replaces /System/Library/VideoDecoders/H264H2.videodecoder, whose stock iPhone 5 AppleVXD390 hardware path cannot open here.
 * Decodes every sample in decode order (LOW_DELAY, one output per input) to 420v CVPixelBuffers from the session pool. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>

typedef const void *CF;
typedef int32_t OSStatus;
typedef struct { int32_t width, height; } Dims;

#define F(ret, name, args) static ret (*p_##name) args
F(void *, CMBaseObjectGetDerivedStorage, (void *));
F(OSStatus, CMDerivedObjectCreate, (CF, const void *, uint32_t, void **));
F(CF, CMFormatDescriptionGetExtension, (CF, CF));
F(Dims, CMVideoFormatDescriptionGetDimensions, (CF));
F(CF, CMSampleBufferGetDataBuffer, (CF));
F(size_t, CMBlockBufferGetDataLength, (CF));
F(OSStatus, CMBlockBufferCopyDataBytes, (CF, size_t, size_t, void *));
F(CF, CFDictionaryGetValue, (CF, CF));
F(void *, CFDictionaryCreateMutable, (CF, long, const void *, const void *));
F(void, CFDictionarySetValue, (void *, CF, CF));
F(CF, CFNumberCreate, (CF, long, const void *));
F(CF, CFStringCreateWithCString, (CF, const char *, uint32_t));
F(const uint8_t *, CFDataGetBytePtr, (CF));
F(long, CFDataGetLength, (CF));
F(unsigned long, CFGetTypeID, (CF));
F(unsigned long, CFDataGetTypeID, (void));
F(void, CFRelease, (CF));
F(OSStatus, CVPixelBufferPoolCreatePixelBuffer, (CF, CF, void **));
F(OSStatus, CVPixelBufferLockBaseAddress, (CF, unsigned long));
F(OSStatus, CVPixelBufferUnlockBaseAddress, (CF, unsigned long));
F(void *, CVPixelBufferGetBaseAddressOfPlane, (CF, size_t));
F(size_t, CVPixelBufferGetBytesPerRowOfPlane, (CF, size_t));
F(size_t, CVPixelBufferGetHeightOfPlane, (CF, size_t));
F(size_t, CVPixelBufferGetWidthOfPlane, (CF, size_t));
F(void, CVBufferRelease, (CF));
F(uint32_t, VTVideoDecoderGetClassID, (void));
F(OSStatus, VTRegisterVideoDecoder, (uint32_t, OSStatus (*)(uint32_t, CF, void **)));
F(OSStatus, VTDecoderSessionSetPixelBufferAttributes, (void *, CF));
F(CF, VTDecoderSessionGetPixelBufferPool, (void *));
F(OSStatus, VTDecoderSessionEmitDecodedFrame, (void *, void *, OSStatus, uint32_t, CF));
static CF *p_kCFAllocatorDefault, *p_kCFTypeDictionaryKeyCallBacks, *p_kCFTypeDictionaryValueCallBacks;
static CF *p_kAtoms, *p_kCVPixelBufferPixelFormatTypeKey, *p_kCVPixelBufferWidthKey, *p_kCVPixelBufferHeightKey, *p_kCVPixelBufferIOSurfacePropertiesKey;

static void dlog(const char *fmt, ...) {
    char b[200]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n <= 0) return; if (n >= (int)sizeof b) n = sizeof b - 1;
    int fd = open("/var/log/skeuse_h264dec.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { write(fd, b, n); close(fd); }
}

#define LS(h, n) do { p_##n = dlsym(h, #n); if (!p_##n) { dlog("missing %s\n", #n); return -1; } } while (0)
static int resolve(void) {
    static int done;
    if (done) return 0;
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void *cm = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_LAZY);
    void *cv = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    void *vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_LAZY);
    if (!cf || !cm || !cv || !vt) return -1;
    LS(cf, kCFAllocatorDefault); LS(cf, kCFTypeDictionaryKeyCallBacks); LS(cf, kCFTypeDictionaryValueCallBacks);
    LS(cf, CFDictionaryGetValue); LS(cf, CFDictionaryCreateMutable); LS(cf, CFDictionarySetValue); LS(cf, CFNumberCreate);
    LS(cf, CFStringCreateWithCString); LS(cf, CFDataGetBytePtr); LS(cf, CFDataGetLength); LS(cf, CFGetTypeID);
    LS(cf, CFDataGetTypeID); LS(cf, CFRelease);
    LS(cm, CMBaseObjectGetDerivedStorage); LS(cm, CMDerivedObjectCreate); LS(cm, CMFormatDescriptionGetExtension);
    LS(cm, CMVideoFormatDescriptionGetDimensions); LS(cm, CMSampleBufferGetDataBuffer); LS(cm, CMBlockBufferGetDataLength);
    LS(cm, CMBlockBufferCopyDataBytes);
    p_kAtoms = dlsym(cm, "kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms");
    LS(cv, CVPixelBufferPoolCreatePixelBuffer); LS(cv, CVPixelBufferLockBaseAddress); LS(cv, CVPixelBufferUnlockBaseAddress);
    LS(cv, CVPixelBufferGetBaseAddressOfPlane); LS(cv, CVPixelBufferGetBytesPerRowOfPlane); LS(cv, CVPixelBufferGetHeightOfPlane);
    LS(cv, CVPixelBufferGetWidthOfPlane); LS(cv, CVBufferRelease);
    LS(cv, kCVPixelBufferPixelFormatTypeKey); LS(cv, kCVPixelBufferWidthKey); LS(cv, kCVPixelBufferHeightKey);
    LS(cv, kCVPixelBufferIOSurfacePropertiesKey);
    LS(vt, VTVideoDecoderGetClassID); LS(vt, VTRegisterVideoDecoder); LS(vt, VTDecoderSessionSetPixelBufferAttributes);
    LS(vt, VTDecoderSessionGetPixelBufferPool); LS(vt, VTDecoderSessionEmitDecodedFrame);
    if (!p_kAtoms) return -1;
    done = 1;
    return 0;
}

typedef struct { void *session; AVCodecContext *ctx; AVFrame *frm; AVPacket *pkt; int w, h; } Dec;

static void dec_finalize(void *o) {
    Dec *d = p_CMBaseObjectGetDerivedStorage(o);
    if (d->frm) av_frame_free(&d->frm);
    if (d->pkt) av_packet_free(&d->pkt);
    if (d->ctx) avcodec_free_context(&d->ctx);
}
static CF dec_debug(void *o) { (void)o; return NULL; }
static OSStatus dec_copy_prop(void *o, CF k, CF a, void *out) { (void)o; (void)k; (void)a; (void)out; return -12784; }
static OSStatus dec_set_prop(void *o, CF k, CF v) { (void)o; (void)k; (void)v; return 0; }

static OSStatus dec_start(void *o, void *session, CF fd) {
    Dec *d = p_CMBaseObjectGetDerivedStorage(o);
    d->session = session;
    Dims dm = p_CMVideoFormatDescriptionGetDimensions(fd);
    d->w = dm.width; d->h = dm.height;
    CF key = p_CFStringCreateWithCString(*p_kCFAllocatorDefault, "avcC", 0x08000100);
    CF atoms = p_CMFormatDescriptionGetExtension(fd, *p_kAtoms);
    CF avcc = atoms ? p_CFDictionaryGetValue(atoms, key) : NULL;
    p_CFRelease(key);
    if (!avcc || p_CFGetTypeID(avcc) != p_CFDataGetTypeID()) { dlog("no avcC\n"); return -12911; }
    long n = p_CFDataGetLength(avcc);
    const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!c || !(d->ctx = avcodec_alloc_context3(c))) return -12911;
    d->ctx->extradata = av_mallocz(n + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!d->ctx->extradata) return -12911;
    memcpy(d->ctx->extradata, p_CFDataGetBytePtr(avcc), n);
    d->ctx->extradata_size = (int)n;
    d->ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    d->ctx->thread_count = 1;
    int r = avcodec_open2(d->ctx, c, NULL);
    d->frm = av_frame_alloc(); d->pkt = av_packet_alloc();
    if (r < 0 || !d->frm || !d->pkt) { dlog("open %d\n", r); return -12911; }
    int32_t v;
    void *at = p_CFDictionaryCreateMutable(*p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    void *io = p_CFDictionaryCreateMutable(*p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    CF nw, nh, nf;
    v = d->w; nw = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &v);
    v = d->h; nh = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &v);
    v = 0x34323076; nf = p_CFNumberCreate(*p_kCFAllocatorDefault, 3, &v);   /* '420v' */
    p_CFDictionarySetValue(at, *p_kCVPixelBufferWidthKey, nw); p_CFDictionarySetValue(at, *p_kCVPixelBufferHeightKey, nh);
    p_CFDictionarySetValue(at, *p_kCVPixelBufferPixelFormatTypeKey, nf); p_CFDictionarySetValue(at, *p_kCVPixelBufferIOSurfacePropertiesKey, io);
    OSStatus s = p_VTDecoderSessionSetPixelBufferAttributes(session, at);
    p_CFRelease(nw); p_CFRelease(nh); p_CFRelease(nf); p_CFRelease(io); p_CFRelease(at);
    dlog("start %dx%d avcC=%ld attrs=%d\n", d->w, d->h, n, (int)s);
    return s;
}

static OSStatus dec_decode(void *o, void *frameRef, CF sbuf, uint32_t flags, uint32_t *infoOut) {
    (void)flags;
    Dec *d = p_CMBaseObjectGetDerivedStorage(o);
    if (infoOut) *infoOut = 0;
    CF bb = p_CMSampleBufferGetDataBuffer(sbuf);
    size_t len = bb ? p_CMBlockBufferGetDataLength(bb) : 0;
    OSStatus err = -12909;
    void *pb = NULL;
    uint8_t *buf = len ? av_malloc(len + AV_INPUT_BUFFER_PADDING_SIZE) : NULL;
    if (buf && p_CMBlockBufferCopyDataBytes(bb, 0, len, buf) == 0) {
        memset(buf + len, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        av_packet_unref(d->pkt);
        d->pkt->data = buf; d->pkt->size = (int)len;
        int r = avcodec_send_packet(d->ctx, d->pkt);
        d->pkt->data = NULL; d->pkt->size = 0;
        if (r >= 0 && avcodec_receive_frame(d->ctx, d->frm) >= 0) {
            AVFrame *f = d->frm;
            CF pool = p_VTDecoderSessionGetPixelBufferPool(d->session);
            if (pool && p_CVPixelBufferPoolCreatePixelBuffer(*p_kCFAllocatorDefault, pool, &pb) == 0 &&
                p_CVPixelBufferLockBaseAddress(pb, 0) == 0) {
                size_t pw = p_CVPixelBufferGetWidthOfPlane(pb, 0), ph = p_CVPixelBufferGetHeightOfPlane(pb, 0);
                size_t sy = p_CVPixelBufferGetBytesPerRowOfPlane(pb, 0), sc = p_CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
                uint8_t *Y = p_CVPixelBufferGetBaseAddressOfPlane(pb, 0), *C = p_CVPixelBufferGetBaseAddressOfPlane(pb, 1);
                size_t w = pw < (size_t)f->width ? pw : (size_t)f->width, h = ph < (size_t)f->height ? ph : (size_t)f->height;
                for (size_t y = 0; y < h; y++) memcpy(Y + y * sy, f->data[0] + y * f->linesize[0], w);
                for (size_t y = 0; y < h / 2; y++) {
                    uint8_t *dst = C + y * sc; const uint8_t *u = f->data[1] + y * f->linesize[1], *v = f->data[2] + y * f->linesize[2];
                    for (size_t x = 0; x < w / 2; x++) { dst[2 * x] = u[x]; dst[2 * x + 1] = v[x]; }
                }
                p_CVPixelBufferUnlockBaseAddress(pb, 0);
                err = 0;
            }
            av_frame_unref(f);
        }
    }
    av_free(buf);
    p_VTDecoderSessionEmitDecodedFrame(d->session, frameRef, err, 0, err == 0 ? pb : NULL);
    if (pb) p_CVBufferRelease(pb);
    return 0;
}

static OSStatus dec_copy_supported(void *o, CF *out) {
    (void)o;
    if (out) *out = p_CFDictionaryCreateMutable(*p_kCFAllocatorDefault, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    return 0;
}

static const struct { size_t version, storage; void *eq, *fmt; void (*fin)(void *); CF (*dbg)(void *);
    OSStatus (*cp)(void *, CF, CF, void *); OSStatus (*sp)(void *, CF, CF); void *rsv; } kBase = {
    1, sizeof(Dec), 0, 0, dec_finalize, dec_debug, dec_copy_prop, dec_set_prop, 0 };
static const struct { size_t version; OSStatus (*start)(void *, void *, CF); OSStatus (*decode)(void *, void *, CF, uint32_t, uint32_t *);
    OSStatus (*supported)(void *, CF *); void *rsv[4]; } kDecClass = { 1, dec_start, dec_decode, dec_copy_supported, { 0, 0, 0, 0 } };
static const struct { size_t version; const void *base, *dec; } kVTable = { 0, &kBase, &kDecClass };

static OSStatus dec_create(uint32_t type, CF alloc, void **out) {
    (void)type;
    if (!out) return -12902;
    *out = NULL;
    return p_CMDerivedObjectCreate(alloc, &kVTable, p_VTVideoDecoderGetClassID(), out);
}

__attribute__((visibility("default")))
void H264H2Register(void) {
    if (resolve() != 0) { dlog("resolve failed\n"); return; }
    av_log_set_level(AV_LOG_QUIET);
    OSStatus s = p_VTRegisterVideoDecoder(0x61766331 /* avc1 */, dec_create);
    dlog("register avc1 -> %d\n", (int)s);
}
