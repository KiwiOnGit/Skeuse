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

/* backboardd: iOS 6 MultitouchSupport power-cycles the touch IC across display sleep only if the driver publishes
 * DisablePowerForUILock; iOS 10's driver does not. Answer that one key as true. Off switch: /private/var/tmp/skeuse_no_mtpower. */
#include <string.h>
#include <unistd.h>
#include <stdint.h>
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFAllocatorRef;
extern const CFTypeRef kCFBooleanTrue;
extern unsigned char CFStringGetCString(CFStringRef, char *, long, uint32_t);
extern CFTypeRef IORegistryEntryCreateCFProperty(uint32_t, CFStringRef, CFAllocatorRef, uint32_t);
extern const char *getprogname(void);

static CFTypeRef my_IORegistryEntryCreateCFProperty(uint32_t e, CFStringRef k, CFAllocatorRef a, uint32_t o) {
    CFTypeRef r = IORegistryEntryCreateCFProperty(e, k, a, o);
    char b[32];
    if (!r && k && CFStringGetCString(k, b, sizeof b, 0x08000100) && !strcmp(b, "DisablePowerForUILock")
        && getprogname() && !strcmp(getprogname(), "backboardd") && access("/private/var/tmp/skeuse_no_mtpower", F_OK))
        return kCFBooleanTrue;
    return r;
}
__attribute__((used)) static const struct { const void *r, *o; } _ip_mtpower
    __attribute__((section("__DATA,__interpose"))) = { (const void *)my_IORegistryEntryCreateCFProperty, (const void *)IORegistryEntryCreateCFProperty };
