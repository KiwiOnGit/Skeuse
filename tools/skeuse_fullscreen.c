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
 * 6s family only: the panel size comes from the board (kPanels: 375x667pt on the 6s,
 * 360x640pt on the 6s Plus). tools/port_rootfs_6s.py drops the tweak into the rootfs only
 * on the 6s / 6s Plus hardware step; it is never shipped on the SE.
 * A MobileGestalt ProductType device gate was tried and VERIFIED NOT TO WORK: MGCopyAnswer
 * returns no ProductType inside sandboxed apps (Settings, etc.), so the gate silently
 * skipped full-screen for exactly the apps that need it while passing in unsandboxed CLI
 * tools -- the hardware-step install is the correct guard instead.
 * Settings > Skeuse > Full-Screen Apps controls normal apps on launch. Calculator
 * and Notes always keep their 568pt layouts. The emergency off switch disables
 * all hooks: /private/var/tmp/skeuse_no_fullscreen.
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

/* UIKit canvas size in points, per board (sysctl hw.model). The 6s uses 375x667 pt at 2x.
 * On N66AP, use 360x640 pt at 3x for the 1080x1920 panel. The camera plugin probes the
 * board the same way; a MobileGestalt ProductType gate cannot be used (MGCopyAnswer returns nothing in
 * sandboxed apps, see above). Unknown boards keep the 6s panel. 20pt status bar for applicationFrame. */
#define FS_STATUSBAR 20.0f
typedef struct { const char *prefix; float w, h; } Panel;
static const Panel kPanels[] = {
    { "N71", 375.0f, 667.0f },   /* iPhone 6s (N71AP / N71mAP), 750x1334 @2x */
    { "N66", 360.0f, 640.0f },   /* iPhone 6s Plus (N66AP / N66mAP), 1080x1920 @3x */
    { 0, 0, 0 }
};
static float g_panel_w = 375.0f, g_panel_h = 667.0f;   /* this device's panel, in points */

#define OFF_PATH "/private/var/tmp/skeuse_no_fullscreen"
#define LOG_PATH "/private/var/tmp/skeuse_fullscreen.log"
#define PREFS_PATH "/var/mobile/Library/Preferences/com.skeuse.enhancements.plist"

extern void *CFDataCreate(void *, const unsigned char *, long);
extern void *CFPropertyListCreateWithData(void *, void *, unsigned long, void *, void *);
extern void *CFStringCreateWithCString(void *, const char *, uint32_t);
extern const void *CFDictionaryGetValue(const void *, const void *);
extern unsigned long CFGetTypeID(const void *), CFDictionaryGetTypeID(void), CFBooleanGetTypeID(void);
extern unsigned char CFBooleanGetValue(const void *);
extern void CFRelease(const void *);

/* CFPreferences looks in the app container. Read the shared file directly, accepting
 * binary and XML plists. Only an explicit false opts out of the existing default. */
static int native_mode(void) {
    int fd = open(PREFS_PATH, O_RDONLY);
    if (fd < 0) return 0;
    unsigned char bytes[8192];
    size_t used = 0;
    ssize_t n;
    while (used < sizeof bytes && (n = read(fd, bytes + used, sizeof bytes - used)) > 0)
        used += n;
    close(fd);
    if (!used || used == sizeof bytes || n < 0) return 0;
    void *data = CFDataCreate(NULL, bytes, used);
    if (!data) return 0;
    void *prefs = CFPropertyListCreateWithData(NULL, data, 0, NULL, NULL);
    CFRelease(data);
    if (!prefs) return 0;
    int native = 0;
    if (CFGetTypeID(prefs) == CFDictionaryGetTypeID()) {
        void *key = CFStringCreateWithCString(NULL, "fullscreen", 0x08000100);
        if (key) {
            const void *value = CFDictionaryGetValue(prefs, key);
            native = value && CFGetTypeID(value) == CFBooleanGetTypeID() && !CFBooleanGetValue(value);
            CFRelease(key);
        }
    }
    CFRelease(prefs);
    return native;
}

/* Apps whose fixed layout breaks when forced full-screen: keep them letterboxed.
 * (Currently empty -- the former entries, Calculator and MobileNotes, are handled by the
 * 4" table below; the mechanism is kept for any future app that needs plain letterboxing.) */
static const char *kBlacklist[] = { 0 };

/* iPhone-5-era 4" apps: their UI is laid out for a 568pt screen and they load art via UIKit's
 * _deviceSpecificImageNamed:, which appends -568h only when the screen is 568pt tall. Key art
 * they need ships ONLY as -568h@2x (Calculator's whole keypad; MobileNotes' LS* lined-paper
 * backgrounds). The 6s panel is 667pt and these apps are not in the generic full-screen set, so
 * they fell back to the 480pt letterbox -- UIKit then never appended -568h and those lookups
 * returned nil. Calculator drew only its display label ("giant 0"); MobileNotes was worse --
 * NotesBackgroundView._imageForStyle asserts ret != nil, so the nil image aborted the app on
 * launch (crash to home). Reporting a 568pt-tall screen to just these processes makes UIKit
 * append -568h, so the native art loads and the app lays out as a 4" app. Per-process UIScreen
 * swizzle only -- the compositor and framebuffer are untouched, unlike the global 568pt force
 * that garbled both (reverted; see docs/sep_live_boot_6s.md).
 *
 * Width is per-app. Calculator uses the true iPhone-5 320pt: its keypad art is pixel-exact and the
 * centred 320pt window looks right (no keyboard). MobileNotes uses the full 375pt panel width so it
 * fills the screen like every other app (the whole point of this port is full-screen over letterbox);
 * a 320pt Notes window renders pixel-perfect but is letterboxed with black margins all round, which
 * looks worse everywhere than 375pt's one blemish -- a black gap behind the + in the list title bar,
 * since Notes hardcodes its list content to 320pt wide. (The keyboard sits a little left of centre in
 * either width; full-width was chosen for the look, not to fix that.) Height stays 568 so the apps'
 * -568h art resolves. */
typedef struct { const char *needle; float w, h; } FourInch;
static const FourInch kFourInch[] = {
    { "/Calculator.app/",  320.0f, 568.0f },
    { "/MobileNotes.app/", 0.0f, 568.0f },   /* w 0 = the panel width (375pt on the 6s) */
    { 0, 0, 0 }
};

/* Dimensions this process reports; default to the full panel, overridden for 4" apps. */
static float g_w = 375.0f, g_h = 667.0f;

extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
static void probe_panel(void) {
    char buf[64];
    size_t len = sizeof buf;
    memset(buf, 0, sizeof buf);
    if (sysctlbyname("hw.model", buf, &len, NULL, 0) != 0) return;
    for (int i = 0; kPanels[i].prefix; i++) {
        size_t n = strlen(kPanels[i].prefix);
        if (!strncmp(buf, kPanels[i].prefix, n)) { g_panel_w = kPanels[i].w; g_panel_h = kPanels[i].h; return; }
    }
}

/* The device's panel width in points, for the other tweak sources (skeuse_weather_layout.m). */
float skeuse_panel_width(void) { return g_panel_w; }
/* Also the panel height: the keyboard host is sometimes laid out before it has a superview. */
float skeuse_panel_height(void) { return g_panel_h; }

static void logln(const char *msg, const char *exe) {
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    char b[320];
    int n = snprintf(b, sizeof b, "%s exe=%s\n", msg, exe ? exe : "?");
    if (n > 0) write(fd, b, (size_t)(n < (int)sizeof b ? n : (int)sizeof b - 1));
    close(fd);
}

/* One-line diagnostics for the other tweak sources (no newline needed). */
void skeuse_logf(const char *msg) {
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    if (msg) write(fd, msg, strlen(msg));
    write(fd, "\n", 1);
    close(fd);
}

static Rect sw_bounds(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, 0, g_w, g_h }; return r;
}
static Rect sw_appframe(id self, SEL _cmd) {
    (void)self; (void)_cmd; Rect r = { 0, FS_STATUSBAR, g_w, g_h - FS_STATUSBAR }; return r;
}

/* Some iOS 6 apps (e.g. Settings around DevicePINController) set the root
 * UILayoutContainerView to 320x460/480 while superview is nil or UIWindow even
 * though UIScreen.bounds and UIWindow remain 375x667. Expand that portrait
 * fallback back to the full panel size without touching subviews or landscape. */
static IMP g_orig_setFrame;
static Class g_cls_UIWindow, g_cls_UILayoutContainerView;
static id (*g_msg_id)(id, SEL);
static unsigned char (*g_msg_isKind)(id, SEL, Class);
static void (*g_setNeedsLayout)(id, SEL);
static SEL g_sel_superview, g_sel_isKind, g_sel_setNeedsLayout;

static void sw_view_setFrame(id self, SEL _cmd, Rect r) {
    if (g_cls_UILayoutContainerView && g_msg_id && g_msg_isKind &&
        r.w == 320.0f && (r.h == 460.0f || r.h == 480.0f) && r.x == 0.0f &&
        (r.y == 0.0f || r.y == FS_STATUSBAR) &&
        g_msg_isKind(self, g_sel_isKind, g_cls_UILayoutContainerView)) {
        id sv = g_msg_id(self, g_sel_superview);
        if (!sv || (g_cls_UIWindow && g_msg_isKind(sv, g_sel_isKind, g_cls_UIWindow))) {
            r.w = g_w;
            r.h = g_h - r.y;
            ((void (*)(id, SEL, Rect))g_orig_setFrame)(self, _cmd, r);
            if (g_setNeedsLayout && g_sel_setNeedsLayout)
                g_setNeedsLayout(self, g_sel_setNeedsLayout);
            return;
        }
    }
    ((void (*)(id, SEL, Rect))g_orig_setFrame)(self, _cmd, r);
}

__attribute__((constructor))
static void skeuse_fullscreen_init(void) {
    const char *exe = _dyld_image_count() ? _dyld_get_image_name(0) : 0;

    /* Off switch */
    { int off = open(OFF_PATH, O_RDONLY); if (off >= 0) { close(off); return; } }

    if (exe) for (int i = 0; kBlacklist[i]; i++)
        if (strstr(exe, kBlacklist[i])) { logln("skip (blacklist)", exe); return; }

    /* 4" (568pt) apps get the iPhone-5 screen (per-app width); everyone else the real panel. */
    probe_panel();
    g_w = g_panel_w;
    g_h = g_panel_h;
    int fourinch = 0;
    if (exe) for (int i = 0; kFourInch[i].needle; i++)
        if (strstr(exe, kFourInch[i].needle)) {
            g_w = kFourInch[i].w > 0 ? kFourInch[i].w : g_panel_w;
            g_h = kFourInch[i].h;
            fourinch = 1;
            break;
        }

    void *objc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_NOW);
    Class  (*getClass)(const char *)    = (Class (*)(const char *))dlsym(objc, "objc_getClass");
    SEL    (*selReg)(const char *)      = (SEL (*)(const char *))dlsym(objc, "sel_registerName");
    Method (*classGetInst)(Class, SEL)  = (Method (*)(Class, SEL))dlsym(objc, "class_getInstanceMethod");
    IMP    (*methodSetImp)(Method, IMP) = (IMP (*)(Method, IMP))dlsym(objc, "method_setImplementation");
    if (!getClass || !selReg || !classGetInst || !methodSetImp) return;

    if (!fourinch && exe && strstr(exe, ".app/") && !strstr(exe, "/SpringBoard.app/") && native_mode()) {
        /* Weather's day/night glass and hourly belt only ship as -568h art.
         * In full-screen mode the tweak fits the same card to the panel instead. */
        if (strstr(exe, "/Weather.app/")) {
            g_w = 320.0f;
            g_h = 568.0f;
            fourinch = 1;
        } else {
            logln("native iOS 6", exe);
            return;
        }
    }
    Class UIScreen = getClass("UIScreen");
    if (!UIScreen) return;   /* not a UIKit process: silent no-op */

    Method mB = classGetInst(UIScreen, selReg("bounds"));
    if (mB) methodSetImp(mB, (IMP)sw_bounds);
    Method mA = classGetInst(UIScreen, selReg("applicationFrame"));
    if (mA) methodSetImp(mA, (IMP)sw_appframe);
    if (!fourinch && exe && strstr(exe, ".app/") && !strstr(exe, "/SpringBoard.app/")) {
        Class UIView = getClass("UIView");
        g_cls_UIWindow = getClass("UIWindow");
        g_cls_UILayoutContainerView = getClass("UILayoutContainerView");
        void *msg = dlsym(objc, "objc_msgSend");
        g_msg_id = (id (*)(id, SEL))msg;
        g_msg_isKind = (unsigned char (*)(id, SEL, Class))msg;
        g_setNeedsLayout = (void (*)(id, SEL))msg;
        g_sel_superview = selReg("superview");
        g_sel_isKind = selReg("isKindOfClass:");
        g_sel_setNeedsLayout = selReg("setNeedsLayout");
        Method mF = UIView ? classGetInst(UIView, selReg("setFrame:")) : 0;
        if (mF && g_cls_UIWindow && g_cls_UILayoutContainerView && msg)
            g_orig_setFrame = methodSetImp(mF, (IMP)sw_view_setFrame);
    }
    logln(fourinch ? "installed 4\" (568pt)" : "installed full-screen", exe);
}
