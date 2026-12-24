// SPDX-License-Identifier: GPL-2.0-or-later
// iOS 6.1.4 Weather layouts for the 6s. Built into SkeuseFullScreen.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern void skeuse_logf(const char *msg);

typedef struct { float x, y, w, h; } Rect;
typedef struct { float a, b, c, d, tx, ty; } Transform;
extern Class objc_getClass(const char *);
extern const char *object_getClassName(id);
extern void *class_getInstanceMethod(Class, SEL);
extern void *method_setImplementation(void *, void *);

@interface NSObject
+ (id)defaultCenter;
- (void)addObserver:(id)observer selector:(SEL)selector name:(id)name object:(id)object;
- (void)removeObserver:(id)observer name:(id)name object:(id)object;
- (Rect)bounds;
- (Rect)frame;
- (void)setFrame:(Rect)frame;
- (void)setTransform:(Transform)transform;
- (id)superview;
- (id)subviews;
- (unsigned)count;
- (id)objectAtIndex:(unsigned)index;
@end

// The forecast is drawn at fixed offsets in a 320 pt canvas. Give the card
// that coordinate space, leaving the pager and its touch targets at panel width.
extern float skeuse_panel_width(void);   // this board's panel width in points (skeuse_fullscreen.c)
static id (*initCard)(id, SEL, Rect);
static id fitCard(id self, SEL cmd, Rect frame) {
    // The 6s card frame is 375x619 pt; the 6s Plus's is 360x592 pt, so only
    // require room for the unscaled 320x512 card, not 600 pt of height.
    char b[128];
    snprintf(b, sizeof b, "weather card frame %.0fx%.0f panel=%.0f", frame.w, frame.h, skeuse_panel_width());
    skeuse_logf(b);
    if (frame.w != skeuse_panel_width() || frame.w < 320 || frame.h < 512)
        return initCard(self, cmd, frame);
    skeuse_logf("weather card fitted");
    float scale = frame.w / 320;
    Rect card = {frame.x + (frame.w - 320) / 2, frame.y + (frame.h - 512) / 2, 320, 512};
    id view = initCard(self, cmd, card);
    [view setTransform:(Transform){scale, 0, 0, scale, 0, 0}];
    return view;
}

static void (*layoutWidget)(id, SEL);
static void fitWidget(id self, SEL cmd) {
    id parent = [self superview];
    Rect frame = [self frame];
    float panel = skeuse_panel_width();
    if (parent && [parent bounds].w == panel && frame.w == 316) {
        frame.w = panel - 4;
        [self setFrame:frame];
        id siblings = [parent subviews];
        for (unsigned i = 0; i < [siblings count]; i++) {
            id v = [siblings objectAtIndex:i];
            if (!strcmp(object_getClassName(v), "UIImageView") && [v frame].w == 316)
                [v setFrame:frame];
        }
    }
    layoutWidget(self, cmd);
}

// SpringBoard loads the widget bundle after startup.
@interface SkeuseWeatherLayout : NSObject
@end
@implementation SkeuseWeatherLayout
+ (void)bundleLoaded:(id)notification {
    if (layoutWidget) return;
    Class cls = objc_getClass("CityNotificationView");
    if (!cls) return;
    void *method = class_getInstanceMethod(cls, @selector(layoutSubviews));
    if (method) {
        layoutWidget = method_setImplementation(method, fitWidget);
        [[objc_getClass("NSNotificationCenter") defaultCenter] removeObserver:self
            name:@"NSBundleDidLoadNotification" object:0];
    }
}
+ (void)load {
    if (!strcmp(getprogname(), "SpringBoard")) {
        [[objc_getClass("NSNotificationCenter") defaultCenter] addObserver:self
            selector:@selector(bundleLoaded:) name:@"NSBundleDidLoadNotification" object:0];
        [self bundleLoaded:0];
    } else if (!strcmp(getprogname(), "Weather")) {
        Class cls = objc_getClass("BeltCityView");
        if (!cls) return;
        void *method = class_getInstanceMethod(cls, @selector(initWithFrame:));
        if (method) initCard = method_setImplementation(method, fitCard);
    }
}
@end
