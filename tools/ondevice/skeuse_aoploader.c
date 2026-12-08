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

// skeuse_aoploader: userland AOP / M9 motion coprocessor firmware loader for iOS 6.1.4
// on the iOS 10.2.1 n69 kernel.
// Opens RTBuddyFirmwareLoader (coprocessor == "AOP") and calls RTBuddyLoaderUserClient
// Selector 1 (loadImage4Bundle) with the unencrypted OSSerialize bundle stripped from
// Firmware/aopfw.im4p (offset 0x19, 1811124 bytes).
// Requires root + com.apple.RTBuddy.load-firmware entitlement + kernel 'aop' patches.
#include <stdint.h>
#include <stddef.h>
#include "skeuse_log.h"

typedef unsigned int mach_port_t, io_object_t, io_service_t, io_iterator_t, io_connect_t, kern_return_t;
typedef const void *CFTypeRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef long CFIndex;
typedef unsigned long CFTypeID;

extern mach_port_t kIOMasterPortDefault, mach_task_self_;
CFDictionaryRef IOServiceMatching(const char *);
kern_return_t IOServiceGetMatchingServices(mach_port_t, CFDictionaryRef, io_iterator_t *);
io_object_t IOIteratorNext(io_iterator_t);
kern_return_t IOServiceOpen(io_service_t, mach_port_t, uint32_t, io_connect_t *);
kern_return_t IOServiceClose(io_connect_t);
kern_return_t IOObjectRelease(io_object_t);
kern_return_t IOConnectCallScalarMethod(io_connect_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
CFTypeRef IORegistryEntryCreateCFProperty(io_object_t, CFStringRef, const void *, uint32_t);
CFStringRef CFStringCreateWithCString(const void *, const char *, uint32_t);
int CFStringGetCString(CFStringRef, char *, CFIndex, uint32_t);
CFTypeID CFGetTypeID(CFTypeRef), CFStringGetTypeID(void);
void CFRelease(CFTypeRef);

int open(const char *, int, ...);
long long lseek(int, long long, int);
long read(int, void *, unsigned long);
int close(int);
void *malloc(unsigned long);
void free(void *);
int strcmp(const char *, const char *);
unsigned int sleep(unsigned int);

#define UTF8 0x08000100u
#define AOP_BUNDLE_PATH "/usr/standalone/firmware/aopfw.bundle"

static io_service_t find_aop_loader(void) {
    io_iterator_t iter = 0;
    kern_return_t kr = IOServiceGetMatchingServices(kIOMasterPortDefault,
                                                    IOServiceMatching("RTBuddyFirmwareLoader"),
                                                    &iter);
    if (kr != 0 || iter == 0) {
        printf("IOServiceGetMatchingServices(RTBuddyFirmwareLoader) -> 0x%x iter=0x%x\n", kr, iter);
        return 0;
    }
    CFStringRef key = CFStringCreateWithCString(0, "coprocessor", UTF8);
    io_service_t found = 0, svc = 0;
    while ((svc = IOIteratorNext(iter)) != 0) {
        char name[64];
        name[0] = '\0';
        CFTypeRef v = IORegistryEntryCreateCFProperty(svc, key, 0, 0);
        if (v) {
            if (CFGetTypeID(v) == CFStringGetTypeID())
                CFStringGetCString((CFStringRef)v, name, sizeof name, UTF8);
            CFRelease(v);
        }
        printf("  found RTBuddyFirmwareLoader svc=0x%x coprocessor='%s'\n", svc, name);
        if (!found && strcmp(name, "AOP") == 0) {
            found = svc;
        } else {
            IOObjectRelease(svc);
        }
    }
    CFRelease(key);
    IOObjectRelease(iter);
    return found;
}

int main(void) {
    g_logfd = open("/var/log/skeuse_aoploader.log", 0x1 | 0x200 | 0x8, 0644); // O_WRONLY|O_CREAT|O_APPEND
    if (g_logfd < 0) g_logfd = 1;
    printf("skeuse_aoploader start\n");

    int fd = open(AOP_BUNDLE_PATH, 0);
    if (fd < 0) {
        printf("ERROR: open(%s) failed\n", AOP_BUNDLE_PATH);
        return 1;
    }
    long long fsz = lseek(fd, 0, 2);
    lseek(fd, 0, 0);
    if (fsz <= 16 || fsz > 16 * 1024 * 1024) {
        printf("ERROR: invalid bundle size %lld\n", fsz);
        close(fd);
        return 1;
    }
    uint8_t *buf = (uint8_t *)malloc((unsigned long)fsz);
    if (!buf) {
        printf("ERROR: malloc(%lld) failed\n", fsz);
        close(fd);
        return 1;
    }
    long total = 0;
    while (total < (long)fsz) {
        long n = read(fd, buf + total, (unsigned long)((long)fsz - total));
        if (n <= 0) break;
        total += n;
    }
    close(fd);
    if (total != (long)fsz) {
        printf("ERROR: short read %ld/%lld\n", total, fsz);
        free(buf);
        return 1;
    }
    uint32_t magic = *(const uint32_t *)buf;
    printf("loaded %s (%ld bytes, magic=0x%08x)\n", AOP_BUNDLE_PATH, total, magic);
    if (magic != 0x000000d3u) {
        printf("ERROR: unexpected OSSerialize magic 0x%08x (expected 0x000000d3)\n", magic);
        free(buf);
        return 1;
    }

    io_service_t svc = 0;
    for (int i = 0; i < 10 && !svc; i++) {
        if (i > 0) sleep(1);
        printf("lookup attempt %d/10...\n", i + 1);
        svc = find_aop_loader();
    }
    if (!svc) {
        printf("ERROR: RTBuddyFirmwareLoader (AOP) not found after 10s\n");
        free(buf);
        return 1;
    }

    io_connect_t conn = 0;
    kern_return_t kr = IOServiceOpen(svc, mach_task_self_, 0, &conn);
    printf("IOServiceOpen(svc=0x%x) -> 0x%x conn=0x%x\n", svc, kr, conn);
    if (kr != 0 || conn == 0) {
        IOObjectRelease(svc);
        free(buf);
        return 1;
    }

    uint64_t in[2] = { (uint64_t)(uintptr_t)buf, (uint64_t)(unsigned long)total };
    kr = IOConnectCallScalarMethod(conn, 1, in, 2, 0, 0);
    printf("IOConnectCallScalarMethod(sel=1, addr=0x%llx, len=%llu) -> 0x%x\n",
           in[0], in[1], kr);

    IOServiceClose(conn);
    IOObjectRelease(svc);
    free(buf);
    if (g_logfd > 2) close(g_logfd);
    return kr == 0 ? 0 : 1;
}
