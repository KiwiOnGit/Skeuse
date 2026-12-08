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

/* usage: skeuse_launch <bundle-id> - launches an app through SpringBoardServices. */
#include <stdio.h>
typedef const void *CFTypeRef;
extern CFTypeRef CFStringCreateWithCString(CFTypeRef, const char *, unsigned);
extern int SBSLaunchApplicationWithIdentifier(CFTypeRef, int);
extern const char *SBSApplicationLaunchingErrorString(int);
extern CFTypeRef kCFAllocatorDefault;
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int r = SBSLaunchApplicationWithIdentifier(CFStringCreateWithCString(kCFAllocatorDefault, argv[1], 0x08000100), 0);
    printf("%s -> %d %s\n", argv[1], r, r ? SBSApplicationLaunchingErrorString(r) : "ok");
    return r != 0;
}
