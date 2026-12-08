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

/* cellular2_probe.c — On-device arm64 (/usr/lib/dyld64) hardware & cellular stack inspector
 * for Project SkeuSE (Round 21b cellular2). */

#include "cellular2_ct_state.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define IOKIT_PATH "/System/Library/Frameworks/IOKit.framework/IOKit"
#define CF_PATH    "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation"

#define MAGIC_REQ  0x51444242u
#define MAGIC_RSP  0x52444242u
#define OP_PING    1u
#define OP_STATUS  2u

/* Opaque IOKit / CoreFoundation types (zero-SDK build) */
typedef uint32_t mach_port_t;
typedef uint32_t io_object_t;
typedef io_object_t io_iterator_t;
typedef io_object_t io_registry_entry_t;
typedef int32_t kern_return_t;
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFDictionaryRef;
typedef const void *CFMutableDictionaryRef;
typedef const void *CFNumberRef;
typedef const void *CFAllocatorRef;
typedef uint32_t CFStringEncoding;

#define KERN_SUCCESS          0
#define kCFStringEncodingUTF8 0x08000100u
#define kCFNumberSInt32Type   3

static mach_port_t *p_kIOMasterPortDefault;
static CFMutableDictionaryRef (*p_IOServiceMatching)(const char *name);
static kern_return_t (*p_IOServiceGetMatchingServices)(mach_port_t masterPort,
                                                       CFDictionaryRef matching,
                                                       io_iterator_t *existing);
static io_object_t (*p_IOIteratorNext)(io_iterator_t iterator);
static kern_return_t (*p_IOObjectRelease)(io_object_t object);
static kern_return_t (*p_IORegistryEntryGetName)(io_registry_entry_t entry, char name[128]);
static CFTypeRef (*p_IORegistryEntryCreateCFProperty)(io_registry_entry_t entry,
                                                      CFStringRef key,
                                                      CFAllocatorRef allocator,
                                                      uint32_t options);

static CFStringRef (*p_CFStringCreateWithCString)(CFAllocatorRef alloc,
                                                  const char *cStr,
                                                  CFStringEncoding encoding);
static void (*p_CFRelease)(CFTypeRef cf);
static int (*p_CFNumberGetValue)(CFNumberRef number, int theType, void *valuePtr);

static int load_iokit(void) {
    void *io = dlopen(IOKIT_PATH, RTLD_NOW);
    void *cf = dlopen(CF_PATH, RTLD_NOW);
    if (!io || !cf) {
        fprintf(stderr, "cellular2_probe: dlopen IOKit/CF failed: %s\n", dlerror());
        return -1;
    }

    p_kIOMasterPortDefault = (mach_port_t *)dlsym(io, "kIOMasterPortDefault");
    p_IOServiceMatching = (CFMutableDictionaryRef (*)(const char *))dlsym(io, "IOServiceMatching");
    p_IOServiceGetMatchingServices = (kern_return_t (*)(mach_port_t, CFDictionaryRef, io_iterator_t *))
        dlsym(io, "IOServiceGetMatchingServices");
    p_IOIteratorNext = (io_object_t (*)(io_iterator_t))dlsym(io, "IOIteratorNext");
    p_IOObjectRelease = (kern_return_t (*)(io_object_t))dlsym(io, "IOObjectRelease");
    p_IORegistryEntryGetName = (kern_return_t (*)(io_registry_entry_t, char[128]))
        dlsym(io, "IORegistryEntryGetName");
    p_IORegistryEntryCreateCFProperty = (CFTypeRef (*)(io_registry_entry_t, CFStringRef, CFAllocatorRef, uint32_t))
        dlsym(io, "IORegistryEntryCreateCFProperty");

    p_CFStringCreateWithCString = (CFStringRef (*)(CFAllocatorRef, const char *, CFStringEncoding))
        dlsym(cf, "CFStringCreateWithCString");
    p_CFRelease = (void (*)(CFTypeRef))dlsym(cf, "CFRelease");
    p_CFNumberGetValue = (int (*)(CFNumberRef, int, void *))dlsym(cf, "CFNumberGetValue");

    if (!p_kIOMasterPortDefault || !p_IOServiceMatching || !p_IOServiceGetMatchingServices ||
        !p_IOIteratorNext || !p_IOObjectRelease || !p_IORegistryEntryGetName ||
        !p_IORegistryEntryCreateCFProperty || !p_CFStringCreateWithCString ||
        !p_CFRelease || !p_CFNumberGetValue) {
        fprintf(stderr, "cellular2_probe: missing IOKit/CF symbol\n");
        return -1;
    }
    return 0;
}

static bool get_int32_prop(io_registry_entry_t e, const char *key, int32_t *out) {
    CFStringRef k = p_CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    if (!k) return false;
    CFTypeRef v = p_IORegistryEntryCreateCFProperty(e, k, NULL, 0);
    p_CFRelease(k);
    if (!v) return false;
    int ok = p_CFNumberGetValue((CFNumberRef)v, kCFNumberSInt32Type, out);
    p_CFRelease(v);
    return ok != 0;
}

static void probe_ioreg_class(const char *cls) {
    io_iterator_t it = 0;
    CFMutableDictionaryRef m = p_IOServiceMatching(cls);
    if (!m) {
        printf("  %-36s : matching_failed\n", cls);
        return;
    }
    kern_return_t kr = p_IOServiceGetMatchingServices(*p_kIOMasterPortDefault, m, &it);
    if (kr != KERN_SUCCESS || !it) {
        printf("  %-36s : none (kr=0x%x)\n", cls, kr);
        return;
    }

    int count = 0;
    io_object_t obj = 0;
    while ((obj = p_IOIteratorNext(it)) != 0) {
        char name[128];
        memset(name, 0, sizeof(name));
        (void)p_IORegistryEntryGetName(obj, name);

        int32_t vid = -1, pid = -1, ifcls = -1, ifnum = -1, loc = -1;
        bool has_vid = get_int32_prop(obj, "idVendor", &vid);
        bool has_pid = get_int32_prop(obj, "idProduct", &pid);
        bool has_cls = get_int32_prop(obj, "bInterfaceClass", &ifcls);
        bool has_num = get_int32_prop(obj, "bInterfaceNumber", &ifnum);
        bool has_loc = get_int32_prop(obj, "locationID", &loc);

        printf("  %-36s : [%d] name=%s", cls, count, name[0] ? name : "?");
        if (has_vid || has_pid) printf(" vid=0x%04x pid=0x%04x", vid & 0xffff, pid & 0xffff);
        if (has_cls) printf(" bInterfaceClass=0x%02x", ifcls & 0xff);
        if (has_num) printf(" bInterfaceNumber=%d", ifnum);
        if (has_loc) printf(" locationID=0x%x", (unsigned)loc);
        putchar('\n');

        p_IOObjectRelease(obj);
        count++;
    }
    p_IOObjectRelease(it);
    if (count == 0) {
        printf("  %-36s : 0 entries\n", cls);
    }
}

static void probe_interfaces(void) {
    printf("=== BSD Network Interfaces (pdp_ip* / en* / utun*) ===\n");
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) != 0) {
        printf("  getifaddrs failed: errno=%d\n", errno);
        return;
    }
    int found = 0;
    for (struct ifaddrs *p = ifa; p != NULL; p = p->ifa_next) {
        if (!p->ifa_name) continue;
        bool interesting = (strncmp(p->ifa_name, "pdp_ip", 6) == 0) ||
                           (strncmp(p->ifa_name, "en", 2) == 0) ||
                           (strncmp(p->ifa_name, "utun", 4) == 0);
        if (!interesting) continue;

        char addr_str[INET6_ADDRSTRLEN] = "-";
        int fam = p->ifa_addr ? p->ifa_addr->sa_family : 0;
        if (fam == AF_INET) {
            const struct sockaddr_in *sin = (const struct sockaddr_in *)p->ifa_addr;
            inet_ntop(AF_INET, &sin->sin_addr, addr_str, sizeof(addr_str));
        } else if (fam == AF_INET6) {
            const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)p->ifa_addr;
            inet_ntop(AF_INET6, &sin6->sin6_addr, addr_str, sizeof(addr_str));
        } else if (fam != AF_LINK) {
            continue;
        }
        printf("  %-10s fam=%-2d flags=0x%04x (%s%s) addr=%s\n",
               p->ifa_name, fam, p->ifa_flags,
               (p->ifa_flags & IFF_UP) ? "UP" : "DOWN",
               (p->ifa_flags & IFF_RUNNING) ? ",RUNNING" : "",
               addr_str);
        found++;
    }
    freeifaddrs(ifa);
    if (found == 0) {
        printf("  (no pdp_ip*/en*/utun* interfaces found)\n");
    }
}

static void probe_bbd_socket(void) {
    printf("=== cellular_bbd2 Socket (%s) ===\n", CELLULAR2_BBD_SOCK_PATH);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        printf("  socket() failed: errno=%d\n", errno);
        return;
    }
    struct timeval tv = { 3, 0 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un sun;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    snprintf(sun.sun_path, sizeof(sun.sun_path), "%s", CELLULAR2_BBD_SOCK_PATH);

    if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
        printf("  connect failed (daemon not running or absent): errno=%d\n", errno);
        close(fd);
        return;
    }

    uint32_t req[3] = { MAGIC_REQ, OP_STATUS, 0 };
    if (write(fd, req, sizeof(req)) != (ssize_t)sizeof(req)) {
        printf("  write failed: errno=%d\n", errno);
        close(fd);
        return;
    }
    uint32_t rsp[3] = { 0, 0, 0 };
    if (read(fd, rsp, sizeof(rsp)) != (ssize_t)sizeof(rsp) || rsp[0] != MAGIC_RSP) {
        printf("  bad response header\n");
        close(fd);
        return;
    }
    printf("  status=%u payload_len=%u\n", rsp[1], rsp[2]);
    if (rsp[2] > 0 && rsp[2] < 4096) {
        char buf[4096];
        ssize_t n = read(fd, buf, rsp[2]);
        if (n > 0) {
            buf[n] = '\0';
            printf("  json=%s\n", buf);
        }
    }
    close(fd);
}

int main(int argc, char **argv) {
    bool do_bbd = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bbd") == 0) do_bbd = true;
    }

    printf("=== SkeuSE cellular2_probe (arm64 / dyld64) ===\n");
    printf("Off-switch bbd     (%s): %s\n",
           CELLULAR2_BBD_OFF_SWITCH,
           access(CELLULAR2_BBD_OFF_SWITCH, F_OK) == 0 ? "PRESENT (disabled)" : "absent");
    printf("Off-switch ccbridge(%s): %s\n",
           CELLULAR2_CC_OFF_SWITCH,
           access(CELLULAR2_CC_OFF_SWITCH, F_OK) == 0 ? "PRESENT (disabled)" : "absent");

    printf("=== IORegistry Baseband / HSIC / PCIe / PDP Nodes ===\n");
    if (load_iokit() == 0) {
        static const char *const classes[] = {
            "AppleBaseband",
            "AppleBasebandN61",
            "AppleS5L8960XUSBHSIC",
            "AppleUSBHSICDevice",
            "AppleUSBHSICPort",
            "AppleUSBHSICCellularManager",
            "AppleUSBHSICCellularCompositeDriver",
            "IOUSBHostDevice",
            "IOUSBHostInterface",
            "AppleUSBHSICPDP",
            "AppleUSBHSICQMAP",
            "IOPCIDevice",
            "AppleBasebandPCI"
        };
        for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
            probe_ioreg_class(classes[i]);
        }
    }

    probe_interfaces();

    if (do_bbd) {
        probe_bbd_socket();
    }
    return 0;
}
