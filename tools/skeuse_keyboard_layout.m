// SPDX-License-Identifier: GPL-2.0-or-later
// iOS 6 keyboard geometry on the 6s / 6s Plus (panels wider than the 320 pt
// keyboard) plus key preview bubbles in full-width mode.
// Built into SkeuseFullScreen.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>

extern void skeuse_logf(const char *msg);
extern float skeuse_panel_width(void);
extern float skeuse_panel_height(void);

/* Settings > Skeuse > Keyboard > Full-Width Keyboard (com.skeuse.enhancements
 * key "fullwidthkeyboard", default on). Read the shared plist directly, as
 * skeuse_fullscreen.c does for "fullscreen": CFPreferences in a sandboxed app
 * looks in the app's own container. */
#define KBD_PREFS "/var/mobile/Library/Preferences/com.skeuse.enhancements.plist"
extern void *CFDataCreate(void *, const unsigned char *, long);
extern void *CFPropertyListCreateWithData(void *, void *, unsigned long, void *, void *);
extern void *CFStringCreateWithCString(void *, const char *, uint32_t);
extern const void *CFDictionaryGetValue(const void *, const void *);
extern unsigned long CFGetTypeID(const void *), CFDictionaryGetTypeID(void), CFBooleanGetTypeID(void);
extern unsigned char CFBooleanGetValue(const void *);
extern void CFRelease(const void *);

static int kbdPrefsCached = -1;
static time_t kbdPrefsStamp;

static int keyboard_full_width(void) {
    struct stat st;
    if (stat(KBD_PREFS, &st) != 0) { kbdPrefsCached = -1; return 1; }
    if (kbdPrefsCached >= 0 && st.st_mtime == kbdPrefsStamp) return kbdPrefsCached;
    int full = 1;
    int fd = open(KBD_PREFS, O_RDONLY);
    if (fd >= 0) {
        unsigned char bytes[8192];
        size_t used = 0;
        ssize_t n;
        while (used < sizeof bytes && (n = read(fd, bytes + used, sizeof bytes - used)) > 0)
            used += n;
        close(fd);
        if (used && used < sizeof bytes && n >= 0) {
            void *data = CFDataCreate(0, bytes, (long)used);
            if (data) {
                void *plist = CFPropertyListCreateWithData(0, data, 0, 0, 0);
                CFRelease(data);
                if (plist) {
                    if (CFGetTypeID(plist) == CFDictionaryGetTypeID()) {
                        void *key = CFStringCreateWithCString(0, "fullwidthkeyboard", 0x08000100);
                        if (key) {
                            const void *v = CFDictionaryGetValue(plist, key);
                            if (v && CFGetTypeID(v) == CFBooleanGetTypeID() && !CFBooleanGetValue(v))
                                full = 0;
                            CFRelease(key);
                        }
                    }
                    CFRelease(plist);
                }
            }
        }
    }
    kbdPrefsCached = full;
    kbdPrefsStamp = st.st_mtime;
    return full;
}

typedef struct { float x, y, w, h; } Rect;
typedef struct { float w, h; } Size;
typedef struct { float x, y; } Point;
typedef struct { float a, b, c, d, tx, ty; } Transform;
typedef void (*Layout)(id, SEL);
typedef void (*SetFrame)(id, SEL, Rect);
extern Class objc_getClass(const char *);
extern const char *object_getClassName(id);
extern void *class_getInstanceMethod(Class, SEL);
extern void *method_setImplementation(void *, void *);
extern void *class_replaceMethod(Class, SEL, void *, const char *);
extern const char *method_getTypeEncoding(void *);
extern void *method_getImplementation(void *);

@interface NSObject
- (Rect)bounds;
- (void)setBounds:(Rect)bounds;
- (Rect)frame;
- (void)setFrame:(Rect)frame;
- (Point)center;
- (void)setCenter:(Point)center;
- (Transform)transform;
- (void)setTransform:(Transform)transform;
- (id)superview;
- (id)subviews;
- (unsigned)count;
- (id)objectAtIndex:(unsigned)index;
@end

static void logView(const char *tag, id view, int depth) {
    if (!view) return;
    Rect f = [view frame];
    Rect b = [view bounds];
    Point c = [view center];
    Transform t = [view transform];
    char line[240];
    snprintf(line, sizeof line, "%*s%s %s frame=%.1f,%.1f %.1fx%.1f bounds=%.1fx%.1f center=%.1f,%.1f t=%.3f,%.3f/%.1f",
             depth * 2, "", tag, object_getClassName(view), f.x, f.y, f.w, f.h, b.w, b.h,
             c.x, c.y, t.a, t.d, t.tx);
    skeuse_logf(line);
}

static int kbLogs;
static char lastFitLog[96];

/* Match the keyboard to the panel. UIKit lays the keyboard out for 320 pt and
 * puts it in a UIPeripheralHostView that is either 320 pt wide (no accessory
 * bar: the host is centred on screen, so the keyboard is centred) or as wide
 * as a wide accessory bar (360 pt on this panel, keyboard left-aligned). On
 * first show the host is usually the wide form, but once typing starts UIKit
 * re-lays out with the narrow 320 pt host, which used to undo the stretch.
 * So don't rely on either: give the host the full panel width and centre it,
 * then stretch the 320 pt keyboard (or, with Full-Width Keyboard off, just
 * centre the native 320 pt keyboard in the host). */
static void fitKeyboardToHost(id kb) {
    float panel = skeuse_panel_width();
    if (panel <= 320.0f) return;
    id host = [kb superview];
    if (!host) return;
    Rect kbBounds = [kb bounds];
    if (kbBounds.w != 320.0f) return;   // only the 320 pt portrait keyboard
    Rect hb = [host bounds];
    if (hb.w <= 0) return;
    int full = keyboard_full_width();
    Point hc = [host center];
    Transform t = [kb transform];
    Point c = [kb center];
    /* Always give the host the full panel width and centre it. UIKit makes the
     * host 320 pt wide when the keyboard has no wide accessory bar; a 360 pt
     * accessory bar (Messages' camera/entry/Send bar) then hangs 20 pt off the
     * right edge and its Send button is clipped when Full-Width Keyboard is
     * off (and the host re-layout after typing starts). */
    if (hb.w < panel - 0.5f) {
        hb.w = panel;
        [host setBounds:hb];
    }
    if (hc.x != panel * 0.5f) {
        hc.x = panel * 0.5f;
        [host setCenter:hc];
    }
    /* The full-width keyboard is scaled uniformly, not just widened: stretching
     * only X made every key look squashed. At scale s it is 243 pt tall on the
     * 6s Plus (216 on the 6s at s = 1.172). Keep its bottom edge on the host's
     * bottom and grow the host upward by the extra height, so the keyboard's
     * top row stays inside the host (hit testing) and any accessory bar above
     * the keyboard moves up with it. */
    float topGap = c.y - kbBounds.h * t.d * 0.5f;   // space above the keyboard inside the host
    if (topGap < 0) topGap = 0;
    float scale = full ? panel / 320.0f : 1.0f;
    float kbH = kbBounds.h * scale;
    float hostH = topGap + kbH;
    float bottom = hc.y + hb.h * 0.5f;   // host bottom edge, in the host's superview
    /* UIKit sometimes resets the host's height (back to 216 pt) without moving
     * its centre yet; that mixed state would put the bottom 13.5 pt above the
     * screen and our fit would jump the host up. When the host is docked at
     * the bottom of its window, anchor to the window's bottom edge instead of
     * the transient geometry. When it is parked below the window (the hidden
     * state: the result of the animation left the top 27 pt of the scaled
     * keyboard on screen before a slide-in and after a slide-out). */
    id parent = [host superview];
    float windowH = 0;
    if (parent) {
        Rect pb = [parent bounds];
        windowH = pb.h;
    }
    if (windowH <= 0) windowH = skeuse_panel_height();  // host not in a window yet
    if (windowH > 0) {
        if (bottom > windowH + 40.0f)
            bottom = windowH + hostH;   // parked below the window: top edge on the window bottom
        else if (bottom > windowH - 40.0f)
            bottom = windowH;           // docked at the window bottom
    }
    if (full) {
        if (t.a != scale || t.d != scale || t.b || t.c || t.tx || t.ty)
            [kb setTransform:(Transform){scale, 0, 0, scale, 0, 0}];
    } else {
        if (t.a != 1 || t.d != 1 || t.b || t.c || t.tx || t.ty)
            [kb setTransform:(Transform){1, 0, 0, 1, 0, 0}];
    }
    float wantX = full ? panel * 0.5f : hb.w * 0.5f;
    float wantY = topGap + kbH * 0.5f;
    if (c.x != wantX || c.y != wantY) {
        c.x = wantX;
        c.y = wantY;
        [kb setCenter:c];
    }
    if (hb.h != hostH) {
        hb.h = hostH;
        [host setBounds:hb];
    }
    if (hc.y != bottom - hostH * 0.5f) {
        hc.y = bottom - hostH * 0.5f;
        [host setCenter:hc];
    }
    char line[128];
    snprintf(line, sizeof line, "kb fit full=%d host=%.0fx%.0f@%.1f,%.1f kb=%.1f,%.1f t=%.3f",
             full, hb.w, hb.h, hc.x, hc.y, c.x, c.y, scale);
    if (strcmp(line, lastFitLog)) {
        strcpy(lastFitLog, line);
        skeuse_logf(line);
    }
}

static int inHostFit;
static void fitHostSubviews(id host) {
    id views = [host subviews];
    for (unsigned i = 0; i < [views count]; i++) {
        id v = [views objectAtIndex:i];
        const char *cn = object_getClassName(v);
        if (cn && !strncmp(cn, "UIKeyboard", 10) && strcmp(cn, "UIKeyboardCandidateBar") &&
            strcmp(cn, "UIKeyboardCandidateScrollView"))
            fitKeyboardToHost(v);
    }
}

static void refitHost(id host) {
    if (inHostFit || skeuse_panel_width() <= 320.0f) return;
    inHostFit = 1;
    fitHostSubviews(host);
    inHostFit = 0;
}

/* The frame the host should have when UIKit asks for `frame`: panel wide, as
 * tall as the scaled keyboard needs, anchored to the window bottom when docked
 * or just below it when parked. Handing this to UIKit's own -setFrame: lets
 * the slide animation run straight to the fitted geometry instead of animating
 * to the native 216 pt frame and being corrected mid-animation. */
static Rect fitHostFrame(id host, Rect frame) {
    float panel = skeuse_panel_width();
    if (panel <= 320.0f) return frame;
    id views = [host subviews];
    for (unsigned i = 0; i < [views count]; i++) {
        id v = [views objectAtIndex:i];
        const char *cn = object_getClassName(v);
        if (!cn || strncmp(cn, "UIKeyboard", 10) || !strcmp(cn, "UIKeyboardCandidateBar") ||
            !strcmp(cn, "UIKeyboardCandidateScrollView"))
            continue;
        Rect kbBounds = [v bounds];
        if (kbBounds.w != 320.0f) continue;
        int full = keyboard_full_width();
        float scale = full ? panel / 320.0f : 1.0f;
        Transform t = [v transform];
        Point c = [v center];
        float topGap = c.y - kbBounds.h * t.d * 0.5f;
        if (topGap < 0) topGap = 0;
        float hostH = topGap + kbBounds.h * scale;
        float bottom = frame.y + frame.h;
        id parent = [host superview];
        float windowH = 0;
        if (parent) {
            Rect pb = [parent bounds];
            windowH = pb.h;
        }
        if (windowH <= 0) windowH = skeuse_panel_height();
        if (windowH > 0) {
            if (bottom > windowH + 40.0f)
                bottom = windowH + hostH;
            else if (bottom > windowH - 40.0f)
                bottom = windowH;
        }
        if (frame.w < panel - 0.5f) frame.w = panel;
        frame.h = hostH;
        frame.y = bottom - hostH;
        return frame;
    }
    return frame;
}

/* UIKit positions the host itself when it shows the keyboard (on first show it
 * sets the host back to the native 216 pt frame after our fit, which left the
 * scaled keyboard hanging 27 pt below the screen until the next layout). Put
 * our geometry back whenever UIKit sets the host's frame or centre. */
static void (*originalHostSetFrame)(id, SEL, Rect);
static void hostSetFrame(id self, SEL cmd, Rect frame) {
    if (inHostFit || skeuse_panel_width() <= 320.0f) {
        originalHostSetFrame(self, cmd, frame);
        return;
    }
    inHostFit = 1;
    originalHostSetFrame(self, cmd, fitHostFrame(self, frame));
    fitHostSubviews(self);
    inHostFit = 0;
}
static void (*originalHostSetCenter)(id, SEL, Point);
static void hostSetCenter(id self, SEL cmd, Point c) {
    if (inHostFit || skeuse_panel_width() <= 320.0f) {
        originalHostSetCenter(self, cmd, c);
        return;
    }
    inHostFit = 1;
    originalHostSetCenter(self, cmd, c);
    fitHostSubviews(self);
    inHostFit = 0;
}

static SetFrame originalKBSetFrame;
static void kbSetFrame(id self, SEL cmd, Rect frame) {
    // Undo our own stretch so -setFrame: sees an identity transform again.
    float panel = skeuse_panel_width();
    Rect b = [self bounds];
    Transform cur = [self transform];
    if (cur.a != 1 || cur.d != 1 || cur.b || cur.c || cur.tx || cur.ty)
        [self setTransform:(Transform){1, 0, 0, 1, 0, 0}];
    /* UIKit sometimes lays the keyboard out with the frame it read back from
     * us, which is already scaled (panel wide, e.g. 360x243 on the 6s Plus).
     * Keep the native 320 pt bounds and let fitKeyboardToHost scale it again. */
    if (panel > 320.0f && b.w == 320.0f && frame.w == panel) {
        frame.w = b.w;
        frame.h = b.h;
    }
    originalKBSetFrame(self, cmd, frame);
    fitKeyboardToHost(self);

    id parent = [self superview];

    if (kbLogs < 4) {
        kbLogs++;
        Rect after = [self frame];
        Rect pb = parent ? [parent bounds] : (Rect){0, 0, 0, 0};
        char line[200];
        snprintf(line, sizeof line, "kb setFrame %.1f,%.1f %.1fx%.1f -> %.1f,%.1f %.1fx%.1f parent=%s %.1fx%.1f",
                 frame.x, frame.y, frame.w, frame.h, after.x, after.y, after.w, after.h,
                 parent ? object_getClassName(parent) : "(nil)", pb.w, pb.h);
        skeuse_logf(line);
        if (parent) {
            id views = [parent subviews];
            for (unsigned i = 0; i < [views count] && i < 8; i++) logView("psub", [views objectAtIndex:i], 1);
        }
        id kids = [self subviews];
        for (unsigned i = 0; i < [kids count] && i < 16; i++) logView("ksub", [kids objectAtIndex:i], 1);
    }
}

static Layout originalHostLayout;
static int hostLayoutLogs;
static void hostLayout(id self, SEL cmd) {
    originalHostLayout(self, cmd);
    // UIKit may re-lay out the host (e.g. a 320 pt host once typing starts)
    // without calling -setFrame: on the keyboard again; re-fit it here too.
    refitHost(self);
    Rect b = [self bounds];
    if (hostLayoutLogs >= 40 || b.w < 320 || b.h < 100 || b.h > 420) return;
    hostLayoutLogs++;
    id parent = [self superview];
    Rect pb = parent ? [parent bounds] : (Rect){0, 0, 0, 0};
    char line[160];
    snprintf(line, sizeof line, "host layout parent=%s %.1fx%.1f", parent ? object_getClassName(parent) : "(nil)",
             pb.w, pb.h);
    skeuse_logf(line);
    logView("host", self, 1);
    id views = [self subviews];
    for (unsigned i = 0; i < [views count]; i++) {
        id view = [views objectAtIndex:i];
        logView("sub", view, 2);
        id kids = [view subviews];
        for (unsigned j = 0; j < [kids count] && j < 12; j++)
            logView("subsub", [kids objectAtIndex:j], 3);
    }
}

/* Key preview bubbles in full-width mode. UIKit shows the pressed key's
 * preview as a UIKBKeyView added to the text effects window (outside the
 * scaled keyboard): the single-key bubble, or for keys with accents a wider
 * view holding the accented-character strip. Its rect is laid out with the
 * keyboard's scale applied (114.8x128.2 on the 6s Plus), but the preview's
 * drawing geometry is the native popup (102x114, or 110x113 plus 32 pt per
 * extra variant) in the view's own coordinates: the bubble stayed its native
 * size and sat off to the left of the key. Give the preview view the native
 * bounds and the keyboard's scale as its transform so it grows with the
 * keyboard and lines up like the native (full-width off) preview. */
static void (*originalKeyViewSetFrame)(id, SEL, Rect);
static int popupFixLogs;
static int popupFrameShape(Rect f) {
    /* Preview views are much taller than the key views that sit in the
     * keyplane (<= 47 pt): the single-key bubble is ~102x114 and the accented
     * variant strip is ~110x113 plus 32 pt per extra variant, so its width
     * grows with the number of accents. Match on height and a generous width. */
    return f.h >= 90.0f && f.h <= 220.0f && f.w >= 60.0f && f.w <= 800.0f;
}
static int transformIsIdentity(Transform t) {
    return t.a == 1 && t.d == 1 && !t.b && !t.c && !t.tx && !t.ty;
}
static void fixPopupView(id view, Rect frame) {
    float panel = skeuse_panel_width();
    if (panel <= 320.0f || !keyboard_full_width()) return;
    float s = panel / 320.0f;
    Transform t = [view transform];
    if (!transformIsIdentity(t)) return;
    if (!popupFrameShape(frame)) return;
    Rect b = {0, 0, frame.w / s, frame.h / s};
    Point c = {frame.x + frame.w * 0.5f, frame.y + frame.h * 0.5f};
    [view setBounds:b];
    [view setTransform:(Transform){s, 0, 0, s, 0, 0}];
    [view setCenter:c];
    if (popupFixLogs < 12) {
        popupFixLogs++;
        char line[160];
        snprintf(line, sizeof line, "popup fix frame=%.1f,%.1f %.1fx%.1f -> bounds %.1fx%.1f s=%.3f c=%.1f,%.1f",
                 frame.x, frame.y, frame.w, frame.h, b.w, b.h, s, c.x, c.y);
        skeuse_logf(line);
    }
}
static void popupKeySetFrame(id self, SEL cmd, Rect frame) {
    float panel = skeuse_panel_width();
    Transform t = [self transform];
    int scaled = !transformIsIdentity(t);
    if (panel <= 320.0f || !keyboard_full_width() || (!popupFrameShape(frame) && !scaled)) {
        if (scaled) [self setTransform:(Transform){1, 0, 0, 1, 0, 0}];
        originalKeyViewSetFrame(self, cmd, frame);
        return;
    }
    if (scaled) {
        // Already scaled: UIKit lays it out with the scaled window rect again.
        Point c = {frame.x + frame.w * 0.5f, frame.y + frame.h * 0.5f};
        [self setCenter:c];
        return;
    }
    fixPopupView(self, frame);
}
static void (*originalWindowDidAdd)(id, SEL, id);
static void windowDidAddSubview(id self, SEL cmd, id subview) {
    originalWindowDidAdd(self, cmd, subview);
    if (!subview) return;
    const char *cn = object_getClassName(subview);
    if (cn && !strcmp(cn, "UIKBKeyView")) fixPopupView(subview, [subview frame]);
}

@interface SkeuseKeyboardLayout : NSObject
@end
@implementation SkeuseKeyboardLayout
+ (void)load {
    if (skeuse_panel_width() <= 320.0f) return;
    Class keyView = objc_getClass("UIKBKeyView");
    if (keyView) {
        void *m = class_getInstanceMethod(keyView, @selector(setFrame:));
        if (m) {
            originalKeyViewSetFrame = (void (*)(id, SEL, Rect))method_getImplementation(m);
            class_replaceMethod(keyView, @selector(setFrame:), (void *)popupKeySetFrame, method_getTypeEncoding(m));
        }
    }
    Class window = objc_getClass("UIWindow");
    if (window) {
        void *m = class_getInstanceMethod(window, @selector(didAddSubview:));
        if (m) {
            originalWindowDidAdd = (void (*)(id, SEL, id))method_getImplementation(m);
            class_replaceMethod(window, @selector(didAddSubview:), (void *)windowDidAddSubview, method_getTypeEncoding(m));
        }
    }
    Class kb = objc_getClass("UIKeyboard");
    if (kb) {
        void *m = class_getInstanceMethod(kb, @selector(setFrame:));
        if (m) originalKBSetFrame = (SetFrame)method_setImplementation(m, (void *)kbSetFrame);
    }
    Class host = objc_getClass("UIPeripheralHostView");
    if (host) {
        void *m = class_getInstanceMethod(host, @selector(layoutSubviews));
        if (m) originalHostLayout = (Layout)method_setImplementation(m, (void *)hostLayout);
        m = class_getInstanceMethod(host, @selector(setFrame:));
        if (m) {
            originalHostSetFrame = (void (*)(id, SEL, Rect))method_getImplementation(m);
            class_replaceMethod(host, @selector(setFrame:), (Layout)hostSetFrame, method_getTypeEncoding(m));
        }
        m = class_getInstanceMethod(host, @selector(setCenter:));
        if (m) {
            originalHostSetCenter = (void (*)(id, SEL, Point))method_getImplementation(m);
            class_replaceMethod(host, @selector(setCenter:), (Layout)hostSetCenter, method_getTypeEncoding(m));
        }
    }
}
@end
