/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* lockdownd hactivation enabler (armv7s). iOS 6 lockdownd asks MobileGestalt
 * "ShouldHactivate"; on a production-fused device MG answers false. Forcing it
 * true makes lockdownd run its OWN built-in activation short-circuit ("Short
 * circuiting activation state to Activated."), so the device activates locally
 * with no forged record and no binary patch -- Apple's own code does it.
 * iPhone8,4 never shipped iOS 6, so Apple has no iOS 6 activation record for
 * this chassis and no newer-version ticket is involved; this is the only in-OS
 * activation path. Injected via DYLD_INSERT_LIBRARIES in
 * com.apple.mobile.lockdown.plist (see prepare_se_rootfs.sh). */
#include <CoreFoundation/CoreFoundation.h>
#include <string.h>
#include <sys/stat.h>

extern CFTypeRef MGCopyAnswer(CFStringRef key);

static CFTypeRef skeuse_MGCopyAnswer(CFStringRef key) {
    if (key) {
        char b[64];
        if (CFStringGetCString(key, b, sizeof b, kCFStringEncodingUTF8) &&
            strcmp(b, "ShouldHactivate") == 0)
            return (CFTypeRef)kCFBooleanTrue;   /* constant singleton: no retain needed */
    }
    return MGCopyAnswer(key);
}

__attribute__((used)) static const struct { const void *r, *o; }
_skeuse_interpose_mg __attribute__((section("__DATA,__interpose"))) =
    { (const void *)skeuse_MGCopyAnswer, (const void *)MGCopyAnswer };

/* lockdownd binds /var/run/lockdown/checkin.<N> under its inherited umask, so agents that run as mobile
 * (installation_proxy, house_arrest, springboardservices, mobilesync) cannot connect to it and every
 * StartService for them ends in a 15 s checkin timeout. */
__attribute__((constructor)) static void skeuse_checkin_umask(void) { umask(0); }
