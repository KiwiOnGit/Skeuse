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

// stdio-free logging for the on-device tools: iOS 6 printf/FILE output crashed inside __vfprintf
// in launchd jobs here (emulator, Dec 6), while snprintf + write is proven on the phone (skeuse_diag).
#pragma once
extern int snprintf(char *, unsigned long, const char *, ...);
extern long write(int, const void *, unsigned long);
static int g_logfd = 1;
#define printf(...) ({ char _lb[768]; int _ln = snprintf(_lb, sizeof _lb, __VA_ARGS__); \
    if (_ln > (int)sizeof _lb - 1) _ln = (int)sizeof _lb - 1; if (_ln > 0) write(g_logfd, _lb, (unsigned long)_ln); _ln; })
