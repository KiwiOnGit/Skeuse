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

/* Read-only touch IC state: isPowerEnabled (selector 4 cmd 3) and getReport(0x70) via AppleMultitouchSPIUserClient. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint32_t io_object_t;
extern const uint32_t kIOMasterPortDefault;
extern void *IOServiceMatching(const char *);
extern io_object_t IOServiceGetMatchingService(uint32_t, void *);
extern int IOServiceOpen(io_object_t, uint32_t, uint32_t, uint32_t *);
extern int IOConnectCallStructMethod(uint32_t, uint32_t, const void *, size_t, void *, size_t *);
extern uint32_t mach_task_self_;
int main(void) {
    io_object_t s = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleMultitouchN1SPI"));
    uint32_t c = 0;
    if (!s || IOServiceOpen(s, mach_task_self_, 0, &c)) { puts("open failed"); return 1; }
    uint32_t in[130], out[130]; size_t n;
    memset(in, 0, sizeof in); memset(out, 0, sizeof out); in[0] = 3; n = 0x204;
    int r = IOConnectCallStructMethod(c, 4, in, 0x204, out, &n);
    printf("isPowerEnabled ret=%#x out=%u %u %u\n", r, out[0], out[1], out[2]);
    memset(in, 0, sizeof in); memset(out, 0, sizeof out); in[0] = 0x70; n = 0x208;
    r = IOConnectCallStructMethod(c, 1, in, 0x208, out, &n);
    printf("getReport(0x70) ret=%#x out=%08x %08x %08x %08x\n", r, out[0], out[1], out[2], out[3]);
    return 0;
}
