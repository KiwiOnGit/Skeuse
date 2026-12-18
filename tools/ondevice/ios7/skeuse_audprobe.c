/* Dev tool (silent): lists CoreAudio devices and their output volume controls. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
typedef struct { uint32_t sel, scope, elem; } PA;
static int (*gsz)(uint32_t, const PA *, uint32_t, const void *, uint32_t *), (*gdt)(uint32_t, const PA *, uint32_t, const void *, uint32_t *, void *), (*iss)(uint32_t, const PA *, uint8_t *), (*has)(uint32_t, const PA *);
int main(void) {
    void *ca = dlopen("/System/Library/Frameworks/CoreAudio.framework/CoreAudio", 2);
    if (!ca) return 1;
    gsz = dlsym(ca, "AudioObjectGetPropertyDataSize"); gdt = dlsym(ca, "AudioObjectGetPropertyData"); iss = dlsym(ca, "AudioObjectIsPropertySettable"); has = dlsym(ca, "AudioObjectHasProperty");
    PA devs = { 'dev#', 'glob', 0 }; uint32_t sz = 0; uint32_t ids[32];
    printf("size rc=%d\n", gsz(1, &devs, 0, 0, &sz)); if (sz > sizeof ids) sz = sizeof ids;
    printf("get rc=%d n=%u\n", gdt(1, &devs, 0, 0, &sz, ids), sz / 4);
    for (unsigned i = 0; i < sz / 4; i++) {
        char name[128] = "?"; uint32_t ns = sizeof name; PA pn = { 'lnam', 'glob', 0 };
        void *cfs = 0; uint32_t cs = sizeof cfs; PA pu = { 'uid ', 'glob', 0 };
        gdt(ids[i], &pu, 0, 0, &cs, &cfs);
        if (cfs) { int (*gcs)(void *, char *, long, uint32_t) = dlsym(dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2), "CFStringGetCString"); gcs(cfs, name, sizeof name, 0x08000100); }
        printf("dev %u uid=%s\n", ids[i], name); (void)ns; (void)pn;
        for (int e = 0; e < 3; e++) { PA v = { 'volm', 'outp', (uint32_t)e }; uint8_t s = 0; if (has(ids[i], &v)) { iss(ids[i], &v, &s); float f = -1; uint32_t fs = 4; gdt(ids[i], &v, 0, 0, &fs, &f); printf("  out volm elem%d settable=%d val=%.3f\n", e, s, f); } }
        for (int e = 0; e < 3; e++) { PA v = { 'mute', 'outp', (uint32_t)e }; if (has(ids[i], &v)) printf("  out mute elem%d\n", e); }
    }
    return 0;
}
