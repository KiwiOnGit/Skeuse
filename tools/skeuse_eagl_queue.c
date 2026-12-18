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

/* OpenGL ES apps (games) ran at 40 fps instead of 60: iOS 6 CAEAGLLayer creates its image queue with 3 slots
 * (CAImageQueueCreate(0, 0, 3) in its native-window setup, QuartzCore 0x32d66930, `movs r2, #3` at 0x32d669f4).
 * With the A9 render server a buffer comes back one vsync later than iOS 6 expects, so every third frame waited a
 * vsync (16.7 / 16.7 / 33.3 ms). Right after the first native-window setup we swap in an identical queue with 4 slots,
 * before any buffer is registered: Geometry Dash 2.x and other GL games run at a steady 60 fps.
 * Not in SpringBoard. The method is found by IMP address and the `movs r2, #3` site is checked first, so a different
 * QuartzCore leaves everything untouched. Off switch: /private/var/tmp/skeuse_no_eagl4. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>

extern const char *getprogname(void);

#define QC_NATIVE_WINDOW 0x32d66930u   /* -[CAEAGLLayer _nativeWindow-ish setup] IMP (unslid) */
#define QC_SLOTS_SITE    0x32d669f4u   /* movs r2, #3 before CAImageQueueCreate */
#define QC_QUEUE_CREATE  0x32d66ad0u   /* CAImageQueueCreate (unslid), used to compute the slide */

static void *(*q_create)(unsigned, unsigned, unsigned);
static void (*q_flags)(void *, unsigned, unsigned);
static void (*cf_release)(const void *);
static void *(*msg_send)(void *, void *, ...);
static void *(*reg_sel)(const char *);
static void *(*o_native_window)(void *, void *);

static void *hook_native_window(void *self, void *cmd) {
    void *before = *(void **)((char *)self + 0x30);
    void *w = o_native_window(self, cmd);
    if (!before && w) {
        void *q_old = *(void **)((char *)w + 0x3c);
        void *q_new = q_create(0, 0, 4);
        if (q_old && q_new) {
            q_flags(q_new, 0x20001, 0x20000);
            *(void **)((char *)w + 0x3c) = q_new;
            msg_send(self, reg_sel("setContents:"), q_new);
            cf_release(q_old);
        } else if (q_new) cf_release(q_new);
    }
    return w;
}

__attribute__((constructor))
static void skeuse_eagl_queue_init(void) {
    const char *prog = getprogname();
    if (!prog || !strcmp(prog, "SpringBoard") || !access("/private/var/tmp/skeuse_no_eagl4", F_OK)) return;
    void *(*get_cls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void **(*copy_methods)(void *, unsigned *) = (void **(*)(void *, unsigned *))dlsym(RTLD_DEFAULT, "class_copyMethodList");
    void *(*get_imp)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "method_getImplementation");
    void *(*set_imp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    q_create = (void *(*)(unsigned, unsigned, unsigned))dlsym(RTLD_DEFAULT, "CAImageQueueCreate");
    q_flags = (void (*)(void *, unsigned, unsigned))dlsym(RTLD_DEFAULT, "CAImageQueueSetFlags");
    cf_release = (void (*)(const void *))dlsym(RTLD_DEFAULT, "CFRelease");
    msg_send = (void *(*)(void *, void *, ...))dlsym(RTLD_DEFAULT, "objc_msgSend");
    reg_sel = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    if (!get_cls || !copy_methods || !get_imp || !set_imp || !q_create || !q_flags || !cf_release || !msg_send || !reg_sel) return;
    void *cls = get_cls("CAEAGLLayer");
    if (!cls) return;
    uintptr_t slide = ((uintptr_t)q_create & ~(uintptr_t)1) - QC_QUEUE_CREATE;
    if (*(const uint16_t *)(QC_SLOTS_SITE + slide) != 0x2203) return;   /* not the expected QuartzCore */
    unsigned n = 0;
    void **ms = copy_methods(cls, &n);
    for (unsigned i = 0; ms && i < n; i++)
        if (((uintptr_t)get_imp(ms[i]) & ~(uintptr_t)1) == QC_NATIVE_WINDOW + slide) {
            o_native_window = (void *(*)(void *, void *))set_imp(ms[i], (void *)hook_native_window);
            break;
        }
    free(ms);
}
