/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* iOS 6 MobileKeyBag reads the lock state as AppleKeyStore sel 17 (no input, 1 scalar out); the live iOS 10 SEP
 * answers sel 17 as (bag handle in, DER dict out), so iOS 6 saw 0 = "passcode set, unlocked".
 * skeuse_sep_lock_state() asks the SEP the iOS 10 way and returns its "sls" (0 unlocked, 1 locked, 3 no passcode),
 * or -1. Used by the SpringBoard lock-state hooks in skeuse_sbfix.c. */
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
typedef int kern_return_t;
typedef uint32_t mach_port_t;
typedef kern_return_t (*callM_t)(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t,
                                 uint64_t *, uint32_t *, void *, size_t *);

/* "sls" INTEGER in SET { SEQ { UTF8String key, INTEGER value } ... } */
static int der_sls(const unsigned char *p, size_t n) {
    for (size_t i = 0; i + 8 <= n; i++)
        if (p[i] == 0x0c && p[i + 1] == 3 && !memcmp(p + i + 2, "sls", 3) && p[i + 5] == 0x02 && p[i + 6] == 1)
            return p[i + 7];
    return -1;
}

int skeuse_sep_lock_state(void) {
    static callM_t callM;
    static mach_port_t aks;
    if (!aks) {
        void *(*match)(const char *) = (void *(*)(const char *))dlsym(RTLD_DEFAULT, "IOServiceMatching");
        mach_port_t (*get)(mach_port_t, void *) = (mach_port_t (*)(mach_port_t, void *))dlsym(RTLD_DEFAULT, "IOServiceGetMatchingService");
        kern_return_t (*open)(mach_port_t, mach_port_t, uint32_t, mach_port_t *) =
            (kern_return_t (*)(mach_port_t, mach_port_t, uint32_t, mach_port_t *))dlsym(RTLD_DEFAULT, "IOServiceOpen");
        mach_port_t *task = (mach_port_t *)dlsym(RTLD_DEFAULT, "mach_task_self_");
        callM = (callM_t)dlsym(RTLD_DEFAULT, "IOConnectCallMethod");
        if (!match || !get || !open || !task || !callM) return -1;
        mach_port_t s = get(0, match("AppleKeyStore"));
        mach_port_t c = 0;
        if (!s || open(s, *task, 0, &c) || !c) return -1;
        aks = c;
    }
    unsigned char der[1024];
    size_t dn = sizeof der;
    uint64_t h = 0;
    if (callM(aks, 17, &h, 1, 0, 0, 0, 0, der, &dn)) return -1;
    return der_sls(der, dn);
}
