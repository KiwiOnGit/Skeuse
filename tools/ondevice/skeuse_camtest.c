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

/* skeuse_camtest.c — SkeuSE Camera Milestone 1 On-Device Bring-Up Test (armv7s)
 * Drives iOS 10's AppleH6CamInUserClient directly from 32-bit armv7s userland: */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "skeuse_log.h"

/* libSystem / POSIX / dlfcn */
extern void *malloc(size_t size);
extern void  free(void *ptr);
extern void *memcpy(void *dst, const void *src, size_t n);
extern void *memset(void *s, int c, size_t n);
extern int   open(const char *path, int oflag, ...);
extern long  read(int fd, void *buf, size_t nbyte);
extern long  lseek(int fd, int64_t offset, int whence);
extern int   close(int fd);
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *symbol);
extern char *dlerror(void);
extern uint32_t mach_task_self_;

#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_CREAT  0x0200
#define O_TRUNC  0x0400
#define SEEK_SET 0
#define SEEK_END 2
#define RTLD_NOW 2
#define RTLD_GLOBAL 8

/* IOKit base types */
typedef uint32_t mach_port_t;
typedef uint32_t io_object_t;
typedef uint32_t io_service_t;
typedef uint32_t io_connect_t;
typedef int32_t  kern_return_t;
typedef void    *IONotificationPortRef;

extern mach_port_t kIOMasterPortDefault;
extern void        *IOServiceMatching(const char *name);
extern io_service_t IOServiceGetMatchingService(mach_port_t masterPort, void *matching);
extern kern_return_t IOServiceOpen(io_service_t service, mach_port_t owningTask,
                                   uint32_t type, io_connect_t *connect);
extern kern_return_t IOServiceClose(io_connect_t connect);
extern kern_return_t IOObjectRelease(io_object_t object);
extern kern_return_t IOConnectCallScalarMethod(io_connect_t connection, uint32_t selector,
                                               const uint64_t *input, uint32_t inputCnt,
                                               uint64_t *output, uint32_t *outputCnt);
extern kern_return_t IOConnectCallMethod(io_connect_t connection, uint32_t selector,
                                         const uint64_t *input, uint32_t inputCnt,
                                         const void *inputStruct, size_t inputStructCnt,
                                         uint64_t *output, uint32_t *outputCnt,
                                         void *outputStruct, size_t *outputStructCnt);

/* CoreFoundation base types */
typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef const void *CFNumberRef;
typedef const void *CFArrayRef;
typedef void       *CFMutableArrayRef;
typedef const void *CFDictionaryRef;
typedef void       *CFMutableDictionaryRef;
typedef void       *CFRunLoopRef;
typedef void       *CFRunLoopSourceRef;
typedef int32_t     CFIndex;
typedef double      CFTimeInterval;
typedef void       *IOSurfaceRef;

#define kCFStringEncodingUTF8 0x08000100u
#define kCFNumberSInt32Type   3
#define kCFNumberSInt64Type   4

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, uint32_t encoding);
extern void        CFRelease(CFTypeRef cf);

/* Dynamically resolved IOKit / CF / IOSurface symbols */
typedef kern_return_t (*fn_IOConnectCallAsyncMethod_t)(
    io_connect_t connection, uint32_t selector, mach_port_t wake_port,
    uint64_t *reference, uint32_t referenceCnt,
    const uint64_t *input, uint32_t inputCnt,
    const void *inputStruct, size_t inputStructCnt,
    uint64_t *output, uint32_t *outputCnt,
    void *outputStruct, size_t *outputStructCnt);
typedef IONotificationPortRef (*fn_IONotificationPortCreate_t)(mach_port_t masterPort);
typedef mach_port_t (*fn_IONotificationPortGetMachPort_t)(IONotificationPortRef notify);
typedef CFRunLoopSourceRef (*fn_IONotificationPortGetRunLoopSource_t)(IONotificationPortRef notify);
typedef void (*fn_IONotificationPortDestroy_t)(IONotificationPortRef notify);

typedef CFMutableDictionaryRef (*fn_CFDictionaryCreateMutable_t)(
    CFAllocatorRef alloc, CFIndex capacity, const void *keyCB, const void *valCB);
typedef void (*fn_CFDictionarySetValue_t)(CFMutableDictionaryRef dict, const void *key, const void *val);
typedef CFMutableArrayRef (*fn_CFArrayCreateMutable_t)(CFAllocatorRef alloc, CFIndex capacity, const void *cb);
typedef void (*fn_CFArrayAppendValue_t)(CFMutableArrayRef arr, const void *val);
typedef CFNumberRef (*fn_CFNumberCreate_t)(CFAllocatorRef alloc, int32_t type, const void *valPtr);
typedef CFRunLoopRef (*fn_CFRunLoopGetCurrent_t)(void);
typedef void (*fn_CFRunLoopAddSource_t)(CFRunLoopRef rl, CFRunLoopSourceRef src, CFStringRef mode);
typedef int32_t (*fn_CFRunLoopRunInMode_t)(CFStringRef mode, CFTimeInterval secs, bool returnAfterSourceHandled);
typedef void (*fn_CFRunLoopStop_t)(CFRunLoopRef rl);

typedef IOSurfaceRef (*fn_IOSurfaceCreate_t)(CFDictionaryRef props);
typedef uint32_t     (*fn_IOSurfaceGetID_t)(IOSurfaceRef surf);
typedef kern_return_t (*fn_IOSurfaceLock_t)(IOSurfaceRef surf, uint32_t options, uint32_t *seed);
typedef kern_return_t (*fn_IOSurfaceUnlock_t)(IOSurfaceRef surf, uint32_t options, uint32_t *seed);
typedef void        *(*fn_IOSurfaceGetBaseAddressOfPlane_t)(IOSurfaceRef surf, size_t plane);
typedef size_t       (*fn_IOSurfaceGetBytesPerRowOfPlane_t)(IOSurfaceRef surf, size_t plane);
typedef size_t       (*fn_IOSurfaceGetWidthOfPlane_t)(IOSurfaceRef surf, size_t plane);
typedef size_t       (*fn_IOSurfaceGetHeightOfPlane_t)(IOSurfaceRef surf, size_t plane);
typedef size_t       (*fn_IOSurfaceGetPlaneCount_t)(IOSurfaceRef surf);

static fn_IOConnectCallAsyncMethod_t           p_IOConnectCallAsyncMethod;
static fn_IONotificationPortCreate_t           p_IONotificationPortCreate;
static fn_IONotificationPortGetMachPort_t      p_IONotificationPortGetMachPort;
static fn_IONotificationPortGetRunLoopSource_t p_IONotificationPortGetRunLoopSource;
static fn_IONotificationPortDestroy_t          p_IONotificationPortDestroy;

static fn_CFDictionaryCreateMutable_t          p_CFDictionaryCreateMutable;
static fn_CFDictionarySetValue_t               p_CFDictionarySetValue;
static fn_CFArrayCreateMutable_t               p_CFArrayCreateMutable;
static fn_CFArrayAppendValue_t                 p_CFArrayAppendValue;
static fn_CFNumberCreate_t                     p_CFNumberCreate;
static fn_CFRunLoopGetCurrent_t                p_CFRunLoopGetCurrent;
static fn_CFRunLoopAddSource_t                 p_CFRunLoopAddSource;
static fn_CFRunLoopRunInMode_t                 p_CFRunLoopRunInMode;
static fn_CFRunLoopStop_t                      p_CFRunLoopStop;
static const void                             *p_kCFTypeDictionaryKeyCallBacks;
static const void                             *p_kCFTypeDictionaryValueCallBacks;
static const void                             *p_kCFTypeArrayCallBacks;
static CFStringRef                            *p_kCFRunLoopDefaultMode;

static fn_IOSurfaceCreate_t                    p_IOSurfaceCreate;
static fn_IOSurfaceGetID_t                     p_IOSurfaceGetID;
static fn_IOSurfaceLock_t                      p_IOSurfaceLock;
static fn_IOSurfaceUnlock_t                    p_IOSurfaceUnlock;
static fn_IOSurfaceGetBaseAddressOfPlane_t     p_IOSurfaceGetBaseAddressOfPlane;
static fn_IOSurfaceGetBytesPerRowOfPlane_t     p_IOSurfaceGetBytesPerRowOfPlane;
static fn_IOSurfaceGetWidthOfPlane_t           p_IOSurfaceGetWidthOfPlane;
static fn_IOSurfaceGetHeightOfPlane_t          p_IOSurfaceGetHeightOfPlane;
static fn_IOSurfaceGetPlaneCount_t             p_IOSurfaceGetPlaneCount;

static CFStringRef *p_kIOSurfaceWidth;
static CFStringRef *p_kIOSurfaceHeight;
static CFStringRef *p_kIOSurfacePixelFormat;
static CFStringRef *p_kIOSurfaceAllocSize;
static CFStringRef *p_kIOSurfaceBytesPerElement;
static CFStringRef *p_kIOSurfacePlaneInfo;
static CFStringRef *p_kIOSurfacePlaneWidth;
static CFStringRef *p_kIOSurfacePlaneHeight;
static CFStringRef *p_kIOSurfacePlaneBytesPerRow;
static CFStringRef *p_kIOSurfacePlaneBytesPerElement;
static CFStringRef *p_kIOSurfacePlaneOffset;
static CFStringRef *p_kIOSurfacePlaneSize;

#define RESOLVE(h, name) do { \
    p_##name = dlsym((h), #name); \
    if (!p_##name) { printf("[camtest] FAIL: dlsym(%s) failed\n", #name); return -1; } \
} while (0)

static int resolve_symbols(void) {
    void *hIO = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW | RTLD_GLOBAL);
    void *hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW | RTLD_GLOBAL);
    void *hIS = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW | RTLD_GLOBAL);
    if (!hIO || !hCF || !hIS) {
        printf("[camtest] FAIL: dlopen hIO=%p hCF=%p hIS=%p (%s)\n", hIO, hCF, hIS, dlerror());
        return -1;
    }
    RESOLVE(hIO, IOConnectCallAsyncMethod);
    RESOLVE(hIO, IONotificationPortCreate);
    RESOLVE(hIO, IONotificationPortGetMachPort);
    RESOLVE(hIO, IONotificationPortGetRunLoopSource);
    RESOLVE(hIO, IONotificationPortDestroy);

    RESOLVE(hCF, CFDictionaryCreateMutable);
    RESOLVE(hCF, CFDictionarySetValue);
    RESOLVE(hCF, CFArrayCreateMutable);
    RESOLVE(hCF, CFArrayAppendValue);
    RESOLVE(hCF, CFNumberCreate);
    RESOLVE(hCF, CFRunLoopGetCurrent);
    RESOLVE(hCF, CFRunLoopAddSource);
    RESOLVE(hCF, CFRunLoopRunInMode);
    RESOLVE(hCF, CFRunLoopStop);
    RESOLVE(hCF, kCFTypeDictionaryKeyCallBacks);
    RESOLVE(hCF, kCFTypeDictionaryValueCallBacks);
    RESOLVE(hCF, kCFTypeArrayCallBacks);
    RESOLVE(hCF, kCFRunLoopDefaultMode);

    RESOLVE(hIS, IOSurfaceCreate);
    RESOLVE(hIS, IOSurfaceGetID);
    RESOLVE(hIS, IOSurfaceLock);
    RESOLVE(hIS, IOSurfaceUnlock);
    RESOLVE(hIS, IOSurfaceGetBaseAddressOfPlane);
    RESOLVE(hIS, IOSurfaceGetBytesPerRowOfPlane);
    RESOLVE(hIS, IOSurfaceGetWidthOfPlane);
    RESOLVE(hIS, IOSurfaceGetHeightOfPlane);
    RESOLVE(hIS, IOSurfaceGetPlaneCount);
    RESOLVE(hIS, kIOSurfaceWidth);
    RESOLVE(hIS, kIOSurfaceHeight);
    RESOLVE(hIS, kIOSurfacePixelFormat);
    RESOLVE(hIS, kIOSurfaceAllocSize);
    RESOLVE(hIS, kIOSurfaceBytesPerElement);
    RESOLVE(hIS, kIOSurfacePlaneInfo);
    RESOLVE(hIS, kIOSurfacePlaneWidth);
    RESOLVE(hIS, kIOSurfacePlaneHeight);
    RESOLVE(hIS, kIOSurfacePlaneBytesPerRow);
    RESOLVE(hIS, kIOSurfacePlaneBytesPerElement);
    RESOLVE(hIS, kIOSurfacePlaneOffset);
    RESOLVE(hIS, kIOSurfacePlaneSize);
    return 0;
}

/* AppleH6CamInUserClient sel 5 (ISP_SendBuffers) 40-byte entry (verified kc_n69.raw 0xfffffff006acc820) */
struct __attribute__((packed)) H6ISPSendBufferArgs {
    uint64_t callback;   /* +0x00: async completion callback (u64) */
    uint64_t refcon;     /* +0x08: async refcon (u64) */
    uint32_t surfaceID;  /* +0x10: IOSurfaceID */
    uint32_t width;      /* +0x14: frame width */
    uint32_t height;     /* +0x18: frame height */
    uint32_t format;     /* +0x1c: H6ISPFrameFormat (1 = YCbCr420 biplanar) */
    uint32_t channel;    /* +0x20: channel (0 = rear) */
    uint32_t pad;        /* +0x24: 0 */
};

/* AppleH6CamInUserClient sel 9 (ISP_SendCommand) Start/StopCamera 12-byte command */
struct __attribute__((packed)) H6ISPCamCmd {
    uint32_t reserved;   /* +0x00: 0 */
    uint16_t opcode;     /* +0x04: 0x0100 = StartCamera, 0x0101 = StopCamera */
    uint16_t pad;        /* +0x06: 0 */
    uint32_t channel;    /* +0x08: channel (0 = rear) */
};

#define NUM_BUFS    16
#define FRAME_W     1280u
#define FRAME_H     720u
#define PIXFMT_420V 0x34323076u /* '420v' */
#define MODULE_PARAMS_SIZE 0x364u

struct FrameCtx {
    volatile int  got_frame;
    volatile int  callback_count;
    uint32_t      last_result;
    uint32_t      last_arg0;
    uint32_t      last_arg1;
    uint32_t      done_surf_idx;
    CFRunLoopRef  rl;
};

static struct FrameCtx g_ctx;

static void on_frame_done(void *refcon, kern_return_t result, void **args, uint32_t numArgs) {
    struct FrameCtx *ctx = (struct FrameCtx *)refcon;
    uint32_t a0 = (numArgs > 0 && args) ? (uint32_t)(uintptr_t)args[0] : 0;
    uint32_t a1 = (numArgs > 1 && args) ? (uint32_t)(uintptr_t)args[1] : 0;
    printf("[camtest] FRAME CALLBACK #%d: result=0x%08x numArgs=%u a0=0x%08x a1=0x%08x\n",
           ctx->callback_count + 1, (uint32_t)result, numArgs, a0, a1);
    ctx->callback_count++;
    ctx->last_result = (uint32_t)result;
    ctx->last_arg0 = a0;
    ctx->last_arg1 = a1;
    if (ctx->callback_count >= 15 && !ctx->got_frame) {
        ctx->got_frame = 1;
        if (ctx->rl) p_CFRunLoopStop(ctx->rl);
    }
}

static uint8_t *load_file_blob(const char *path, size_t *out_len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("[camtest] open('%s') failed\n", path);
        return NULL;
    }
    int64_t sz = lseek(fd, 0, SEEK_END);
    if (sz <= 0 || sz > (16 * 1024 * 1024)) {
        printf("[camtest] invalid file size %lld for '%s'\n", (long long)sz, path);
        close(fd);
        return NULL;
    }
    lseek(fd, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        printf("[camtest] malloc(%lld) failed\n", (long long)sz);
        close(fd);
        return NULL;
    }
    size_t got = 0;
    while (got < (size_t)sz) {
        long r = read(fd, buf + got, (size_t)sz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != (size_t)sz) {
        printf("[camtest] short read %u/%u for '%s'\n", (unsigned)got, (unsigned)sz, path);
        free(buf);
        return NULL;
    }
    *out_len = got;
    return buf;
}

static void dict_set_i32(CFMutableDictionaryRef d, CFStringRef k, int32_t v) {
    CFNumberRef n = p_CFNumberCreate(NULL, kCFNumberSInt32Type, &v);
    p_CFDictionarySetValue(d, k, n);
    CFRelease(n);
}

static IOSurfaceRef create_nv12_surface(uint32_t w, uint32_t h) {
    uint32_t y_bpr  = w;
    uint32_t y_sz   = y_bpr * h;
    uint32_t uv_w   = w / 2;
    uint32_t uv_h   = h / 2;
    uint32_t uv_bpr = w;
    uint32_t uv_sz  = uv_bpr * uv_h;
    uint32_t total  = y_sz + uv_sz;

    CFMutableDictionaryRef p0 = p_CFDictionaryCreateMutable(
        NULL, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    dict_set_i32(p0, *p_kIOSurfacePlaneWidth, (int32_t)w);
    dict_set_i32(p0, *p_kIOSurfacePlaneHeight, (int32_t)h);
    dict_set_i32(p0, *p_kIOSurfacePlaneBytesPerRow, (int32_t)y_bpr);
    dict_set_i32(p0, *p_kIOSurfacePlaneBytesPerElement, 1);
    dict_set_i32(p0, *p_kIOSurfacePlaneOffset, 0);
    dict_set_i32(p0, *p_kIOSurfacePlaneSize, (int32_t)y_sz);

    CFMutableDictionaryRef p1 = p_CFDictionaryCreateMutable(
        NULL, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    dict_set_i32(p1, *p_kIOSurfacePlaneWidth, (int32_t)uv_w);
    dict_set_i32(p1, *p_kIOSurfacePlaneHeight, (int32_t)uv_h);
    dict_set_i32(p1, *p_kIOSurfacePlaneBytesPerRow, (int32_t)uv_bpr);
    dict_set_i32(p1, *p_kIOSurfacePlaneBytesPerElement, 2);
    dict_set_i32(p1, *p_kIOSurfacePlaneOffset, (int32_t)y_sz);
    dict_set_i32(p1, *p_kIOSurfacePlaneSize, (int32_t)uv_sz);

    CFMutableArrayRef planes = p_CFArrayCreateMutable(NULL, 2, p_kCFTypeArrayCallBacks);
    p_CFArrayAppendValue(planes, p0);
    p_CFArrayAppendValue(planes, p1);

    CFMutableDictionaryRef props = p_CFDictionaryCreateMutable(
        NULL, 0, p_kCFTypeDictionaryKeyCallBacks, p_kCFTypeDictionaryValueCallBacks);
    dict_set_i32(props, *p_kIOSurfaceWidth, (int32_t)w);
    dict_set_i32(props, *p_kIOSurfaceHeight, (int32_t)h);
    dict_set_i32(props, *p_kIOSurfacePixelFormat, (int32_t)PIXFMT_420V);
    dict_set_i32(props, *p_kIOSurfaceAllocSize, (int32_t)total);
    p_CFDictionarySetValue(props, *p_kIOSurfacePlaneInfo, planes);

    IOSurfaceRef surf = p_IOSurfaceCreate(props);
    CFRelease(p0);
    CFRelease(p1);
    CFRelease(planes);
    CFRelease(props);
    return surf;
}

static const char *pick_imx247_setfile(uint16_t mod_id, uint32_t sf_variant, size_t *out_exact_len) {
    /* H6ISPSetfileSelector: vendor_nibble = mod_id >> 4, sf_variant = *(u32*)(mod_params + 0x35c) */
    uint8_t vendor = (uint8_t)(mod_id >> 4);
    if (sf_variant == 2) {
        if (vendor == 3) { *out_exact_len = 0x3fa8; return "IMX247_setfile_9613_03XX.bin"; }
        *out_exact_len = 0x4050;
        return "IMX247_setfile_9611_03XX.bin";
    }
    if (vendor == 2) { *out_exact_len = 0x9e24; return "IMX247_setfile_9612_01XX.bin"; }
    if (vendor == 3) { *out_exact_len = 0x9db4; return "IMX247_setfile_9613_01XX.bin"; }
    *out_exact_len = 0x9f3c;
    return "IMX247_setfile_9611_01XX.bin";
}

static kern_return_t isp_send_cmd(io_connect_t conn, const void *cmd, size_t len, const char *name) {
    uint64_t s_in[4] = { (uint64_t)(uintptr_t)cmd, (uint64_t)len, 0, 0xffffffffULL };
    kern_return_t kr = IOConnectCallScalarMethod(conn, 9, s_in, 4, NULL, NULL);
    printf("[camtest] sel 9 (%s, %u B): kr=0x%08x\n", name, (unsigned)len, (uint32_t)kr);
    return kr;
}

int main(int argc, char **argv) {
    const char *asset_dir = (argc > 1 && argv[1][0]) ? argv[1] : "/private/var/tmp/camtest";
    const char *sf_override = (argc > 2 && argv[2][0]) ? argv[2] : NULL;
    char pathbuf[512];

    printf("[camtest] === SkeuSE Camera Milestone 1 (armv7s, AppleH6CamIn) ===\n");
    printf("[camtest] asset_dir=%s\n", asset_dir);

    if (resolve_symbols() != 0) return 1;

    /* Step 1: Open AppleH6CamIn */
    io_service_t svc = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleH6CamIn"));
    if (!svc) {
        printf("[camtest] FAIL: AppleH6CamIn service not found in IORegistry\n");
        return 1;
    }
    io_connect_t conn = 0;
    kern_return_t kr = IOServiceOpen(svc, mach_task_self_, 0, &conn);
    IOObjectRelease(svc);
    if (kr != 0 || !conn) {
        printf("[camtest] FAIL: IOServiceOpen(AppleH6CamIn) kr=0x%08x\n", (uint32_t)kr);
        return 1;
    }
    printf("[camtest] IOServiceOpen OK (conn=0x%x)\n", conn);

    uint64_t s_in[4], s_out[2];
    uint32_t s_out_cnt;

    /* sel 0: Open(0) */
    s_in[0] = 0;
    kr = IOConnectCallScalarMethod(conn, 0, s_in, 1, NULL, NULL);
    printf("[camtest] sel 0 (Open): kr=0x%08x\n", (uint32_t)kr);
    if (kr != 0) goto cleanup_close_svc;

    /* sel 37: ISP_GetVersion, sel 38: ISP_GetNumChannels, sel 4: IsPowered */
    s_out_cnt = 1; s_out[0] = 0;
    kr = IOConnectCallScalarMethod(conn, 37, NULL, 0, s_out, &s_out_cnt);
    printf("[camtest] sel 37 (ISP_GetVersion): kr=0x%08x ver=%llu\n", (uint32_t)kr, s_out[0]);

    s_out_cnt = 1; s_out[0] = 0;
    kr = IOConnectCallScalarMethod(conn, 38, NULL, 0, s_out, &s_out_cnt);
    printf("[camtest] sel 38 (ISP_GetNumChannels): kr=0x%08x numCh=%llu\n", (uint32_t)kr, s_out[0]);

    s_out_cnt = 1; s_out[0] = 0;
    kr = IOConnectCallScalarMethod(conn, 4, NULL, 0, s_out, &s_out_cnt);
    printf("[camtest] sel 4 (IsPowered initial): kr=0x%08x powered=%llu\n", (uint32_t)kr, s_out[0]);

    /* Step 2: PowerOnCamera (sel 10) + LoadFirmware (sel 6) if needed */
    kr = IOConnectCallScalarMethod(conn, 10, NULL, 0, NULL, NULL);
    printf("[camtest] sel 10 (ISP_PowerOnCamera #1): kr=0x%08x\n", (uint32_t)kr);

    s_out_cnt = 1; s_out[0] = 0;
    IOConnectCallScalarMethod(conn, 4, NULL, 0, s_out, &s_out_cnt);
    if (kr != 0 || s_out[0] == 0) {
        snprintf(pathbuf, sizeof(pathbuf), "%s/adc-poseidon.bin", asset_dir);
        size_t fw_len = 0;
        uint8_t *fw_buf = load_file_blob(pathbuf, &fw_len);
        if (!fw_buf) goto cleanup_close;
        printf("[camtest] loaded %s (%u bytes @ %p)\n", pathbuf, (unsigned)fw_len, fw_buf);

        s_in[0] = (uint64_t)(uintptr_t)fw_buf;
        s_in[1] = (uint64_t)fw_len;
        s_in[2] = 0;
        kr = IOConnectCallScalarMethod(conn, 6, s_in, 3, NULL, NULL);
        printf("[camtest] sel 6 (ISP_LoadFirmware): kr=0x%08x\n", (uint32_t)kr);
        free(fw_buf);
        if (kr != 0) goto cleanup_close;

        kr = IOConnectCallScalarMethod(conn, 10, NULL, 0, NULL, NULL);
        printf("[camtest] sel 10 (ISP_PowerOnCamera #2): kr=0x%08x\n", (uint32_t)kr);
        if (kr != 0) goto cleanup_close;
    }

    extern int usleep(unsigned int);
    for (int wait_i = 0; wait_i < 30; wait_i++) {
        s_out_cnt = 1; s_out[0] = 0;
        kr = IOConnectCallScalarMethod(conn, 4, NULL, 0, s_out, &s_out_cnt);
        if (s_out[0] != 0) break;
        usleep(100000);
    }
    printf("[camtest] sel 4 (IsPowered after boot): kr=0x%08x powered=%llu\n", (uint32_t)kr, s_out[0]);
    if (s_out[0] == 0) {
        printf("[camtest] WARN: IsPowered still 0 after 3s, continuing to GetModuleParams/LoadSetfile\n");
    }

    /* Step 3: ISP_GetModuleParams (sel 13, 0x364 B) for channel 0 (rear) */
    uint8_t mod_params[MODULE_PARAMS_SIZE];
    memset(mod_params, 0, sizeof(mod_params));
    size_t mp_len = sizeof(mod_params);
    s_in[0] = 0; /* channel 0 = rear */
    kr = IOConnectCallMethod(conn, 13, s_in, 1, NULL, 0, NULL, NULL, mod_params, &mp_len);
    printf("[camtest] sel 13 (ISP_GetModuleParams ch=0): kr=0x%08x outLen=0x%x\n",
           (uint32_t)kr, (unsigned)mp_len);

    uint32_t mp_w1 = 0, sf_variant = 0;
    uint16_t sensor_id = 0, mod_rev = 0, mod_id = 0, mp_358 = 0;
    if (kr == 0 && mp_len >= 0x360) {
        memcpy(&mp_w1, mod_params + 4, 4);
        memcpy(&mod_rev, mod_params + 8, 2);
        memcpy(&mod_id, mod_params + 10, 2);
        memcpy(&mp_358, mod_params + 0x358, 2);
        memcpy(&sf_variant, mod_params + 0x35c, 4);
        sensor_id = (uint16_t)(mp_w1 >> 16);
        printf("[camtest] ModuleParams: sensorID=0x%04x valid=0x%02x modID=0x%04x(v=%u) modRev=0x%04x mp358=0x%04x sfVar=%u\n",
               sensor_id, mp_w1 & 0xff, mod_id, (unsigned)(mod_id >> 4), mod_rev, mp_358, sf_variant);
    }

    /* Step 4: Load matching IMX247 setfile (sel 7) with exact unpadded size */
    size_t sf_exact_len = 0;
    const char *sf_name = sf_override ? sf_override : pick_imx247_setfile(mod_id, sf_variant, &sf_exact_len);
    snprintf(pathbuf, sizeof(pathbuf), "%s/%s", asset_dir, sf_name);
    size_t sf_len = 0;
    uint8_t *sf_buf = load_file_blob(pathbuf, &sf_len);
    if (!sf_buf) goto cleanup_poweroff;
    if (sf_exact_len > 0 && sf_exact_len <= sf_len) sf_len = sf_exact_len;
    printf("[camtest] loaded setfile %s (%u bytes)\n", pathbuf, (unsigned)sf_len);

    s_in[0] = (uint64_t)(uintptr_t)sf_buf;
    s_in[1] = (uint64_t)sf_len;
    s_in[2] = 0; /* channel 0 */
    kr = IOConnectCallScalarMethod(conn, 7, s_in, 3, NULL, NULL);
    printf("[camtest] sel 7 (ISP_LoadSetfile ch=0): kr=0x%08x\n", (uint32_t)kr);
    free(sf_buf);
    if (kr != 0) goto cleanup_poweroff;

    /* Step 4b: Enable rear sensor power (sel 21: ISP_EnableSensorPower) */
    s_in[0] = 0; /* channel 0 = rear */
    s_in[1] = 1; /* enable = true */
    s_in[2] = 0; /* arg3 = false */
    kr = IOConnectCallScalarMethod(conn, 21, s_in, 3, NULL, NULL);
    printf("[camtest] sel 21 (ISP_EnableSensorPower ch=0 on): kr=0x%08x\n", (uint32_t)kr);
    if (kr != 0) goto cleanup_poweroff;

    /* Step 4c: SetCameraConfig for IMX247 preset #13 (1280x720 NV12, cfgIdx=5, FES 1408x792) */
    {
        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, cfgIdx; } c107 = {0, 0x0107, 0, 0, 5};
        if (isp_send_cmd(conn, &c107, sizeof(c107), "SelectSensorCfg 0x0107") != 0) goto cleanup_sensor_off;

        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, w, h; } c901 = {0, 0x0901, 0, 0, 1408, 792};
        if (isp_send_cmd(conn, &c901, sizeof(c901), "SetFESOutSize 0x0901") != 0) goto cleanup_sensor_off;

        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, x, y, w, h; } c900 = {0, 0x0900, 0, 0, 0, 0, 2048, 1152};
        if (isp_send_cmd(conn, &c900, sizeof(c900), "SetFESCrop 0x0900") != 0) goto cleanup_sensor_off;

        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, x, y, w, h; } c801 = {0, 0x0801, 0, 0, 0, 0, 1408, 792};
        if (isp_send_cmd(conn, &c801, sizeof(c801), "SetScalerCrop 0x0801") != 0) goto cleanup_sensor_off;

        uint32_t stride = (FRAME_W + 63u) & ~63u;
        struct __attribute__((packed)) {
            uint32_t r; uint16_t op, pad; uint32_t ch, w, h, colorRange, outFmt, s0, s1, r2, arg7;
        } cb01 = {0, 0x0b01, 0, 0, FRAME_W, FRAME_H, 0, 0, stride, stride, 0, 0};
        if (isp_send_cmd(conn, &cb01, sizeof(cb01), "SetOutputFormat 0x0b01") != 0) goto cleanup_sensor_off;

        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, en; } c10e = {0, 0x010e, 0, 0, 1};
        if (isp_send_cmd(conn, &c10e, sizeof(c10e), "EnableOutput 0x010e") != 0) goto cleanup_sensor_off;

        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch; } c10f = {0, 0x010f, 0, 0};
        if (isp_send_cmd(conn, &c10f, sizeof(c10f), "CommitConfig 0x010f") != 0) goto cleanup_sensor_off;
    }

    /* Step 4d: Query sCIspCameraConfig (sel 31) to get poolID */
    uint8_t cfg_info[0x74];
    memset(cfg_info, 0, sizeof(cfg_info));
    size_t cfg_info_len = sizeof(cfg_info);
    s_in[0] = 0; /* ch = 0 */
    s_in[1] = 5; /* cfgIdx = 5 */
    kr = IOConnectCallMethod(conn, 31, s_in, 2, NULL, 0, NULL, NULL, cfg_info, &cfg_info_len);
    uint32_t pool_id = 0;
    if (kr == 0 && cfg_info_len >= 0x14) {
        memcpy(&pool_id, cfg_info + 0x10, 4);
    }
    printf("[camtest] sel 31 (ISP_GetSensorConfigInfo ch=0 cfg=5): kr=0x%08x len=0x%x poolID=%u\n",
           (uint32_t)kr, (unsigned)cfg_info_len, pool_id);

    /* Step 5: Allocate 4 NV12 1280x720 IOSurfaces and queue via async sel 5 */
    IOSurfaceRef surfs[NUM_BUFS];
    struct H6ISPSendBufferArgs bufs[NUM_BUFS];
    memset(surfs, 0, sizeof(surfs));
    memset(bufs, 0, sizeof(bufs));

    for (int i = 0; i < NUM_BUFS; i++) {
        surfs[i] = create_nv12_surface(FRAME_W, FRAME_H);
        if (!surfs[i]) {
            printf("[camtest] FAIL: IOSurfaceCreate[%d] returned NULL\n", i);
            goto cleanup_surfs;
        }
        uint32_t sid = p_IOSurfaceGetID(surfs[i]);
        if (i == 0) {
            printf("[camtest] IOSurface[0]: id=%u planes=%u p0=%ux%u(bpr=%u) p1=%ux%u(bpr=%u)\n",
                   sid, (unsigned)p_IOSurfaceGetPlaneCount(surfs[i]),
                   (unsigned)p_IOSurfaceGetWidthOfPlane(surfs[i], 0),
                   (unsigned)p_IOSurfaceGetHeightOfPlane(surfs[i], 0),
                   (unsigned)p_IOSurfaceGetBytesPerRowOfPlane(surfs[i], 0),
                   (unsigned)p_IOSurfaceGetWidthOfPlane(surfs[i], 1),
                   (unsigned)p_IOSurfaceGetHeightOfPlane(surfs[i], 1),
                   (unsigned)p_IOSurfaceGetBytesPerRowOfPlane(surfs[i], 1));
        }
        /* Pre-zero surface so non-zero bytes prove real ISP DMA */
        p_IOSurfaceLock(surfs[i], 0, NULL);
        void *ybase = p_IOSurfaceGetBaseAddressOfPlane(surfs[i], 0);
        void *uvbase = p_IOSurfaceGetBaseAddressOfPlane(surfs[i], 1);
        if (ybase)  memset(ybase,  0, FRAME_W * FRAME_H);
        if (uvbase) memset(uvbase, 0, FRAME_W * (FRAME_H / 2));
        p_IOSurfaceUnlock(surfs[i], 0, NULL);

        bufs[i].callback  = (uint64_t)(uintptr_t)on_frame_done;
        bufs[i].refcon    = (uint64_t)(uintptr_t)&g_ctx;
        bufs[i].surfaceID = sid;
        bufs[i].width     = FRAME_W;
        bufs[i].height    = FRAME_H;
        bufs[i].format    = 0; /* 0 = NV12 biplanar 4:2:0 */
        bufs[i].channel   = pool_id;
        bufs[i].pad       = 0;
    }

    IONotificationPortRef np = p_IONotificationPortCreate(kIOMasterPortDefault);
    mach_port_t wake_port = p_IONotificationPortGetMachPort(np);
    CFRunLoopRef rl = p_CFRunLoopGetCurrent();
    CFRunLoopSourceRef rl_src = p_IONotificationPortGetRunLoopSource(np);
    p_CFRunLoopAddSource(rl, rl_src, *p_kCFRunLoopDefaultMode);

    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.rl = rl;

    uint64_t async_ref[8];
    memset(async_ref, 0, sizeof(async_ref));
    kr = p_IOConnectCallAsyncMethod(conn, 5, wake_port, async_ref, 8,
                                    NULL, 0, bufs, sizeof(bufs),
                                    NULL, NULL, NULL, NULL);
    printf("[camtest] sel 5 (ISP_SendBuffers x%d, %u B): kr=0x%08x\n",
           NUM_BUFS, (unsigned)sizeof(bufs), (uint32_t)kr);
    if (kr != 0) {
        p_IONotificationPortDestroy(np);
        goto cleanup_surfs;
    }

    /* Step 6: StartCamera (sel 9, opcode 0x0100) */
    struct H6ISPCamCmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode  = 0x0100; /* StartCamera */
    cmd.channel = 0;
    s_in[0] = (uint64_t)(uintptr_t)&cmd;
    s_in[1] = sizeof(cmd);
    s_in[2] = 0;
    s_in[3] = 0xffffffffULL;
    kr = IOConnectCallScalarMethod(conn, 9, s_in, 4, NULL, NULL);
    printf("[camtest] sel 9 (StartCamera ch=0): kr=0x%08x\n", (uint32_t)kr);
    if (kr == 0) {
        /* Enable hardware AE (0x0200), AWB (0x0300), and Continuous AF (0x840f) */
        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch; } c200 = {0, 0x0200, 0, 0};
        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch; } c300 = {0, 0x0300, 0, 0};
        struct __attribute__((packed)) { uint32_t r; uint16_t op, pad; uint32_t ch, mode; } c840f = {0, 0x840f, 0, 0, 1};
        isp_send_cmd(conn, &c200, sizeof(c200), "EnableAE 0x0200");
        isp_send_cmd(conn, &c300, sizeof(c300), "EnableAWB 0x0300");
        isp_send_cmd(conn, &c840f, sizeof(c840f), "EnableCAF 0x840f");
        printf("[camtest] waiting up to 3.0s for 15 frames (AE/AWB warmup)...\n");
        p_CFRunLoopRunInMode(*p_kCFRunLoopDefaultMode, 3.0, false);
        printf("[camtest] wait done: got_frame=%d callbacks=%d\n",
               g_ctx.got_frame, g_ctx.callback_count);
    }

    /* Step 7: Inspect surfaces for luma stats & save frame0 */
    int dump_idx = 0;
    for (int i = 0; i < NUM_BUFS; i++) {
        p_IOSurfaceLock(surfs[i], 1 /* kIOSurfaceLockReadOnly */, NULL);
        const uint8_t *y = (const uint8_t *)p_IOSurfaceGetBaseAddressOfPlane(surfs[i], 0);
        size_t y_bpr = p_IOSurfaceGetBytesPerRowOfPlane(surfs[i], 0);
        uint32_t minv = 255, maxv = 0, nz = 0;
        uint32_t sum = 0;
        if (y && y_bpr >= FRAME_W) {
            for (uint32_t r = 0; r < FRAME_H; r++) {
                const uint8_t *row = y + r * y_bpr;
                for (uint32_t c = 0; c < FRAME_W; c++) {
                    uint8_t v = row[c];
                    if (v < minv) minv = v;
                    if (v > maxv) maxv = v;
                    if (v != 0) nz++;
                    sum += v;
                }
            }
        }
        p_IOSurfaceUnlock(surfs[i], 1, NULL);
        uint32_t avg = (uint32_t)(sum / (FRAME_W * FRAME_H));
        printf("[camtest] surf[%d] (id=%u): Y min=%u max=%u avg=%u nonzero=%u/%u\n",
               i, p_IOSurfaceGetID(surfs[i]), minv, maxv, avg, nz, FRAME_W * FRAME_H);
        if (nz > 0) dump_idx = i;
    }

    /* Dump frame0_1280x720.nv12 */
    const char *out_path = "/private/var/tmp/frame0_1280x720.nv12";
    int ofd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (ofd >= 0) {
        p_IOSurfaceLock(surfs[dump_idx], 1, NULL);
        const uint8_t *y  = (const uint8_t *)p_IOSurfaceGetBaseAddressOfPlane(surfs[dump_idx], 0);
        const uint8_t *uv = (const uint8_t *)p_IOSurfaceGetBaseAddressOfPlane(surfs[dump_idx], 1);
        size_t y_bpr  = p_IOSurfaceGetBytesPerRowOfPlane(surfs[dump_idx], 0);
        size_t uv_bpr = p_IOSurfaceGetBytesPerRowOfPlane(surfs[dump_idx], 1);
        size_t written = 0;
        if (y) {
            for (uint32_t r = 0; r < FRAME_H; r++)
                written += (size_t)write(ofd, y + r * y_bpr, FRAME_W);
        }
        if (uv) {
            for (uint32_t r = 0; r < FRAME_H / 2; r++)
                written += (size_t)write(ofd, uv + r * uv_bpr, FRAME_W);
        }
        p_IOSurfaceUnlock(surfs[dump_idx], 1, NULL);
        close(ofd);
        printf("[camtest] dumped surf[%d] -> %s (%u bytes)\n", dump_idx, out_path, (unsigned)written);
    } else {
        printf("[camtest] WARN: could not open %s for writing\n", out_path);
    }

    /* StopCamera (sel 9, opcode 0x0101) */
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode  = 0x0101; /* StopCamera */
    cmd.channel = 0;
    s_in[0] = (uint64_t)(uintptr_t)&cmd;
    s_in[1] = sizeof(cmd);
    s_in[2] = 0;
    s_in[3] = 3;
    kr = IOConnectCallScalarMethod(conn, 9, s_in, 4, NULL, NULL);
    printf("[camtest] sel 9 (StopCamera ch=0): kr=0x%08x\n", (uint32_t)kr);

    p_IONotificationPortDestroy(np);

cleanup_surfs:
    for (int i = 0; i < NUM_BUFS; i++) {
        if (surfs[i]) CFRelease(surfs[i]);
    }
cleanup_sensor_off:
    s_in[0] = 0; s_in[1] = 0; s_in[2] = 0;
    kr = IOConnectCallScalarMethod(conn, 21, s_in, 3, NULL, NULL);
    printf("[camtest] sel 21 (ISP_EnableSensorPower ch=0 off): kr=0x%08x\n", (uint32_t)kr);
cleanup_poweroff:
    kr = IOConnectCallScalarMethod(conn, 11, NULL, 0, NULL, NULL);
    printf("[camtest] sel 11 (ISP_PowerOffCamera): kr=0x%08x\n", (uint32_t)kr);
cleanup_close:
    kr = IOConnectCallScalarMethod(conn, 1, NULL, 0, NULL, NULL);
    printf("[camtest] sel 1 (Close): kr=0x%08x\n", (uint32_t)kr);
cleanup_close_svc:
    IOServiceClose(conn);
    printf("[camtest] done (got_frame=%d)\n", g_ctx.got_frame);
    return g_ctx.got_frame ? 0 : 2;
}
