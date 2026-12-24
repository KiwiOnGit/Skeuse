/*
 * Skeuse - iOS 6.1.4 on the iPhone 6s family (A9).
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

/* CydiaSubstrate tweak (mediaserverd): LED torch while recording video.
 *
 * The Camera app's video light calls -[AVCaptureFigVideoDevice setTorchMode:], which sends
 * {TorchMode = ForceTorchOn, TorchLevel = FLT_MAX} (the "use the default level" sentinel) to the
 * session recorder. In mediaserverd, Celestial's livesource_sendTorchCommand first refreshes the
 * live source's maximum torch level (livesource_updateTorchMaxLevel) from
 * OSThermalNotificationCurrentLevel() in libsystem_c: a thermal level of 0..9 gives a cap of 1.0,
 * 10 or more gives 0.0, and "unavailable" (-1) leaves the cap at its initial 0.0. With the cap at
 * 0.0 the FLT_MAX sentinel becomes 0.0, which equals the stored level (0.0), so Celestial skips the
 * kFigCaptureStreamProperty_TorchLevel property and reports success: the H6ISP.mediacapture plugin
 * never sees a TorchLevel and the LED stays off while recording.
 *
 * On this port the OS thermal notification state is not published, so
 * OSThermalNotificationCurrentLevel() returns -1. This tweak hooks it in mediaserverd and answers 0
 * ("normal") when the real call reports unavailable, so the cap becomes 1.0 and the plugin's
 * TorchLevel handler turns the LED on. Still-camera flash does not use this path.
 *
 * Shipped as SkeuseTorchFix.dylib plus a filter plist (Executables = mediaserverd) in
 * /Library/MobileSubstrate/DynamicLibraries/. Installed by tools/port_rootfs_6s.py for the 6s family.
 * Log: /private/var/tmp/skeuse_torchfix.log
 */

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LOG_PATH "/private/var/tmp/skeuse_torchfix.log"

static int (*g_orig_level)(void);
static int g_calls;

static void logmsg(const char *s) {
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    write(fd, s, strlen(s));
    write(fd, "\n", 1);
    close(fd);
}

static int hook_level(void) {
    int level = g_orig_level ? g_orig_level() : -1;
    if (level >= 0) return level;
    if (g_calls++ < 16) {
        char b[96];
        snprintf(b, sizeof b, "OSThermalNotificationCurrentLevel=%d -> 0 (call %d)", level, g_calls);
        logmsg(b);
    }
    return 0;
}

__attribute__((constructor))
static void skeuse_torchfix_init(void) {
    void *sub = dlopen("/usr/lib/libsubstrate.dylib", RTLD_NOW);
    void (*mshook)(void *, void *, void **) =
        sub ? (void (*)(void *, void *, void **))dlsym(sub, "MSHookFunction") : 0;
    if (!mshook) { logmsg("MSHookFunction missing; not hooked"); return; }
    void *sym = dlsym(RTLD_DEFAULT, "OSThermalNotificationCurrentLevel");
    if (!sym) { logmsg("OSThermalNotificationCurrentLevel missing; not hooked"); return; }
    mshook(sym, (void *)hook_level, (void **)&g_orig_level);
    logmsg("hooked OSThermalNotificationCurrentLevel");
}
