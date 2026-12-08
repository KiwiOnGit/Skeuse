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

/* skeuse_glestest.c — SkeuSE GPU Milestone 3: Native OpenGL ES 2.0 on Apple A9 Metal
 * Loads the un-shadowed iOS 10 OpenGLE1.framework -> GLEngin1.bundle -> */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

typedef void *id;
typedef void *SEL;
typedef uint32_t GLenum;
typedef uint32_t GLuint;
typedef int32_t GLint;
typedef int32_t GLsizei;
typedef float GLfloat;
typedef uint32_t GLbitfield;

#define GL_VENDOR                 0x1F00
#define GL_RENDERER               0x1F01
#define GL_VERSION                0x1F02
#define GL_COLOR_BUFFER_BIT       0x00004000
#define GL_RGBA                   0x1908
#define GL_UNSIGNED_BYTE          0x1401
#define GL_TEXTURE_2D             0x0DE1
#define GL_FRAMEBUFFER            0x8D40
#define GL_COLOR_ATTACHMENT0      0x8CE0
#define GL_FRAMEBUFFER_COMPLETE   0x8CD5
#define GL_VERTEX_SHADER          0x8B31
#define GL_FRAGMENT_SHADER        0x8B30
#define GL_COMPILE_STATUS         0x8B81
#define GL_LINK_STATUS            0x8B82
#define GL_FLOAT                  0x1406
#define GL_TRIANGLES              0x0004

int main(void) {
    printf("skeuse_glestest: SkeuSE Milestone 3 OpenGL ES 2.0 on Apple A9 Metal\n");

    void *hObjc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    void *hFound = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_LAZY);
    void *hGL = dlopen("/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1", RTLD_NOW);
    if (!hObjc || !hFound || !hGL) {
        printf("FAIL: dlopen error: %s\n", dlerror());
        return 1;
    }
    printf("1. dlopen(OpenGLE1) OK: %p\n", hGL);

    id (*pGetClass)(const char *) = dlsym(hObjc, "objc_getClass");
    SEL (*pSel)(const char *) = dlsym(hObjc, "sel_registerName");
    id (*pMsg)(id, SEL, ...) = dlsym(hObjc, "objc_msgSend");

    id pool = pMsg(pMsg(pGetClass("NSAutoreleasePool"), pSel("alloc")), pSel("init"));

    /* Create EAGLContext with kEAGLRenderingAPIOpenGLES2 = 2 */
    id clsCtx = pGetClass("EAGLContext");
    id ctx = ((id (*)(id, SEL, unsigned long))pMsg)(
        pMsg(clsCtx, pSel("alloc")), pSel("initWithAPI:"), 2UL);
    printf("2. [EAGLContext initWithAPI:2] = %p\n", ctx);
    if (!ctx) { printf("FAIL: EAGLContext is nil\n"); return 1; }

    int ok = (int)(intptr_t)((id (*)(id, SEL, id))pMsg)(clsCtx, pSel("setCurrentContext:"), ctx);
    printf("3. [EAGLContext setCurrentContext:] = %d\n", ok);
    if (!ok) { printf("FAIL: setCurrentContext failed\n"); return 1; }

    const uint8_t *(*pGetString)(GLenum) = dlsym(hGL, "glGetString");
    GLenum (*pGetError)(void) = dlsym(hGL, "glGetError");
    void (*pGenFB)(GLsizei, GLuint *) = dlsym(hGL, "glGenFramebuffers");
    void (*pBindFB)(GLenum, GLuint) = dlsym(hGL, "glBindFramebuffer");
    void (*pGenTex)(GLsizei, GLuint *) = dlsym(hGL, "glGenTextures");
    void (*pBindTex)(GLenum, GLuint) = dlsym(hGL, "glBindTexture");
    void (*pTexImg)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) = dlsym(hGL, "glTexImage2D");
    void (*pFBTex)(GLenum, GLenum, GLenum, GLuint, GLint) = dlsym(hGL, "glFramebufferTexture2D");
    GLenum (*pCheckFB)(GLenum) = dlsym(hGL, "glCheckFramebufferStatus");
    void (*pViewport)(GLint, GLint, GLsizei, GLsizei) = dlsym(hGL, "glViewport");
    void (*pClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = dlsym(hGL, "glClearColor");
    void (*pClear)(GLbitfield) = dlsym(hGL, "glClear");
    void (*pFinish)(void) = dlsym(hGL, "glFinish");
    void (*pReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) = dlsym(hGL, "glReadPixels");

    printf("4. GL_VENDOR   = %s\n", (const char *)pGetString(GL_VENDOR));
    printf("   GL_RENDERER = %s\n", (const char *)pGetString(GL_RENDERER));
    printf("   GL_VERSION  = %s\n", (const char *)pGetString(GL_VERSION));

    /* Create 64x64 RGBA8 FBO */
    GLuint fbo = 0, tex = 0;
    pGenTex(1, &tex);
    pBindTex(GL_TEXTURE_2D, tex);
    pTexImg(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    pGenFB(1, &fbo);
    pBindFB(GL_FRAMEBUFFER, fbo);
    pFBTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLenum st = pCheckFB(GL_FRAMEBUFFER);
    printf("5. FBO status = 0x%x (expect 0x%x)\n", st, GL_FRAMEBUFFER_COMPLETE);
    if (st != GL_FRAMEBUFFER_COMPLETE) return 1;

    pViewport(0, 0, 64, 64);
    pClearColor(0.25f, 1.0f, 0.0f, 1.0f); /* RGBA = (0x40, 0xFF, 0x00, 0xFF) -> u32 0xFF00FF40 */
    pClear(GL_COLOR_BUFFER_BIT);
    pFinish();

    uint32_t pix[64 * 64];
    memset(pix, 0xEE, sizeof(pix));
    pReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    printf("6. glClear readback: pix[0]=0x%08x pix[32*64+32]=0x%08x (expect 0xFF00FF40) err=0x%x\n",
           pix[0], pix[32 * 64 + 32], pGetError());

    /* Test GLSL ES 2.0 shader compile + draw red quad */
    GLuint (*pCreateShader)(GLenum) = dlsym(hGL, "glCreateShader");
    void (*pShaderSource)(GLuint, GLsizei, const char **, const GLint *) = dlsym(hGL, "glShaderSource");
    void (*pCompileShader)(GLuint) = dlsym(hGL, "glCompileShader");
    void (*pGetShaderiv)(GLuint, GLenum, GLint *) = dlsym(hGL, "glGetShaderiv");
    GLuint (*pCreateProg)(void) = dlsym(hGL, "glCreateProgram");
    void (*pAttach)(GLuint, GLuint) = dlsym(hGL, "glAttachShader");
    void (*pLink)(GLuint) = dlsym(hGL, "glLinkProgram");
    void (*pGetProgiv)(GLuint, GLenum, GLint *) = dlsym(hGL, "glGetProgramiv");
    void (*pUse)(GLuint) = dlsym(hGL, "glUseProgram");
    GLint (*pGetAttrib)(GLuint, const char *) = dlsym(hGL, "glGetAttribLocation");
    void (*pEnableVA)(GLuint) = dlsym(hGL, "glEnableVertexAttribArray");
    void (*pVAPtr)(GLuint, GLint, GLenum, uint8_t, GLsizei, const void *) = dlsym(hGL, "glVertexAttribPointer");
    void (*pDraw)(GLenum, GLint, GLsizei) = dlsym(hGL, "glDrawArrays");

    const char *vsrc = "attribute vec2 pos; void main() { gl_Position = vec4(pos, 0.0, 1.0); }";
    const char *fsrc = "precision mediump float; void main() { gl_FragColor = vec4(1.0, 0.0, 0.5, 1.0); }";
    GLuint vs = pCreateShader(GL_VERTEX_SHADER);
    pShaderSource(vs, 1, &vsrc, NULL);
    pCompileShader(vs);
    GLint vsOk = 0; pGetShaderiv(vs, GL_COMPILE_STATUS, &vsOk);

    GLuint fs = pCreateShader(GL_FRAGMENT_SHADER);
    pShaderSource(fs, 1, &fsrc, NULL);
    pCompileShader(fs);
    GLint fsOk = 0; pGetShaderiv(fs, GL_COMPILE_STATUS, &fsOk);

    GLuint prog = pCreateProg();
    pAttach(prog, vs); pAttach(prog, fs);
    pLink(prog);
    GLint linkOk = 0; pGetProgiv(prog, GL_LINK_STATUS, &linkOk);
    printf("7. GLSL ES 2.0 compile/link: vs=%d fs=%d link=%d\n", vsOk, fsOk, linkOk);

    uint32_t qpix = 0;
    if (vsOk && fsOk && linkOk) {
        static const GLfloat verts[] = { -1,-1, 1,-1, -1,1, 1,-1, 1,1, -1,1 };
        pUse(prog);
        GLint loc = pGetAttrib(prog, "pos");
        pEnableVA((GLuint)loc);
        pVAPtr((GLuint)loc, 2, GL_FLOAT, 0, 0, verts);
        pDraw(GL_TRIANGLES, 0, 6);
        pFinish();
        pReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &qpix);
        printf("8. GLSL quad draw readback: pixel(32,32)=0x%08x (expect ~0xFF8000FF) err=0x%x\n",
               qpix, pGetError());
    }

    pMsg(pool, pSel("drain"));
    int pass = (pix[0] == 0xFF00FF40 && (qpix & 0xFF0000FF) == 0xFF0000FF);
    printf("=== MILESTONE 3 GLES2-ON-METAL RESULT: %s ===\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
