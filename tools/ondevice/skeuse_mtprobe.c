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

/* skeuse_mtprobe: dumps IORegistry entries of the multitouch/HID stack (class or name containing Multitouch, MTSPI, HID Event, SPI).
 * usage: skeuse_mtprobe [substring ...]   Build: tools/ondevice/build.sh */
#include <stdint.h>
#include <stddef.h>
typedef const void *CFTypeRef; typedef const void *CFStringRef; typedef const void *CFAllocatorRef;
typedef uint32_t io_object_t; typedef int IOReturn;
#include "skeuse_log.h"
extern char *strstr(const char *, const char *);
extern CFStringRef CFCopyDescription(CFTypeRef);
extern int CFStringGetCString(CFStringRef, char *, long, uint32_t);
extern void CFRelease(CFTypeRef);
extern IOReturn IORegistryCreateIterator(uint32_t, const char *, uint32_t, io_object_t *);
extern io_object_t IOIteratorNext(io_object_t);
extern IOReturn IOObjectGetClass(io_object_t, char *);
extern IOReturn IORegistryEntryGetName(io_object_t, char *);
extern IOReturn IORegistryEntryGetPath(io_object_t, const char *, char *);
extern IOReturn IORegistryEntryCreateCFProperties(io_object_t, void **, CFAllocatorRef, uint32_t);
extern IOReturn IOServiceGetBusyState(io_object_t, uint32_t *);
extern IOReturn IOObjectRelease(io_object_t);

int main(int argc, char **argv) {
    static const char *def[] = { "ultitouch", "MTSPI", "HIDEvent", "HIDSystem", "SPIDevice", NULL };
    const char *pats[16]; int np = 0;
    if (argc > 1) for (int i = 1; i < argc && np < 15; i++) pats[np++] = argv[i];
    else for (int i = 0; def[i]; i++) pats[np++] = def[i];
    io_object_t it = 0;
    if (IORegistryCreateIterator(0, "IOService", 1, &it)) { printf("iterator failed\n"); return 1; }
    io_object_t e; int shown = 0;
    while ((e = IOIteratorNext(it))) {
        char cls[128] = "", name[128] = "", path[512] = "";
        IOObjectGetClass(e, cls); IORegistryEntryGetName(e, name);
        int hit = 0;
        for (int i = 0; i < np; i++) if (strstr(cls, pats[i]) || strstr(name, pats[i])) hit = 1;
        if (hit) {
            uint32_t busy = 0; IOServiceGetBusyState(e, &busy);
            IORegistryEntryGetPath(e, "IOService", path);
            printf("== %s [%s] busy=%u\n   %s\n", name, cls, busy, path);
            void *props = NULL;
            if (!IORegistryEntryCreateCFProperties(e, &props, NULL, 0) && props) {
                CFStringRef d = CFCopyDescription(props);
                static char buf[32768];
                if (d && CFStringGetCString(d, buf, sizeof buf, 0x08000100)) printf("   props: %s\n", buf);
                if (d) CFRelease(d);
                CFRelease(props);
            }
            shown++;
        }
        IOObjectRelease(e);
    }
    printf("-- %d entries shown\n", shown);
    return 0;
}
