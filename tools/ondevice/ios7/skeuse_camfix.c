/* mediaserverd only (its launchd plist adds this to DYLD_INSERT_LIBRARIES).
 * HDR.videoprocessor's OpenGLWrapper reads GL limits into heap fields only when a GL context exists; with none they stay uninitialised
 * and `new float[n]` throws bad_alloc, killing mediaserverd. When that plugin loads, point its operator new/new[] symbol pointers at a
 * zeroing allocator (no interposing, so nothing else in the process is touched). */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
extern void _dyld_register_func_for_add_image(void (*)(const struct mach_header *, intptr_t));
static void *znw(unsigned long n) { return calloc(1, n ? n : 1); }

static void patch(const struct mach_header *mh, intptr_t slide) {
    const struct load_command *lc = (const void *)((const char *)mh + sizeof(struct mach_header));
    const struct symtab_command *st = 0; const struct dysymtab_command *ds = 0; const struct segment_command *le = 0;
    for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd == LC_SYMTAB) st = (const void *)lc;
        else if (lc->cmd == LC_DYSYMTAB) ds = (const void *)lc;
        else if (lc->cmd == LC_SEGMENT && !strcmp(((const struct segment_command *)lc)->segname, "__LINKEDIT")) le = (const void *)lc;
    }
    if (!st || !ds || !le) return;
    uintptr_t base = le->vmaddr + slide - le->fileoff;
    const struct nlist *syms = (const void *)(base + st->symoff); const char *strs = (const char *)(base + st->stroff);
    const uint32_t *ind = (const void *)(base + ds->indirectsymoff);
    lc = (const void *)((const char *)mh + sizeof(struct mach_header));
    for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd != LC_SEGMENT) continue;
        const struct segment_command *sg = (const void *)lc; const struct section *s = (const void *)(sg + 1);
        for (uint32_t k = 0; k < sg->nsects; k++, s++) {
            uint32_t t = s->flags & SECTION_TYPE;
            if (t != S_LAZY_SYMBOL_POINTERS && t != S_NON_LAZY_SYMBOL_POINTERS) continue;
            void **p = (void **)(s->addr + slide);
            for (uint32_t j = 0; j < s->size / 4; j++) {
                uint32_t si = ind[s->reserved1 + j];
                if (si == INDIRECT_SYMBOL_LOCAL || si == INDIRECT_SYMBOL_ABS || si >= st->nsyms) continue;
                const char *nm = strs + syms[si].n_un.n_strx;
                if (!strcmp(nm, "__Znwj") || !strcmp(nm, "__Znaj") || !strcmp(nm, "__Znwm") || !strcmp(nm, "__Znam")) p[j] = (void *)znw;
            }
        }
    }
}
static void added(const struct mach_header *mh, intptr_t slide) {
    Dl_info di; if (!dladdr(mh, &di) || !di.dli_fname || !strstr(di.dli_fname, "HDR.videoprocessor")) return;
    patch(mh, slide);
}
__attribute__((constructor)) static void camfix_init(void) { _dyld_register_func_for_add_image(added); }

struct interpose { void *r, *o; };
extern unsigned long IOSurfaceGetWidth(void *); extern unsigned long IOSurfaceGetHeight(void *); extern unsigned IOSurfaceGetPixelFormat(void *); extern unsigned long IOSurfaceGetPlaneCount(void *);
/* The iOS 10 accelerator has no selector for iOS 7's TransferSurface (kernel "outputCount mismatch", e00002c2). Celestial uses it to turn the
   plug-in's BGRA preview buffer into the 420v/420f frames a data output asks for, so do that conversion on the CPU. */
extern int IOSurfaceLock(void *, unsigned, unsigned *); extern int IOSurfaceUnlock(void *, unsigned, unsigned *);
extern void *IOSurfaceGetBaseAddressOfPlane(void *, unsigned long); extern unsigned long IOSurfaceGetBytesPerRowOfPlane(void *, unsigned long);
extern void *IOSurfaceGetBaseAddress(void *); extern unsigned long IOSurfaceGetBytesPerRow(void *);
static int sw_bgra_to_420(void *src, void *dst) {
    unsigned pf = IOSurfaceGetPixelFormat(dst); int full = pf == 0x34323066;
    if (IOSurfaceGetPixelFormat(src) != 0x42475241 || (pf != 0x34323076 && !full) || IOSurfaceGetPlaneCount(dst) != 2) return -1;
    unsigned long w = IOSurfaceGetWidth(src), h = IOSurfaceGetHeight(src), dw = IOSurfaceGetWidth(dst), dh = IOSurfaceGetHeight(dst);
    if (dw < w) w = dw; if (dh < h) h = dh;
    if (IOSurfaceLock(src, 1, 0) || IOSurfaceLock(dst, 0, 0)) return -1;
    const unsigned char *s = IOSurfaceGetBaseAddress(src); unsigned long sb = IOSurfaceGetBytesPerRow(src);
    unsigned char *y = IOSurfaceGetBaseAddressOfPlane(dst, 0), *c = IOSurfaceGetBaseAddressOfPlane(dst, 1);
    unsigned long yb = IOSurfaceGetBytesPerRowOfPlane(dst, 0), cb = IOSurfaceGetBytesPerRowOfPlane(dst, 1);
    for (unsigned long j = 0; j < h; j++) for (unsigned long i = 0; i < w; i++) {
        const unsigned char *p = s + j * sb + i * 4; int B = p[0], G = p[1], R = p[2];
        int Y = full ? (77 * R + 150 * G + 29 * B) >> 8 : 16 + ((66 * R + 129 * G + 25 * B + 128) >> 8);
        y[j * yb + i] = Y > 255 ? 255 : Y;
        if (!(j & 1) && !(i & 1)) {
            int U, V;
            if (full) { U = 128 + ((-43 * R - 85 * G + 128 * B) >> 8); V = 128 + ((128 * R - 107 * G - 21 * B) >> 8); }
            else { U = 128 + ((-38 * R - 74 * G + 112 * B + 128) >> 8); V = 128 + ((112 * R - 94 * G - 18 * B + 128) >> 8); }
            unsigned char *q = c + (j >> 1) * cb + i; q[0] = U < 0 ? 0 : U > 255 ? 255 : U; q[1] = V < 0 ? 0 : V > 255 ? 255 : V;
        }
    }
    IOSurfaceUnlock(dst, 0, 0); IOSurfaceUnlock(src, 1, 0); return 0;
}
/* The real entry points take up to ~15 stack words (BlitSurface reads 15), so forward 20 of them rather than the register args only. */
#define WRAP(n) extern int IOSurfaceAccelerator##n(void *, void *, void *, void *, ...); \
    static int w_##n(void *ac, void *src, void *dst, void *d, unsigned s0, unsigned s1, unsigned s2, unsigned s3, unsigned s4, unsigned s5, unsigned s6, \
                     unsigned s7, unsigned s8, unsigned s9, unsigned s10, unsigned s11, unsigned s12, unsigned s13, unsigned s14, unsigned s15) { \
        if (src && dst && (IOSurfaceGetWidth(src) != IOSurfaceGetWidth(dst) || IOSurfaceGetHeight(src) != IOSurfaceGetHeight(dst))) { \
            if (!sw_blit(src, dst, 0)) return 0; \
        } \
        int r = IOSurfaceAccelerator##n(ac, src, dst, d, s0, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15); \
        if (r && src && dst && (!sw_bgra_to_420(src, dst) || !sw_blit(src, dst, 0))) r = 0; return r; }
/* BlitSurface (preview layer path; the iOS 10 kernel has no selector for it either): src is arg 1, dst is the 5th stack word. Scales to the dst size and,
   when the dst is the src turned on its side, rotates 90 degrees clockwise (the rear sensor is landscape, the preview portrait). Reads 420v/420f/BGRA,
   writes 420v/420f/BGRA. */
static int px_fmt_ok(void *s) { unsigned f = IOSurfaceGetPixelFormat(s); return f == 0x42475241 || ((f == 0x34323076 || f == 0x34323066) && IOSurfaceGetPlaneCount(s) == 2); }
static void px_rgb(void *s, unsigned f, const unsigned char *b0, unsigned long bb0, const unsigned char *b1, unsigned long bb1, unsigned long x, unsigned long y, int *R, int *G, int *B) {
    if (f == 0x42475241) { const unsigned char *p = b0 + y * bb0 + x * 4; *B = p[0]; *G = p[1]; *R = p[2]; return; }
    int Y = b0[y * bb0 + x]; const unsigned char *c = b1 + (y >> 1) * bb1 + (x & ~1ul); int U = c[0] - 128, V = c[1] - 128;
    if (f == 0x34323076) { Y = (Y - 16) * 298; *R = (Y + 409 * V + 128) >> 8; *G = (Y - 100 * U - 208 * V + 128) >> 8; *B = (Y + 516 * U + 128) >> 8; }
    else { *R = Y + ((359 * V) >> 8); *G = Y - ((88 * U + 183 * V) >> 8); *B = Y + ((454 * U) >> 8); }
}
static int cl(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static int sw_blit_rect(void *src, void *dst, int allow_rot,
                        unsigned sx0, unsigned sy0, unsigned srw, unsigned srh,
                        unsigned dx0, unsigned dy0, unsigned drw, unsigned drh) {
    if (!src || !dst || !px_fmt_ok(src) || !px_fmt_ok(dst)) return -1;
    unsigned sf = IOSurfaceGetPixelFormat(src), df = IOSurfaceGetPixelFormat(dst);
    unsigned long sw = IOSurfaceGetWidth(src), sh = IOSurfaceGetHeight(src), dw = IOSurfaceGetWidth(dst), dh = IOSurfaceGetHeight(dst);
    if (!srw || !srh || sx0 + srw > sw || sy0 + srh > sh) { sx0 = 0; sy0 = 0; srw = (unsigned)sw; srh = (unsigned)sh; }
    if (!drw || !drh || dx0 + drw > dw || dy0 + drh > dh) { dx0 = 0; dy0 = 0; drw = (unsigned)dw; drh = (unsigned)dh; }
    int rot = allow_rot && ((srw > srh && drw < drh) || (srw < srh && drw > drh));
    if (IOSurfaceLock(src, 1, 0)) return -1;
    if (IOSurfaceLock(dst, 0, 0)) { IOSurfaceUnlock(src, 1, 0); return -1; }
    int sp = sf != 0x42475241, dp = df != 0x42475241;
    const unsigned char *s0 = sp ? IOSurfaceGetBaseAddressOfPlane(src, 0) : IOSurfaceGetBaseAddress(src), *s1 = sp ? IOSurfaceGetBaseAddressOfPlane(src, 1) : 0;
    unsigned long sb0 = sp ? IOSurfaceGetBytesPerRowOfPlane(src, 0) : IOSurfaceGetBytesPerRow(src), sb1 = sp ? IOSurfaceGetBytesPerRowOfPlane(src, 1) : 0;
    unsigned char *d0 = dp ? IOSurfaceGetBaseAddressOfPlane(dst, 0) : IOSurfaceGetBaseAddress(dst), *d1 = dp ? IOSurfaceGetBaseAddressOfPlane(dst, 1) : 0;
    unsigned long db0 = dp ? IOSurfaceGetBytesPerRowOfPlane(dst, 0) : IOSurfaceGetBytesPerRow(dst), db1 = dp ? IOSurfaceGetBytesPerRowOfPlane(dst, 1) : 0;
    if (dp && (dx0 || dy0 || drw < dw || drh < dh)) {
        memset(d0, 16, dh * db0);
        memset(d1, 128, (dh >> 1) * db1);
    }
    if (sp && dp && sf == df) {
        /* Fast direct NV12 -> NV12 copy/scale/rotate without YUV->RGB->YUV round-trip */
        for (unsigned long y = 0; y < drh; y++) {
            unsigned long dy = dy0 + y;
            unsigned char *ydst = d0 + dy * db0 + dx0;
            unsigned char *cdst = (!(dy & 1)) ? (d1 + (dy >> 1) * db1 + (dx0 & ~1ul)) : 0;
            if (rot) {
                unsigned long sx = sx0 + y * srw / drh;
                unsigned long sxh = sx & ~1ul;
                for (unsigned long x = 0; x < drw; x++) {
                    unsigned long sy = sy0 + srh - 1 - x * srh / drw;
                    ydst[x] = s0[sy * sb0 + sx];
                    if (cdst && !(x & 1)) {
                        const unsigned char *c = s1 + (sy >> 1) * sb1 + sxh;
                        cdst[x] = c[0]; cdst[x + 1] = c[1];
                    }
                }
            } else {
                unsigned long sy = sy0 + y * srh / drh;
                const unsigned char *ysrc = s0 + sy * sb0 + sx0;
                const unsigned char *csrc = s1 + (sy >> 1) * sb1;
                for (unsigned long x = 0; x < drw; x++) {
                    unsigned long sx = x * srw / drw;
                    ydst[x] = ysrc[sx];
                    if (cdst && !(x & 1)) {
                        const unsigned char *c = csrc + ((sx0 + sx) & ~1ul);
                        cdst[x] = c[0]; cdst[x + 1] = c[1];
                    }
                }
            }
        }
    } else {
        for (unsigned long y = 0; y < drh; y++) for (unsigned long x = 0; x < drw; x++) {
            unsigned long sx, sy;
            if (rot) { sx = sx0 + y * srw / drh; sy = sy0 + srh - 1 - x * srh / drw; }
            else { sx = sx0 + x * srw / drw; sy = sy0 + y * srh / drh; }
            int R, G, B; px_rgb(src, sf, s0, sb0, s1, sb1, sx, sy, &R, &G, &B); R = cl(R); G = cl(G); B = cl(B);
            unsigned long dx = dx0 + x, dy = dy0 + y;
            if (!dp) { unsigned char *p = d0 + dy * db0 + dx * 4; p[0] = B; p[1] = G; p[2] = R; p[3] = 255; continue; }
            int full = df == 0x34323066;
            d0[dy * db0 + dx] = full ? cl((77 * R + 150 * G + 29 * B) >> 8) : cl(16 + ((66 * R + 129 * G + 25 * B + 128) >> 8));
            if (!(dy & 1) && !(dx & 1)) {
                int U = full ? 128 + ((-43 * R - 85 * G + 128 * B) >> 8) : 128 + ((-38 * R - 74 * G + 112 * B + 128) >> 8);
                int V = full ? 128 + ((128 * R - 107 * G - 21 * B) >> 8) : 128 + ((112 * R - 94 * G - 18 * B + 128) >> 8);
                unsigned char *q = d1 + (dy >> 1) * db1 + dx; q[0] = cl(U); q[1] = cl(V);
            }
        }
    }
    IOSurfaceUnlock(dst, 0, 0); IOSurfaceUnlock(src, 1, 0); return 0;
}
static int sw_blit(void *src, void *dst, int allow_rot) {
    return sw_blit_rect(src, dst, allow_rot, 0, 0, 0, 0, 0, 0, 0, 0);
}
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <dispatch/dispatch.h>
#include <CoreFoundation/CoreFoundation.h>
extern int IOSurfaceAcceleratorBlitSurface(void *, void *, void *, void *, ...);
static int w_BlitSurface(void *ac, void *src, void *a2, void *a3, unsigned s0, unsigned s1, unsigned s2, unsigned s3, void *dst, unsigned s5, unsigned s6, unsigned s7,
                         unsigned s8, unsigned s9, unsigned s10, unsigned s11, unsigned s12, unsigned s13, unsigned s14, unsigned s15) {
    int r0 = IOSurfaceAcceleratorBlitSurface(ac, src, a2, a3, s0, s1, s2, s3, dst, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15);
    int r = r0;
    static int lcnt;
    if (r && ++lcnt <= 4) {
        char dbuf[256] = "(null)";
        if (s11) {
            CFStringRef ds = CFCopyDescription((CFTypeRef)(uintptr_t)s11);
            if (ds) { CFStringGetCString(ds, dbuf, sizeof dbuf, kCFStringEncodingUTF8); CFRelease(ds); }
        }
        int fd = open("/private/var/tmp/skeuse_camfix.log", 0x209, 0666);
        if (fd >= 0) {
            char b[512];
            int n = snprintf(b, sizeof b, "Blit #%d src=%lux%lu(%lx) rect=(%u,%u,%u,%u) dst=%lux%lu(%lx) rect=(%u,%u,%u,%u) opt=%s\n",
                lcnt, src ? IOSurfaceGetWidth(src) : 0ul, src ? IOSurfaceGetHeight(src) : 0ul, src ? (unsigned long)IOSurfaceGetPixelFormat(src) : 0ul,
                (unsigned)(uintptr_t)a2, (unsigned)(uintptr_t)a3, s0, s1,
                dst ? IOSurfaceGetWidth(dst) : 0ul, dst ? IOSurfaceGetHeight(dst) : 0ul, dst ? (unsigned long)IOSurfaceGetPixelFormat(dst) : 0ul,
                s5, s6, s7, s8, dbuf);
            if (n > 0) { if ((size_t)n >= sizeof b) n = sizeof b - 1; write(fd, b, (unsigned)n); }
            close(fd);
        }
    }
    if (r && !sw_blit_rect(src, dst, 1, (unsigned)(uintptr_t)a2, (unsigned)(uintptr_t)a3, s0, s1, s5, s6, s7, s8)) {
        r = 0;
        if (s12) {
            void (*cb)(void *, int, void *) = (void (*)(void *, int, void *))(uintptr_t)s12;
            void *rc1 = (void *)(uintptr_t)s13;
            void *rc2 = (void *)(uintptr_t)s14;
            dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_HIGH, 0), ^{
                cb(rc1, 0, rc2);
            });
        }
    }
    return r; }
WRAP(TransformSurface) WRAP(TransferSurface) WRAP(TransferSurfaceWithSwap)
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tabts[] = {
    {(void *)w_TransformSurface, (void *)IOSurfaceAcceleratorTransformSurface}, {(void *)w_TransferSurface, (void *)IOSurfaceAcceleratorTransferSurface},
    {(void *)w_BlitSurface, (void *)IOSurfaceAcceleratorBlitSurface}, {(void *)w_TransferSurfaceWithSwap, (void *)IOSurfaceAcceleratorTransferSurfaceWithSwap}};
