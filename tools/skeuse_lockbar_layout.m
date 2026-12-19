// SPDX-License-Identifier: GPL-2.0-or-later
// Keep the iOS 6 lock-screen camera grabber clear of the unlock track on the 6s.
#include <stdlib.h>
#include <string.h>

typedef struct { float x, y, w, h; } Rect;
typedef void (*Layout)(id, SEL);
extern Class objc_getClass(const char *);
extern const char *object_getClassName(id);
extern void *class_getInstanceMethod(Class, SEL);
extern const char *method_getTypeEncoding(void *);
extern Layout method_getImplementation(void *);
extern Layout class_replaceMethod(Class, SEL, Layout, const char *);

@interface NSObject
- (Rect)bounds;
- (Rect)frame;
- (void)setFrame:(Rect)frame;
- (id)subviews;
- (unsigned)count;
- (id)objectAtIndex:(unsigned)index;
@end

static Layout originalLayout;

static void layoutLockBar(id self, SEL cmd) {
    originalLayout(self, cmd);
    Rect bounds = [self bounds];
    if (bounds.w != 375) return;

    id well = 0;
    id grabber = 0;
    id views = [self subviews];
    for (unsigned i = 0; i < [views count]; i++) {
        id view = [views objectAtIndex:i];
        Rect frame = [view frame];
        const char *name = object_getClassName(view);
        if (!strcmp(name, "TPWell") && frame.w == 232 && frame.h == 52)
            well = view;
        if (!strcmp(name, "UIImageView") && frame.x == 271 && frame.w == 30 && frame.h == 52)
            grabber = view;
    }
    if (!well || !grabber) return;
    Rect track = [well frame];
    Rect camera = [grabber frame];
    if (track.y != camera.y || camera.x >= track.x + track.w) return;

    // Move the existing grabber as a unit, including its gesture recognizers.
    camera.x = bounds.w - track.x - camera.w;
    if (camera.x > track.x + track.w)
        [grabber setFrame:camera];
}

@interface SkeuseLockBarLayout : NSObject
@end
@implementation SkeuseLockBarLayout
+ (void)load {
    if (strcmp(getprogname(), "SpringBoard")) return;
    Class cls = objc_getClass("SBAwayLockBar");
    if (!cls) return;
    SEL sel = @selector(layoutSubviews);
    void *method = class_getInstanceMethod(cls, sel);
    if (!method) return;
    originalLayout = method_getImplementation(method);
    class_replaceMethod(cls, sel, layoutLockBar, method_getTypeEncoding(method));
}
@end
