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

/* gpu_games_camera_appstore_probe.c — On-device 32-bit armv7s App Store Preflight Probe
 * Built, NOT verified on device (Round 21B Area F: gpu_games_camera). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/stat.h>

typedef void *Class;
typedef void *SEL;
typedef void *Method;
typedef void *Ivar;

int main(void) {
    printf("=== gpu_games_camera_appstore_probe (armv7s, built not verified on device) ===\n");
    int fails = 0;

    if (access("/private/var/tmp/skeuse_no_appstore", F_OK) == 0) {
        printf("[1] WARN: /private/var/tmp/skeuse_no_appstore exists (App Store hooks disabled)\n");
    } else {
        printf("[1] Kill-switch absent (App Store hooks active)\n");
    }

    static const char *const paths[] = {
        "/private/var/Keychains/TrustStore.sqlite3",
        "/usr/sbin/fairplayd.N41",
        "/var/mobile/Library/FairPlay",
        "/usr/lib/libSkeuSECompat.dylib",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        struct stat st;
        if (stat(paths[i], &st) == 0) {
            printf("[2] OK   %s (mode=%04o uid=%u gid=%u size=%lld)\n",
                   paths[i], (unsigned)(st.st_mode & 07777),
                   (unsigned)st.st_uid, (unsigned)st.st_gid, (long long)st.st_size);
        } else {
            printf("[2] MISS %s\n", paths[i]);
            fails++;
        }
    }

    void *hObjc = dlopen("/usr/lib/libobjc.A.dylib", RTLD_LAZY);
    void *hFound = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_LAZY);
    void *hSec = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
    void *hSS = dlopen("/System/Library/PrivateFrameworks/StoreServices.framework/StoreServices", RTLD_LAZY);
    void *hIS = dlopen("/System/Library/PrivateFrameworks/iTunesStore.framework/iTunesStore", RTLD_LAZY);
    if (!hObjc || !hFound || !hSec || !hSS || !hIS) {
        printf("[3] FAIL dlopen: %s\n", dlerror());
        return 1;
    }
    printf("[3] Frameworks loaded OK\n");

    Class (*pGetClass)(const char *) = dlsym(hObjc, "objc_getClass");
    SEL (*pSel)(const char *) = dlsym(hObjc, "sel_registerName");
    Method (*pInst)(Class, SEL) = dlsym(hObjc, "class_getInstanceMethod");
    Ivar (*pIvar)(Class, const char *) = dlsym(hObjc, "class_getInstanceVariable");
    ptrdiff_t (*pIvarOff)(Ivar) = dlsym(hObjc, "ivar_getOffset");

    static const struct { const char *cls; const char *sel; } targets[] = {
        { "ISURLBag", "valueForKey:" },
        { "ISURLBag", "urlForKey:" },
        { "ISURLOperation", "newRequestWithURL:" },
        { "ISURLOperation", "_runRequestWithURL:" },
        { "ISStoreURLOperation", "newRequestWithURL:" },
        { "SSDevice", "storeFrontIdentifier" },
        { "SSAccount", "storeFrontIdentifier" },
        { "SSAccount", "setStoreFrontIdentifier:" },
        { "NSMutableURLRequest", "setValue:forHTTPHeaderField:" },
        { "NSMutableURLRequest", "addValue:forHTTPHeaderField:" },
        { "NSMutableURLRequest", "setAllHTTPHeaderFields:" },
        { "ISURLOperation", "_isTrustExtendedValidation:" },
        { "ISDevice", "checkCapabilities:withMismatches:" },
        { "ISCertificate", "setCertificateData:" },
    };

    int ok_m = 0;
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        Class c = pGetClass(targets[i].cls);
        Method m = c ? pInst(c, pSel(targets[i].sel)) : NULL;
        printf("[4] %-4s -[%s %s]\n", m ? "OK" : "MISS", targets[i].cls, targets[i].sel);
        if (m) ok_m++; else fails++;
    }

    Class isCert = pGetClass("ISCertificate");
    Ivar iv = isCert ? pIvar(isCert, "_trust") : NULL;
    ptrdiff_t off = iv ? pIvarOff(iv) : -1;
    printf("[4] ISCertificate._trust ivar=%s offset=%td (expect 4)\n", iv ? "OK" : "MISS", off);
    if (!iv || off != 4) fails++;

    void *pEval = dlsym(RTLD_DEFAULT, "SecTrustEvaluate");
    void *pDate = dlsym(RTLD_DEFAULT, "SecTrustSetVerifyDate");
    void *pSha  = dlsym(RTLD_DEFAULT, "CC_SHA256");
    printf("[5] SecTrustEvaluate=%p SecTrustSetVerifyDate=%p CC_SHA256=%p\n", pEval, pDate, pSha);
    if (!pEval || !pDate || !pSha) fails++;

    printf("=== APP STORE PROBE RESULT: %s (methods=%d/14 fails=%d) ===\n",
           fails == 0 ? "PASS" : "FAIL", ok_m, fails);
    return fails == 0 ? 0 : 1;
}
