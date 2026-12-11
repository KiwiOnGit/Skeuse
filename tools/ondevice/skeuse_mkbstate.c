/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* Prints the MobileKeyBag device lock state; "unlock" unlocks it with the empty passcode. */
#include <stdio.h>
#include <string.h>
#include <dlfcn.h>

typedef const void *CFTypeRef;
static void *sym(void *h, const char *n) { void *p = dlsym(h, n); if (!p) printf("missing %s\n", n); return p; }

int main(int argc, char **argv) {
    void *mkb = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_NOW);
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    if (!mkb || !cf) { printf("dlopen failed\n"); return 1; }
    int (*lockState)(CFTypeRef) = sym(mkb, "MKBGetDeviceLockState");
    int (*sinceBoot)(void) = sym(mkb, "MKBDeviceUnlockedSinceBoot");
    CFTypeRef (*stateInfo)(CFTypeRef) = dlsym(mkb, "MKBGetDeviceLockStateInfo");
    void (*show)(CFTypeRef) = sym(cf, "CFShow");
    if (lockState) printf("MKBGetDeviceLockState = %d\n", lockState(0));
    if (sinceBoot) printf("MKBDeviceUnlockedSinceBoot = %d\n", sinceBoot());
    if (stateInfo && show) { CFTypeRef d = stateInfo(0); if (d) show(d); }
    if (argc > 1 && !strcmp(argv[1], "unlock")) {
        int (*unlock)(CFTypeRef, CFTypeRef) = sym(mkb, "MKBUnlockDevice");
        CFTypeRef (*dataCreate)(CFTypeRef, const unsigned char *, long) = sym(cf, "CFDataCreate");
        if (!unlock || !dataCreate) return 1;
        printf("MKBUnlockDevice(empty) = %d\n", unlock(dataCreate(0, (const unsigned char *)"", 0), 0));
        if (lockState) printf("MKBGetDeviceLockState = %d\n", lockState(0));
    }
    return 0;
}
