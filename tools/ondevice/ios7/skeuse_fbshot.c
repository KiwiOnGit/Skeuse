/* Dev tool: skeuse_fbshot out.ppm: renders the main display into an IOSurface via CARenderServerRenderDisplay and writes a half-size PPM. */
#include <stdio.h>
#include <stdint.h>
#include <dlfcn.h>
typedef void *R;
int main(int argc, char **argv) {
    dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", 2); dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", 2);
    R (*mkd)(R, const R *, const R *, long, void *, void *) = dlsym((void *)-2, "CFDictionaryCreate"); R (*num)(R, int, const void *) = dlsym((void *)-2, "CFNumberCreate");
    R (*str)(R, const char *, unsigned) = dlsym((void *)-2, "CFStringCreateWithCString"); R (*sc)(R) = dlsym((void *)-2, "IOSurfaceCreate");
    int (*lk)(R, unsigned, void *) = dlsym((void *)-2, "IOSurfaceLock"); void *(*ba)(R) = dlsym((void *)-2, "IOSurfaceGetBaseAddress"); unsigned long (*bb)(R) = dlsym((void *)-2, "IOSurfaceGetBytesPerRow");
    int (*rd)(unsigned, R, R, int, int) = dlsym((void *)-2, "CARenderServerRenderDisplay"); void *kk = dlsym((void *)-2, "kCFTypeDictionaryKeyCallBacks"), *kv = dlsym((void *)-2, "kCFTypeDictionaryValueCallBacks");
    if (!mkd || !num || !str || !sc || !lk || !ba || !rd || !kk) { fputs("missing symbols\n", stderr); return 1; }
    int w = 640, h = 1136, vv[6] = {w, h, 4, w * 4, 0x42475241, w * h * 4};
    const char *nm[6] = {"IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfacePixelFormat", "IOSurfaceAllocSize"};
    R k[6], v[6]; for (int i = 0; i < 6; i++) { k[i] = str(0, nm[i], 0x8000100); v[i] = num(0, 9, &vv[i]); }
    R s = sc(mkd(0, k, v, 6, kk, kv)); fprintf(stderr, "surf=%p\n", s); if (!s) return 1;
    unsigned (*gp)(void) = dlsym((void *)-2, "CARenderServerGetPort"); unsigned pt = gp ? gp() : 0; fprintf(stderr, "port=%u\n", pt); int r = rd(pt, str(0, "LCD", 0x8000100), s, 0, 0); fprintf(stderr, "render=%d\n", r);
    lk(s, 1, 0); const uint8_t *p = ba(s); unsigned long b = bb(s);
    FILE *f = fopen(argv[1], "wb"); fprintf(f, "P6\n%d %d\n255\n", w / 2, h / 2);
    for (int y = 0; y < h; y += 2) for (int x = 0; x < w; x += 2) { const uint8_t *q = p + (unsigned long)y * b + x * 4; uint8_t o[3] = {q[2], q[1], q[0]}; fwrite(o, 1, 3, f); }
    fclose(f); return 0;
}
