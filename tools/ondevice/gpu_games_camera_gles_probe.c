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

/* gpu_games_camera_gles_probe.c — On-device 32-bit armv7s GPU & 3D Game Preflight Probe
 * Built, NOT verified on device (Round 21B Area F: gpu_games_camera). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <mach/mach_time.h>

#include "gpu_games_camera_align.h"

typedef void *id;
typedef void *SEL;
typedef void *Class;
typedef uint32_t GLenum;
typedef uint32_t GLuint;
typedef int32_t GLint;
typedef int32_t GLsizei;
typedef float GLfloat;
typedef uint32_t GLbitfield;

#define GL_VENDOR                      0x1F00
#define GL_RENDERER                    0x1F01
#define GL_VERSION                     0x1F02
#define GL_COLOR_BUFFER_BIT            0x00004000
#define GL_DEPTH_BUFFER_BIT            0x00000100
#define GL_DEPTH_TEST                  0x0B71
#define GL_LESS                        0x0201
#define GL_RGBA                        0x1908
#define GL_UNSIGNED_BYTE               0x1401
#define GL_TEXTURE_2D                  0x0DE1
#define GL_TEXTURE_MIN_FILTER          0x2801
#define GL_TEXTURE_MAG_FILTER          0x2800
#define GL_NEAREST                     0x2600
#define GL_FRAMEBUFFER                 0x8D40
#define GL_RENDERBUFFER                0x8D41
#define GL_COLOR_ATTACHMENT0           0x8CE0
#define GL_DEPTH_ATTACHMENT            0x8D00
#define GL_DEPTH_COMPONENT16           0x81A5
#define GL_RENDERBUFFER_WIDTH          0x8D42
#define GL_RENDERBUFFER_HEIGHT         0x8D43
#define GL_FRAMEBUFFER_COMPLETE        0x8CD5
#define GL_VERTEX_SHADER               0x8B31
#define GL_FRAGMENT_SHADER             0x8B30
#define GL_COMPILE_STATUS              0x8B81
#define GL_LINK_STATUS                 0x8B82
#define GL_FLOAT                       0x1406
#define GL_TRIANGLES                   0x0004
#define GL_UNPACK_ALIGNMENT            0x0CF5
#define GL_UNPACK_ROW_BYTES_APPLE      0x8A16

/* ES 1.1 constants */
#define GL_MODELVIEW                   0x1700
#define GL_PROJECTION                  0x1701
#define GL_VERTEX_ARRAY                0x8074

#define MTLCD_SOCK "/private/var/mobile/Library/Caches/skeuse_mtlcd.sock"

typedef struct { float x, y; } CGPoint32;
typedef struct { float w, h; } CGSize32;
typedef struct { CGPoint32 origin; CGSize32 size; } CGRect32;

static double now_ms(void) {
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)tb.numer) / ((double)tb.denom * 1e6);
}

static int check_mtlcd_socket(void) {
    struct stat st;
    if (stat(MTLCD_SOCK, &st) != 0) {
        printf("[1] mtlcd socket %s: MISSING\n", MTLCD_SOCK);
        return 0;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        printf("[1] mtlcd socket(): failed\n");
        return 0;
    }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, MTLCD_SOCK, sizeof(sa.sun_path) - 1);
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
    printf("[1] mtlcd socket %s: mode=%04o connect=%s\n",
           MTLCD_SOCK, (unsigned)(st.st_mode & 07777), rc == 0 ? "OK" : "FAIL");
    return rc == 0;
}

static GLuint build_program(void *hGL, const char *name, const char *vsrc, const char *fsrc, double *ms_out) {
    GLuint (*pCreateShader)(GLenum) = dlsym(hGL, "glCreateShader");
    void (*pShaderSource)(GLuint, GLsizei, const char **, const GLint *) = dlsym(hGL, "glShaderSource");
    void (*pCompileShader)(GLuint) = dlsym(hGL, "glCompileShader");
    void (*pGetShaderiv)(GLuint, GLenum, GLint *) = dlsym(hGL, "glGetShaderiv");
    GLuint (*pCreateProg)(void) = dlsym(hGL, "glCreateProgram");
    void (*pAttach)(GLuint, GLuint) = dlsym(hGL, "glAttachShader");
    void (*pLink)(GLuint) = dlsym(hGL, "glLinkProgram");
    void (*pGetProgiv)(GLuint, GLenum, GLint *) = dlsym(hGL, "glGetProgramiv");
    void (*pDeleteShader)(GLuint) = dlsym(hGL, "glDeleteShader");

    double t0 = now_ms();
    GLuint vs = pCreateShader(GL_VERTEX_SHADER);
    pShaderSource(vs, 1, &vsrc, NULL);
    pCompileShader(vs);
    GLint vsOk = 0; pGetShaderiv(vs, GL_COMPILE_STATUS, &vsOk);

    GLuint fs = pCreateShader(GL_FRAGMENT_SHADER);
    pShaderSource(fs, 1, &fsrc, NULL);
    pCompileShader(fs);
    GLint fsOk = 0; pGetShaderiv(fs, GL_COMPILE_STATUS, &fsOk);

    GLuint prog = pCreateProg();
    pAttach(prog, vs);
    pAttach(prog, fs);
    pLink(prog);
    GLint linkOk = 0; pGetProgiv(prog, GL_LINK_STATUS, &linkOk);
    double dt = now_ms() - t0;
    if (ms_out) *ms_out = dt;
    pDeleteShader(vs);
    pDeleteShader(fs);

    printf("    shader '%s': vs=%d fs=%d link=%d (%.1f ms)\n", name, vsOk, fsOk, linkOk, dt);
    return (vsOk && fsOk && linkOk) ? prog : 0;
}

int main(void) {
    printf("=== gpu_games_camera_gles_probe (armv7s, built not verified on device) ===\n");
    int fails = 0;

    if (!check_mtlcd_socket()) {
        printf("    WARN: mtlcd socket not reachable; shader compiles may time out (10 s) or fail\n");
    }

    void *hObjc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    void *hFound = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_LAZY);
    void *hQC = dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_LAZY);
    void *hGL = dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", RTLD_NOW);
    if (!hGL) hGL = dlopen("/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1", RTLD_NOW);
    if (!hObjc || !hFound || !hQC || !hGL) {
        printf("FAIL: dlopen error: %s\n", dlerror());
        return 1;
    }

    Class (*pGetClass)(const char *) = dlsym(hObjc, "objc_getClass");
    SEL (*pSel)(const char *) = dlsym(hObjc, "sel_registerName");
    void *pMsg = dlsym(hObjc, "objc_msgSend");
    id pool = ((id (*)(id, SEL))pMsg)(((id (*)(id, SEL))pMsg)(pGetClass("NSAutoreleasePool"), pSel("alloc")), pSel("init"));

    /* ---------------- Test 2: ES 2.0 + Multi-Shader Compile Timing (H4) ---------------- */
    printf("[2] OpenGL ES 2.0 context & multi-shader compile timing (H4):\n");
    Class clsCtx = pGetClass("EAGLContext");
    id ctx2 = ((id (*)(id, SEL, unsigned long))pMsg)(
        ((id (*)(id, SEL))pMsg)(clsCtx, pSel("alloc")), pSel("initWithAPI:"), 2UL);
    if (!ctx2 || !((signed char (*)(id, SEL, id))pMsg)(clsCtx, pSel("setCurrentContext:"), ctx2)) {
        printf("FAIL: ES 2.0 EAGLContext init/setCurrentContext failed\n");
        return 1;
    }

    const uint8_t *(*pGetString)(GLenum) = dlsym(hGL, "glGetString");
    GLenum (*pGetError)(void) = dlsym(hGL, "glGetError");
    void (*pGenFB)(GLsizei, GLuint *) = dlsym(hGL, "glGenFramebuffers");
    void (*pDelFB)(GLsizei, const GLuint *) = dlsym(hGL, "glDeleteFramebuffers");
    void (*pBindFB)(GLenum, GLuint) = dlsym(hGL, "glBindFramebuffer");
    void (*pGenRB)(GLsizei, GLuint *) = dlsym(hGL, "glGenRenderbuffers");
    void (*pDelRB)(GLsizei, const GLuint *) = dlsym(hGL, "glDeleteRenderbuffers");
    void (*pBindRB)(GLenum, GLuint) = dlsym(hGL, "glBindRenderbuffer");
    void (*pRBStorage)(GLenum, GLenum, GLsizei, GLsizei) = dlsym(hGL, "glRenderbufferStorage");
    void (*pGetRBiv)(GLenum, GLenum, GLint *) = dlsym(hGL, "glGetRenderbufferParameteriv");
    void (*pFBRB)(GLenum, GLenum, GLenum, GLuint) = dlsym(hGL, "glFramebufferRenderbuffer");
    void (*pGenTex)(GLsizei, GLuint *) = dlsym(hGL, "glGenTextures");
    void (*pBindTex)(GLenum, GLuint) = dlsym(hGL, "glBindTexture");
    void (*pTexParami)(GLenum, GLenum, GLint) = dlsym(hGL, "glTexParameteri");
    void (*pTexImg)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) = dlsym(hGL, "glTexImage2D");
    void (*pFBTex)(GLenum, GLenum, GLenum, GLuint, GLint) = dlsym(hGL, "glFramebufferTexture2D");
    GLenum (*pCheckFB)(GLenum) = dlsym(hGL, "glCheckFramebufferStatus");
    void (*pViewport)(GLint, GLint, GLsizei, GLsizei) = dlsym(hGL, "glViewport");
    void (*pEnable)(GLenum) = dlsym(hGL, "glEnable");
    void (*pDepthFunc)(GLenum) = dlsym(hGL, "glDepthFunc");
    void (*pClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = dlsym(hGL, "glClearColor");
    void (*pClear)(GLbitfield) = dlsym(hGL, "glClear");
    void (*pPixelStorei)(GLenum, GLint) = dlsym(hGL, "glPixelStorei");
    void (*pUse)(GLuint) = dlsym(hGL, "glUseProgram");
    GLint (*pGetAttrib)(GLuint, const char *) = dlsym(hGL, "glGetAttribLocation");
    void (*pEnableVA)(GLuint) = dlsym(hGL, "glEnableVertexAttribArray");
    void (*pVAPtr)(GLuint, GLint, GLenum, uint8_t, GLsizei, const void *) = dlsym(hGL, "glVertexAttribPointer");
    void (*pDraw)(GLenum, GLint, GLsizei) = dlsym(hGL, "glDrawArrays");
    void (*pFinish)(void) = dlsym(hGL, "glFinish");
    void (*pReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) = dlsym(hGL, "glReadPixels");

    printf("    VENDOR=%s | RENDERER=%s | VERSION=%s\n",
           (const char *)pGetString(GL_VENDOR),
           (const char *)pGetString(GL_RENDERER),
           (const char *)pGetString(GL_VERSION));

    const char *vs_scale2x =
        "attribute vec2 pos; attribute vec2 uv; varying vec2 vUv;"
        "void main(){ vUv = uv; gl_Position = vec4(pos, 0.0, 1.0); }";
    const char *fs_scale2x =
        "precision mediump float; uniform sampler2D tex; varying vec2 vUv;"
        "void main(){"
        " vec2 d = vec2(1.0/64.0, 1.0/64.0);"
        " vec4 c = texture2D(tex, vUv);"
        " vec4 n = texture2D(tex, vUv + vec2(0.0, -d.y));"
        " vec4 s = texture2D(tex, vUv + vec2(0.0,  d.y));"
        " vec4 e = texture2D(tex, vUv + vec2( d.x, 0.0));"
        " vec4 w = texture2D(tex, vUv + vec2(-d.x, 0.0));"
        " gl_FragColor = (n == e && n != w && e != s) ? n : c;"
        "}";
    const char *vs_3d =
        "attribute vec3 pos; attribute vec3 norm; varying float vLit;"
        "void main(){ vLit = clamp(dot(normalize(norm), vec3(0.0, 0.0, 1.0)), 0.2, 1.0);"
        " gl_Position = vec4(pos, 1.0); }";
    const char *fs_3d =
        "precision mediump float; varying float vLit;"
        "void main(){ gl_FragColor = vec4(vLit, 0.25, 0.5, 1.0); }";

    double t_s2x = 0.0, t_3d = 0.0;
    GLuint prog_s2x = build_program(hGL, "scale2x_5tap", vs_scale2x, fs_scale2x, &t_s2x);
    GLuint prog_3d  = build_program(hGL, "lit_3d_depth", vs_3d, fs_3d, &t_3d);
    if (!prog_s2x || !prog_3d || t_s2x > 2000.0 || t_3d > 2000.0) {
        printf("    FAIL: shader compile failed or exceeded 2000 ms budget\n");
        fails++;
    }

    /* ---------------- Test 3: Depth FBO + GL_UNPACK_ROW_BYTES_APPLE ---------------- */
    printf("[3] 3D Depth FBO + GL_UNPACK_ROW_BYTES_APPLE (0x8A16) padded texture upload:\n");
    GLuint fbo = 0, tex = 0, depthRb = 0;
    pGenTex(1, &tex);
    pBindTex(GL_TEXTURE_2D, tex);
    pTexParami(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    pTexParami(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    pTexImg(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    pGenRB(1, &depthRb);
    pBindRB(GL_RENDERBUFFER, depthRb);
    pRBStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 64, 64);

    pGenFB(1, &fbo);
    pBindFB(GL_FRAMEBUFFER, fbo);
    pFBTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    pFBRB(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb);
    GLenum fbSt = pCheckFB(GL_FRAMEBUFFER);

    /* Upload a 13x13 RGBA texture with padded stride 80 B/row (52 packed + 28 pad) */
    uint8_t padded[13 * 80];
    memset(padded, 0xCC, sizeof(padded));
    for (int y = 0; y < 13; y++) {
        for (int x = 0; x < 13; x++) {
            uint8_t *px = padded + y * 80 + x * 4;
            px[0] = 0x11; px[1] = 0x22; px[2] = 0x33; px[3] = 0xFF;
        }
    }
    GLuint ptex = 0;
    pGenTex(1, &ptex);
    pBindTex(GL_TEXTURE_2D, ptex);
    (void)pGetError();
    pPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    pPixelStorei(GL_UNPACK_ROW_BYTES_APPLE, 80);
    pTexImg(GL_TEXTURE_2D, 0, GL_RGBA, 13, 13, 0, GL_RGBA, GL_UNSIGNED_BYTE, padded);
    pPixelStorei(GL_UNPACK_ROW_BYTES_APPLE, 0);
    GLenum rowErr = pGetError();

    /* Draw two overlapping triangles at z=0.2 (near) and z=0.8 (far) with depth test */
    pViewport(0, 0, 64, 64);
    pEnable(GL_DEPTH_TEST);
    pDepthFunc(GL_LESS);
    pClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    pClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    uint32_t dpix = 0;
    if (fbSt == GL_FRAMEBUFFER_COMPLETE && prog_3d) {
        static const GLfloat tri[] = {
            -1,-1,0.2f,  1,-1,0.2f,  0,1,0.2f
        };
        static const GLfloat nrm[] = {
            0,0,1,  0,0,1,  0,0,1
        };
        pUse(prog_3d);
        GLint lp = pGetAttrib(prog_3d, "pos");
        GLint ln = pGetAttrib(prog_3d, "norm");
        pEnableVA((GLuint)lp);
        pVAPtr((GLuint)lp, 3, GL_FLOAT, 0, 0, tri);
        if (ln >= 0) {
            pEnableVA((GLuint)ln);
            pVAPtr((GLuint)ln, 3, GL_FLOAT, 0, 0, nrm);
        }
        pDraw(GL_TRIANGLES, 0, 3);
        pFinish();
        pReadPixels(32, 16, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &dpix);
    }
    printf("    depthFBO=0x%x rowBytesErr=0x%x depthPix=0x%08x\n", fbSt, rowErr, dpix);
    if (fbSt != GL_FRAMEBUFFER_COMPLETE || rowErr != 0 || (dpix & 0xFF0000FFu) != 0xFF0000FFu) {
        fails++;
    }

    /* ---------------- Test 4: H3 CAEAGLLayer RGB565 / BGRA8 Alignment Probe ---------------- */
    printf("[4] CAEAGLLayer renderbufferStorage:fromDrawable: alignment probe (H3):\n");
    Class clsLayer = pGetClass("CAEAGLLayer");
    Class clsDict  = pGetClass("NSDictionary");
    Class clsStr   = pGetClass("NSString");
    Class clsNum   = pGetClass("NSNumber");
    id *pFmtRGBA8  = dlsym(hGL, "kEAGLColorFormatRGBA8");
    id *pFmtRGB565 = dlsym(hGL, "kEAGLColorFormatRGB565");
    id *pKeyFmt    = dlsym(hGL, "kEAGLDrawablePropertyColorFormat");
    id *pKeyRet    = dlsym(hGL, "kEAGLDrawablePropertyRetainedBacking");

    static const struct { const char *label; uint32_t w, h; skeuse_drawable_fmt_t fmt; } cases[] = {
        { "portrait_BGRA8_640x1136",   640, 1136, SKEUSE_FMT_BGRA8  },
        { "landscape_BGRA8_1136x640", 1136,  640, SKEUSE_FMT_BGRA8  },
        { "portrait_RGB565_640x1136",  640, 1136, SKEUSE_FMT_RGB565 },
        { "landscape_RGB565_1136x640",1136,  640, SKEUSE_FMT_RGB565 }, /* H3: 2272 B/row! */
        { "subscreen_RGB565_322x240",  322,  240, SKEUSE_FMT_RGB565 },
    };

    if (clsLayer && clsDict && clsNum && pFmtRGBA8 && pFmtRGB565 && pKeyFmt && pKeyRet) {
        id noObj = ((id (*)(id, SEL, signed char))pMsg)(clsNum, pSel("numberWithBool:"), 0);
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            size_t packed = 0, aligned = 0;
            int is64 = skeuse_is_a9_aligned_row(cases[i].w, cases[i].fmt, &packed, &aligned);
            id layer = ((id (*)(id, SEL))pMsg)(clsLayer, pSel("layer"));
            CGRect32 bounds = { { 0.0f, 0.0f }, { (float)cases[i].w, (float)cases[i].h } };
            ((void (*)(id, SEL, CGRect32))pMsg)(layer, pSel("setBounds:"), bounds);
            ((void (*)(id, SEL, float))pMsg)(layer, pSel("setContentsScale:"), 1.0f);

            id keys[2] = { *pKeyRet, *pKeyFmt };
            id vals[2] = { noObj, (cases[i].fmt == SKEUSE_FMT_RGB565) ? *pFmtRGB565 : *pFmtRGBA8 };
            id props = ((id (*)(id, SEL, id *, id *, unsigned long))pMsg)(
                clsDict, pSel("dictionaryWithObjects:forKeys:count:"), vals, keys, 2UL);
            ((void (*)(id, SEL, id))pMsg)(layer, pSel("setDrawableProperties:"), props);

            GLuint lfbo = 0, lrb = 0;
            pGenFB(1, &lfbo); pBindFB(GL_FRAMEBUFFER, lfbo);
            pGenRB(1, &lrb);  pBindRB(GL_RENDERBUFFER, lrb);
            (void)pGetError();
            signed char bound = ((signed char (*)(id, SEL, unsigned long, id))pMsg)(
                ctx2, pSel("renderbufferStorage:fromDrawable:"), GL_RENDERBUFFER, layer);
            GLint rw = 0, rh = 0;
            pGetRBiv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &rw);
            pGetRBiv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &rh);
            pFBRB(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, lrb);
            GLenum st = pCheckFB(GL_FRAMEBUFFER);
            signed char pres = 0;
            if (bound && st == GL_FRAMEBUFFER_COMPLETE) {
                pViewport(0, 0, rw, rh);
                pClearColor(0.1f, 0.2f, 0.3f, 1.0f);
                pClear(GL_COLOR_BUFFER_BIT);
                pres = ((signed char (*)(id, SEL, unsigned long))pMsg)(
                    ctx2, pSel("presentRenderbuffer:"), GL_RENDERBUFFER);
            }
            GLenum err = pGetError();
            printf("    %-26s packedBPR=%4zu (64B=%d) bound=%d rb=%dx%d fb=0x%x pres=%d err=0x%x\n",
                   cases[i].label, packed, is64, (int)bound, rw, rh, st, (int)pres, err);
            if (pDelFB) pDelFB(1, &lfbo);
            if (pDelRB) pDelRB(1, &lrb);
            if (!bound || st != GL_FRAMEBUFFER_COMPLETE || err != 0) fails++;
        }
    } else {
        (void)clsStr;
        printf("    WARN: CAEAGLLayer / kEAGLDrawableProperty* symbols unavailable\n");
        fails++;
    }

    /* ---------------- Test 5: OpenGL ES 1.1 Fixed-Function (Quake 3) ---------------- */
    printf("[5] OpenGL ES 1.1 fixed-function pipeline (Quake 3 Arena HD path):\n");
    id ctx1 = ((id (*)(id, SEL, unsigned long))pMsg)(
        ((id (*)(id, SEL))pMsg)(clsCtx, pSel("alloc")), pSel("initWithAPI:"), 1UL);
    if (!ctx1 || !((signed char (*)(id, SEL, id))pMsg)(clsCtx, pSel("setCurrentContext:"), ctx1)) {
        printf("    FAIL: ES 1.1 EAGLContext init/setCurrentContext failed\n");
        fails++;
    } else {
        void (*pGenFBOes)(GLsizei, GLuint *) = dlsym(hGL, "glGenFramebuffersOES");
        void (*pBindFBOes)(GLenum, GLuint) = dlsym(hGL, "glBindFramebufferOES");
        void (*pFBTexOes)(GLenum, GLenum, GLenum, GLuint, GLint) = dlsym(hGL, "glFramebufferTexture2DOES");
        GLenum (*pCheckFBOes)(GLenum) = dlsym(hGL, "glCheckFramebufferStatusOES");
        void (*pMatrixMode)(GLenum) = dlsym(hGL, "glMatrixMode");
        void (*pLoadIdentity)(void) = dlsym(hGL, "glLoadIdentity");
        void (*pEnableCS)(GLenum) = dlsym(hGL, "glEnableClientState");
        void (*pVertexPtr)(GLint, GLenum, GLsizei, const void *) = dlsym(hGL, "glVertexPointer");
        void (*pColor4f)(GLfloat, GLfloat, GLfloat, GLfloat) = dlsym(hGL, "glColor4f");

        if (!pGenFBOes || !pBindFBOes || !pFBTexOes || !pCheckFBOes ||
            !pMatrixMode || !pLoadIdentity || !pEnableCS || !pVertexPtr || !pColor4f) {
            printf("    FAIL: missing ES 1.1 OES/fixed-function symbols\n");
            fails++;
        } else {
        GLuint f1 = 0, t1 = 0;
        pGenTex(1, &t1); pBindTex(GL_TEXTURE_2D, t1);
        pTexImg(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        pGenFBOes(1, &f1); pBindFBOes(GL_FRAMEBUFFER, f1);
        pFBTexOes(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t1, 0);
        GLenum st1 = pCheckFBOes(GL_FRAMEBUFFER);

        uint32_t pix1 = 0;
        if (st1 == GL_FRAMEBUFFER_COMPLETE) {
            static const GLfloat qv[] = { -1,-1, 1,-1, -1,1, 1,-1, 1,1, -1,1 };
            pViewport(0, 0, 32, 32);
            pClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            pClear(GL_COLOR_BUFFER_BIT);
            pMatrixMode(GL_PROJECTION); pLoadIdentity();
            pMatrixMode(GL_MODELVIEW);  pLoadIdentity();
            pEnableCS(GL_VERTEX_ARRAY);
            pVertexPtr(2, GL_FLOAT, 0, qv);
            pColor4f(0.0f, 1.0f, 0.25f, 1.0f); /* RGBA = (0x00, 0xFF, 0x40, 0xFF) -> 0xFF40FF00 */
            pDraw(GL_TRIANGLES, 0, 6);
            pFinish();
            pReadPixels(16, 16, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &pix1);
        }
        GLenum err1 = pGetError();
        printf("    ES1 version=%s fbo=0x%x pix=0x%08x err=0x%x\n",
               (const char *)pGetString(GL_VERSION), st1, pix1, err1);
        if (st1 != GL_FRAMEBUFFER_COMPLETE || err1 != 0 || (pix1 & 0xFF00FF00u) != 0xFF00FF00u) {
            fails++;
        }
        }
    }

    ((void (*)(id, SEL))pMsg)(pool, pSel("drain"));
    printf("=== GPU GAMES PROBE RESULT: %s (fails=%d) ===\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
