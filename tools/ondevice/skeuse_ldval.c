/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* skeuse_ldval [key...]: what iOS 6 lockdownd reports (lockdown_copy_value, global domain).
 * Device identifiers print as <present>, never their values. */
#include <stdio.h>
#include <string.h>
#include <dlfcn.h>

typedef const void *CFTypeRef;
static const char *def_keys[] = { "ActivationState", "BasebandStatus", "BasebandVersion", "BasebandBootloaderVersion",
    "SIMStatus", "SIMTrayStatus", "ProductType", "InternationalMobileEquipmentIdentity", "MobileEquipmentIdentifier",
    "IntegratedCircuitCardIdentity", "InternationalMobileSubscriberIdentity", "BasebandSerialNumber", "BasebandChipID",
    "BasebandMasterKeyHash", "BasebandRegionSKU", "CarrierBundleInfoArray", "PhoneNumber", 0 };
static const char *secret[] = { "InternationalMobileEquipmentIdentity", "MobileEquipmentIdentifier",
    "IntegratedCircuitCardIdentity", "InternationalMobileSubscriberIdentity", "BasebandSerialNumber",
    "BasebandMasterKeyHash", "PhoneNumber", "BasebandChipID", 0 };

int main(int argc, char **argv) {
    void *ld = dlopen("/usr/lib/liblockdown.dylib", RTLD_NOW);
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    if (!ld || !cf) { printf("dlopen failed\n"); return 1; }
    void *(*conn)(void) = (void *(*)(void))dlsym(ld, "lockdown_connect");
    CFTypeRef (*copyv)(void *, CFTypeRef, CFTypeRef) = (CFTypeRef (*)(void *, CFTypeRef, CFTypeRef))dlsym(ld, "lockdown_copy_value");
    CFTypeRef (*mkstr)(void *, const char *, unsigned) = (CFTypeRef (*)(void *, const char *, unsigned))dlsym(cf, "CFStringCreateWithCString");
    CFTypeRef (*desc)(CFTypeRef) = (CFTypeRef (*)(CFTypeRef))dlsym(cf, "CFCopyDescription");
    int (*cstr)(CFTypeRef, char *, long, unsigned) = (int (*)(CFTypeRef, char *, long, unsigned))dlsym(cf, "CFStringGetCString");
    void *c = conn ? conn() : 0;
    if (!c || !copyv) { printf("lockdown_connect failed\n"); return 1; }
    const char **keys = argc > 1 ? (const char **)argv + 1 : def_keys;
    for (int i = 0; keys[i]; i++) {
        CFTypeRef v = copyv(c, 0, mkstr(0, keys[i], 0x08000100));
        int hide = 0;
        for (int j = 0; secret[j]; j++) if (!strcmp(keys[i], secret[j])) hide = 1;
        char b[600] = "<none>";
        if (v && hide) snprintf(b, sizeof b, "<present>");
        else if (v) { CFTypeRef d = desc(v); if (!d || !cstr(d, b, sizeof b, 0x08000100)) snprintf(b, sizeof b, "<?>"); }
        printf("%s = %s\n", keys[i], b);
    }
    return 0;
}
