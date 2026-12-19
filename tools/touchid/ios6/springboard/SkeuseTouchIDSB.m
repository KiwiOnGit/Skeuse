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

// SpringBoard plugin: while the lock screen is up and the screen is on, ask skeuse_touchidd to match;
// unlock on MATCH_OK, short buzz on MATCH_FAIL. Also provides the Skeuse software passcode on the Lock screen; with it
// set, Touch ID works like iOS 7 (the passcode is required once after SpringBoard starts). Loaded by Skeuse's tweak loader (filter: com.apple.springboard).
#import <UIKit/UIKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <notify.h>
#include <syslog.h>
#import "../common/SKTouchIDClient.h"
#import "../common/SKPasscodeStore.h"

static SKTouchIDClient *client;
static BOOL matching, enabled = YES;
static int ticksSinceConnectTry = 3;   // first tick after start connects immediately
static int armRetryWait;               // ticks to wait before re-sending MATCH_START after a failed arm

static void readPrefs(void) {
    CFPreferencesAppSynchronize(CFSTR("com.skeuse.touchid"));
    CFPropertyListRef v = CFPreferencesCopyAppValue(CFSTR("unlockEnabled"), CFSTR("com.skeuse.touchid"));
    enabled = v ? CFBooleanGetValue((CFBooleanRef)v) : YES;
    if (v) CFRelease(v);
}

static id awayController(void) {
    Class c = objc_getClass("SBAwayController");
    return c ? ((id (*)(id, SEL))objc_msgSend)(c, @selector(sharedAwayController)) : nil;
}
static BOOL flag(id o, SEL s) { return o && [o respondsToSelector:s] && ((BOOL (*)(id, SEL))objc_msgSend)(o, s); }

// ---- software passcode (see common/SKPasscodeStore.h) ----
// When it is set, SpringBoard's passcode questions are answered here: the stock keypad shows on the Lock screen and
// what's typed is checked against the stored hash; the keybag is never involved (Skeuse runs it without a passcode).
static BOOL gSet, gLocked = YES, gEnteredSinceStart;
static CFAbsoluteTime gUnlockedAt;   // a late lockcomplete from the previous lock must not undo a fresh unlock
typedef struct { const char *sel; IMP mine; IMP prev; } SKHook;
static void logState(const char *why);
static BOOL hk_isProtected(id self, SEL _cmd);
static BOOL hk_isLocked(id self, SEL _cmd);
static BOOL hk_attempt(id self, SEL _cmd, NSString *pw, BOOL appRequested);
static SKHook gHooks[] = {
    { "isPasswordProtected", (IMP)hk_isProtected, NULL },
    { "isPasscodeLocked", (IMP)hk_isLocked, NULL },
    { "deviceIsPasscodeLocked", (IMP)hk_isLocked, NULL },
    { "isPasscodeLockedOrBlocked", (IMP)hk_isLocked, NULL },
    { "isDeviceLocked", (IMP)hk_isLocked, NULL },            // the iOS 6 names: SpringBoard's own lock timer sets this
    { "isDeviceLockedOrBlocked", (IMP)hk_isLocked, NULL },
    { "attemptDeviceUnlockWithPassword:appRequested:", (IMP)hk_attempt, NULL },
};
#define NHOOKS (sizeof gHooks / sizeof gHooks[0])
static IMP prevFor(SEL s) { for (unsigned i = 0; i < NHOOKS; i++) if (sel_isEqual(sel_registerName(gHooks[i].sel), s)) return gHooks[i].prev; return NULL; }
static BOOL hk_isProtected(id self, SEL _cmd) {
    if (gSet) return YES;
    IMP p = prevFor(_cmd); return p ? ((BOOL (*)(id, SEL))p)(self, _cmd) : NO;
}
static BOOL hk_isLocked(id self, SEL _cmd) {
    if (gSet) return gLocked;
    IMP p = prevFor(_cmd); return p ? ((BOOL (*)(id, SEL))p)(self, _cmd) : NO;
}
static BOOL hk_attempt(id self, SEL _cmd, NSString *pw, BOOL appRequested) {
    if (!gSet) { IMP p = prevFor(_cmd); return p ? ((BOOL (*)(id, SEL, id, BOOL))p)(self, _cmd, pw, appRequested) : NO; }
    BOOL ok = SKPasscodeVerify(pw);
    syslog(LOG_NOTICE, "SkeuseTouchIDSB: attempt appRequested=%d class=%s len=%u -> %d", appRequested,
           pw ? object_getClassName(pw) : "nil", [pw isKindOfClass:[NSString class]] ? (unsigned)pw.length : 0, ok);
    if (!ok) return NO;
    gLocked = NO; gEnteredSinceStart = YES; gUnlockedAt = CFAbsoluteTimeGetCurrent();
    logState("attempt ok");
    for (int i = 1; i <= 3; i++)
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(i * 0.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ logState("after attempt"); });
    return YES;
}
static IMP p_screenType;
static int hk_unlockScreenType(id self, SEL _cmd) {   // which keypad the Lock screen shows
    int t = gSet ? SKPasscodeUnlockScreenType() : -1;
    int r = t >= 0 ? t : p_screenType ? ((int (*)(id, SEL))p_screenType)(self, _cmd) : 0;
    static int lastLogged = -9; if (r != lastLogged) { syslog(LOG_NOTICE, "SkeuseTouchIDSB: unlockScreenType %d (stored %d)", r, t); lastLogged = r; }
    return r;
}
// (Re)install on SBDeviceLockController; libSkeuSECompat hooks some of these too, so its version becomes `prev`.
static void ensureHooks(void) {
    Class mc = objc_getClass("MCProfileConnection");
    Method sm = mc ? class_getInstanceMethod(mc, @selector(unlockScreenType)) : NULL;
    if (sm && method_getImplementation(sm) != (IMP)hk_unlockScreenType) p_screenType = method_setImplementation(sm, (IMP)hk_unlockScreenType);
    Class c = objc_getClass("SBDeviceLockController");
    if (!c) return;
    for (unsigned i = 0; i < NHOOKS; i++) {
        Method m = class_getInstanceMethod(c, sel_registerName(gHooks[i].sel));
        if (!m || method_getImplementation(m) == gHooks[i].mine) continue;
        gHooks[i].prev = method_setImplementation(m, gHooks[i].mine);
    }
}
static void passcodeChanged(CFNotificationCenterRef c, void *o, CFStringRef n, const void *obj, CFDictionaryRef ui) {
    BOOL was = gSet;
    gSet = SKPasscodeIsSet();
    syslog(LOG_NOTICE, "SkeuseTouchIDSB: passcode changed, set %d -> %d", was, gSet);
    if (gSet && !was) { gLocked = NO; gEnteredSinceStart = YES; }   // just set in Settings, while unlocked
}
static void lockComplete(CFNotificationCenterRef c, void *o, CFStringRef n, const void *obj, CFDictionaryRef ui) {
    if (CFAbsoluteTimeGetCurrent() - gUnlockedAt < 2.0) { logState("lockcomplete ignored (just unlocked)"); return; }
    gLocked = YES; logState("lockcomplete");
}

static void touchUnlock(id ac) {
    if (gSet && !gEnteredSinceStart) {   // like iOS 7: the passcode is required once after (Spring)board start
        ((void (*)(id, SEL, BOOL))objc_msgSend)(ac, @selector(unlockWithSound:), YES);
        return;
    }
    gLocked = NO; gUnlockedAt = CFAbsoluteTimeGetCurrent();
    if ([ac respondsToSelector:@selector(unlockWithSound:bypassPinLock:)])
        ((void (*)(id, SEL, BOOL, BOOL))objc_msgSend)(ac, @selector(unlockWithSound:bypassPinLock:), YES, YES);
    else
        ((void (*)(id, SEL, BOOL))objc_msgSend)(ac, @selector(unlockWithSound:), YES);
}

static void handleLine(NSString *line) {
    if ([line hasPrefix:@"MATCH_OK"]) {
        id ac = awayController();
        if (enabled && flag(ac, @selector(isLocked)))
            touchUnlock(ac);   // matching stays YES: the next tick sees want == NO and sends MATCH_STOP (the daemon
                               // would otherwise keep re-arming the sensor in the background while unlocked)
    } else if ([line hasPrefix:@"MATCH_ARMED"]) {
        int r = atoi([line UTF8String] + 11);
        if (r != 0) {   // BiometricKit refused the match: retry from the tick instead of waiting forever
            syslog(LOG_NOTICE, "SkeuseTouchIDSB: match arm failed (%d), retrying", r);
            if (matching) { matching = NO; armRetryWait = 3; }
        }
    } else if ([line hasPrefix:@"MATCH_FAIL"]) {
        if (flag(awayController(), @selector(isLocked))) AudioServicesPlaySystemSound(kSystemSoundID_Vibrate);
    }
}

static void logState(const char *why) {
    id ac = awayController();
    IMP p = prevFor(@selector(isDeviceLocked)); Class dc = objc_getClass("SBDeviceLockController");
    id dl = (dc && [dc respondsToSelector:@selector(sharedController)]) ? ((id (*)(id, SEL))objc_msgSend)(dc, @selector(sharedController)) : nil;
    int sbLocked = (p && dl) ? ((BOOL (*)(id, SEL))p)(dl, @selector(isDeviceLocked)) : -1;
    syslog(LOG_NOTICE, "SkeuseTouchIDSB: [%s] set=%d gLocked=%d entered=%d isLocked=%d dimmed=%d sbDeviceLocked=%d", why, gSet, gLocked,
           gEnteredSinceStart, flag(ac, @selector(isLocked)), flag(ac, @selector(isDimmed)), sbLocked);
}
static void tick(CFRunLoopTimerRef t, void *info) {
    id ac = awayController();
    ensureHooks();
    { static int last = -1; int cur = (gLocked ? 1 : 0) | (flag(ac, @selector(isLocked)) ? 2 : 0) | (flag(ac, @selector(isDimmed)) ? 4 : 0);
      if (cur != last) { last = cur; logState("tick"); } }
    if (gLocked && ac && !flag(ac, @selector(isLocked))) gLocked = NO;   // Lock screen gone: nothing left to guard
    // Screen off on the Lock screen = locked, even if its lockcomplete was dropped by the guard above
    if (gSet && !gLocked && flag(ac, @selector(isLocked)) && flag(ac, @selector(isDimmed))) { gLocked = YES; logState("dimmed lock"); }
    BOOL want = enabled && flag(ac, @selector(isLocked)) && !flag(ac, @selector(isDimmed));
    if (!client.connected) {
        matching = NO;
        if (!want || ++ticksSinceConnectTry < 3) return;      // retry the helper every ~1.2 s while needed
        ticksSinceConnectTry = 0;
        if (![client connect]) return;
    }
    if (want != matching) {
        if (want && armRetryWait > 0) { armRetryWait--; return; }   // after a failed arm: retry in ~1.2 s
        // START is always preceded by STOP: the daemon ignores MATCH_START while it believes a match is running,
        // and that match can have ended silently (seen after re-enabling iPhone Unlock: sensor never answered)
        [client send:@"MATCH_STOP"];
        if (want) [client send:@"MATCH_START"];
        matching = want;
    }
}

static void prefsChanged(CFNotificationCenterRef c, void *o, CFStringRef n, const void *obj, CFDictionaryRef ui) { readPrefs(); }

__attribute__((constructor)) static void init(void) {
    @autoreleasepool {
        readPrefs();
        gSet = SKPasscodeIsSet();
        ensureHooks();
        CFNotificationCenterAddObserver(CFNotificationCenterGetDarwinNotifyCenter(), NULL, passcodeChanged,
                                        CFSTR(SK_PASSCODE_CHANGED), NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
        CFNotificationCenterAddObserver(CFNotificationCenterGetDarwinNotifyCenter(), NULL, lockComplete,
                                        CFSTR("com.apple.springboard.lockcomplete"), NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
        client = [[SKTouchIDClient alloc] init];
        client.onLine = ^(NSString *line) { handleLine(line); };
        client.onDisconnect = ^{ matching = NO; };
        CFNotificationCenterAddObserver(CFNotificationCenterGetDarwinNotifyCenter(), NULL, prefsChanged,
                                        CFSTR("com.skeuse.touchid.prefschanged"), NULL, CFNotificationSuspensionBehaviorCoalesce);
        CFRunLoopTimerRef t = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 1, 0.4, 0, 0, tick, NULL);
        CFRunLoopAddTimer(CFRunLoopGetMain(), t, kCFRunLoopCommonModes);
    }
}
