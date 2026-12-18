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

// Settings plugin: adds the Touch ID section ("Use Touch ID For:", fingerprints, Add a Fingerprint) to the top of
// the real Passcode Lock pane (PasscodeLockController, opened after the passcode prompt), like iOS 7's
// "Touch ID & Passcode". Loaded into Preferences (filter: com.apple.Preferences).
#import "SKPreferences.h"
#import "../common/SKPasscodeStore.h"
#import <objc/runtime.h>
#import <mach-o/dyld.h>
#include <syslog.h>
#include <string.h>
#include <dlfcn.h>
#include <stdlib.h>

extern NSArray *SKTouchIDSpecifiers(id target);
extern void SKAddFinger(PSListController *host);

static IMP o_specifiers, o_willAppear, o_rootSpecs, o_generalSpecs;
static BOOL hooked;
static IMP p_isSet, p_change, p_validate, p_screenType, p_isSimple;
static void hookPasscodeStore(void);

#define SK_LABEL @"Touch ID & Passcode"
typedef NSArray *(*SpecifiersFromPlist_t)(NSDictionary *plist, PSSpecifier *prev, id target, NSString *plistName, NSBundle *bundle,
                                          NSString **title, NSString **specifierID, PSListController *caller, NSMutableArray **bundleControllers);

// Replace the controller's cached _specifiers (what `specs` came from) with `m`.
static NSArray *SKSetSpecifiers(PSListController *self, NSArray *specs, NSArray *m) {
    Ivar iv = class_getInstanceVariable([PSListController class], "_specifiers");
    if (!iv) return specs;
    NSArray **slot = (NSArray **)((char *)self + ivar_getOffset(iv));
    if (*slot != specs) return specs;   // not the cached array: leave it alone
    [*slot release]; *slot = [m retain];
    return *slot;
}
static BOOL SKIsPasscodeRow(PSSpecifier *sp) {
    Class plc = objc_getClass("PasscodeLockController");
    return plc && sp->detailControllerClass == plc;
}

// Settings root: a "Touch ID & Passcode" row right after General, defined exactly like General's Passcode Lock row
// (DevicePINPane asks for the passcode before PasscodeLockController opens).
__attribute__((unused)) static NSArray *hk_rootSpecs(PSListController *self, SEL _cmd) {
    NSArray *specs = ((NSArray *(*)(id, SEL))o_rootSpecs)(self, _cmd);
    if (!specs) return specs;
    NSUInteger after = NSNotFound;
    for (NSUInteger i = 0; i < specs.count; i++) {
        PSSpecifier *sp = [specs objectAtIndex:i];
        if ([[sp propertyForKey:@"id"] isEqual:@"TOUCHID_PASSCODE"]) return specs;
        if ([[sp propertyForKey:@"id"] isEqual:@"General"] || [sp->detailControllerClass isEqual:objc_getClass("GeneralController")]) after = i;
    }
    NSDictionary *item = [NSDictionary dictionaryWithObjectsAndKeys:@"PSLinkCell", @"cell", @"PasscodeLockController", @"detail",
        @"DevicePINController", @"customControllerClass", @"DevicePINPane", @"pane", SK_LABEL, @"label", @"TOUCHID_PASSCODE", @"id",
        [NSNumber numberWithInt:0], @"mode", nil];
    SpecifiersFromPlist_t SpecifiersFromPlist = (SpecifiersFromPlist_t)dlsym(RTLD_DEFAULT, "SpecifiersFromPlist");
    if (!SpecifiersFromPlist) return specs;
    NSArray *made = SpecifiersFromPlist([NSDictionary dictionaryWithObject:[NSArray arrayWithObject:item] forKey:@"items"],
                                        nil, self, @"General", [NSBundle mainBundle], NULL, NULL, self, NULL);
    if (made.count != 1) { syslog(LOG_NOTICE, "SkeuseTouchIDPasscode: root row not made (%u)", (unsigned)made.count); return specs; }
    PSSpecifier *row = [made objectAtIndex:0];
    [row setName:SK_LABEL];
    [row setProperty:@"TOUCHID_PASSCODE" forKey:@"id"];
    UIImage *icon = [UIImage imageWithContentsOfFile:@"/Library/PreferenceBundles/SkeuseTouchID.bundle/TouchID.png"];
    if (icon) [row setProperty:icon forKey:@"iconImage"];
    NSMutableArray *m = [[specs mutableCopy] autorelease];
    [m insertObject:row atIndex:after == NSNotFound ? m.count : after + 1];
    return SKSetSpecifiers(self, specs, m);
}
// General: the Passcode Lock row reads "Touch ID & Passcode" too.
static NSArray *hk_generalSpecs(PSListController *self, SEL _cmd) {
    NSArray *specs = ((NSArray *(*)(id, SEL))o_generalSpecs)(self, _cmd);
    for (PSSpecifier *sp in specs) if (SKIsPasscodeRow(sp)) [sp setName:SK_LABEL];
    return specs;
}
static IMP SKSwap(Class c, SEL sel, IMP imp) {
    Method m = c ? class_getInstanceMethod(c, sel) : NULL;
    if (!m) return NULL;
    class_addMethod(c, sel, method_getImplementation(m), method_getTypeEncoding(m));   // own copy: never swizzle the superclass
    return method_setImplementation(class_getInstanceMethod(c, sel), imp);
}

static NSArray *hk_specifiers(PSListController *self, SEL _cmd) {
    NSArray *specs = ((NSArray *(*)(id, SEL))o_specifiers)(self, _cmd);
    if (!specs) return specs;
    for (PSSpecifier *sp in specs) if ([[sp propertyForKey:@"id"] isEqual:@"SK_TOUCHID_GROUP"]) return specs;
    NSMutableArray *m = [[specs mutableCopy] autorelease];
    NSArray *ours = SKTouchIDSpecifiers(self);
    [m replaceObjectsInRange:NSMakeRange(0, 0) withObjectsFromArray:ours];
    return SKSetSpecifiers(self, specs, m);
}
static void hk_willAppear(PSListController *self, SEL _cmd, BOOL animated) {
    ((void (*)(id, SEL, BOOL))o_willAppear)(self, _cmd, animated);
    self.title = @"Touch ID & Passcode";
    if (!p_isSet || !p_change || !p_validate || !p_screenType || !p_isSimple) hookPasscodeStore();
    if (o_specifiers) [self reloadSpecifiers];   // fingerprints may have been added, renamed or deleted
}
static void sk_addFinger(PSListController *self, SEL _cmd, PSSpecifier *s) { SKAddFinger(self); }

static void tryHook(void) {
    if (hooked) return;
    Class c = objc_getClass("PasscodeLockController");
    if (!c) return;
    hooked = YES;
    Method m = class_getInstanceMethod(c, @selector(specifiers));
    Method w = class_getInstanceMethod(c, @selector(viewWillAppear:));
    if (!m || !w) { syslog(LOG_NOTICE, "SkeuseTouchIDPasscode: PasscodeLockController methods missing"); return; }
    // add our own copies on the class itself so we never swizzle PSListController for every pane
    class_addMethod(c, @selector(specifiers), method_getImplementation(m), method_getTypeEncoding(m));
    class_addMethod(c, @selector(viewWillAppear:), method_getImplementation(w), method_getTypeEncoding(w));
    o_specifiers = method_setImplementation(class_getInstanceMethod(c, @selector(specifiers)), (IMP)hk_specifiers);
    o_willAppear = method_setImplementation(class_getInstanceMethod(c, @selector(viewWillAppear:)), (IMP)hk_willAppear);
    class_addMethod(c, @selector(sk_addFinger:), (IMP)sk_addFinger, "v@:@");
    hookPasscodeStore();
    // (no row on the Settings main screen: Touch ID & Passcode lives in General, per user preference)
    o_generalSpecs = SKSwap(objc_getClass("GeneralController"), @selector(specifiers), (IMP)hk_generalSpecs);
    if (!o_generalSpecs) syslog(LOG_NOTICE, "SkeuseTouchIDPasscode: General row not hooked");
    syslog(LOG_NOTICE, "SkeuseTouchIDPasscode: hooked PasscodeLockController");
}
// ---- software passcode: Turn Passcode On/Off, Change Passcode and the passcode prompt use the Skeuse store ----
static BOOL hk_isPasscodeSet(id self, SEL _cmd) { return SKPasscodeIsSet(); }
static BOOL hk_change(id self, SEL _cmd, NSString *from, NSString *to, NSError **err) {
    if (err) *err = nil;
    if (SKPasscodeIsSet() && !SKPasscodeVerify(from)) return NO;
    return SKPasscodeSet(to);
}
static BOOL hk_validatePIN(id self, SEL _cmd, NSString *pin) {
    Class r = objc_getClass("RestrictionsPINController");
    if ((r && [self isKindOfClass:r]) || !SKPasscodeIsSet())
        return p_validate ? ((BOOL (*)(id, SEL, id))p_validate)(self, _cmd, pin) : NO;
    return SKPasscodeVerify(pin);
}
static int hk_unlockScreenType(id self, SEL _cmd) {
    int t = SKPasscodeUnlockScreenType();
    return t >= 0 ? t : p_screenType ? ((int (*)(id, SEL))p_screenType)(self, _cmd) : 0;
}
static id hk_isSimple(id self, SEL _cmd, PSSpecifier *sp) {   // PasscodeLockController's Simple Passcode switch
    int t = SKPasscodeUnlockScreenType();
    if (t >= 0) return [NSNumber numberWithBool:t == 0];
    return p_isSimple ? ((id (*)(id, SEL, id))p_isSimple)(self, _cmd, sp) : nil;
}
static void hookPasscodeStore(void) {
    if (!p_screenType) p_screenType = SKSwap(objc_getClass("MCProfileConnection"), @selector(unlockScreenType), (IMP)hk_unlockScreenType);
    if (!p_isSimple) p_isSimple = SKSwap(objc_getClass("PasscodeLockController"), @selector(isSimplePasscodeEnabled:), (IMP)hk_isSimple);
    Class mc = objc_getClass("MCProfileConnection"), pin = objc_getClass("DevicePINController");
    if (mc && !p_isSet) p_isSet = SKSwap(mc, @selector(isPasscodeSet), (IMP)hk_isPasscodeSet);
    if (mc && !p_change) p_change = SKSwap(mc, @selector(changePasscodeFrom:to:outError:), (IMP)hk_change);
    if (pin && !p_validate) p_validate = SKSwap(pin, @selector(validatePIN:), (IMP)hk_validatePIN);
    syslog(LOG_NOTICE, "SkeuseTouchIDPasscode: passcode store hooks isSet %d change %d validate %d screenType %d simple %d", !!p_isSet, !!p_change, !!p_validate, !!p_screenType, !!p_isSimple);
}

static void imageAdded(const struct mach_header *mh, intptr_t slide) { tryHook(); }

__attribute__((constructor)) static void init(void) {
    if (strcmp(getprogname(), "Preferences")) return;   // Bundles filter com.apple.Preferences also matches Preferences.framework
    tryHook();
    if (!hooked) _dyld_register_func_for_add_image(imageAdded);
}
