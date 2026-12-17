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

/* CydiaSubstrate tweak: full-screen app rendering on the iPhone 6s (iPhone8,1).
 *
 * iOS 6 UIKit only knows the 3.5" (480pt) and 4" (568pt) screens. The 6s panel is
 * 375x667pt (750x1334 @2x) -- a size iOS 6 does not recognise -- so every app falls
 * back to the 480pt / 640x960 letterbox canvas (black bars, wasted screen; the port's
 * N71 capabilities carry no screen size, so iOS 6 takes it from the display). This tweak
 * makes apps use the whole panel by swizzling, per process, -[UIScreen bounds] and
 * -[UIScreen applicationFrame] to the real 375x667pt in a constructor, before
 * UIApplicationMain creates the key window. Touch is unaffected: the real screen size is
 * unchanged and the app is genuinely full-screen, so UIKit applies no letterbox transform
 * (unlike reporting a 568pt screen the panel does not have, which both garbled the
 * compositor and offset touch -- tested and reverted; see docs/sep_live_boot_6s.md).
 *
 * Shipped as a stand-alone Substrate tweak -- SkeuseFullScreen.dylib plus a filter plist
 * (Bundles = com.apple.UIKit) in /Library/MobileSubstrate/DynamicLibraries/ -- NOT folded
 * into libSkeuSECompat. Folding it into libSkeuSECompat was tried and VERIFIED NOT TO
 * WORK on-device: libSkeuSECompat's injection (com.skeuse.substrate.plist's global
 * launchctl setenv DYLD_INSERT_LIBRARIES plus a few apps' LSEnvironment) reaches daemons
 * and a handful of named apps, but NOT the apps SpringBoard launches (Settings, Compass,
 * ...), which get no module constructor at all. Substrate's own com.apple.UIKit bundle
 * filter injects every UIKit app, which is what this hook needs.
 *
 * ObjC method swizzling (not symbol rebinding like skeuse_model5) is required: UIKit's
 * own calls to -[UIScreen bounds] live inside the dyld shared cache and symbol rebinding
 * cannot catch intra-cache calls, whereas a swizzled IMP is dispatched for every caller.
 * Native SpringBoard is preserved automatically: its UIScreen bounds are already 375x667,
 * so the swizzle is a no-op there.
 *
 * 6s-specific: the 375x667pt dimensions are hard-coded, so this tweak must only be
 * installed on the 6s. That is enforced by the install path -- tools/port_rootfs_6s.py
 * drops it into the rootfs only on the 6s hardware step; it is never shipped on the SE.
 * A MobileGestalt ProductType device gate was tried and VERIFIED NOT TO WORK: MGCopyAnswer
 * returns no ProductType inside sandboxed apps (Settings, etc.), so the gate silently
 * skipped full-screen for exactly the apps that need it while passing in unsandboxed CLI
 * tools -- the 6s-only install is the correct guard instead.
 * Off switch: /private/var/tmp/skeuse_no_fullscreen.
 * Log: /private/var/tmp/skeuse_fullscreen.log.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

extern uint32_t _dyld_image_count(void);
extern const char *_dyld_get_image_name(uint32_t);

/* CGRect as a 4-float struct. On armv7s a 16-byte struct return is passed via a hidden
 * sret pointer in r0 (clang emits `vst1.32 {d16,d17}, [r0]`, confirmed by disasm),
 * matching UIKit's -[UIScreen bounds]/applicationFrame CGRect return -- NOT an s0-s3 HFA. */
typedef struct { float x, y, w, h; } Rect;
typedef void *id; typedef void *SEL; typedef void *Class; typedef void *Method; typedef void *IMP;

/* 6s point dimensions (750x1334 @2x); 20pt status bar for applicationFrame. */
#define FS_W         375.0f
#define FS_H         667.0f
#define FS_STATUSBAR 20.0f

/* 4" (iPhone 5 / 568pt) dimensions, for apps that ship only -568h art (see kFourInch). */
#define FOUR_W       320.0f
#define FOUR_H       568.0f

#define OFF_PATH "/private/var/tmp/skeuse_no_fullscreen"
#define LOG_PATH "/private/var/tmp/skeuse_fullscreen.log"

/* Apps whose fixed layout breaks when forced full-screen: keep them letterboxed. */
static const char *kBlacklist[] = { "/MobileNotes.app/", 0 };

/* iPhone-5-era 4" apps: their UI is laid out for a 568pt screen and they ship ONLY -568h
 * art (no base @2x), loaded via UIKit's _deviceSpecificImageNamed:, which appends -568h
 * only when the screen is 568pt tall. The 6s panel is 667pt and these apps are not in the
 * generic full-screen set, so they fell back to the 480pt letterbox -- UIKit then never
 * appended -568h, every image came back nil, and only the display label drew (Calculator's
 * "giant 0"). Reporting a 568pt screen to just these processes makes UIKit append -568h, so
 * their native art loads and lays out exactly as designed, rendering as a faithful iPhone 5
 * app in a 320x568pt window on the 6s. Per-process UIScreen swizzle only -- the compositor
 * and framebuffer are untouched, unlike the global 568pt force that garbled both (reverted;
 * see docs/sep_live_boot_6s.md). */
static const char *kFourInch[] = { "/Calculator.app/", 0 };

static void logln(const char *msg, const char *exe) {
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    char b[320];
    int n = snprintf(b, sizeof b, "%s exe=%s\n", msg, exe ? exe : "?");
    if (n > 0) write(fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
    close(fd);
}

static Rect full_bounds(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, 0, FS_W, FS_H }; return r;
}
static Rect full_appframe(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, FS_STATUSBAR, FS_W, FS_H - FS_STATUSBAR }; return r;
}
static Rect four_bounds(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, 0, FOUR_W, FOUR_H }; return r;
}
static Rect four_appframe(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, FS_STATUSBAR, FOUR_W, FOUR_H - FS_STATUSBAR }; return r;
}

__attribute__((constructor))
static void skeuse_fullscreen_init(void) {
    const char *exe = _dyld_image_count() ? _dyld_get_image_name(0) : 0;

    /* Off switch */
    { int off = open(OFF_PATH, O_RDONLY); if (off >= 0) { close(off); return; } }

    if (exe) for (int i = 0; kBlacklist[i]; i++)
        if (strstr(exe, kBlacklist[i])) { logln("skip (blacklist)", exe); return; }

    /* 4" (568pt) apps get the iPhone-5 screen; everyone else gets the real 667pt panel. */
    int fourinch = 0;
    if (exe) for (int i = 0; kFourInch[i]; i++)
        if (strstr(exe, kFourInch[i])) { fourinch = 1; break; }

    void *objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_NOW);
    Class  (*getClass)(const char *)    = (Class (*)(const char *))dlsym(objc, "objc_getClass");
    SEL    (*selReg)(const char *)      = (SEL (*)(const char *))dlsym(objc, "sel_registerName");
    Method (*classGetInst)(Class, SEL)  = (Method (*)(Class, SEL))dlsym(objc, "class_getInstanceMethod");
    IMP    (*methodSetImp)(Method, IMP) = (IMP (*)(Method, IMP))dlsym(objc, "method_setImplementation");
    if (!getClass || !selReg || !classGetInst || !methodSetImp) return;

    Class UIScreen = getClass("UIScreen");
    if (!UIScreen) return;   /* not a UIKit process: silent no-op */

    Method mB = classGetInst(UIScreen, selReg("bounds"));
    if (mB) methodSetImp(mB, fourinch ? (IMP)four_bounds : (IMP)full_bounds);
    Method mA = classGetInst(UIScreen, selReg("applicationFrame"));
    if (mA) methodSetImp(mA, fourinch ? (IMP)four_appframe : (IMP)full_appframe);
    logln(fourinch ? "installed 4\" (568pt)" : "installed full-screen", exe);
}
