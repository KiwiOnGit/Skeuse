// SPDX-License-Identifier: GPL-2.0-or-later
// Self-heal a missing cached wallpaper on SpringBoard startup (6s / 6s Plus).
// Built into SkeuseFullScreen.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <dlfcn.h>

extern void skeuse_logf(const char *msg);
extern float skeuse_panel_width(void);
extern Class objc_getClass(const char *);

@interface NSObject
+ (id)new;
- (void)performSelector:(SEL)sel withObject:(id)obj afterDelay:(float)delay;
@end

#define WALLPAPER_CACHE "/var/mobile/Library/SpringBoard/LockBackground.cpbitmap"

@interface SkeuseWallpaperHeal : NSObject
@end
@implementation SkeuseWallpaperHeal
- (void)checkAndHeal {
    if (access(WALLPAPER_CACHE, F_OK) == 0) {
        skeuse_logf("wallpaper heal: cache present");
        return;
    }
    skeuse_logf("wallpaper heal: cache missing, resetting to defaults");
    void (*resetToDefaults)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "SBWallpaperResetToDefaults");
    if (!resetToDefaults) {
        skeuse_logf("wallpaper heal: SBWallpaperResetToDefaults not found");
        return;
    }
    resetToDefaults();
    id helper = [objc_getClass("SkeuseWallpaperHeal") new];
    [helper performSelector:@selector(verifyHeal) withObject:0 afterDelay:4.0f];
}
- (void)verifyHeal {
    char b[96];
    snprintf(b, sizeof b, "wallpaper heal: cache created=%d", access(WALLPAPER_CACHE, F_OK) == 0);
    skeuse_logf(b);
}
+ (void)load {
    if (skeuse_panel_width() <= 320.0f) return;
    if (strcmp(getprogname(), "SpringBoard")) return;
    id helper = [self new];
    [helper performSelector:@selector(checkAndHeal) withObject:0 afterDelay:8.0f];
}
@end
