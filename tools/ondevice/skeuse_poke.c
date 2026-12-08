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

/* skeuse_poke: keep the screen awake and drive UI animations unattended (GPU tracing without a user).
 *   skeuse_poke syms                 which SpringBoardServices calls exist
 *   skeuse_poke undim                wake the screen once
 *   skeuse_poke unlock               unlock (no passcode set)
 *   skeuse_poke demo <seconds> id..  undim+unlock every 3 s and launch the given apps in turn */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <dlfcn.h>
typedef const struct __CFString *CFStringRef;
static void *hSB, *hCF;
static void *sym(const char *n) { return dlsym(hSB, n); }
static const char *k_names[] = { "SBSUndimScreen", "SBSUnlockDevice", "SBSUnlockDeviceAndLaunchApplication",
    "SBSLaunchApplicationWithIdentifier", "SBSSpringBoardServerPort", "SBSetDeviceLockState",
    "SBSUnlockDeviceRequestingPasscode", "SBDimScreen", "SBSetAutoDimTimeout", "SBGetScreenLockStatus", NULL };
int main(int argc, char **argv) {
    hCF = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    hSB = dlopen("/System/Library/PrivateFrameworks/SpringBoardServices.framework/SpringBoardServices", RTLD_LAZY);
    if (!hCF || !hSB || argc < 2) { printf("usage: see source\n"); return 1; }
    CFStringRef (*str)(const void *, const char *, uint32_t) = dlsym(hCF, "CFStringCreateWithCString");
    void (*undim)(void) = sym("SBSUndimScreen");
    int (*unlock)(void) = sym("SBSUnlockDevice");
    int (*launch)(CFStringRef, int) = sym("SBSLaunchApplicationWithIdentifier");
    if (!strcmp(argv[1], "syms")) { for (int i = 0; k_names[i]; i++) printf("%-40s %p\n", k_names[i], sym(k_names[i])); return 0; }
    if (!strcmp(argv[1], "undim")) { if (undim) undim(); return !undim; }
    if (!strcmp(argv[1], "unlock")) { if (undim) undim(); int r = unlock ? unlock() : -1; printf("unlock -> %d\n", r); return 0; }
    if (!strcmp(argv[1], "demo") && argc >= 3) {
        int secs = 0; for (const char *c = argv[2]; *c >= 48 && *c <= 57; c++) secs = secs * 10 + (*c - 48);
        int n = argc - 3, k = 0;
        for (int t = 0; t < secs; t += 3, k++) {
            if (undim) undim();
            if (unlock) unlock();
            if (n > 0 && launch && k % 2 == 0) launch(str(NULL, argv[3 + (k / 2) % n], 0x08000100u), 0);
            sleep(3);
        }
        return 0;
    }
    return 1;
}
