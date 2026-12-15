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

/* Music~iphone Cover Flow crash guard (SkeuseManager #1 / #19):
 * -[UICoverFlowLayer setImage:atIndex:type:imageSubRect:] (UIKit 0x331b02dc) falls back to the placeholder image when
 * `image == NULL`, then calls CFGetTypeID(r5) unconditionally. If both `image` and the placeholder image are NULL
 * (e.g. when Cover Flow IOSurface creation fails), CFGetTypeID(NULL) crashes with SIGSEGV at 0x0.
 * Off switch: /private/var/tmp/skeuse_no_music. */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>

extern const char *getprogname(void);

typedef struct { float x, y, w, h; } cf_rect_t;
typedef void (*set_image_imp_t)(void *self, void *sel, void *image, unsigned int index, unsigned int type, cf_rect_t rect);
typedef void (*set_ph_imp_t)(void *self, void *sel, void *image, unsigned int idx);

static set_image_imp_t o_set_image = NULL;
static set_ph_imp_t    o_set_ph    = NULL;
static int             g_has_ph    = 0;

static void hook_set_ph(void *self, void *sel, void *image, unsigned int idx) {
    if (image) g_has_ph = 1;
    if (o_set_ph) o_set_ph(self, sel, image, idx);
}

static void hook_set_image(void *self, void *sel, void *image, unsigned int index, unsigned int type, cf_rect_t rect) {
    if (!image && !g_has_ph) return;
    if (o_set_image) o_set_image(self, sel, image, index, type, rect);
}

__attribute__((constructor))
static void skeuse_music_init(void) {
    const char *prog = getprogname();
    if (!prog || strcmp(prog, "Music~iphone") != 0) return;
    extern int skeuse_enh_disabled(const char *key, const char *tmp_off);
    if (skeuse_enh_disabled("music", "/private/var/tmp/skeuse_no_music")) return;

    void *(*get_cls)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "objc_getClass");
    void *(*reg_sel)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "sel_registerName");
    void *(*get_m)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    void *(*set_imp)(void *, void *) = (void *(*)(void *, void *))dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!get_cls || !reg_sel || !get_m || !set_imp) return;

    void *cls = get_cls("UICoverFlowLayer");
    if (!cls) return;

    void *m_ph = get_m(cls, reg_sel("setPlaceholderImage:atPlaceholderIndex:"));
    if (m_ph) o_set_ph = (set_ph_imp_t)set_imp(m_ph, (void *)hook_set_ph);

    void *m_img = get_m(cls, reg_sel("setImage:atIndex:type:imageSubRect:"));
    if (m_img) o_set_image = (set_image_imp_t)set_imp(m_img, (void *)hook_set_image);
}
