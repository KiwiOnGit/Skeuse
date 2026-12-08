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

/* skeuse_gputest.c — SkeuSE Milestone 1 Native Apple A9 GPU Bring-Up Test (armv7s)
 * Stage A: Raw IOAccelerat10 + AGXAcceleratorG5P_C0 kernel handshake */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "skeuse_log.h"

/* libSystem / dlfcn */
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *symbol);
extern char *dlerror(void);
#define RTLD_NOW 2
#define RTLD_GLOBAL 8

/* IOKit */
typedef uint32_t mach_port_t;
typedef uint32_t io_object_t;
typedef uint32_t io_service_t;
typedef uint32_t io_registry_entry_t;
typedef int32_t  kern_return_t;
extern mach_port_t kIOMasterPortDefault;
extern void *IOServiceMatching(const char *name);
extern io_service_t IOServiceGetMatchingService(mach_port_t masterPort, void *matching);
extern void *IORegistryEntryCreateCFProperty(io_registry_entry_t entry, void *key, void *allocator, uint32_t options);
extern kern_return_t IOObjectRelease(io_object_t object);

/* CoreFoundation */
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFAllocatorRef;
typedef const void *CFDictionaryRef;
extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, uint32_t encoding);
extern bool CFStringGetCString(CFStringRef str, char *buf, long bufSize, uint32_t encoding);
extern void CFRelease(CFTypeRef cf);
#define kCFStringEncodingUTF8 0x08000100

/* Objective-C runtime (loaded via dlsym to keep stub tbds minimal) */
typedef void *id;
typedef void *SEL;
typedef void *Class;

typedef struct {
    double red;
    double green;
    double blue;
    double alpha;
} MTLClearColor;

typedef struct {
    uint32_t location;
    uint32_t length;
} NSRange32;

static id (*p_objc_getClass)(const char *);
static SEL (*p_sel_registerName)(const char *);
static void *p_objc_msgSend;

static inline id msg0(id o, const char *s) {
    return ((id (*)(id, SEL))p_objc_msgSend)(o, p_sel_registerName(s));
}
static inline id msg1_p(id o, const char *s, void *a) {
    return ((id (*)(id, SEL, void *))p_objc_msgSend)(o, p_sel_registerName(s), a);
}
static inline id msg1_u(id o, const char *s, uint32_t a) {
    return ((id (*)(id, SEL, uint32_t))p_objc_msgSend)(o, p_sel_registerName(s), a);
}
static inline uint32_t msg0_u(id o, const char *s) {
    return ((uint32_t (*)(id, SEL))p_objc_msgSend)(o, p_sel_registerName(s));
}
static inline void msg0_v(id o, const char *s) {
    ((void (*)(id, SEL))p_objc_msgSend)(o, p_sel_registerName(s));
}
static inline void msg1_v_p(id o, const char *s, void *a) {
    ((void (*)(id, SEL, void *))p_objc_msgSend)(o, p_sel_registerName(s), a);
}
static inline void msg1_v_u(id o, const char *s, uint32_t a) {
    ((void (*)(id, SEL, uint32_t))p_objc_msgSend)(o, p_sel_registerName(s), a);
}
static inline const char *nsstr_utf8(id ns) {
    if (!ns) return "(nil)";
    const char *c = ((const char *(*)(id, SEL))p_objc_msgSend)(ns, p_sel_registerName("UTF8String"));
    return c ? c : "(null)";
}

/* Stage A: Raw IOAccelerat10 + AGXAcceleratorG5P_C0 handshake */
static int run_stage_a(void) {
    printf("\n=== [Stage A] Raw IOAccelerat10 + AGXAcceleratorG5P_C0 Handshake ===\n");
    void *ioa = dlopen("/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10", RTLD_NOW | RTLD_GLOBAL);
    if (!ioa) {
        printf("[Stage A] FAIL: dlopen(IOAccelerat10) failed: %s\n", dlerror() ?: "unknown");
        return -1;
    }
    printf("[Stage A] OK: dlopen(IOAccelerat10) = %p\n", ioa);

    io_service_t svc = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOAcceleratorES"));
    if (!svc) {
        printf("[Stage A] FAIL: IOServiceMatching(IOAcceleratorES) returned 0\n");
        return -1;
    }
    printf("[Stage A] OK: IOAcceleratorES service = 0x%x\n", svc);

    CFStringRef kPlugin = CFStringCreateWithCString(NULL, "MetalPluginName", kCFStringEncodingUTF8);
    CFStringRef vPlugin = (CFStringRef)IORegistryEntryCreateCFProperty(svc, (void *)kPlugin, NULL, 0);
    if (vPlugin) {
        char buf[128] = {0};
        CFStringGetCString(vPlugin, buf, sizeof(buf), kCFStringEncodingUTF8);
        printf("[Stage A] OK: MetalPluginName = %s\n", buf);
        CFRelease(vPlugin);
    }
    CFRelease(kPlugin);

    void *(*fn_dev_create)(io_service_t) = dlsym(ioa, "IOAccelDeviceCreate");
    int   (*fn_dev_name)(void *, char *, size_t) = dlsym(ioa, "IOAccelDeviceGetName");
    int   (*fn_dev_shmem)(void *, uint64_t *) = dlsym(ioa, "IOAccelDeviceGetSharedMemorySize");
    void  (*fn_dev_rel)(void *) = dlsym(ioa, "IOAccelDeviceRelease");
    void *(*fn_shared_create)(void *) = dlsym(ioa, "IOAccelSharedCreate");
    void  (*fn_shared_rel)(void *) = dlsym(ioa, "IOAccelSharedRelease");
    void *(*fn_cq_create)(void *) = dlsym(ioa, "IOAccelCommandQueueCreate");
    void  (*fn_cq_rel)(void *) = dlsym(ioa, "IOAccelCommandQueueRelease");

    if (!fn_dev_create || !fn_shared_create || !fn_cq_create) {
        printf("[Stage A] FAIL: missing IOAccel* symbols (%p %p %p)\n", fn_dev_create, fn_shared_create, fn_cq_create);
        IOObjectRelease(svc);
        return -1;
    }

    void *dev = fn_dev_create(svc);
    if (!dev) {
        printf("[Stage A] FAIL: IOAccelDeviceCreate returned NULL\n");
        IOObjectRelease(svc);
        return -1;
    }
    char dname[128] = {0};
    if (fn_dev_name) fn_dev_name(dev, dname, sizeof(dname));
    uint64_t shmem = 0;
    if (fn_dev_shmem) fn_dev_shmem(dev, &shmem);
    printf("[Stage A] OK: IOAccelDeviceCreate = %p name='%s' sharedMem=%llu MB\n",
           dev, dname, (unsigned long long)(shmem / (1024ULL * 1024ULL)));

    void *shared = fn_shared_create(dev);
    if (!shared) {
        printf("[Stage A] WARN: IOAccelSharedCreate returned NULL\n");
    } else {
        printf("[Stage A] OK: IOAccelSharedCreate = %p (AGXSharedUserClient open!)\n", shared);
    }

    void *cq = shared ? fn_cq_create(shared) : NULL;
    if (!cq) {
        printf("[Stage A] WARN: IOAccelCommandQueueCreate(shared) returned NULL\n");
    } else {
        printf("[Stage A] OK: IOAccelCommandQueueCreate = %p (IOAccelCommandQueue2 open!)\n", cq);
        if (fn_cq_rel) fn_cq_rel(cq);
    }

    if (shared && fn_shared_rel) fn_shared_rel(shared);
    if (fn_dev_rel) fn_dev_rel(dev);
    IOObjectRelease(svc);
    printf("[Stage A] PASS!\n");
    return 0;
}

/* Stage B & C: Metal A9 Hardware Clear + Blit + Compiler Probe */
static int run_stage_bc(void) {
    printf("\n=== [Stage B] Metal A9 Hardware Clear into IOSurface + Blit ===\n");

    void *objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_NOW | RTLD_GLOBAL);
    void *cf   = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW | RTLD_GLOBAL);
    void *ios  = dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", RTLD_NOW | RTLD_GLOBAL);
    void *mtl  = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_NOW | RTLD_GLOBAL);
    if (!mtl) {
        printf("[Stage B] FAIL: dlopen(Metal) failed: %s\n", dlerror() ?: "unknown");
        return -1;
    }
    printf("[Stage B] OK: dlopen(Metal) = %p\n", mtl);

    p_objc_getClass = dlsym(objc, "objc_getClass");
    p_sel_registerName = dlsym(objc, "sel_registerName");
    p_objc_msgSend = dlsym(objc, "objc_msgSend");

    /* Autorelease pool */
    id pool = msg0(msg0(p_objc_getClass("NSAutoreleasePool"), "alloc"), "init");

    id (*fn_create_dev)(void) = dlsym(mtl, "MTLCreateSystemDefaultDevice");
    if (!fn_create_dev) {
        printf("[Stage B] FAIL: dlsym(MTLCreateSystemDefaultDevice) failed\n");
        return -1;
    }

    id dev = fn_create_dev();
    if (!dev) {
        printf("[Stage B] FAIL: MTLCreateSystemDefaultDevice() returned nil\n");
        return -1;
    }
    printf("[Stage B] OK: MTLCreateSystemDefaultDevice() = %p name='%s'\n", dev, nsstr_utf8(msg0(dev, "name")));

    id queue = msg0(dev, "newCommandQueue");
    if (!queue) {
        printf("[Stage B] FAIL: [dev newCommandQueue] returned nil\n");
        return -1;
    }
    printf("[Stage B] OK: [dev newCommandQueue] = %p\n", queue);

    /* --- Stage B1: MTLBlitCommandEncoder fillBuffer:range:value: (pure GPU DMA) --- */
    id mtlBuf = ((id (*)(id, SEL, uint32_t, uint32_t))p_objc_msgSend)(
        dev, p_sel_registerName("newBufferWithLength:options:"), 4096, 0);
    if (mtlBuf) {
        uint32_t *ptr = (uint32_t *)msg0(mtlBuf, "contents");
        for (int i = 0; i < 1024; i++) ptr[i] = 0x11223344;
        id cb = msg0(queue, "commandBuffer");
        id blit = msg0(cb, "blitCommandEncoder");
        NSRange32 rng = {0, 4096};
        ((void (*)(id, SEL, id, NSRange32, uint8_t))p_objc_msgSend)(
            blit, p_sel_registerName("fillBuffer:range:value:"), mtlBuf, rng, 0x5A);
        msg0_v(blit, "endEncoding");
        msg0_v(cb, "commit");
        msg0_v(cb, "waitUntilCompleted");
        uint32_t st = msg0_u(cb, "status");
        id err = msg0(cb, "error");
        printf("[Stage B1 Blit] status=%u err=%s ptr[0]=0x%08x ptr[511]=0x%08x (expect 0x5a5a5a5a)\n",
               st, err ? nsstr_utf8(msg0(err, "description")) : "nil", ptr[0], ptr[511]);
    } else {
        printf("[Stage B1 Blit] WARN: newBufferWithLength returned nil\n");
    }

    /* --- Stage B2: 64x64 BGRA8888 IOSurface + MTLLoadActionClear --- */
    void *(*fn_cfnum)(void *, int, const void *) = dlsym(cf, "CFNumberCreate");
    void *(*fn_cfdict)(void *, const void **, const void **, long, const void *, const void *) = dlsym(cf, "CFDictionaryCreate");
    void *kcb = dlsym(cf, "kCFTypeDictionaryKeyCallBacks");
    void *vcb = dlsym(cf, "kCFTypeDictionaryValueCallBacks");

    void *(*fn_surf_create)(void *) = dlsym(ios, "IOSurfaceCreate");
    uint32_t (*fn_surf_id)(void *) = dlsym(ios, "IOSurfaceGetID");
    int (*fn_surf_lock)(void *, uint32_t, uint32_t *) = dlsym(ios, "IOSurfaceLock");
    int (*fn_surf_unlock)(void *, uint32_t, uint32_t *) = dlsym(ios, "IOSurfaceUnlock");
    void *(*fn_surf_base)(void *) = dlsym(ios, "IOSurfaceGetBaseAddress");
    size_t (*fn_surf_bpr)(void *) = dlsym(ios, "IOSurfaceGetBytesPerRow");

    CFTypeRef *pkW   = dlsym(ios, "kIOSurfaceWidth");
    CFTypeRef *pkH   = dlsym(ios, "kIOSurfaceHeight");
    CFTypeRef *pkBPE = dlsym(ios, "kIOSurfaceBytesPerElement");
    CFTypeRef *pkFmt = dlsym(ios, "kIOSurfacePixelFormat");
    CFTypeRef *pkBPR = dlsym(ios, "kIOSurfaceBytesPerRow");
    CFTypeRef *pkSz  = dlsym(ios, "kIOSurfaceAllocSize");

    int32_t w = 64, h = 64, bpe = 4, bpr = 256, sz = 64 * 256;
    int32_t fmt = 0x42475241; /* 'BGRA' */
    const void *keys[6] = { *pkW, *pkH, *pkBPE, *pkFmt, *pkBPR, *pkSz };
    /* kCFNumberSInt32Type = 3 */
    const void *vals[6] = {
        fn_cfnum(NULL, 3, &w), fn_cfnum(NULL, 3, &h), fn_cfnum(NULL, 3, &bpe),
        fn_cfnum(NULL, 3, &fmt), fn_cfnum(NULL, 3, &bpr), fn_cfnum(NULL, 3, &sz)
    };
    void *dict = fn_cfdict(NULL, keys, vals, 6, kcb, vcb);
    void *surf = fn_surf_create(dict);
    CFRelease(dict);
    for (int i = 0; i < 6; i++) CFRelease(vals[i]);

    if (!surf) {
        printf("[Stage B2 Clear] FAIL: IOSurfaceCreate returned NULL\n");
        return -1;
    }
    uint32_t sid = fn_surf_id(surf);
    size_t real_bpr = fn_surf_bpr(surf);
    fn_surf_lock(surf, 0, NULL);
    uint32_t *pix = (uint32_t *)fn_surf_base(surf);
    for (int y = 0; y < 64; y++) {
        uint32_t *row = (uint32_t *)((uint8_t *)pix + y * real_bpr);
        for (int x = 0; x < 64; x++) row[x] = 0xDEADBEEF;
    }
    fn_surf_unlock(surf, 0, NULL);
    printf("[Stage B2 Clear] OK: IOSurface=%p id=%u bpr=%u seeded=0xDEADBEEF\n", surf, sid, (unsigned)real_bpr);

    id clsTexDesc = p_objc_getClass("MTLTextureDescriptor");
    id texDesc = ((id (*)(id, SEL, uint32_t, uint32_t, uint32_t, uint8_t))p_objc_msgSend)(
        clsTexDesc, p_sel_registerName("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"),
        80 /* MTLPixelFormatBGRA8Unorm */, 64, 64, 0);
    msg1_v_u(texDesc, "setUsage:", 5 /* ShaderRead | RenderTarget */);

    id tex = ((id (*)(id, SEL, id, void *, uint32_t))p_objc_msgSend)(
        dev, p_sel_registerName("newTextureWithDescriptor:iosurface:plane:"), texDesc, surf, 0);
    if (!tex) {
        printf("[Stage B2 Clear] FAIL: newTextureWithDescriptor:iosurface:plane: returned nil\n");
        return -1;
    }
    printf("[Stage B2 Clear] OK: MTLTexture(IOSurface) = %p\n", tex);

    id rpd = msg0(p_objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
    id atts = msg0(rpd, "colorAttachments");
    id att0 = msg1_u(atts, "objectAtIndexedSubscript:", 0);
    msg1_v_p(att0, "setTexture:", tex);
    msg1_v_u(att0, "setLoadAction:", 2 /* MTLLoadActionClear */);
    msg1_v_u(att0, "setStoreAction:", 1 /* MTLStoreActionStore */);
    MTLClearColor green = { 0.0, 1.0, 0.25, 1.0 }; /* BGRA8Unorm -> 0xFF00FF40 */
    ((void (*)(id, SEL, MTLClearColor))p_objc_msgSend)(att0, p_sel_registerName("setClearColor:"), green);

    id cb2 = msg0(queue, "commandBuffer");
    id enc = msg1_p(cb2, "renderCommandEncoderWithDescriptor:", rpd);
    if (!enc) {
        printf("[Stage B2 Clear] FAIL: renderCommandEncoderWithDescriptor returned nil\n");
        return -1;
    }
    msg0_v(enc, "endEncoding");
    msg0_v(cb2, "commit");
    msg0_v(cb2, "waitUntilCompleted");

    uint32_t st2 = msg0_u(cb2, "status");
    id err2 = msg0(cb2, "error");
    fn_surf_lock(surf, 1 /* kIOSurfaceLockReadOnly */, NULL);
    uint32_t *pix2 = (uint32_t *)fn_surf_base(surf);
    uint32_t p00 = pix2[0];
    uint32_t p32 = ((uint32_t *)((uint8_t *)pix2 + 32 * real_bpr))[32];
    fn_surf_unlock(surf, 1, NULL);

    printf("[Stage B2 Clear] status=%u err=%s pixel(0,0)=0x%08x pixel(32,32)=0x%08x (expect 0xFF00FF40)\n",
           st2, err2 ? nsstr_utf8(msg0(err2, "description")) : "nil", p00, p32);
    if (st2 == 4 && p00 == 0xFF00FF40 && p32 == 0xFF00FF40) {
        printf("[Stage B2 Clear] *** HARDWARE A9 GPU CLEAR VERIFIED! ***\n");
    }

    /* --- Stage C: Diagnostic probe for Milestone 2 (MTLCompilerService) --- */
    printf("\n=== [Stage C] Milestone 2 Diagnostic Probe (MTLCompilerService) ===\n");
    id clsNSString = p_objc_getClass("NSString");
    id src = ((id (*)(id, SEL, const char *))p_objc_msgSend)(
        clsNSString, p_sel_registerName("stringWithUTF8String:"),
        "#include <metal_stdlib>\nusing namespace metal;\nvertex float4 v_main(uint vid [[vertex_id]]) { return float4(0,0,0,1); }\n");
    id libErr = NULL;
    id lib = ((id (*)(id, SEL, id, id, id *))p_objc_msgSend)(
        dev, p_sel_registerName("newLibraryWithSource:options:error:"), src, NULL, &libErr);
    printf("[Stage C] newLibraryWithSource: lib=%p err=%s\n",
           lib, libErr ? nsstr_utf8(msg0(libErr, "description")) : "nil");

    msg0_v(pool, "drain");
    return 0;
}

int main(void) {
    printf("skeuse_gputest: SkeuSE Milestone 1 Apple A9 GPU Bring-Up\n");
    if (run_stage_a() != 0) {
        printf("skeuse_gputest: Stage A failed, stopping.\n");
        return 1;
    }
    return run_stage_bc();
}
