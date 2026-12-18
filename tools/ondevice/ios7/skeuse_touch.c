/* Dev tool: skeuse_touch x0 y0 x1 y1 [ms]: injects a one-finger drag (normalised 0..1 coordinates, a tap when the points match). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <dlfcn.h>
#include <unistd.h>
#include <mach/mach_time.h>
typedef const void *R;
int main(int argc, char **argv) {
    if (argc < 5) return 2;
    dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", 2); dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    R (*mkc)(R) = dlsym((void *)-2, "IOHIDEventSystemClientCreate");
    R (*par)(R, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, float, float, float, float, float, int, int, uint32_t) = dlsym((void *)-2, "IOHIDEventCreateDigitizerEvent");
    R (*fin)(R, uint64_t, uint32_t, uint32_t, uint32_t, float, float, float, float, float, int, int, uint32_t) = dlsym((void *)-2, "IOHIDEventCreateDigitizerFingerEvent");
    void (*app)(R, R) = dlsym((void *)-2, "IOHIDEventAppendEvent"); void (*dsp)(R, R) = dlsym((void *)-2, "IOHIDEventSystemClientDispatchEvent");
    R *alloc = dlsym((void *)-2, "kCFAllocatorDefault");
    if (!mkc || !par || !fin || !app || !dsp || !alloc) { puts("missing symbols"); return 1; }
    R c = mkc(*alloc); float x0 = atof(argv[1]), y0 = atof(argv[2]), x1 = atof(argv[3]), y1 = atof(argv[4]); int ms = argc > 5 ? atoi(argv[5]) : 300, steps = 12;
    for (int i = 0; i <= steps + 1; i++) {
        int up = i == steps + 1; float t = (float)(i > steps ? steps : i) / steps, x = x0 + (x1 - x0) * t, y = y0 + (y1 - y0) * t;
        uint32_t mask = i == 0 ? 7 : up ? 3 : 4; int touch = !up; uint64_t ts = mach_absolute_time();
        R p = par(*alloc, ts, 3, 0, 0, mask, 0, x, y, 0, 0, 0, touch, touch, 0);
        R f = fin(*alloc, ts, 1, 2, mask, x, y, 0, touch ? 0.5f : 0, 0, touch, touch, 0);
        app(p, f); dsp(c, p); usleep(ms * 1000 / (steps + 2));
    }
    puts("sent"); return 0;
}
