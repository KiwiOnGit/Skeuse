// SPDX-License-Identifier: GPL-2.0-or-later
// Fit the iOS 6 Setup screens and Settings alerts on the iPhone 6s family (N71/N66).
// The 3x-panel fixes are no-ops on the 6s's 2x panel; the Setup layout hooks fix both.
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <dlfcn.h>
#include <sys/sysctl.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>

extern void skeuse_logf(const char *msg);

typedef struct { float x, y, w, h; } Rect;
typedef struct { float x, y; } Point;
typedef struct { float w, h; } Size;
typedef void (*Disappear)(id, SEL, signed char);
typedef void (*Layout)(id, SEL);
typedef void (*SelectRow)(id, SEL, id, id);
extern Class objc_getClass(const char *);
extern const char *object_getClassName(id);
extern void *class_getInstanceMethod(Class, SEL);
extern void *class_getClassMethod(Class, SEL);
extern const char *method_getTypeEncoding(void *);
extern Layout method_getImplementation(void *);
extern Layout class_replaceMethod(Class, SEL, Layout, const char *);
extern void *method_setImplementation(void *, void *);
extern signed char class_addMethod(Class, SEL, void *, const char *);
extern void *class_getInstanceVariable(Class, const char *);
extern long ivar_getOffset(void *ivar);

@interface NSObject
- (Rect)bounds;
- (Rect)frame;
- (id)hitTest:(Point)point withEvent:(id)event;
- (id)image;
- (id)retain;
- (void)setFrame:(Rect)frame;
- (void)setContentMode:(int)mode;
- (void)setClipsToBounds:(signed char)clip;
- (void)setNumberOfLines:(int)lines;
- (Size)sizeThatFits:(Size)size;
- (void)setNeedsLayout;
- (id)text;
- (id)layer;
- (void)setCornerRadius:(float)radius;
- (id)subviews;
- (id)superview;
- (id)window;
+ (id)imageWithContentsOfFile:(id)path;
+ (id)buttonWithType:(int)type;
- (id)viewWithTag:(int)tag;
- (void)setTag:(int)tag;
- (void)addSubview:(id)view;
- (void)bringSubviewToFront:(id)view;
- (void)removeFromSuperview;
- (id)view;
- (id)navigationController;
- (id)navigationBar;
- (Rect)convertRect:(Rect)rect toView:(id)view;
+ (id)whiteColor;
+ (id)colorWithRed:(float)r green:(float)g blue:(float)b alpha:(float)a;
- (void)setBackgroundColor:(id)color;
- (void)setTitleColor:(id)color forState:(unsigned)state;
+ (id)sharedApplication;
- (id)navigationItem;
- (id)rightBarButtonItem;
- (id)title;
- (unsigned)length;
- (signed char)isEqualToString:(id)other;
- (id)target;
- (SEL)action;
- (signed char)isEnabled;
- (void)setEnabled:(signed char)enabled;
- (void)setTitle:(id)title forState:(unsigned)state;
- (void)addTarget:(id)target action:(SEL)action forControlEvents:(unsigned)events;
- (signed char)sendAction:(SEL)action to:(id)target from:(id)sender forEvent:(id)event;
- (unsigned)count;
- (id)objectAtIndex:(unsigned)index;
+ (id)mainScreen;   // UIScreen
- (float)scale;     // UIScreen
- (signed char)hasSuffix:(id)suffix;   // NSString
- (id)stringByReplacingOccurrencesOfString:(id)old withString:(id)new;
- (id)stringByAppendingString:(id)s;
- (const char *)UTF8String;
+ (id)defaultManager;                  // NSFileManager
- (signed char)fileExistsAtPath:(id)path;
+ (id)alloc;                           // UIImage
- (void *)CGImage;                     // UIImage
- (id)initWithCGImage:(void *)cgImage scale:(float)scale orientation:(int)orientation;
@end

static Layout originalBackdropLayout;
static Layout originalLanguageLayout;

static void layoutBackdrop(id self, SEL cmd) {
    originalBackdropLayout(self, cmd);
    Rect bounds = [self bounds];
    if (bounds.w <= 320 || bounds.h <= 568) return;

    // The linen is the first image view. The wordmark is a separate sibling.
    id views = [self subviews];
    if (![views count]) return;
    id linen = [views objectAtIndex:0];
    if (strcmp(object_getClassName(linen), "UIImageView")) return;
    [linen setContentMode:2];  // UIViewContentModeScaleAspectFill
    [linen setClipsToBounds:1];
    [linen setFrame:bounds];
}

static void layoutLanguage(id self, SEL cmd) {
    originalLanguageLayout(self, cmd);
    id parent = [self superview];
    if (!parent) return;

    Rect bounds = [parent bounds];
    Rect frame = [self frame];
    if (frame.w != 320 || bounds.w <= frame.w) return;

    float centered = bounds.x + (bounds.w - frame.w) / 2;
    if (frame.x != centered) {
        frame.x = centered;
        [self setFrame:frame];
    }
}

static id (*originalDeviceImage)(id, SEL, id);
static Layout originalSetupWindowLayout;
static id setupLinen;

static id loadSetupImage(id self, SEL cmd, id name) {
    id image = originalDeviceImage(self, cmd, name);
    if (image || ![name isEqualToString:@"Linen"]) return image;

    // Setup uses this lookup for its shared background. N66 does not match
    // the only available size variant, supplied by the installed Setup bundle.
    if (!setupLinen)
        setupLinen = [[self imageWithContentsOfFile:@"/Applications/Setup.app/Linen-568h@2x~iphone.png"] retain];
    return setupLinen;
}

static void layoutSetupWindow(id self, SEL cmd) {
    originalSetupWindowLayout(self, cmd);
    if (!setupLinen) return;

    id layers = [self subviews];
    for (unsigned i = 0; i < [layers count]; i++) {
        id root = [layers objectAtIndex:i];
        id children = [root subviews];
        for (unsigned j = 0; j < [children count]; j++) {
            id view = [children objectAtIndex:j];
            if (!strcmp(object_getClassName(view), "UIImageView") && [view image] == setupLinen) {
                [view setContentMode:2];
                [view setClipsToBounds:1];
                [view setFrame:[root bounds]];
                return;
            }
        }
    }
}

static Layout originalAlertLayout;
static int layingOutAlert;

static void layoutAlert(id self, SEL cmd) {
    if (layingOutAlert) return;
    originalAlertLayout(self, cmd);
    id parent = [self superview];
    if (!parent || [parent bounds].w < 280) return;

    id background = 0;
    id labels[2] = {0};
    id buttons[2] = {0};
    unsigned labelCount = 0, buttonCount = 0;
    id views = [self subviews];
    for (unsigned i = 0; i < [views count]; i++) {
        id view = [views objectAtIndex:i];
        const char *name = object_getClassName(view);
        if (!strcmp(name, "UIImageView") && !background)
            background = view;
        else if (!strcmp(name, "UILabel") && labelCount < 2)
            labels[labelCount++] = view;
        else if (!strcmp(name, "UIAlertButton") && buttonCount < 2)
            buttons[buttonCount++] = view;
        else
            return;  // Leave text fields and other alert styles alone.
    }
    if (!background || !buttonCount || [background image]) return;
    if ([self bounds].w > 0 && [buttons[0] bounds].w > 0) return;

    const float width = 300, inset = 16, gap = 8, buttonHeight = 44;
    Rect host = [parent bounds];
    float y = inset;
    layingOutAlert = 1;
    for (unsigned i = 0; i < labelCount; i++) {
        id label = labels[i];
        if (![[label text] length]) continue;
        [label setNumberOfLines:0];
        Size size = [label sizeThatFits:(Size){width - 2 * inset, host.h / 2}];
        [label setFrame:(Rect){inset, y, width - 2 * inset, size.h}];
        y += size.h + gap;
    }
    float height = y + buttonHeight + inset;
    [self setFrame:(Rect){host.x + (host.w - width) / 2, host.y + (host.h - height) / 2, width, height}];

    Class color = objc_getClass("UIColor");
    [background setFrame:(Rect){0, 0, width, height}];
    [background setBackgroundColor:[color colorWithRed:0.15f green:0.19f blue:0.25f alpha:1]];
    [[background layer] setCornerRadius:12];

    float buttonWidth = (width - 2 * inset - (buttonCount - 1) * gap) / buttonCount;
    for (unsigned i = 0; i < buttonCount; i++) {
        id button = buttons[i];
        [button setFrame:(Rect){inset + i * (buttonWidth + gap), y, buttonWidth, buttonHeight}];
        [button setBackgroundColor:[color colorWithRed:0.25f green:0.36f blue:0.54f alpha:1]];
        [[button layer] setCornerRadius:7];
        [button setNeedsLayout];
    }
    layingOutAlert = 0;
}

static SelectRow originalSelectLanguage;
static Disappear originalLanguageDisappear;
enum { kSetupNextTag = 0x534b4e58 };

static void invokeLanguageNext(id self, SEL cmd, id sender) {
    (void)cmd;
    (void)sender;
    id item = [[self navigationItem] rightBarButtonItem];
    if ([item isEnabled] && [item action])
        [[objc_getClass("UIApplication") sharedApplication] sendAction:[item action]
            to:[item target] from:item forEvent:0];
}

static void selectLanguage(id self, SEL cmd, id table, id row) {
    originalSelectLanguage(self, cmd, table, row);

    // Before the UISharedArtwork hook (below) restored the @2x navigation-bar
    // button art, UIKit created the bar item but its view was not tappable on
    // N66, so a button is placed over the same spot in the window. Now that
    // the bar draws and hit-tests its own button, use it and drop the overlay.
    id item = [[self navigationItem] rightBarButtonItem];
    id window = [[self view] window];
    id bar = [[self navigationController] navigationBar];
    if (!item || ![item action] || !window || !bar) return;

    id button = [window viewWithTag:kSetupNextTag];
    Rect barBounds = [bar bounds];
    id hit = [bar hitTest:(Point){barBounds.w - 24, barBounds.h / 2} withEvent:0];
    const char *hitName = hit ? object_getClassName(hit) : "(nil)";
    char log[96];
    snprintf(log, sizeof log, "setup language: bar hit %s", hitName);
    skeuse_logf(log);
    if (hit && hit != bar && strstr(hitName, "Button") && [hit isEnabled]) {
        if (button) [button removeFromSuperview];
        return;
    }
    if (!button) {
        button = [objc_getClass("UIButton") buttonWithType:0];
        [button setTag:kSetupNextTag];
        Class color = objc_getClass("UIColor");
        [button setBackgroundColor:[color colorWithRed:0.23f green:0.36f blue:0.55f alpha:1]];
        [button setTitleColor:[color whiteColor] forState:0];
        [button addTarget:self action:@selector(skeuseSetupNext:) forControlEvents:1u << 6];
        [window addSubview:button];
    }
    id title = [item title];
    [button setTitle:[title length] ? title : @"Next" forState:0];
    Rect barFrame = [bar convertRect:[bar bounds] toView:window];
    [button setFrame:(Rect){barFrame.x + barFrame.w - 80, barFrame.y + 5, 72, 34}];
    [button setEnabled:[item isEnabled]];
    [window bringSubviewToFront:button];
}

static void languageDisappear(id self, SEL cmd, signed char animated) {
    [[[[self view] window] viewWithTag:kSetupNextTag] removeFromSuperview];
    originalLanguageDisappear(self, cmd, animated);
}

/* iOS 6 UIKit only selects its shared @2x artwork when [UIScreen scale] is
 * exactly 2.0: -[UISharedArtwork initWithBasePath:] stores _preferredScale = 1
 * for a 2x screen and 0 otherwise, and -[UISharedArtworkFile
 * hasImagesForScale:device:] rejects a file whose own scale (1 for the
 * @2x*.artwork files) is above the preferred one. N66 reports 3x, so the
 * lookups returned nil for everything in Shared@2x.artwork and
 * Shared@2x~iphone.artwork: alert background and buttons (zero-width alert),
 * UISwitch and UINavigationBar art. Keep _preferredScale at the 2x value on
 * this 3x panel so UIKit uses those existing files; -[UISharedArtworkFile
 * imageAtIndex:] still builds the images at scale 2.0. */
static long preferredScaleOffset = -1;
static id (*originalSharedArtworkInit)(id, SEL, id);
static void (*originalSetPreferredScale)(id, SEL, float);

static void useRetinaArtwork(id artwork) {
    if (preferredScaleOffset < 0) return;
    id screenClass = (id)objc_getClass("UIScreen");
    id screen = screenClass ? [screenClass mainScreen] : 0;
    if (screen && [screen scale] > 2.0f)
        *(int *)((char *)artwork + preferredScaleOffset) = 1;
}

static id sharedArtworkInit(id self, SEL cmd, id basePath) {
    self = originalSharedArtworkInit(self, cmd, basePath);
    if (self) useRetinaArtwork(self);
    return self;
}

static void setPreferredScale(id self, SEL cmd, float scale) {
    originalSetPreferredScale(self, cmd, scale);
    useRetinaArtwork(self);
}

static void hookSharedArtwork(void) {
    Class cls = objc_getClass("UISharedArtwork");
    if (!cls) return;
    void *ivar = class_getInstanceVariable(cls, "_preferredScale");
    if (ivar) preferredScaleOffset = ivar_getOffset(ivar);
    if (preferredScaleOffset < 0) return;
    void *method = class_getInstanceMethod(cls, @selector(initWithBasePath:));
    if (method)
        originalSharedArtworkInit = (id (*)(id, SEL, id))method_setImplementation(method, (void *)sharedArtworkInit);
    method = class_getInstanceMethod(cls, @selector(setPreferredScale:));
    if (method)
        originalSetPreferredScale = (void (*)(id, SEL, float))method_setImplementation(method, (void *)setPreferredScale);
}

static void hookLayout(const char *name, Layout replacement, Layout *original) {
    Class cls = objc_getClass(name);
    if (!cls) return;
    SEL sel = @selector(layoutSubviews);
    void *method = class_getInstanceMethod(cls, sel);
    if (!method) return;
    *original = method_getImplementation(method);
    class_replaceMethod(cls, sel, replacement, method_getTypeEncoding(method));
}

/* SpringBoard asks UIImage for application icons at the main-screen scale.
 * On N66 that is 3.0, but the iOS 6 icon cache only holds @2x data, so the
 * returned UIImage is tagged 3x and every Home-screen icon draws at 2/3
 * size. Request the existing Retina variant instead. */
static id (*originalAppIconImage)(id, SEL, id, int, float);
static id appIconImage(id self, SEL cmd, id bundle, int format, float scale) {
    if (scale > 2.0f) {
        char b[128];
        snprintf(b, sizeof b, "icon scale clamp format=%d scale=%.1f", format, scale);
        skeuse_logf(b);
        scale = 2.0f;
    }
    return originalAppIconImage(self, cmd, bundle, format, scale);
}

static void hookAppIconScale(void) {
    Class cls = objc_getClass("UIImage");
    if (!cls) return;
    void *method = class_getClassMethod(cls, @selector(_applicationIconImageForBundleIdentifier:format:scale:));
    if (method)
        originalAppIconImage = (id (*)(id, SEL, id, int, float))method_setImplementation(method, (void *)appIconImage);
}

/* Preferences builds its row-icon cache from iconCache@2x.artwork only when
 * fabs([UIScreen mainScreen].scale - 2.0) < 0.001; otherwise it looks for
 * iconCache.artwork, which does not exist, so every Settings row icon is nil
 * on N66 (3x). It also tags the loaded images with that same scale through
 * +[UIImage imageWithCGImage:scale:orientation:], which would draw the @2x
 * artwork at 2/3 size. Redirect the missing lookup to the @2x file and cap
 * the image scale at 2x. */
static void *(*originalCPBitmap)(id, void *, void *, void *);
static void *preferencesCPBitmap(id path, void *out, void *a, void *b) {
    if (path) {
        const char *p = [path UTF8String];
        char b[224];
        snprintf(b, sizeof b, "prefs CPBitmap path: %s", p ? p : "(null)");
        skeuse_logf(b);
    }
    if (path && [path hasSuffix:@"iconCache.artwork"]) {
        id fixed = [path stringByReplacingOccurrencesOfString:@"iconCache.artwork"
                                                  withString:@"iconCache@2x.artwork"];
        id fm = [objc_getClass("NSFileManager") defaultManager];
        if (fixed && fm && [fm fileExistsAtPath:fixed]) {
            skeuse_logf("prefs iconcache -> iconCache@2x.artwork");
            path = fixed;
        } else {
            skeuse_logf("prefs iconcache lookup, @2x file missing");
        }
    }
    return originalCPBitmap(path, out, a, b);
}

static id (*originalCGImageImage)(id, SEL, void *, float, int);
static id cgImageImage(id self, SEL cmd, void *cgImage, float scale, int orientation) {
    // Preferences' icon-cache block runs in the main executable; UIKit's own
    // callers (UISwitch artwork and the like) live in the shared cache. Only
    // clamp the former: clamping UISwitch's images drew its knob and OFF text
    // 1.5x too large.
    void *caller = __builtin_return_address(0);
    if (scale > 2.0f && (uintptr_t)caller < 0x10000000u) {
        char b[128];
        snprintf(b, sizeof b, "prefs image scale clamp %.1f caller=0x%lx", scale, (unsigned long)caller);
        skeuse_logf(b);
        scale = 2.0f;
    }
    return originalCGImageImage(self, cmd, cgImage, scale, orientation);
}

extern const struct mach_header *_dyld_get_image_header(unsigned);
extern long _dyld_get_image_vmaddr_slide(unsigned);

// fishhook-style rebind of one imported symbol in the main executable's
// __la_symbol_ptr / __nl_symbol_ptr slots (Preferences imports CPBitmap as a
// C function, so there is no ObjC method to swizzle).
static int rebindMainExecutable(const char *name, void *replacement) {
    int patched = 0;
    const struct mach_header *mh = _dyld_get_image_header(0);
    if (!mh || mh->magic != MH_MAGIC) return -1;
    long slide = _dyld_get_image_vmaddr_slide(0);
    const struct symtab_command *symtab = 0;
    const struct dysymtab_command *dysym = 0;
    uintptr_t linkedit = 0;
    const struct load_command *cmd = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        if (cmd->cmd == LC_SEGMENT) {
            const struct segment_command *seg = (const struct segment_command *)cmd;
            if (!strcmp(seg->segname, "__LINKEDIT"))
                linkedit = (uintptr_t)(slide + (intptr_t)seg->vmaddr) - seg->fileoff;
        } else if (cmd->cmd == LC_SYMTAB) {
            symtab = (const struct symtab_command *)cmd;
        } else if (cmd->cmd == LC_DYSYMTAB) {
            dysym = (const struct dysymtab_command *)cmd;
        }
        cmd = (const struct load_command *)((const char *)cmd + cmd->cmdsize);
    }
    if (!symtab || !dysym || !linkedit) return -2;
    const struct nlist *symbols = (const struct nlist *)(linkedit + symtab->symoff);
    const char *strings = (const char *)(linkedit + symtab->stroff);
    const uint32_t *indirect = (const uint32_t *)(linkedit + dysym->indirectsymoff);
    cmd = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        if (cmd->cmd == LC_SEGMENT) {
            const struct segment_command *seg = (const struct segment_command *)cmd;
            const struct section *sect = (const struct section *)(seg + 1);
            for (uint32_t j = 0; j < seg->nsects; j++, sect++) {
                uint32_t type = sect->flags & SECTION_TYPE;
                if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS) continue;
                uintptr_t *slots = (uintptr_t *)(slide + (intptr_t)sect->addr);
                for (uint32_t k = 0; k < sect->size / sizeof(uintptr_t); k++) {
                    uint32_t symIndex = indirect[sect->reserved1 + k];
                    if (symIndex >= symtab->nsyms) continue;
                    if (!strcmp(strings + symbols[symIndex].n_un.n_strx, name)) {
                        slots[k] = (uintptr_t)replacement;
                        patched++;
                    }
                }
            }
        }
        cmd = (const struct load_command *)((const char *)cmd + cmd->cmdsize);
    }
    return patched;
}

static void hookPathForResource(void);

static void hookPreferencesIconCache(void) {
    Class cls = objc_getClass("UIImage");
    if (cls) {
        void *method = class_getClassMethod(cls, @selector(imageWithCGImage:scale:orientation:));
        if (method)
            originalCGImageImage = (id (*)(id, SEL, void *, float, int))method_setImplementation(
                method, (void *)cgImageImage);
    }
    // The loader asks the bundle for iconCache / .artwork on non-2x screens;
    // the pathForResource hook below retries as iconCache@2x / .artwork.
    hookPathForResource();
    originalCPBitmap = (void *(*)(id, void *, void *, void *))dlsym(RTLD_DEFAULT, "CPBitmapCreateImagesFromPath");
    if (!originalCPBitmap) {
        skeuse_logf("prefs: CPBitmapCreateImagesFromPath not found");
        return;
    }
    int n = rebindMainExecutable("_CPBitmapCreateImagesFromPath", (void *)preferencesCPBitmap);
    char b[96];
    snprintf(b, sizeof b, "prefs hooks: CPBitmap slots=%d", n);
    skeuse_logf(b);
}

/* Log the names SpringBoard derives for its panel-specific artwork so the
 * 6s Plus linen lookups can be checked against the installed files. */
static id (*originalModifiedName)(id);
static int modifiedNameLogs;
static id modifiedFullscreenImageName(id name) {
    id result = originalModifiedName(name);
    if (modifiedNameLogs < 150 && name) {
        const char *in = [name UTF8String];
        const char *out = result ? [result UTF8String] : "(nil)";
        char b[240];
        snprintf(b, sizeof b, "modname %s -> %s", in ? in : "?", out);
        skeuse_logf(b);
        modifiedNameLogs++;
    }
    return result;
}

static void hookFullscreenImageName(void) {
    originalModifiedName = (id (*)(id))dlsym(RTLD_DEFAULT, "SBModifiedFullscreenImageNameForName");
    if (!originalModifiedName) {
        skeuse_logf("sb: SBModifiedFullscreenImageNameForName not found");
        return;
    }
    rebindMainExecutable("_SBModifiedFullscreenImageNameForName", (void *)modifiedFullscreenImageName);
}

/* SpringBoard's image-by-name helper appends "@2x" to the name only when
 * [UIScreen mainScreen].scale == 2.0; otherwise it asks the bundle for the
 * plain name. On N66 (3x) the panel-specific linen looks up
 * FolderSwitcherBG-640h-360w and BulletinListLinen-640h-360w without @2x,
 * which do not exist, so the folder switcher and Notification Center stayed
 * black. Retry those lookups with "@2x"; the @2x file also makes UIImage load
 * it at 2x. */
static id (*originalPathForResource)(id, SEL, id, id);
static id pathForResource(id self, SEL cmd, id name, id ofType) {
    id result = originalPathForResource(self, cmd, name, ofType);
    if (!result && name) {
        id alt = 0;
        if ([name hasSuffix:@"-640h-360w"])
            alt = [name stringByAppendingString:@"@2x"];
        else if ([name isEqualToString:@"iconCache"] && ofType && [ofType isEqualToString:@"artwork"])
            alt = @"iconCache@2x";
        if (alt) {
            result = originalPathForResource(self, cmd, alt, ofType);
            if (result) {
                const char *p = [alt UTF8String];
                char b[200];
                snprintf(b, sizeof b, "pathForResource @2x: %s", p ? p : "?");
                skeuse_logf(b);
            }
        }
    }
    return result;
}

static void hookPathForResource(void) {
    Class cls = objc_getClass("NSBundle");
    if (!cls) return;
    void *method = class_getInstanceMethod(cls, @selector(pathForResource:ofType:));
    if (!method) return;
    originalPathForResource = (id (*)(id, SEL, id, id))method_setImplementation(method, (void *)pathForResource);
}

/* SpringBoard's image-by-name helper loads the panel-specific linen with
 * -[UIImage initWithContentsOfFile:] on the "@2x" path. On N66 that returns
 * the 2x artwork tagged with the 3x scale, so the folder switcher and app
 * switcher linen drew at 2/3 size (240 pt wide). Rebuild @2x files at scale
 * 2.0 so they keep their Retina size. */
static id (*originalInitWithContentsOfFile)(id, SEL, id);
static id initWithContentsOfFile(id self, SEL cmd, id path) {
    id img = originalInitWithContentsOfFile(self, cmd, path);
    if (img && path && [path hasSuffix:@"@2x.png"]) {
        float scale = [img scale];
        if (scale != 2.0f) {
            const char *p = [path UTF8String];
            char b[220];
            snprintf(b, sizeof b, "initWithContentsOfFile scale %.1f -> 2.0: %s", scale, p ? p : "?");
            skeuse_logf(b);
            id fixed = [[objc_getClass("UIImage") alloc] initWithCGImage:[img CGImage] scale:2.0f orientation:0];
            if (fixed) return fixed;
        }
    }
    return img;
}

static void hookImageFileScale(void) {
    Class cls = objc_getClass("UIImage");
    if (!cls) return;
    void *method = class_getInstanceMethod(cls, @selector(initWithContentsOfFile:));
    if (!method) return;
    originalInitWithContentsOfFile = (id (*)(id, SEL, id))method_setImplementation(method, (void *)initWithContentsOfFile);
}

/* Photos' camera roll and the Settings wallpaper picker both draw each table
 * row as one CGImage through -[PLAlbumView _updateTableCell:photoStartIndexPath:].
 * That method sizes the row with PLScreenScale(): the row is
 * floor(bounds.width) * scale pixels wide, 79 * scale pixels per tile, and it
 * copies (79 * scale) * 2 bytes of each of (79 * scale) rows out of the
 * thumbnail data its data source returns (albumView:imageDataForPhoto...).
 * The data source asks for +[PLManagedAsset indexSheetFormat], which picks
 * the Retina index-sheet thumbnail for any scale > 1 -- on iOS 6 that is the
 * 2x asset (158x158 px, 316-byte rows). On N66 the scale is 3.0, so the cell
 * code read 237 rows of 474 bytes out of a 158x158 buffer: the wallpaper
 * picker showed the overrun as duplicated slices and noise bands, and the
 * camera roll ran off the end of the thumbnail mapping and crashed in memmove.
 * Report the 2x scale from PLScreenScale() only while that method runs; its
 * data source call runs inside it too, so both sides agree on 158 px tiles.
 * Everything is in points (cell size 360x79 pt, 4 columns) and the CGImage
 * layer scales the row bitmap down to the cell, as it already does on the 6s. */
extern uint32_t _dyld_image_count(void);
extern const char *_dyld_get_image_name(uint32_t);
extern void _dyld_register_func_for_add_image(void (*callback)(const struct mach_header *, intptr_t));

static float (*albumOriginalScale)(void);
static void (*albumOriginalUpdateTableCell)(id, SEL, id, id);
static unsigned long (*albumThreadSelf)(void);
static int albumScaleDepth;
static unsigned long albumScaleOwner;
static int albumHooked;

static unsigned long albumCurrentThread(void) {
    if (!albumThreadSelf) albumThreadSelf = (unsigned long (*)(void))dlsym(RTLD_DEFAULT, "pthread_self");
    return albumThreadSelf ? albumThreadSelf() : 0;
}

/* Return the 2x scale for all of PhotoLibrary, not only while
 * -[PLAlbumView _updateTableCell:photoStartIndexPath:] runs: the thumbnail
 * format and pixel sizes are chosen with the same function, so the real 3.0
 * stored 79 px thumbnails (1x) that the album grid then read as 158 px
 * (blank tiles on a freshly built library). Every ithmb and index sheet the
 * library holds is 2x, as on an iPhone 5. */
static float albumScreenScale(void) {
    return 2.0f;
}

static void albumUpdateTableCell(id self, SEL cmd, id cell, id indexPath) {
    int depth = albumScaleDepth;
    unsigned long owner = albumScaleOwner;
    albumScaleDepth = depth + 1;
    albumScaleOwner = albumCurrentThread();
    albumOriginalUpdateTableCell(self, cmd, cell, indexPath);
    albumScaleDepth = depth;
    albumScaleOwner = owner;
}

static void *albumFindImage(const char *needle, long *slideOut) {
    uint32_t n = _dyld_image_count();
    for (uint32_t i = 0; i < n; i++) {
        const char *name = _dyld_get_image_name(i);
        if (name && strstr(name, needle)) {
            if (slideOut) *slideOut = _dyld_get_image_vmaddr_slide(i);
            return (void *)_dyld_get_image_header(i);
        }
    }
    return 0;
}

// Address of a named symbol (exported or local) in one loaded image.
static uintptr_t albumSymbol(const struct mach_header *mh, long slide, const char *want) {
    const struct symtab_command *symtab = 0;
    uintptr_t linkedit = 0;
    const struct load_command *cmd = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        if (cmd->cmd == LC_SEGMENT) {
            const struct segment_command *seg = (const struct segment_command *)cmd;
            if (!strcmp(seg->segname, "__LINKEDIT"))
                linkedit = (uintptr_t)(slide + (intptr_t)seg->vmaddr) - seg->fileoff;
        } else if (cmd->cmd == LC_SYMTAB) {
            symtab = (const struct symtab_command *)cmd;
        }
        cmd = (const struct load_command *)((const char *)cmd + cmd->cmdsize);
    }
    if (!symtab || !linkedit) return 0;
    const struct nlist *symbols = (const struct nlist *)(linkedit + symtab->symoff);
    const char *strings = (const char *)(linkedit + symtab->stroff);
    for (uint32_t i = 0; i < symtab->nsyms; i++) {
        if (symbols[i].n_un.n_strx && !strcmp(strings + symbols[i].n_un.n_strx, want) && symbols[i].n_value)
            return (uintptr_t)slide + symbols[i].n_value;
    }
    return 0;
}

// Point every lazy/non-lazy import slot in one image that currently holds
// `target` at `replacement`; returns how many slots were changed.
static int albumPatchSlots(const struct mach_header *mh, long slide, uintptr_t target,
                           void *replacement, void **original) {
    int patched = 0;
    const struct load_command *cmd = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        if (cmd->cmd == LC_SEGMENT) {
            const struct segment_command *seg = (const struct segment_command *)cmd;
            const struct section *sect = (const struct section *)(seg + 1);
            for (uint32_t j = 0; j < seg->nsects; j++, sect++) {
                uint32_t type = sect->flags & SECTION_TYPE;
                if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS) continue;
                uint32_t *slots = (uint32_t *)(slide + (intptr_t)sect->addr);
                for (uint32_t k = 0; k < sect->size / sizeof(uint32_t); k++) {
                    if ((slots[k] & ~1u) == ((uint32_t)target & ~1u)) {
                        if (original && !*original) *original = (void *)(uintptr_t)slots[k];
                        slots[k] = (uint32_t)(uintptr_t)replacement;
                        patched++;
                    }
                }
            }
        }
        cmd = (const struct load_command *)((const char *)cmd + cmd->cmdsize);
    }
    return patched;
}

static void hookAlbumGrid(void) {
    if (albumHooked) return;
    Class cls = objc_getClass("PLAlbumView");
    if (!cls) return;   // PhotoLibrary not loaded (yet) in this process
    void *method = class_getInstanceMethod(cls, @selector(_updateTableCell:photoStartIndexPath:));
    if (!method) return;
    long svcSlide = 0, libSlide = 0;
    void *svc = albumFindImage("/PhotoLibraryServices.framework/PhotoLibraryServices", &svcSlide);
    void *lib = albumFindImage("/PhotoLibrary.framework/PhotoLibrary", &libSlide);
    if (!svc || !lib) return;
    uintptr_t scaleAddr = albumSymbol((const struct mach_header *)svc, svcSlide, "_PLScreenScale");
    int slots = scaleAddr ? albumPatchSlots((const struct mach_header *)lib, libSlide, scaleAddr,
                                            (void *)albumScreenScale, (void **)&albumOriginalScale) : -1;
    char b[128];
    snprintf(b, sizeof b, "album grid: PLScreenScale slots=%d", slots);
    skeuse_logf(b);
    if (slots <= 0 || !albumOriginalScale) return;
    albumOriginalUpdateTableCell = (void (*)(id, SEL, id, id))method_setImplementation(method, (void *)albumUpdateTableCell);
    albumHooked = 1;
}

static void hookIndexSheetFormat(void);

static void albumImageAdded(const struct mach_header *mh, intptr_t slide) {
    (void)mh; (void)slide;
    hookIndexSheetFormat();
    hookAlbumGrid();
}

/* The camera roll grid reads its thumbnails through
 * -[PLThumbnailManager indexSheetThumbs], whose table comes from
 * +[PLManagedAsset indexSheetFormat] (158x158 format 3141 when PLScreenScale()
 * is above 1, else the 79x79 format 3041). On N66 the index-sheet tables in
 * /var/mobile/Media/PhotoData/Thumbnails were created at 79x79: the importing
 * process (assetsd) has no usable UIScreen, so PLScreenScale() falls to 1x
 * there while the Photos app asks for 158x158 and draws black cells. Pin the
 * 2x sheet format on N66 in every process so both sides agree, as on the 6s. */
static unsigned indexSheetFormat(id self, SEL cmd) {
    (void)self; (void)cmd;
    return 0xc45;
}
static int indexSheetHooked;
static void hookIndexSheetFormat(void) {
    if (indexSheetHooked) return;
    Class cls = objc_getClass("PLManagedAsset");
    if (!cls) return;
    void *method = class_getClassMethod(cls, @selector(indexSheetFormat));
    if (!method) return;
    indexSheetHooked = 1;
    method_setImplementation(method, (void *)indexSheetFormat);
    skeuse_logf("album grid: indexSheetFormat -> 3141");
}

@interface SkeuseSetupLayout : NSObject
@end
@implementation SkeuseSetupLayout
+ (void)load {
    const char *process = getprogname();
    char model[32] = {0};
    size_t size = sizeof model;
    if (sysctlbyname("hw.model", model, &size, 0, 0) ||
        (strncmp(model, "N66", 3) && strncmp(model, "N71", 3))) return;

    hookSharedArtwork();   // every UIKit process on the 6s family (N71/N66)
    hookIndexSheetFormat();  // Photos camera roll thumbnail format
    hookAlbumGrid();       // Photos camera roll / Settings wallpaper picker
    _dyld_register_func_for_add_image(albumImageAdded);   // PhotoLibrary may load later (Preferences bundles)

    if (strcmp(process, "SpringBoard") && strcmp(process, "Setup") && strcmp(process, "Preferences")) return;

    if (!strcmp(process, "Preferences")) {
        hookLayout("UIAlertView", layoutAlert, &originalAlertLayout);
        hookPreferencesIconCache();
        return;
    }
    if (!strcmp(process, "SpringBoard")) {
        hookLayout("SBAwayBuddyBackgroundView", layoutBackdrop, &originalBackdropLayout);
        hookAppIconScale();
        hookFullscreenImageName();
        hookPathForResource();
        hookImageFileScale();
    } else {
        void *lookup = class_getClassMethod(objc_getClass("UIImage"), @selector(_deviceSpecificImageNamed:));
        if (lookup)
            originalDeviceImage = (id (*)(id, SEL, id))method_setImplementation(lookup, (void *)loadSetupImage);
        hookLayout("UIWindow", layoutSetupWindow, &originalSetupWindowLayout);
        hookLayout("UIAlertView", layoutAlert, &originalAlertLayout);
        hookLayout("LanguageView", layoutLanguage, &originalLanguageLayout);
        Class languageController = objc_getClass("BuddyLanguageController");
        if (!languageController) return;
        void *select = class_getInstanceMethod(languageController, @selector(tableView:didSelectRowAtIndexPath:));
        if (!select) return;
        SEL disappearSelector = @selector(viewWillDisappear:);
        void *disappear = class_getInstanceMethod(languageController, disappearSelector);
        if (!disappear) return;
        if (class_addMethod(languageController, @selector(skeuseSetupNext:), (void *)invokeLanguageNext, "v@:@")) {
            originalSelectLanguage = (SelectRow)method_setImplementation(select, (void *)selectLanguage);
            originalLanguageDisappear = (Disappear)method_getImplementation(disappear);
            class_replaceMethod(languageController, disappearSelector, (Layout)languageDisappear,
                                method_getTypeEncoding(disappear));
        }
    }
}
@end
