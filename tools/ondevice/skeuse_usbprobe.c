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

/* skeuse_usbprobe: iOS 6.1.4 armv7s. Diagnoses (and with "fix" repairs) USB device-mode setup.
 * configd's USBDeviceConfiguration.bundle silently gives up when */
#include <stdint.h>
#include <stddef.h>
typedef const void *CFTypeRef; typedef const void *CFStringRef; typedef const void *CFAllocatorRef;
typedef void *Ctl; typedef void *Desc; typedef uint32_t io_service_t; typedef int IOReturn;
#include "skeuse_log.h"
extern int strcmp(const char*, const char*);
extern unsigned int sleep(unsigned int);
extern CFStringRef CFStringCreateWithCString(CFAllocatorRef, const char*, uint32_t);
extern CFStringRef CFCopyDescription(CFTypeRef); extern int CFStringGetCString(CFStringRef, char*, long, uint32_t);
extern void CFRelease(CFTypeRef);
extern IOReturn IOUSBDeviceControllerCreate(CFAllocatorRef, Ctl*);
extern io_service_t IOUSBDeviceControllerGetService(Ctl);
extern Desc IOUSBDeviceControllerCreateDefaultDescription(Ctl, CFAllocatorRef);
extern IOReturn IOUSBDeviceControllerSetDescription(Ctl, Desc);
extern IOReturn IOUSBDeviceControllerGoOffAndOnBus(Ctl, uint32_t msec);
extern Desc IOUSBDeviceDescriptionCreateWithType(CFAllocatorRef, CFStringRef);
extern void IOUSBDeviceDescriptionSetSerialString(Desc, CFStringRef);
extern CFTypeRef IORegistryEntryCreateCFProperty(io_service_t, CFStringRef, CFAllocatorRef, uint32_t);
extern CFTypeRef MGCopyAnswer(CFStringRef, void*);
#define UTF8 0x08000100
static CFStringRef S(const char *c) { return CFStringCreateWithCString(0, c, UTF8); }
static char buf[8192];
static void show(const char *what, CFTypeRef v) {
    if (!v) { printf("%s = NULL\n", what); return; }
    CFStringRef d = CFCopyDescription(v); buf[0] = 0;
    if (d) { CFStringGetCString(d, buf, sizeof buf, UTF8); CFRelease(d); }
    printf("%s = %s\n", what, buf);
}
int main(int argc, char **argv) {
    printf("skeuse_usbprobe start argc=%d\n", argc);
    int fix = argc > 1 && !strcmp(argv[1], "fix");
    const char *type = argc > 2 ? argv[2] : "standardMuxOnly";
    Ctl c = 0; IOReturn kr = 0;
    for (int i = 0; i < 60; i++) { kr = IOUSBDeviceControllerCreate(0, &c); if (!kr && c) break; sleep(1); }
    printf("IOUSBDeviceControllerCreate kr=0x%x ctl=%p\n", kr, c);
    if (!c) return 1;
    printf("step GetService\n");
    io_service_t s = IOUSBDeviceControllerGetService(c);
    printf("service=0x%x\n", s);
    const char *keys[] = {"ConfigurationType", "DefaultDeviceDescription", "DeviceDescription", "USBDeviceConfiguration", 0};
    for (int i = 0; keys[i]; i++) { printf("step prop %s\n", keys[i]); CFTypeRef v = IORegistryEntryCreateCFProperty(s, S(keys[i]), 0, 0); show(keys[i], v); if (v) CFRelease(v); }
    printf("step CreateDefaultDescription\n");
    Desc d = IOUSBDeviceControllerCreateDefaultDescription(c, 0);
    show("CreateDefaultDescription", d);
    if (fix) {
        /* Always use the named type: the device-tree default (stdMuxPTPEthValIDA) needs the PTP
         * interface, which ptpd can't register on iOS 10 (setClassCommandCallbacks e00002c2). */
        d = IOUSBDeviceDescriptionCreateWithType(0, S(type)); show("CreateWithType", d);
        if (!d) { printf("no description, giving up\n"); return 2; }
        CFTypeRef udid = MGCopyAnswer(S("UniqueDeviceID"), 0);
        if (udid) IOUSBDeviceDescriptionSetSerialString(d, udid);
        sleep(20); /* let configd's own arrival callback run first, then override it */
        kr = IOUSBDeviceControllerSetDescription(c, d);
        printf("SetDescription kr=0x%x\n", kr);
        if (!kr) printf("GoOffAndOnBus kr=0x%x\n", IOUSBDeviceControllerGoOffAndOnBus(c, 1000));
    }
    return 0;
}
