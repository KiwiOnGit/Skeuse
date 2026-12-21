/* Skeuse - iPhone 6s (N71AP) true hardware-scaled Display Zoom.
 * Reports 640x1136 (320x568@2x, native iPhone 5 resolution) from IOMobileFramebufferGetDisplaySize
 * so all of iOS 6 (SpringBoard, lock screen, keyboards, Camera, Photos, Weather, Clock, Compass,
 * VoiceMemos, Notes, Calculator, Settings, 3rd-party apps) renders pixel-perfect 320x568 layouts,
 * and rewrites SwapSetLayer dstRect to 750x1334 so the A9 display controller hardware-scales it
 * edge-to-edge at 60 fps with zero CPU/GPU overhead.
 *
 * Off switch: /private/var/tmp/skeuse_no_zoom (restart backboardd).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>

#define OFF_PATH "/private/var/tmp/skeuse_no_zoom"
#define DBG_PATH "/private/var/tmp/skeuse_zoom_debug"
#define LOG_PATH "/var/tmp/zoom_probe.log"
#define QC_NAME  "/System/Library/Frameworks/QuartzCore.framework/QuartzCore"

#define ZOOM_W 640.0f
#define ZOOM_H 1136.0f

extern const char *getprogname(void);
extern int vm_protect(unsigned target_task, uint32_t address, uint32_t size, int set_max, int new_prot);
extern unsigned mach_task_self_;

static float g_phys_w = 0.0f;
static float g_phys_h = 0.0f;

static void zlog(const char *fmt, ...) {
    if (access(DBG_PATH, F_OK) != 0) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { (void)write(fd, buf, (size_t)n); close(fd); }
}

static int (*g_orig_getSz)(void *fb, float *sz);
static int (*g_orig_swapSetLayer)(void *fb, int layer, void *buf, uint32_t r3,
                                  uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3,
                                  uint32_t s4, uint32_t s5, uint32_t s6, uint32_t s7);
static int g_sz_n = 0, g_sl_n = 0;

static int hk_getSz(void *fb, float *sz) {
    int r = g_orig_getSz(fb, sz);
    if (r == 0 && sz && sz[0] == 750.0f && sz[1] == 1334.0f) {
        g_phys_w = sz[0];
        g_phys_h = sz[1];
        sz[0] = ZOOM_W;
        sz[1] = ZOOM_H;
    }
    if (g_sz_n < 6) {
        g_sz_n++;
        zlog("[zoom] GetDisplaySize r=%d out=(%.1f,%.1f) phys=(%.1f,%.1f)\n",
             r, sz ? sz[0] : -1, sz ? sz[1] : -1, g_phys_w, g_phys_h);
    }
    return r;
}

static int hk_swapSetLayer(void *fb, int layer, void *buf, uint32_t r3,
                           uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3,
                           uint32_t s4, uint32_t s5, uint32_t s6, uint32_t s7) {
    float sw = 0, sh = 0, dw = 0, dh = 0;
    memcpy(&sw, &s1, 4); memcpy(&sh, &s2, 4);
    memcpy(&dw, &s5, 4); memcpy(&dh, &s6, 4);

    if (buf != NULL && g_phys_w == 750.0f && g_phys_h == 1334.0f &&
        dw > 0.0f && dh > 0.0f && (dw != g_phys_w || dh != g_phys_h)) {
        /* Scale dstRect proportionally from 640x1136 logical display space -> 750x1334 physical panel. */
        float fx = 0, fy = 0;
        memcpy(&fx, &s3, 4); memcpy(&fy, &s4, 4);
        float sx = g_phys_w / ZOOM_W;
        float sy = g_phys_h / ZOOM_H;
        if (dw == ZOOM_W && dh == ZOOM_H && fx == 0.0f && fy == 0.0f) {
            dw = g_phys_w;
            dh = g_phys_h;
            memcpy(&s5, &dw, 4);
            memcpy(&s6, &dh, 4);
        } else {
            fx *= sx; fy *= sy; dw *= sx; dh *= sy;
            memcpy(&s3, &fx, 4); memcpy(&s4, &fy, 4);
            memcpy(&s5, &dw, 4); memcpy(&s6, &dh, 4);
        }
    }

    int r = g_orig_swapSetLayer(fb, layer, buf, r3, s0, s1, s2, s3, s4, s5, s6, s7);
    if (buf != NULL && g_sl_n < 8) {
        g_sl_n++;
        zlog("[zoom] SwapSetLayer r=0x%x layer=%d src=(%.1f,%.1f) dst=(%.1f,%.1f) flags=0x%x\n",
             r, layer, sw, sh, dw, dh, s7);
    }
    return r;
}

static void patch_slot(uint32_t addr, void *repl, void **orig) {
    uint32_t page = addr & ~0x3fffu;
    int kr = vm_protect(mach_task_self_, page, 0x4000, 0, 3);
    if (kr != 0) kr = vm_protect(mach_task_self_, page, 0x4000, 0, 0x13);
    volatile uint32_t *slot = (volatile uint32_t *)addr;
    *orig = (void *)*slot;
    *slot = (uint32_t)repl;
}

static int g_patched = 0;
static void try_patch(void) {
    if (g_patched) return;
    uint32_t n = _dyld_image_count();
    for (uint32_t i = 0; i < n; i++) {
        const char *name = _dyld_get_image_name(i);
        if (!name || strcmp(name, QC_NAME) != 0) continue;
        intptr_t slide = _dyld_get_image_vmaddr_slide(i);
        void *h = dlopen("/System/Library/PrivateFrameworks/IOMobileFramebuffer.framework/IOMobileFramebuffer", RTLD_NOW);
        uint32_t fn_sz = (uint32_t)dlsym(h, "IOMobileFramebufferGetDisplaySize");
        uint32_t fn_sl = (uint32_t)dlsym(h, "IOMobileFramebufferSwapSetLayer");
        uint32_t slot_sz = 0x39794db4u + (uint32_t)slide;
        uint32_t slot_sl = 0x39794e0cu + (uint32_t)slide;
        if (*(uint32_t *)slot_sz == fn_sz && *(uint32_t *)slot_sl == fn_sl) {
            patch_slot(slot_sz, (void *)hk_getSz, (void **)&g_orig_getSz);
            patch_slot(slot_sl, (void *)hk_swapSetLayer, (void **)&g_orig_swapSetLayer);
            g_patched = 1;
            zlog("[zoom] DisplayZoom active (640x1136 -> 750x1334)\n");
        } else {
            zlog("[zoom] slot mismatch slide=0x%lx\n", (long)slide);
        }
        return;
    }
}

__attribute__((constructor)) static void init(void) {
    const char *p = getprogname();
    if (!p || strcmp(p, "backboardd") != 0) return;
    if (access(OFF_PATH, F_OK) == 0) return;
    try_patch();
}
