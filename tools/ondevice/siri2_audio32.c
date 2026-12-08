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

/* siri2_audio32.c — armv7s skeuse_siri_audio32_2 (iOS 6.1.4 native AudioQueue)
 * Project SkeuSE — Round 21 Delegation 2, Area A (siri2) */

#include <CoreFoundation/CoreFoundation.h>

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SKEUSE_SIRI_OFFSWITCH_PATH "/private/var/tmp/skeuse_no_siri"

#define SAMPLE_RATE        16000U
#define CHANNELS           1U
#define BITS_PER_CHANNEL   16U
#define BYTES_PER_FRAME    2U
#define BUFFER_FRAMES      640U  /* 40 ms per callback at 16 kHz */
#define BUFFER_BYTES       (BUFFER_FRAMES * BYTES_PER_FRAME)
#define NUM_BUFFERS        4

#ifndef SIRI2_AUDIO32_HOST_TEST

/* --- Minimal iOS 6 AudioToolbox declarations (verified in DSC32) --- */
typedef uint32_t AudioFormatID;
typedef uint32_t AudioFormatFlags;
typedef uint32_t AudioSessionPropertyID;
typedef struct OpaqueAudioQueue *AudioQueueRef;

typedef struct {
    double           mSampleRate;
    AudioFormatID    mFormatID;
    AudioFormatFlags mFormatFlags;
    uint32_t         mBytesPerPacket;
    uint32_t         mFramesPerPacket;
    uint32_t         mBytesPerFrame;
    uint32_t         mChannelsPerFrame;
    uint32_t         mBitsPerChannel;
    uint32_t         mReserved;
} AudioStreamBasicDescription;

typedef struct {
    int64_t  mStartOffset;
    uint32_t mVariableFramesInPacket;
    uint32_t mDataByteSize;
} AudioStreamPacketDescription;

typedef struct {
    double   mSampleTime;
    uint64_t mHostTime;
    double   mRateScalar;
    uint64_t mWordClockTime;
    struct {
        int16_t  mSubframes;
        int16_t  mSubframeDivisor;
        uint32_t mCounter;
        uint32_t mType;
        uint32_t mFlags;
        int16_t  mHours;
        int16_t  mMinutes;
        int16_t  mSeconds;
        int16_t  mFrames;
    } mSMPTETime;
    uint32_t mFlags;
    uint32_t mReserved;
} AudioTimeStamp;

typedef struct AudioQueueBuffer {
    const uint32_t  mAudioDataBytesCapacity;
    void *const     mAudioData;
    uint32_t        mAudioDataByteSize;
    void           *mUserData;
    const uint32_t  mPacketDescriptionCapacity;
    AudioStreamPacketDescription *const mPacketDescriptions;
    uint32_t        mPacketDescriptionCount;
} AudioQueueBuffer;

typedef AudioQueueBuffer *AudioQueueBufferRef;

typedef void (*AudioQueueInputCallback)(
    void *inUserData,
    AudioQueueRef inAQ,
    AudioQueueBufferRef inBuffer,
    const AudioTimeStamp *inStartTime,
    uint32_t inNumberPacketDescriptions,
    const AudioStreamPacketDescription *inPacketDescs);

typedef void (*AudioSessionInterruptionListener)(
    void *inClientData,
    uint32_t inInterruptionState);

extern OSStatus AudioSessionInitialize(CFRunLoopRef inRunLoop,
                                       CFStringRef inRunLoopMode,
                                       AudioSessionInterruptionListener inInterruptionListener,
                                       void *inClientData);
extern OSStatus AudioSessionSetProperty(AudioSessionPropertyID inID,
                                        uint32_t inDataSize,
                                        const void *inData);
extern OSStatus AudioSessionSetActive(Boolean active);

extern OSStatus AudioQueueNewInput(const AudioStreamBasicDescription *inFormat,
                                   AudioQueueInputCallback inCallbackProc,
                                   void *inUserData,
                                   CFRunLoopRef inCallbackRunLoop,
                                   CFStringRef inCallbackRunLoopMode,
                                   uint32_t inFlags,
                                   AudioQueueRef *outAQ);
extern OSStatus AudioQueueAllocateBuffer(AudioQueueRef inAQ,
                                         uint32_t inBufferByteSize,
                                         AudioQueueBufferRef *outBuffer);
extern OSStatus AudioQueueEnqueueBuffer(AudioQueueRef inAQ,
                                        AudioQueueBufferRef inBuffer,
                                        uint32_t inNumPacketDescs,
                                        const AudioStreamPacketDescription *inPacketDescs);
extern OSStatus AudioQueueStart(AudioQueueRef inAQ, const AudioTimeStamp *inStartTime);
extern OSStatus AudioQueueStop(AudioQueueRef inAQ, Boolean inImmediate);
extern OSStatus AudioQueueDispose(AudioQueueRef inAQ, Boolean inImmediate);

#endif /* !SIRI2_AUDIO32_HOST_TEST */

#define FOURCC(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

#define kAudioFormatLinearPCM                  FOURCC('l','p','c','m')
#define kLinearPCMFormatFlagIsSignedInteger    (1U << 2)
#define kLinearPCMFormatFlagIsPacked           (1U << 3)
#define kAudioSessionProperty_AudioCategory    FOURCC('a','c','a','t')
#define kAudioSessionCategory_RecordAudio      FOURCC('r','e','c','a')
#define kCAFLinearPCMFormatFlagIsLittleEndian  (1U << 1)

/* --- Big-endian CAF writer --- */

static void wr_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v);
}

static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

static void wr_be64(uint8_t *p, uint64_t v) {
    wr_be32(p, (uint32_t)(v >> 32));
    wr_be32(p + 4, (uint32_t)(v & 0xffffffffU));
}

static void wr_bef64(uint8_t *p, double d) {
    uint64_t u = 0;
    memcpy(&u, &d, sizeof(u));
    wr_be64(p, u);
}

/* CAF layout (68-byte header before raw PCM):
 * [0..7]   CAFFileHeader: 'caff', version=1, flags=0 */
#define CAF_HEADER_SIZE      68U
#define CAF_DATA_SIZE_OFFSET 56

static int caf_write_header(FILE *fp) {
    uint8_t hdr[CAF_HEADER_SIZE];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr + 0, "caff", 4);
    wr_be16(hdr + 4, 1); /* fileVersion */
    wr_be16(hdr + 6, 0); /* fileFlags */

    memcpy(hdr + 8, "desc", 4);
    wr_be64(hdr + 12, 32);
    wr_bef64(hdr + 20, (double)SAMPLE_RATE);
    wr_be32(hdr + 28, kAudioFormatLinearPCM);
    wr_be32(hdr + 32, kCAFLinearPCMFormatFlagIsLittleEndian);
    wr_be32(hdr + 36, BYTES_PER_FRAME);
    wr_be32(hdr + 40, 1);
    wr_be32(hdr + 44, CHANNELS);
    wr_be32(hdr + 48, BITS_PER_CHANNEL);

    memcpy(hdr + 52, "data", 4);
    wr_be64(hdr + 56, 4); /* updated on finalize */
    wr_be32(hdr + 64, 0); /* mEditCount */

    return fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr) ? 0 : -1;
}

static int caf_finalize(FILE *fp, uint64_t pcm_bytes) {
    uint8_t sz[8];
    wr_be64(sz, 4ULL + pcm_bytes);
    if (fseek(fp, CAF_DATA_SIZE_OFFSET, SEEK_SET) != 0) return -1;
    if (fwrite(sz, 1, sizeof(sz), fp) != sizeof(sz)) return -1;
    return fflush(fp);
}

/* --- Capture state, power metering, and silence endpointing --- */

#ifndef SIRI2_AUDIO32_HOST_TEST
static volatile sig_atomic_t g_stop_graceful = 0;
static volatile sig_atomic_t g_cancel = 0;
static volatile sig_atomic_t g_interrupted = 0;

static void on_sigusr1(int sig) {
    (void)sig;
    g_stop_graceful = 1;
}

static void on_sigterm(int sig) {
    (void)sig;
    g_cancel = 1;
}
#endif

static bool siri_offswitch_active(void) {
    return access(SKEUSE_SIRI_OFFSWITCH_PATH, F_OK) == 0;
}

typedef struct {
    FILE       *fp;
    uint64_t    pcm_bytes;
    uint32_t    max_bytes;
    uint32_t    silence_limit_ms;
    bool        endpoint_enabled;
    bool        saw_speech;
    uint32_t    trailing_silence_ms;
    bool        done;
    const char *stop_reason;
} capture_ctx_t;

static void compute_power_db(const int16_t *samples, size_t count,
                             float *out_avg_db, float *out_peak_db) {
    if (!samples || count == 0) {
        *out_avg_db = -120.0f;
        *out_peak_db = -120.0f;
        return;
    }
    double sum_sq = 0.0;
    int32_t peak = 0;
    for (size_t i = 0; i < count; i++) {
        int32_t s = samples[i];
        int32_t a = s < 0 ? -s : s;
        if (a > peak) peak = a;
        sum_sq += (double)s * (double)s;
    }
    double rms = sqrt(sum_sq / (double)count) / 32768.0;
    double pk  = (double)peak / 32768.0;
    *out_avg_db  = (rms > 1e-6) ? (float)(20.0 * log10(rms)) : -120.0f;
    *out_peak_db = (pk  > 1e-6) ? (float)(20.0 * log10(pk))  : -120.0f;
}

static void process_pcm_chunk(capture_ctx_t *ctx,
                              const int16_t *samples,
                              uint32_t nbytes,
                              bool emit_stdout) {
    if (!ctx || !samples || nbytes == 0) return;
    if (ctx->fp) {
        fwrite(samples, 1, nbytes, ctx->fp);
    }
    ctx->pcm_bytes += nbytes;

    float avg_db = -120.0f, peak_db = -120.0f;
    compute_power_db(samples, nbytes / sizeof(int16_t), &avg_db, &peak_db);
    if (emit_stdout) {
        printf("PWR %.2f %.2f\n", avg_db, peak_db);
        fflush(stdout);
    }

    if (ctx->endpoint_enabled) {
        uint32_t chunk_ms = (nbytes / BYTES_PER_FRAME) * 1000U / SAMPLE_RATE;
        if (avg_db >= -38.0f) {
            ctx->saw_speech = true;
            ctx->trailing_silence_ms = 0;
        } else if (ctx->saw_speech && avg_db <= -42.0f) {
            ctx->trailing_silence_ms += chunk_ms;
            if (ctx->trailing_silence_ms >= ctx->silence_limit_ms) {
                ctx->done = true;
                ctx->stop_reason = "endpoint";
            }
        }
    }

    if (!ctx->done && ctx->pcm_bytes >= ctx->max_bytes) {
        ctx->done = true;
        ctx->stop_reason = "max_sec";
    }
}

#ifndef SIRI2_AUDIO32_HOST_TEST

static void aq_input_cb(void *inUserData,
                        AudioQueueRef inAQ,
                        AudioQueueBufferRef inBuffer,
                        const AudioTimeStamp *inStartTime,
                        uint32_t inNumberPacketDescriptions,
                        const AudioStreamPacketDescription *inPacketDescs) {
    (void)inStartTime;
    (void)inNumberPacketDescriptions;
    (void)inPacketDescs;

    capture_ctx_t *ctx = (capture_ctx_t *)inUserData;
    if (!ctx || ctx->done || g_cancel || g_stop_graceful || siri_offswitch_active()) {
        if (ctx && !ctx->done) {
            ctx->done = true;
            ctx->stop_reason = g_interrupted ? "interrupted" : "sigusr1";
        }
        return;
    }

    if (inBuffer->mAudioDataByteSize > 0) {
        process_pcm_chunk(ctx,
                          (const int16_t *)inBuffer->mAudioData,
                          inBuffer->mAudioDataByteSize,
                          true);
    }

    if (!ctx->done) {
        AudioQueueEnqueueBuffer(inAQ, inBuffer, 0, NULL);
    }
}

static void on_audio_interruption(void *inClientData, uint32_t inInterruptionState) {
    (void)inClientData;
    (void)inInterruptionState;
    g_interrupted = 1;
    g_stop_graceful = 1;
}

#endif /* !SIRI2_AUDIO32_HOST_TEST */

static int run_self_test(void) {
    const char *path = "/tmp/skeuse_siri2_audio32_selftest.caf";
    printf("skeuse_siri_audio32_2 --self-test\n");
    printf("  off-switch (%s): %s\n", SKEUSE_SIRI_OFFSWITCH_PATH,
           siri_offswitch_active() ? "ACTIVE (disabled)" : "inactive");

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "FAIL: cannot open %s\n", path);
        return 1;
    }
    if (caf_write_header(fp) != 0) {
        fclose(fp);
        unlink(path);
        return 2;
    }

    /* Simulate 400 ms speech (1 kHz tone at -12 dBFS) followed by 1400 ms silence */
    capture_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.fp = fp;
    ctx.max_bytes = 5U * SAMPLE_RATE * BYTES_PER_FRAME;
    ctx.silence_limit_ms = 1200U;
    ctx.endpoint_enabled = true;

    int16_t tone[BUFFER_FRAMES];
    int16_t silence[BUFFER_FRAMES];
    memset(silence, 0, sizeof(silence));
    for (uint32_t i = 0; i < BUFFER_FRAMES; i++) {
        tone[i] = (int16_t)(8192.0 * sin(2.0 * 3.141592653589793 * 1000.0 * (double)i / (double)SAMPLE_RATE));
    }

    for (int i = 0; i < 10 && !ctx.done; i++) {
        process_pcm_chunk(&ctx, tone, sizeof(tone), false);
    }
    if (!ctx.saw_speech || ctx.done) {
        fprintf(stderr, "FAIL: speech detection failed\n");
        fclose(fp); unlink(path);
        return 3;
    }
    for (int i = 0; i < 40 && !ctx.done; i++) {
        process_pcm_chunk(&ctx, silence, sizeof(silence), false);
    }
    if (!ctx.done || !ctx.stop_reason || strcmp(ctx.stop_reason, "endpoint") != 0) {
        fprintf(stderr, "FAIL: silence endpointing failed (done=%d reason=%s)\n",
                ctx.done, ctx.stop_reason ? ctx.stop_reason : "none");
        fclose(fp); unlink(path);
        return 4;
    }

    if (caf_finalize(fp, ctx.pcm_bytes) != 0) {
        fclose(fp); unlink(path);
        return 5;
    }
    fclose(fp);

    /* Verify header magic, data chunk size, and total file size */
    fp = fopen(path, "rb");
    if (!fp) return 6;
    uint8_t hdr[CAF_HEADER_SIZE];
    size_t r = fread(hdr, 1, sizeof(hdr), fp);
    fseek(fp, 0, SEEK_END);
    long total = ftell(fp);
    fclose(fp);
    unlink(path);

    if (r != CAF_HEADER_SIZE || memcmp(hdr, "caff", 4) != 0 ||
        memcmp(hdr + 8, "desc", 4) != 0 || memcmp(hdr + 52, "data", 4) != 0 ||
        total != (long)(CAF_HEADER_SIZE + ctx.pcm_bytes)) {
        fprintf(stderr, "FAIL: CAF header/size mismatch (total=%ld expected=%llu)\n",
                total, (unsigned long long)(CAF_HEADER_SIZE + ctx.pcm_bytes));
        return 7;
    }

    printf("  CAF 16kHz mono PCM writer + endpointing: PASS (%ld bytes, reason=%s)\n",
           total, ctx.stop_reason);
    printf("PASS: skeuse_siri_audio32_2 self-test complete\n");
    return 0;
}

int main(int argc, char **argv) {
#ifdef SIRI2_AUDIO32_HOST_TEST
    (void)argc; (void)argv;
    return run_self_test();
#else
    const char *out_path = "/tmp/skeuse_siri_capture.caf";
    uint32_t max_sec = 12;
    uint32_t silence_ms = 1200;
    bool endpoint_enabled = true;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (strcmp(m, "dictation") == 0) {
                max_sec = 30;
                silence_ms = 1800;
            }
        } else if (strcmp(argv[i], "--max-sec") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v > 0 && v <= 60) max_sec = (uint32_t)v;
        } else if (strcmp(argv[i], "--silence-ms") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v >= 400 && v <= 5000) silence_ms = (uint32_t)v;
        } else if (strcmp(argv[i], "--no-endpoint") == 0) {
            endpoint_enabled = false;
        }
    }

    if (siri_offswitch_active()) {
        fprintf(stderr, "[skeuse_siri_audio32_2] off-switch %s present; exiting\n",
                SKEUSE_SIRI_OFFSWITCH_PATH);
        return 0;
    }

    signal(SIGUSR1, on_sigusr1);
    signal(SIGTERM, on_sigterm);
    signal(SIGINT,  on_sigterm);

    FILE *fp = fopen(out_path, "wb");
    if (!fp) {
        printf("FAIL -1\n");
        fflush(stdout);
        fprintf(stderr, "[skeuse_siri_audio32_2] failed to open %s\n", out_path);
        return 1;
    }
    if (caf_write_header(fp) != 0) {
        fclose(fp);
        unlink(out_path);
        printf("FAIL -2\n");
        fflush(stdout);
        return 1;
    }

    AudioSessionInitialize(CFRunLoopGetCurrent(), kCFRunLoopCommonModes,
                           on_audio_interruption, NULL);
    uint32_t cat = kAudioSessionCategory_RecordAudio;
    AudioSessionSetProperty(kAudioSessionProperty_AudioCategory, sizeof(cat), &cat);
    AudioSessionSetActive(true);

    AudioStreamBasicDescription fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.mSampleRate       = (double)SAMPLE_RATE;
    fmt.mFormatID         = kAudioFormatLinearPCM;
    fmt.mFormatFlags      = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    fmt.mBytesPerPacket   = BYTES_PER_FRAME;
    fmt.mFramesPerPacket  = 1;
    fmt.mBytesPerFrame    = BYTES_PER_FRAME;
    fmt.mChannelsPerFrame = CHANNELS;
    fmt.mBitsPerChannel   = BITS_PER_CHANNEL;

    capture_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.fp = fp;
    ctx.max_bytes = max_sec * SAMPLE_RATE * BYTES_PER_FRAME;
    ctx.silence_limit_ms = silence_ms;
    ctx.endpoint_enabled = endpoint_enabled;
    ctx.stop_reason = "sigusr1";

    AudioQueueRef aq = NULL;
    OSStatus st = AudioQueueNewInput(&fmt, aq_input_cb, &ctx,
                                     CFRunLoopGetCurrent(), kCFRunLoopCommonModes,
                                     0, &aq);
    if (st != 0 || !aq) {
        printf("FAIL %d\n", (int)st);
        fflush(stdout);
        fprintf(stderr, "[skeuse_siri_audio32_2] AudioQueueNewInput failed: %d\n", (int)st);
        fclose(fp);
        unlink(out_path);
        return 1;
    }

    for (int i = 0; i < NUM_BUFFERS; i++) {
        AudioQueueBufferRef buf = NULL;
        if (AudioQueueAllocateBuffer(aq, BUFFER_BYTES, &buf) != 0 || !buf) {
            AudioQueueDispose(aq, true);
            fclose(fp);
            unlink(out_path);
            printf("FAIL -3\n");
            fflush(stdout);
            return 1;
        }
        AudioQueueEnqueueBuffer(aq, buf, 0, NULL);
    }

    st = AudioQueueStart(aq, NULL);
    if (st != 0) {
        printf("FAIL %d\n", (int)st);
        fflush(stdout);
        fprintf(stderr, "[skeuse_siri_audio32_2] AudioQueueStart failed: %d\n", (int)st);
        AudioQueueDispose(aq, true);
        fclose(fp);
        unlink(out_path);
        return 1;
    }

    printf("BEGIN\n");
    fflush(stdout);

    while (!ctx.done && !g_stop_graceful && !g_cancel && !siri_offswitch_active()) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, true);
    }

    AudioQueueStop(aq, true);
    AudioQueueDispose(aq, true);
    AudioSessionSetActive(false);

    if (g_cancel || siri_offswitch_active()) {
        fclose(fp);
        unlink(out_path);
        return 2;
    }

    caf_finalize(fp, ctx.pcm_bytes);
    fclose(fp);
    printf("END %llu %s\n", (unsigned long long)ctx.pcm_bytes,
           ctx.stop_reason ? ctx.stop_reason : "sigusr1");
    fflush(stdout);
    return 0;
#endif
}
