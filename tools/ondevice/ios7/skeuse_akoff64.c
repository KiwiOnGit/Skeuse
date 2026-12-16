/* Skeuse iOS 7 arm64: AppleKeyStore fail-fast interposer for arm64 helpers (skeuse_cyberkitd / skeuse_webd2). */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef uint32_t mach_port_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
extern kern_return_t mach_port_allocate(mach_port_t, int, mach_port_t *);
extern kern_return_t IOServiceOpen(uint32_t, mach_port_t, uint32_t, mach_port_t *);
extern kern_return_t IOServiceClose(mach_port_t);
extern kern_return_t IOObjectGetClass(uint32_t, char *);
extern kern_return_t IOConnectCallMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
extern kern_return_t IOConnectCallScalarMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
extern kern_return_t IOConnectCallStructMethod(mach_port_t, uint32_t, const void *, size_t, void *, size_t *);

#define UNSUPPORTED 0xe00002c7
#define NO_PASSCODE 3
static mach_port_t fake[16];
static int nfake;
static int is_fake(mach_port_t c) { for (int i = 0; i < nfake; i++) if (fake[i] == c) return 1; return 0; }

static kern_return_t answer(uint32_t sel, uint64_t *out, uint32_t *outc, size_t *outs) {
    if (outs) *outs = 0;
    if (sel == 0) { if (outc) *outc = 0; return 0; }
    if (sel == 17 || sel == 35) { if (out && outc && *outc >= 1) out[0] = NO_PASSCODE; if (outc) *outc = 1; return 0; }
    if (outc) *outc = 0;
    return UNSUPPORTED;
}

static kern_return_t my_open(uint32_t sv, mach_port_t t, uint32_t ty, mach_port_t *c) {
    char n[128];
    if (IOObjectGetClass(sv, n) == 0 && strcmp(n, "AppleKeyStore") == 0) {
        mach_port_t p = 0;
        if (mach_port_allocate(mach_task_self_, 1, &p) == 0 && nfake < 16) fake[nfake++] = p;
        *c = p;
        return 0;
    }
    return IOServiceOpen(sv, t, ty, c);
}
static kern_return_t my_close(mach_port_t c) { return is_fake(c) ? 0 : IOServiceClose(c); }
static kern_return_t my_call(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, const void *is, size_t isz, uint64_t *o, uint32_t *oc, void *os, size_t *osz) {
    return is_fake(c) ? answer(s, o, oc, osz) : IOConnectCallMethod(c, s, i, ic, is, isz, o, oc, os, osz);
}
static kern_return_t my_sc(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, uint64_t *o, uint32_t *oc) {
    return is_fake(c) ? answer(s, o, oc, 0) : IOConnectCallScalarMethod(c, s, i, ic, o, oc);
}
static kern_return_t my_st(mach_port_t c, uint32_t s, const void *is, size_t isz, void *os, size_t *osz) {
    return is_fake(c) ? answer(s, 0, 0, osz) : IOConnectCallStructMethod(c, s, is, isz, os, osz);
}

struct interpose { void *r, *o; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {
    {(void *)my_open,  (void *)IOServiceOpen},
    {(void *)my_close, (void *)IOServiceClose},
    {(void *)my_call,  (void *)IOConnectCallMethod},
    {(void *)my_sc,    (void *)IOConnectCallScalarMethod},
    {(void *)my_st,    (void *)IOConnectCallStructMethod},
};
