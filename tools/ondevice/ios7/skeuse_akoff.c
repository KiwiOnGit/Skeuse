/* Skeuse iOS 7: DYLD_INSERT_LIBRARIES shim. The live SEP never reports its keystore endpoint, so the kernel's AppleKeyStore
 * blocks every IOServiceOpen forever. Hand AppleKeyStore openers a stand-in connection instead and answer MobileKeyBag's
 * calls locally: selector 0 (open) succeeds, selectors 17 and 35 (device lock state) report "no passcode" (3), the rest report
 * unsupported. Everything that is not AppleKeyStore goes to IOKit untouched. */
#include <stdint.h>
extern int close(int);
#include <stddef.h>
extern void *memcpy(void *, const void *, size_t); extern void *memset(void *, int, size_t); extern int memcmp(const void *, const void *, size_t);
typedef uint32_t mach_port_t; typedef int kern_return_t;
extern mach_port_t mach_task_self_;
extern kern_return_t mach_port_allocate(mach_port_t, int, mach_port_t *);
extern kern_return_t IOServiceOpen(uint32_t, mach_port_t, uint32_t, mach_port_t *);
extern kern_return_t IOServiceClose(mach_port_t);
extern kern_return_t IOObjectGetClass(uint32_t, char *);
extern kern_return_t IOConnectCallMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
extern kern_return_t IOConnectCallScalarMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
extern kern_return_t IOConnectCallStructMethod(mach_port_t, uint32_t, const void *, size_t, void *, size_t *);
extern char *strncpy(char *, const char *, unsigned long);
extern size_t strlen(const char *);
extern int open(const char *, int, ...); extern long write(int, const void *, unsigned long); extern int getpid(void);
static int logn;
static struct { mach_port_t c; char n[28]; } cn[48]; static int ncn;
/* failed IOKit calls go to /var/log/skeuse_ioerr.log (pid sel ret), first 300 per process */
static kern_return_t lg(mach_port_t c, uint32_t sel, kern_return_t r) {
    if (r && logn < 300) {
        static const char hx[] = "0123456789abcdef"; char b[40]; int n = 0; uint32_t v[3] = {(uint32_t)getpid(), sel, (uint32_t)r};
        for (int k = 0; k < 3; k++) { for (int i = 28; i >= 0; i -= 4) b[n++] = hx[(v[k] >> i) & 15]; b[n++] = k < 2 ? ' ' : '\n'; }
        int f = open("/var/log/skeuse_ioerr.log", 0x209, 0644);
        if (f >= 0) { write(f, b, n - 1); for (int i = 0; i < ncn; i++) if (cn[i].c == c) { write(f, " ", 1); write(f, cn[i].n, strlen(cn[i].n)); } write(f, "\n", 1); close(f); logn++; }
    }
    (void)c; return r;
}
#define UNSUPPORTED 0xe00002c7
#define NO_PASSCODE 3
static mach_port_t fake[16]; static int nfake;
/* iOS 7 IOSurface selectors not yet patched in the DSC:
 * 5(UnlockPlane)->3, 7(SetYCbCrMatrix)->5, 8(CreateFast)->6, 14(BindAccel)->12, 16(GetLimits)->13,
 * 17..19(UseCount)->14..16, 24(SetTiled)->21. None collide with DSC-patched selectors (2,4,9,10,11,20,22). */
static mach_port_t surf[16]; static int nsurf;
static uint32_t rs(mach_port_t c, uint32_t s) {
    uint32_t ns = s;
    if (s == 5 || s == 7 || s == 8 || s == 14) ns = s - 2;
    else if (s == 16 || (s >= 0x11 && s <= 0x13) || s == 0x18) ns = s - 3;
    else return s;
    for (int i = 0; i < nsurf; i++) if (surf[i] == c) return ns;
    return s;
}
static int is_fake(mach_port_t c) { for (int i = 0; i < nfake; i++) if (fake[i] == c) return 1; return 0; }
/* sel 10/11 = aks_wrap_key/aks_unwrap_key: scalars {handle, class}, struct in = key, struct out = key; wrapped = key + 8-byte tag (not secret) */
static const char TAG[8] = {'S','K','E','U','S','E','K','1'};
static kern_return_t wrapkey(uint32_t sel, const uint64_t *in, const void *is, size_t isz, uint64_t *out, uint32_t *outc, void *os, size_t *outs) {
    if (!is || !os || !outs) return 0xe00002c2;
    size_t n = sel == 10 ? isz + 8 : isz - 8;
    if (sel == 11 && (isz < 8 || memcmp((const char *)is + isz - 8, TAG, 8))) return 0xe00002c2;
    if (*outs < n) { *outs = n; return 0xe00002be; }
    if (sel == 10) { memcpy(os, is, isz); memcpy((char *)os + isz, TAG, 8); }
    else memcpy(os, is, n);
    *outs = n;
    if (outc) { if (sel == 10 && out && *outc >= 1 && in) out[0] = in[1]; *outc = sel == 10 ? 1 : 0; }
    return 0;
}
static kern_return_t answer(uint32_t sel, const uint64_t *in, const void *is, size_t isz, uint64_t *out, uint32_t *outc, void *os, size_t *outs) {
    if (sel == 10 || sel == 11) return wrapkey(sel, in, is, isz, out, outc, os, outs);
    lg(0, sel | 0x100, UNSUPPORTED);
    if (outs) *outs = 0;
    if (sel == 0) { if (outc) *outc = 0; return 0; }
    if (sel == 17 || sel == 35) { if (out && outc && *outc >= 1) out[0] = NO_PASSCODE; if (outc) *outc = 1; return 0; }
    if (outc) *outc = 0;
    return UNSUPPORTED;
}
static kern_return_t so(uint32_t sv, mach_port_t t, uint32_t ty, mach_port_t *c) {
    char n[128];
    if (IOObjectGetClass(sv, n) == 0 && n[0] == 'A' && n[1] == 'p' && n[5] == 'K' && n[8] == 'S' && n[12] == 'e' && !n[13]) {  /* AppleKeyStore */
        mach_port_t p;
        if (nfake >= 16 || mach_port_allocate(mach_task_self_, 1, &p)) return UNSUPPORTED;
        fake[nfake++] = p; *c = p; return 0;
    }
    kern_return_t r = IOServiceOpen(sv, t, ty, c);
    if (!r && ncn < 48) { cn[ncn].c = *c; strncpy(cn[ncn].n, n, 27); ncn++; }
    if (!r && n[0] == 'I' && n[2] == 'S' && n[9] == 'R' && !n[13] && nsurf < 16) surf[nsurf++] = *c;  /* IOSurfaceRoot */
    return r;
}
static kern_return_t cl(mach_port_t c) { return is_fake(c) ? 0 : IOServiceClose(c); }
static kern_return_t m(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, const void *is, size_t isc, uint64_t *o, uint32_t *oc, void *os, size_t *osc) {
    return is_fake(c) ? answer(s, i, is, isc, o, oc, os, osc) : lg(c, s, IOConnectCallMethod(c, rs(c, s), i, ic, is, isc, o, oc, os, osc)); }
static kern_return_t sc(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, uint64_t *o, uint32_t *oc) {
    return is_fake(c) ? answer(s, i, 0, 0, o, oc, 0, 0) : lg(c, s, IOConnectCallScalarMethod(c, rs(c, s), i, ic, o, oc)); }
static kern_return_t st(mach_port_t c, uint32_t s, const void *is, size_t isc, void *os, size_t *osc) {
    return is_fake(c) ? answer(s, 0, is, isc, 0, 0, os, osc) : lg(c, s, IOConnectCallStructMethod(c, rs(c, s), is, isc, os, osc)); }
struct interpose { void *rep, *orig; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {
    {(void *)so, (void *)IOServiceOpen}, {(void *)cl, (void *)IOServiceClose}, {(void *)m, (void *)IOConnectCallMethod},
    {(void *)sc, (void *)IOConnectCallScalarMethod}, {(void *)st, (void *)IOConnectCallStructMethod}};

/* backboardd: iOS 7 MultitouchSupport power-cycles the touch IC across display sleep only if the driver publishes
 * DisablePowerForUILock; iOS 10's driver does not, and without it the touch IC wedges after sleep. Answer that key as true. */
typedef const void *CFTypeRef;
extern const CFTypeRef kCFBooleanTrue;
extern unsigned char CFStringGetCString(const void *, char *, long, uint32_t);
extern CFTypeRef IORegistryEntryCreateCFProperty(uint32_t, const void *, const void *, uint32_t);
extern const char *getprogname(void);
extern int strcmp(const char *, const char *);
static CFTypeRef mtp(uint32_t e, const void *k, const void *a, uint32_t o) {
    CFTypeRef r = IORegistryEntryCreateCFProperty(e, k, a, o);
    char b[32];
    if (!r && k && CFStringGetCString(k, b, sizeof b, 0x08000100) && !strcmp(b, "DisablePowerForUILock")
        && getprogname() && !strcmp(getprogname(), "backboardd")) return kCFBooleanTrue;
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab2[] = {{(void *)mtp, (void *)IORegistryEntryCreateCFProperty}};

/* Setup only: every 2 s write each thread's user pc/lr/sp and fp chain to /private/var/tmp/skeuse_th.log (the last dump before a hang
 * shows the call it is stuck in). */
extern int pthread_create(void *, const void *, void *(*)(void *), void *);
extern kern_return_t task_threads(mach_port_t, uint32_t **, uint32_t *);
extern kern_return_t thread_get_state(uint32_t, int, uint32_t *, uint32_t *);
extern kern_return_t mach_vm_read_overwrite(mach_port_t, uint64_t, uint64_t, uint64_t, uint64_t *);
extern uint32_t mach_thread_self(void); extern int usleep(unsigned); extern int close(int);
static char *hx8(char *o, uint32_t v) { static const char h[] = "0123456789abcdef"; for (int i = 28; i >= 0; i -= 4) *o++ = h[(v >> i) & 15]; return o; }
static void *wd(void *a) {
    (void)a; uint32_t me = mach_thread_self();
    for (;;) {
        usleep(2000000);
        uint32_t *th, n = 0;
        if (task_threads(mach_task_self_, &th, &n)) continue;
        static char b[4096]; char *o = b; int f = open("/private/var/tmp/skeuse_th.log", 0x601, 0644);
        for (uint32_t i = 0; i < n && o - b < 3600; i++) {
            if (th[i] == me) continue;
            uint32_t st[17], c = 17; *o++ = 'T'; *o++ = '0' + i % 10; *o++ = ':';
            if (thread_get_state(th[i], 1, st, &c)) { *o++ = '?'; *o++ = '\n'; continue; }
            *o++ = ' '; o = hx8(o, st[15]); *o++ = ' '; o = hx8(o, st[14]); *o++ = ' '; o = hx8(o, st[13]); *o++ = ':';
            uint32_t fp = st[7];
            for (int d = 0; d < 20 && fp; d++) {
                uint32_t fr[2]; uint64_t g = 0;
                if (mach_vm_read_overwrite(mach_task_self_, fp, 8, (uint64_t)(uintptr_t)fr, &g) || g != 8) break;
                *o++ = ' '; o = hx8(o, fr[1]);
                if (fr[0] <= fp) break; fp = fr[0];
            }
            *o++ = '\n';
        }
        if (f >= 0) { write(f, b, o - b); close(f); }
    }
}
__attribute__((constructor)) static void wd_init(void) {
    const char *p = getprogname();
    if (p && p[0] == 'S' && p[1] == 'e' && p[2] == 't' && p[3] == 'u' && p[4] == 'p' && !p[5]) { void *t; pthread_create(&t, 0, wd, 0); }
}

/* wifid only: log every Apple80211 driver request (SIOC[SG]A80211: type, rc, errno) to /var/log/skeuse_wifi.log, first 2000 */
extern int ioctl(int, unsigned long, ...);
extern int *__error(void);
static int wl_n;
static uint32_t v1x(void *a, int e) { return *(uint32_t *)((char *)a + 16) == 0x67 || *(uint32_t *)((char *)a + 16) == 0x14 || *(uint32_t *)((char *)a + 16) == 3 ? *(uint32_t *)((char *)a + 24) : (uint32_t)e; }
/* wifid GET 103 (CURRENT_NETWORK): iOS 7 sends 0x90 bytes = the iOS 6 0x8c layout plus 4 bytes at +0x10; the kernel takes 0x8c (or iOS 10's 0x98) */
static int cur_net(int fd, unsigned long rq, void *a) {
    uint32_t *len = (uint32_t *)((char *)a + 24); char **dp = (char **)((char *)a + 28), *u = *dp, t[0x90];
    memcpy(t, u, 0x10); memcpy(t + 0x10, u + 0x14, 0x7c);
    *len = 0x8c; *dp = t;
    int r = ioctl(fd, rq, a), e = r ? *__error() : 0;
    *len = 0x90; *dp = u;
    if (!r) { memcpy(u, t, 0x10); memset(u + 0x10, 0, 4); memcpy(u + 0x14, t + 0x10, 0x7c); }
    *__error() = e; return r;
}
static int my_ioctl(int fd, unsigned long rq, void *a) {
    const char *pn = getprogname();
    /* Non-en0 Apple80211 ioctls (awdl0, ap1): widen 32-byte apple80211req -> 36-byte apple80211req36. */
    if ((rq == 0x802069c8UL || rq == 0xc02069c9UL) && a) {
        const char *ifn = (const char *)a;
        if (ifn[0] != 'e' || ifn[1] != 'n' || ifn[2] != '0' || ifn[3] != '\0') {
            uint8_t r36[36], d32[32];
            memcpy(r36, a, 32);
            memset(r36 + 32, 0, 4);
            uint32_t *w = (uint32_t *)(r36 + 16);
            /* AWDL SET 0x78 (120): 32-bit 24-byte struct {u32 ver, u32[3], u32 len, u32 ptr@20}
             * -> 64-bit 32-byte struct {u32 ver=1, u32[3], u32 len, u32 pad, u64 ptr@24}. */
            if (rq == 0x802069c8UL && w[0] == 0x78 && w[2] == 0x18 && w[3]) {
                memset(d32, 0, sizeof d32);
                const uint32_t *src = (const uint32_t *)(uintptr_t)w[3];
                uint32_t *dst = (uint32_t *)d32;
                dst[0] = src[0] ? src[0] : 1;
                dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
                dst[4] = src[4]; /* len */
                dst[5] = 0;      /* 8-byte align pad */
                dst[6] = src[5]; /* low 32 bits of 64-bit ptr */
                dst[7] = 0;      /* high 32 bits */
                w[2] = 0x20;
                w[3] = (uint32_t)(uintptr_t)d32;
            }
            int r = ioctl(fd, rq + 0x40000UL, r36);
            int e = r ? *__error() : 0;
            if (rq == 0xc02069c9UL) memcpy(a, r36, 32);
            static int awlog;
            if (ifn[0] == 'a' && ifn[1] == 'w' && awlog < 60) {
                awlog++;
                char b[64]; static const char hx[] = "0123456789abcdef";
                int n = 0;
                uint32_t vs[5] = { (uint32_t)(rq == 0x802069c8UL ? 1 : 0), w[0], w[2], (uint32_t)r, (uint32_t)e };
                for (int k = 0; k < 5; k++) { for (int i = 28; i >= 0; i -= 4) b[n++] = hx[(vs[k] >> i) & 15]; b[n++] = k < 4 ? ' ' : '\n'; }
                int f = open("/private/var/tmp/skeuse_awdl.log", 0x209, 0666);
                if (f >= 0) {
                    write(f, b, (unsigned)n);
                    if (w[0] == 0x78 && awlog <= 5) {
                        char h2[72]; int m = 0;
                        for (int j = 0; j < 24; j++) { h2[m++] = hx[d32[j] >> 4]; h2[m++] = hx[d32[j] & 15]; if ((j & 3) == 3) h2[m++] = ' '; }
                        h2[m++] = '\n'; write(f, h2, (unsigned)m);
                    }
                    close(f);
                }
            }
            *__error() = e;
            return r;
        }
    }
    int r = (rq == 0xc02069c9 && a && pn && !strcmp(pn, "wifid") && *(uint32_t *)((char *)a + 16) == 0x67 && *(uint32_t *)((char *)a + 24) == 0x90) ? cur_net(fd, rq, a) : ioctl(fd, rq, a);
    int e = r ? *__error() : 0;
    if (((rq >> 8) & 0xff) == 0x69 && a && pn && !strcmp(pn, "wifid") && wl_n < 2000) {
        uint32_t v[4] = {(uint32_t)rq, *(uint32_t *)((char *)a + 16), (uint32_t)r, v1x(a, e)};
        char b[40]; int n = 0; static const char h[] = "0123456789abcdef";
        for (int k = 0; k < 4; k++) { for (int i = 28; i >= 0; i -= 4) b[n++] = h[(v[k] >> i) & 15]; b[n++] = k < 3 ? ' ' : '\n'; }
        int f = open("/var/log/skeuse_wifi.log", 0x209, 0644); if (f >= 0) { write(f, b, n); close(f); wl_n++; }
    }
    /* DISASSOCIATE (SET 22) while not associated: the iOS 10 driver errors, iOS 7 wifid then aborts the join before ASSOCIATE */
    if (r && rq == 0x802069c8 && a && pn && !strcmp(pn, "wifid") && *(uint32_t *)((char *)a + 16) == 22) { *__error() = 0; return 0; }
    *__error() = e ? e : *__error();
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab3[] = {{(void *)my_ioctl, (void *)ioctl}};

/* wifid only: log keychain call results (tag, OSStatus) to the same file */
extern int SecItemAdd(const void *, const void **), SecItemCopyMatching(const void *, const void **), SecItemUpdate(const void *, const void *), SecItemDelete(const void *);
static void wl(uint32_t tag, int rc) {
    const char *pn = getprogname();
    if (!pn || strcmp(pn, "wifid")) return;
    uint32_t v[2] = {tag, (uint32_t)rc}; char b[20]; int n = 0; static const char h[] = "0123456789abcdef";
    for (int k = 0; k < 2; k++) { for (int i = 28; i >= 0; i -= 4) b[n++] = h[(v[k] >> i) & 15]; b[n++] = k < 1 ? ' ' : '\n'; }
    int f = open("/var/log/skeuse_wifi.log", 0x209, 0644); if (f >= 0) { write(f, b, n); close(f); }
}
static int ska(const void *a, const void **r) { int x = SecItemAdd(a, r); wl(0x5ec0001, x); return x; }
static int skc(const void *a, const void **r) { int x = SecItemCopyMatching(a, r); wl(0x5ec0002, x); return x; }
static int sku(const void *a, const void *b) { int x = SecItemUpdate(a, b); wl(0x5ec0003, x); return x; }
static int skd(const void *a) { int x = SecItemDelete(a); wl(0x5ec0004, x); return x; }
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab4[] = {
    {(void *)ska, (void *)SecItemAdd}, {(void *)skc, (void *)SecItemCopyMatching}, {(void *)sku, (void *)SecItemUpdate}, {(void *)skd, (void *)SecItemDelete}};

/* BlueTool only: log every open() path and result to /var/log/skeuse_bt.log (finds the boot script name it wants) */
static int my_open(const char *path, int fl, int mode) {
    int r = open(path, fl, mode);
    const char *pn = getprogname();
    if (path && pn && !strcmp(pn, "BlueTool")) {
        int f = open("/var/log/skeuse_bt.log", 0x209, 0666);
        if (f >= 0) { write(f, path, strlen(path)); write(f, r < 0 ? " FAIL\n" : " ok\n", r < 0 ? 6 : 4); close(f); }
    }
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab5[] = {{(void *)my_open, (void *)open}};

/* a NULL service name makes liblaunch strlcpy from NULL: backboardd then dies on every display sleep/wake. Report "unknown service" (1102);
 * the caller already logs and continues on failure. */
extern kern_return_t bootstrap_look_up(mach_port_t, const char *, mach_port_t *);
static kern_return_t blu(mach_port_t bp, const char *name, mach_port_t *sp) {
    if (!name) { if (sp) *sp = 0; return 1102; }
    return bootstrap_look_up(bp, name, sp);
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab6[] = {{(void *)blu, (void *)bootstrap_look_up}};

/* BTServer picks its Device ID record from a table keyed by the device-tree product-id; the SE's id is not in it, so the lookup
 * falls off the table and OI_DI_Register fails (BM3 101, "unavailable"). Report an id that is in the table (last entry). */
extern CFTypeRef IORegistryEntrySearchCFProperty(uint32_t, const char *, const void *, const void *, uint32_t);
extern long CFDataGetLength(const void *); extern unsigned long CFGetTypeID(const void *); extern unsigned long CFDataGetTypeID(void); extern void CFRelease(const void *);
extern const void *CFDataCreate(const void *, const unsigned char *, long);
static CFTypeRef bts(uint32_t e, const char *pl, const void *k, const void *al, uint32_t o) {
    CFTypeRef r = IORegistryEntrySearchCFProperty(e, pl, k, al, o);
    const char *pn = getprogname();
    if (r && pn && !strcmp(pn, "BTServer") && CFGetTypeID(r) == CFDataGetTypeID() && CFDataGetLength(r) == 20) {
        static const unsigned char id[20] = {0x9c,0x04,0xef,0x13,0x54,0xbf,0x22,0xa2,0x88,0x82,0xf6,0x5b,0xce,0xf1,0x08,0x8e,0xd4,0x28,0x80,0x13};
        CFRelease(r); return CFDataCreate(0, id, 20);
    }
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab7[] = {{(void *)bts, (void *)IORegistryEntrySearchCFProperty}};

/* SpringBoard: SBRootFolderView -setIdleText: builds the idle text view even for empty text; effectiveStatusBarHeight then adds 20pt and the
 * home icons sit 20pt low. Ignore empty text unless a view already exists. */
extern void *class_getInstanceMethod(void *, void *); extern void *method_getImplementation(void *); extern void *method_setImplementation(void *, void *);
extern void *objc_msgSend(void *, void *, ...); extern void *sel_registerName(const char *); extern void *objc_getClass(const char *);
static void (*dh_orig)(void *, void *, void *);
static void dh_new(void *self, void *sel, void *str) {
    extern void *class_getInstanceVariable(void *, const char *); extern void *object_getIvar(void *, void *); extern void *object_getClass(void *);
    unsigned long n = str ? ((unsigned long (*)(void *, void *))objc_msgSend)(str, sel_registerName("length")) : 0;
    if (!n && !object_getIvar(self, class_getInstanceVariable(object_getClass(self), "_idleTextView"))) return;
    dh_orig(self, sel, str);
}
static void *dh_swz(void *a) {
    for (int i = 0; i < 600; i++, usleep(100000)) {
        void *c = objc_getClass("SBRootFolderView"); if (!c) continue;
        void *m = class_getInstanceMethod(c, sel_registerName("setIdleText:"));
        if (m) { dh_orig = method_getImplementation(m); method_setImplementation(m, (void *)dh_new); }
        break;
    }
    return 0;
}
/* iOS 7 connectx(s, src, srclen, dst, dstlen, ifscope, aid, cid) shares syscall #447 with iOS 10's sa_endpoints_t connectx -> EINVAL (22).
 * Route iOS 7 connectx() to plain connect(s, dst, dstlen) so CFNetwork, geod (Maps), apt (Cydia), and locationd all connect cleanly. */
extern int connect(int, const void *, uint32_t);
extern int connectx(int, const void *, uint32_t, const void *, uint32_t, uint32_t, uint32_t, uint32_t *);
static int my_connectx(int s, const void *src, uint32_t srclen, const void *dst, uint32_t dstlen, uint32_t ifscope, uint32_t aid, uint32_t *cid) {
    (void)src; (void)srclen; (void)ifscope; (void)aid;
    if (cid) *cid = 1;
    return connect(s, dst, dstlen);
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab8[] = {{(void *)my_connectx, (void *)connectx}};

extern int setenv(const char *, const char *, int);
extern long sysconf(int);
extern int madvise(void *, size_t, int);
extern int munmap(void *, size_t);
static int is_wk_proc(void) {
    static int v = -1;
    if (v < 0) {
        const char *p = getprogname();
        v = (p && (!strcmp(p, "MobileSafari") || !strcmp(p, "Web") || !strcmp(p, "WebSheet") || !strcmp(p, "WebViewService"))) ? 1 : 0;
    }
    return v;
}
/* me.lululab.wk's 32-bit WebKit bmalloc calls sysconf(_SC_PAGESIZE) (29), which returns 4096 on iOS 7
 * userland even though the iOS 10 arm64 kernel uses 16 KB pages. That makes bmalloc's 4 KB madvise/munmap
 * calls zero/unmap live adjacent 4 KB sub-pages. Report 16384 and align madvise/munmap inward to 16 KB. */
static long my_sysconf(int name) {
    if (name == 29 && is_wk_proc()) return 16384;
    return sysconf(name);
}
static int my_madvise(void *addr, size_t len, int advice) {
    if (is_wk_proc() && (advice == 4 || advice == 5 || advice == 7)) {
        uintptr_t s = ((uintptr_t)addr + 0x3fffu) & ~0x3fffu;
        uintptr_t e = ((uintptr_t)addr + len) & ~0x3fffu;
        if (e <= s) return 0;
        return madvise((void *)s, (size_t)(e - s), advice);
    }
    return madvise(addr, len, advice);
}
static int my_munmap(void *addr, size_t len) {
    if (is_wk_proc() && (((uintptr_t)addr & 0x3fffu) || (len & 0x3fffu))) {
        uintptr_t s = ((uintptr_t)addr + 0x3fffu) & ~0x3fffu;
        uintptr_t e = ((uintptr_t)addr + len) & ~0x3fffu;
        if (e <= s) return 0;
        return munmap((void *)s, (size_t)(e - s));
    }
    return munmap(addr, len);
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab9[] = {
    {(void *)my_sysconf, (void *)sysconf},
    {(void *)my_madvise, (void *)madvise},
    {(void *)my_munmap,  (void *)munmap},
};

__attribute__((constructor)) static void dh_init(void) {
    const char *p = getprogname();
    if (!p) return;
    if (!strcmp(p, "SpringBoard")) { void *t; pthread_create(&t, 0, dh_swz, 0); }
}


