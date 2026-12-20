#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <mach-o/dyld.h>
#include <math.h>
#include <string.h>

static const CGFloat kScreenW = 375.0f;

static IMP SKSwap(Class cls, SEL sel, IMP imp) {
    Method m = cls ? class_getInstanceMethod(cls, sel) : NULL;
    if (!m) return NULL;
    class_addMethod(cls, sel, method_getImplementation(m), method_getTypeEncoding(m));
    return method_setImplementation(class_getInstanceMethod(cls, sel), imp);
}

/* ---- 1b-1: SBAwayLockBar camera grabber overlap ---- */
static IMP o_lockBarLayout;
static void hk_lockBarLayout(UIView *self, SEL _cmd) {
    if (o_lockBarLayout) ((void (*)(id, SEL))o_lockBarLayout)(self, _cmd);
    CGFloat w = self.bounds.size.width;
    if (w < 370.0f) return;
    UIView *well = nil;
    UIView *cam = nil;
    Class tpWell = objc_getClass("TPWell");
    for (UIView *sub in self.subviews) {
        if (tpWell && [sub isKindOfClass:tpWell]) {
            well = sub;
        } else if ([sub isMemberOfClass:[UIImageView class]]) {
            CGRect f = sub.frame;
            if (f.size.width >= 28.0f && f.size.width <= 34.0f && f.size.height >= 48.0f && f.origin.x >= 260.0f) {
                cam = sub;
            }
        }
    }
    if (well && cam) {
        CGRect wf = well.frame;
        CGRect cf = cam.frame;
        /* Keep original 19pt gap from right edge of TPWell (47 + 232 + 19 = 298, right margin = 47). */
        cf.origin.x = CGRectGetMaxX(wf) + 19.0f;
        cam.frame = cf;
    }
}

/* ---- 1b-2: SBDeviceLockEntryField (320 -> 375, center 4 passcode boxes, sit directly above scaled keypad) ---- */
static const CGFloat kKeypadScale = 375.0f / 320.0f;
static const CGFloat kKeypadH = 216.0f * (375.0f / 320.0f);   /* 253.125pt */
static const CGFloat kScreenH = 667.0f;

static void fix_entry(UIView *self) {
    CGRect f = self.frame;
    CGFloat targetY = kScreenH - kKeypadH - f.size.height;
    f.origin.x = 0.0f;
    f.size.width = kScreenW;
    if (f.origin.y > 200.0f && fabsf(f.origin.y - targetY) > 0.5f) {
        f.origin.y = targetY;
    }
    self.frame = f;
    Class pcCls = objc_getClass("SBPasscodeField");
    for (UIView *sub in self.subviews) {
        CGRect sf = sub.frame;
        if (pcCls && [sub isKindOfClass:pcCls]) {
            sf.origin.x = (kScreenW - sf.size.width) * 0.5f;
            sub.frame = sf;
        } else if ([sub isMemberOfClass:[UIImageView class]] && sf.size.height <= 4.0f && sf.size.width >= 318.0f && sf.size.width < kScreenW) {
            sf.origin.x = 0.0f;
            sf.size.width = kScreenW;
            sub.frame = sf;
        }
    }
}
static IMP o_entryLayout;
static void hk_entryLayout(UIView *self, SEL _cmd) {
    if (o_entryLayout) ((void (*)(id, SEL))o_entryLayout)(self, _cmd);
    fix_entry(self);
}

/* ---- 1b-3: SBDeviceLockKeypadPhone (uniform 375/320 scale, bottom-aligned, zero distortion) ---- */
static void fix_keypad(UIView *self) {
    CGAffineTransform t = CGAffineTransformMakeScale(kKeypadScale, kKeypadScale);
    if (!CGAffineTransformEqualToTransform(self.transform, t)) {
        self.transform = t;
    }
    CGPoint targetCenter = CGPointMake(kScreenW * 0.5f, kScreenH - kKeypadH * 0.5f);
    if (fabsf(self.center.x - targetCenter.x) > 0.5f || fabsf(self.center.y - targetCenter.y) > 0.5f) {
        self.center = targetCenter;
    }
}
static IMP o_keypadLayout;
static void hk_keypadLayout(UIView *self, SEL _cmd) {
    if (o_keypadLayout) ((void (*)(id, SEL))o_keypadLayout)(self, _cmd);
    fix_keypad(self);
}

static IMP o_lockViewLayout;
static void hk_lockViewLayout(UIView *self, SEL _cmd) {
    if (o_lockViewLayout) ((void (*)(id, SEL))o_lockViewLayout)(self, _cmd);
    Class entryCls = objc_getClass("SBDeviceLockEntryField");
    Class keypadCls = objc_getClass("SBDeviceLockKeypadPhone");
    for (UIView *sub in self.subviews) {
        if (entryCls && [sub isKindOfClass:entryCls]) {
            fix_entry(sub);
        } else if (keypadCls && [sub isKindOfClass:keypadCls]) {
            fix_keypad(sub);
        }
    }
}

/* ---- 1b-4: SpringBoard Spotlight UIPeripheralHostView (320x216 or 320x252 with candidate bar -> uniform 375/320, bottom-aligned) ---- */
static IMP o_kbHostLayout;
static void hk_kbHostLayout(UIView *self, SEL _cmd) {
    if (o_kbHostLayout) ((void (*)(id, SEL))o_kbHostLayout)(self, _cmd);
    CGSize bs = self.bounds.size;
    /* Only portrait keyboard host (216pt plain, ~252pt with candidate bar); never touch landscape. */
    if (fabsf(bs.width - 320.0f) > 2.0f || bs.height < 200.0f || bs.height > 280.0f) return;
    CGAffineTransform t = CGAffineTransformMakeScale(kKeypadScale, kKeypadScale);
    if (!CGAffineTransformEqualToTransform(self.transform, t)) {
        self.transform = t;
    }
    CGFloat superW = self.superview ? self.superview.bounds.size.width : kScreenW;
    CGFloat superH = self.superview ? self.superview.bounds.size.height : kScreenH;
    CGFloat scaledH = bs.height * kKeypadScale;
    CGPoint targetCenter = CGPointMake(superW * 0.5f, superH - scaledH * 0.5f);
    if (fabsf(self.center.x - targetCenter.x) > 0.5f || fabsf(self.center.y - targetCenter.y) > 0.5f) {
        self.center = targetCenter;
    }
}

/* ---- 1c: Camera.app PLCameraPreviewView (keep native 4:3 layer untouched; uniform AspectFill scale to fill 0..613) ---- */
static IMP o_camPreviewLayout;
static IMP o_camViewLayout;
static CGFloat g_camBarTop = 613.0f;

static void scale_cam_preview(UIView *pv) {
    if (!pv) return;
    CGSize bs = pv.bounds.size;
    if (bs.width < 300.0f || bs.height < 400.0f) return;
    CGFloat targetH = g_camBarTop;
    CGFloat s = targetH / bs.height;
    if (s < 1.0f) s = 1.0f;
    CGAffineTransform t = CGAffineTransformMakeScale(s, s);
    if (!CGAffineTransformEqualToTransform(pv.transform, t)) {
        pv.transform = t;
    }
    CGPoint targetCenter = CGPointMake(kScreenW * 0.5f, targetH * 0.5f);
    if (fabsf(pv.center.x - targetCenter.x) > 0.5f || fabsf(pv.center.y - targetCenter.y) > 0.5f) {
        pv.center = targetCenter;
    }
    if (pv.superview && !pv.superview.clipsToBounds) {
        pv.superview.clipsToBounds = YES;
    }
}

static void hk_camPreviewLayout(UIView *self, SEL _cmd) {
    if (o_camPreviewLayout) ((void (*)(id, SEL))o_camPreviewLayout)(self, _cmd);
    scale_cam_preview(self);
}

static void find_and_scale_preview(UIView *v) {
    Class pvCls = objc_getClass("PLCameraPreviewView");
    Class barCls = objc_getClass("PLCameraButtonBar");
    for (UIView *sub in v.subviews) {
        if (barCls && [sub isKindOfClass:barCls] && sub.frame.origin.y > 400.0f) {
            g_camBarTop = sub.frame.origin.y;
        }
    }
    for (UIView *sub in v.subviews) {
        if (pvCls && [sub isKindOfClass:pvCls]) {
            scale_cam_preview(sub);
        } else {
            find_and_scale_preview(sub);
        }
    }
}

static void scale_cam_iris(UIView *v) {
    if (!v) return;
    CGSize bs = v.bounds.size;
    if (bs.width < 100.0f || bs.height < 100.0f) return;
    CGFloat targetH = g_camBarTop;
    CGFloat sx = kScreenW / bs.width;
    CGFloat sy = targetH / bs.height;
    CGFloat s = sx > sy ? sx : sy;
    if (s < 1.0f) s = 1.0f;
    CGAffineTransform t = CGAffineTransformMakeScale(s, s);
    if (!CGAffineTransformEqualToTransform(v.transform, t)) {
        v.transform = t;
    }
    CGPoint targetCenter = CGPointMake(kScreenW * 0.5f, targetH * 0.5f);
    if (fabsf(v.center.x - targetCenter.x) > 0.5f || fabsf(v.center.y - targetCenter.y) > 0.5f) {
        v.center = targetCenter;
    }
}

static void fix_cam_iris(UIView *camView) {
    if (!camView) return;
    Class cv = object_getClass(camView);
    Ivar ivIris = class_getInstanceVariable(cv, "_irisView");
    if (ivIris) {
        id v = object_getIvar(camView, ivIris);
        if ([v isKindOfClass:[UIView class]]) scale_cam_iris((UIView *)v);
    }
    Ivar ivStatic = class_getInstanceVariable(cv, "_staticIrisView");
    if (ivStatic) {
        id v = object_getIvar(camView, ivStatic);
        if ([v isKindOfClass:[UIView class]]) scale_cam_iris((UIView *)v);
    }
}

static void hk_camViewLayout(UIView *self, SEL _cmd) {
    if (o_camViewLayout) ((void (*)(id, SEL))o_camViewLayout)(self, _cmd);
    find_and_scale_preview(self);
    fix_cam_iris(self);
}

static IMP o_showStaticIris;
static void hk_showStaticIris(UIView *self, SEL _cmd) {
    if (o_showStaticIris) ((void (*)(id, SEL))o_showStaticIris)(self, _cmd);
    fix_cam_iris(self);
}

static IMP o_closeIris;
static void hk_closeIris(UIView *self, SEL _cmd, SEL sel, float dur) {
    fix_cam_iris(self);
    if (o_closeIris) ((void (*)(id, SEL, SEL, float))o_closeIris)(self, _cmd, sel, dur);
    fix_cam_iris(self);
}

static IMP o_openIris;
static void hk_openIris(UIView *self, SEL _cmd, SEL sel, float dur) {
    fix_cam_iris(self);
    if (o_openIris) ((void (*)(id, SEL, SEL, float))o_openIris)(self, _cmd, sel, dur);
    fix_cam_iris(self);
}

static IMP o_irisAnimateOpen;
static void hk_irisAnimateOpen(UIView *self, SEL _cmd) {
    scale_cam_iris(self);
    if (o_irisAnimateOpen) ((void (*)(id, SEL))o_irisAnimateOpen)(self, _cmd);
}

static BOOL g_camHooked;
static void try_hook_camera(void) {
    if (g_camHooked) return;
    Class pv = objc_getClass("PLCameraPreviewView");
    Class cv = objc_getClass("PLCameraView");
    if (!pv || !cv) return;
    g_camHooked = YES;
    o_camPreviewLayout = SKSwap(pv, @selector(layoutSubviews), (IMP)hk_camPreviewLayout);
    o_camViewLayout = SKSwap(cv, @selector(layoutSubviews), (IMP)hk_camViewLayout);
    o_showStaticIris = SKSwap(cv, @selector(showStaticClosedIris), (IMP)hk_showStaticIris);
    o_closeIris = SKSwap(cv, @selector(closeIrisWithDidFinishSelector:withDuration:), (IMP)hk_closeIris);
    o_openIris = SKSwap(cv, @selector(openIrisWithDidFinishSelector:withDuration:), (IMP)hk_openIris);
    Class iv = objc_getClass("PLCameraIrisAnimationView");
    if (iv) o_irisAnimateOpen = SKSwap(iv, @selector(animateIrisOpen), (IMP)hk_irisAnimateOpen);
}

static void image_added(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    try_hook_camera();
}

__attribute__((constructor)) static void init(void) {
    const char *prog = getprogname();
    if (!prog) return;
    if (strcmp(prog, "SpringBoard") == 0) {
        o_lockBarLayout = SKSwap(objc_getClass("SBAwayLockBar"), @selector(layoutSubviews), (IMP)hk_lockBarLayout);
        o_entryLayout = SKSwap(objc_getClass("SBDeviceLockEntryField"), @selector(layoutSubviews), (IMP)hk_entryLayout);
        o_keypadLayout = SKSwap(objc_getClass("SBDeviceLockKeypadPhone"), @selector(layoutSubviews), (IMP)hk_keypadLayout);
        o_lockViewLayout = SKSwap(objc_getClass("SBDeviceLockViewWithKeypadPhone"), @selector(layoutSubviews), (IMP)hk_lockViewLayout);
        Class kbHost = objc_getClass("UIPeripheralHostView");
        if (kbHost) o_kbHostLayout = SKSwap(kbHost, @selector(layoutSubviews), (IMP)hk_kbHostLayout);
    } else if (strcmp(prog, "Camera") == 0) {
        try_hook_camera();
        if (!g_camHooked) _dyld_register_func_for_add_image(image_added);
    }
}
