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
/* skeuse_jpegtest <in.jpg> <out.ppm> <maxpixel>: decode through ImageIO exactly as Photos/Preferences do
 * (CGImageSourceCreateThumbnailAtIndex) and dump RGB. Used to see whether the JPEG path corrupts pixels. */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const void *R;
static void *sym(const char *n) { void *p = dlsym(RTLD_DEFAULT, n); if (!p) { fprintf(stderr, "no %s\n", n); exit(2); } return p; }

int main(int argc, char **argv) {
    if (argc < 4) return 1;
    dlopen("/System/Library/Frameworks/ImageIO.framework/ImageIO", RTLD_NOW);
    dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_NOW);
    dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    R (*StrC)(R, const char *, unsigned) = sym("CFStringCreateWithCString");
    R (*URLP)(R, R, int, int) = sym("CFURLCreateWithFileSystemPath");
    R (*Src)(R, R) = sym("CGImageSourceCreateWithURL");
    R (*Dict)(R, R *, R *, long, R, R) = sym("CFDictionaryCreate");
    R (*Num)(R, int, const void *) = sym("CFNumberCreate");
    R (*Thumb)(R, long, R) = sym("CGImageSourceCreateThumbnailAtIndex");
    R (*CS)(void) = sym("CGColorSpaceCreateDeviceRGB");
    R (*Ctx)(void *, unsigned long, unsigned long, unsigned long, unsigned long, R, unsigned) = sym("CGBitmapContextCreate");
    void (*Draw)(R, float, float, float, float, R) = sym("CGContextDrawImage");
    unsigned long (*W)(R) = sym("CGImageGetWidth"), (*H)(R) = sym("CGImageGetHeight");
    R kA = *(R *)sym("kCGImageSourceCreateThumbnailFromImageAlways"), kM = *(R *)sym("kCGImageSourceThumbnailMaxPixelSize"),
      kT = *(R *)sym("kCGImageSourceCreateThumbnailWithTransform");
    R kcb = sym("kCFTypeDictionaryKeyCallBacks"), vcb = sym("kCFTypeDictionaryValueCallBacks"), kTrue = *(R *)sym("kCFBooleanTrue");

    R path = StrC(NULL, argv[1], 0x08000100), url = URLP(NULL, path, 0, 0), src = Src(url, NULL);
    if (!src) { fprintf(stderr, "no image source\n"); return 3; }
    int mx = atoi(argv[3]); R n = Num(NULL, 3, &mx);
    R ks[3] = { kA, kM, kT }, vs[3] = { kTrue, n, kTrue };
    R opt = Dict(NULL, ks, vs, 3, kcb, vcb);
    R img = Thumb(src, 0, opt);
    if (!img) { fprintf(stderr, "no thumbnail\n"); return 4; }
    unsigned long w = W(img), h = H(img);
    if (argc > 4) {   /* raw: the decoded buffer straight from the image's data provider, no CoreGraphics drawing */
        R (*Prov)(R) = sym("CGImageGetDataProvider"), (*Copy)(R) = sym("CGDataProviderCopyData");
        long (*Len)(R) = sym("CFDataGetLength"); const unsigned char *(*Ptr)(R) = sym("CFDataGetBytePtr");
        unsigned long (*Bpr)(R) = sym("CGImageGetBytesPerRow"), (*Bpp)(R) = sym("CGImageGetBitsPerPixel");
        R d = Copy(Prov(img)); long n = Len(d); const unsigned char *p = Ptr(d);
        FILE *f = fopen(argv[2], "wb"); fwrite(p, 1, n, f); fclose(f);
        long nz = 0, mxv = 0; for (long i = 0; i < n; i++) { if (p[i]) nz++; if (p[i] > mxv) mxv = p[i]; }
        printf("raw %lux%lu bpr=%lu bpp=%lu bytes=%ld nonzero=%ld max=%ld\n", w, h, Bpr(img), Bpp(img), n, nz, mxv); return 0;
    }
    unsigned char *buf = calloc(w * h, 4);
    if (getenv("BPC5")) {   /* draw into a 16-bit xRRRRRGGGGGBBBBB context (what the thumbnail store uses), dump as RGB */
        unsigned bi5 = getenv("BI5") ? (unsigned)strtoul(getenv("BI5"), 0, 0) : 6;
        R c5 = Ctx(buf, w, h, 5, w * 2, CS(), bi5);
        printf("c5=%p bi=%#x\n", c5, bi5);
        if (c5) {
            if (getenv("FILL")) { void (*Col)(R, float, float, float, float) = sym("CGContextSetRGBFillColor");
                void (*Rect)(R, float, float, float, float) = sym("CGContextFillRect");
                Col(c5, 0.5f, 0.5f, 0.5f, 1); Rect(c5, 0, 0, (float)w, (float)h);
                unsigned hist[8] = {0}; for (unsigned long i = 0; i < w * h; i++) { unsigned v = buf[2*i] | (buf[2*i+1] << 8); hist[(v >> 5) & 7]++; }
                printf("fill gray: G-bits histogram:"); for (int k = 0; k < 8; k++) printf(" %u", hist[k]); printf("\n");
                printf("first px: %02x%02x %02x%02x %02x%02x\n", buf[1], buf[0], buf[3], buf[2], buf[5], buf[4]); }
            else Draw(c5, 0, 0, (float)w, (float)h, img);
            FILE *f5 = fopen(argv[2], "wb"); fprintf(f5, "P6\n%lu %lu\n255\n", w, h);
            for (unsigned long i = 0; i < w * h; i++) { unsigned v = (buf[2*i] << 8) | buf[2*i+1];   /* default 16-bit order is big-endian */
                unsigned char px[3] = { ((v >> 10) & 31) * 255 / 31, ((v >> 5) & 31) * 255 / 31, (v & 31) * 255 / 31 }; fwrite(px, 1, 3, f5); }
            fclose(f5); return 0; }
    }
    unsigned bi = argc > 3 && getenv("BI") ? (unsigned)strtoul(getenv("BI"), 0, 0) : 1; /* default PremultipliedLast */
    R ctx = Ctx(buf, w, h, 8, w * 4, CS(), bi);
    if (getenv("FILL")) {   /* sanity: does a plain fill land in the buffer? */
        void (*Col)(R, float, float, float, float) = sym("CGContextSetRGBFillColor");
        void (*Rect)(R, float, float, float, float) = sym("CGContextFillRect");
        Col(ctx, 1, 0.5f, 0, 1); Rect(ctx, 0, 0, (float)w / 2, (float)h / 2);
    } else Draw(ctx, 0, 0, (float)w, (float)h, img);
    { void *(*GD)(R) = sym("CGBitmapContextGetData"); unsigned char *q = GD(ctx);
      long nz = 0, nq = 0; for (unsigned long i = 0; i < w * h * 4; i++) { if (buf[i]) nz++; if (q && q[i]) nq++; }
      printf("ctx=%p data=%p buf=%p bi=%#x nonzero(buf)=%ld nonzero(ctxdata)=%ld\n", ctx, q, buf, bi, nz, nq); }
    FILE *f = fopen(argv[2], "wb"); fprintf(f, "P6\n%lu %lu\n255\n", w, h);
    for (unsigned long i = 0; i < w * h; i++) fwrite(buf + 4 * i, 1, 3, f);
    fclose(f); printf("ok %lux%lu\n", w, h); return 0;
}
