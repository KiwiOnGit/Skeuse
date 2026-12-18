/* Dev tool: CVPixelBufferCreate probes (size/format/IOSurface props) to find why camera buffers fail. */
#include <stdio.h>
#include <stdint.h>
#include <dlfcn.h>
typedef const void *CF;
int main(void) {
    void *cv = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", 2), *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", 2);
    int (*cr)(CF, size_t, size_t, uint32_t, CF, CF *) = dlsym(cv, "CVPixelBufferCreate");
    CF (*dc)(CF, long, const void *, const void *) = dlsym(cf, "CFDictionaryCreateMutable");
    void (*ds)(CF, CF, CF) = dlsym(cf, "CFDictionarySetValue");
    CF kio = *(CF *)dlsym(cv, "kCVPixelBufferIOSurfacePropertiesKey");
    CF kcb = dlsym(cf, "kCFTypeDictionaryKeyCallBacks"), kvb = dlsym(cf, "kCFTypeDictionaryValueCallBacks");
    struct { size_t w, h; uint32_t pf; int io; } t[] = {
        {640, 480, 0x42475241, 1}, {640, 480, 0x34323076, 1}, {640, 480, 0x34323066, 1}, {1280, 720, 0x34323076, 1}, {1920, 1080, 0x34323076, 1},
        {1920, 1080, 0x34323076, 0}, {1024, 768, 0x34323076, 1}, {640, 480, 0x34323076, 0}, {1920, 1080, 0x42475241, 1} };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        CF a = dc(0, 0, kcb, kvb), io = dc(0, 0, kcb, kvb), pb = 0;
        CF (*nm)(CF, int, const void *) = dlsym(cf, "CFNumberCreate"); int v64 = 64, w = (int)t[i].w, h = (int)t[i].h, pfv = (int)t[i].pf;
        ds(a, *(CF *)dlsym(cv, "kCVPixelBufferWidthKey"), nm(0, 9, &w)); ds(a, *(CF *)dlsym(cv, "kCVPixelBufferHeightKey"), nm(0, 9, &h)); ds(a, *(CF *)dlsym(cv, "kCVPixelBufferPixelFormatTypeKey"), nm(0, 9, &pfv)); ds(a, *(CF *)dlsym(cv, "kCVPixelBufferBytesPerRowAlignmentKey"), nm(0, 9, &v64));
        if (t[i].io) ds(a, kio, io);
        int r = cr(0, t[i].w, t[i].h, t[i].pf, a, &pb);
        printf("%zux%zu pf=%08x io=%d -> %d\n", t[i].w, t[i].h, t[i].pf, t[i].io, r);
    }
    return 0;
}
