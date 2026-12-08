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

/* usage: skeuse_hidkey <usagePage> <usage>  - injects a HID key press (e.g. 12 48 = Power) through IOHIDEventSystemClient. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <mach/mach_time.h>
typedef const void *CFTypeRef;
extern CFTypeRef IOHIDEventSystemClientCreate(CFTypeRef alloc);
extern CFTypeRef IOHIDEventCreateKeyboardEvent(CFTypeRef alloc, uint64_t ts, uint32_t page, uint32_t usage, int down, uint32_t opts);
extern void IOHIDEventSystemClientDispatchEvent(CFTypeRef c, CFTypeRef ev);
extern CFTypeRef kCFAllocatorDefault;
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    uint32_t pg = atoi(argv[1]), us = atoi(argv[2]);
    CFTypeRef c = IOHIDEventSystemClientCreate(kCFAllocatorDefault);
    if (!c) { puts("no client"); return 1; }
    for (int d = 1; d >= 0; d--) {
        CFTypeRef e = IOHIDEventCreateKeyboardEvent(kCFAllocatorDefault, mach_absolute_time(), pg, us, d, 0);
        if (!e) { puts("no event"); return 1; }
        IOHIDEventSystemClientDispatchEvent(c, e);
        usleep(120000);
    }
    puts("sent");
    return 0;
}
