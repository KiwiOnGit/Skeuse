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

/* skeuse_mtwatch: when backboardd (re)starts, the multitouch controller is already running, so
 * MultitouchHID never sees "device bootloaded" and touch can stay half-initialised until the next
 * screen lock.  Watch backboardd's pid; ~3 s after it changes, power-cycle the controller once
 * (what a lock/unlock does), which makes MultitouchHID apply its detection mode.
 * Runs without libSkeuSECompat (its plist clears DYLD_INSERT_LIBRARIES): with it injected,
 * IOServiceGetMatchingServices fails with 0xE00002C7 in this job and no device is found.
 * Also: after the screen has been off (seen after only 49 s) the controller sometimes doesn't come back (touch dead,
 * nothing restarted, health flags all still report OK). So power-cycle it on every wake.
 * Off switch: /private/var/tmp/skeuse_mtwatch_off */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <notify.h>
#include <time.h>
#define LONG_SLEEP 2   /* any real screen-off: touch has died after only 49 s off */
typedef void *MTDeviceRef;
typedef const void *CFArrayRef;
static MTDeviceRef (*create)(void);
static CFArrayRef (*createList)(void);
static long (*arrCount)(CFArrayRef);
static const void *(*arrGet)(CFArrayRef, long);
static MTDeviceRef get_device(int *how) {
    MTDeviceRef d = create ? create() : NULL;
    *how = 1;
    if (!d && createList && arrCount && arrGet) {
        CFArrayRef a = createList();
        *how = 2;
        if (a && arrCount(a) > 0) d = (MTDeviceRef)arrGet(a, 0);   /* list stays retained: we keep the device */
    }
    return d;
}

static pid_t find_pid(const char *name) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 };
    size_t len = 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0) return -1;
    len += 64 * sizeof(struct kinfo_proc);
    struct kinfo_proc *kp = malloc(len);
    if (!kp) return -1;
    pid_t pid = 0;
    if (sysctl(mib, 3, kp, &len, NULL, 0) == 0) {
        for (size_t i = 0; i < len / sizeof(*kp); i++) {
            const char *c = kp[i].kp_proc.p_comm; const char *n = name;
            while (*c && *c == *n) { c++; n++; }
            if (*c == 0 && *n == 0) { pid = kp[i].kp_proc.p_pid; break; }
        }
    }
    free(kp);
    return pid;
}

static void *mth;
static void log_health(MTDeviceRef d, const char *when) {
    int (*alive)(MTDeviceRef) = dlsym(mth, "MTDeviceIsAlive"), (*ready)(MTDeviceRef) = dlsym(mth, "MTDeviceDriverIsReady");
    int (*avail)(MTDeviceRef) = dlsym(mth, "MTDeviceIsAvailable"), (*crit)(MTDeviceRef, unsigned *) = dlsym(mth, "MTDeviceGetCriticalErrors");
    unsigned e = 0; if (crit) crit(d, &e);
    printf("skeuse_mtwatch: %s: alive %d available %d ready %d criticalErrors 0x%x\n", when,
           alive ? alive(d) : -1, avail ? avail(d) : -1, ready ? ready(d) : -1, e);
}
static void cycle(int (*setpow)(MTDeviceRef, int), const char *why) {
    MTDeviceRef d = NULL; int tries = 0, how = 0;
    for (; tries < 10 && !(d = get_device(&how)); tries++) sleep(1);
    if (!d) { printf("skeuse_mtwatch: no multitouch device after %d tries\n", tries); fflush(stdout); return; }
    log_health(d, why);
    int a = setpow(d, 0);
    usleep(300000);
    int b = setpow(d, 1);
    printf("skeuse_mtwatch: %s, touch controller power-cycled (%d,%d) after %d retries\n", why, a, b, tries);
    fflush(stdout);
}

int main(void) {
    void *h = mth = dlopen("/System/Library/PrivateFrameworks/MultitouchSupport.framework/MultitouchSupport", RTLD_NOW);
    create = h ? dlsym(h, "MTDeviceCreateDefault") : NULL;
    createList = h ? dlsym(h, "MTDeviceCreateList") : NULL;
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    arrCount = cf ? dlsym(cf, "CFArrayGetCount") : NULL;
    arrGet = cf ? dlsym(cf, "CFArrayGetValueAtIndex") : NULL;
    int (*setpow)(MTDeviceRef, int) = h ? dlsym(h, "MTDevicePowerSetEnabled") : NULL;
    if ((!create && !createList) || !setpow) { printf("skeuse_mtwatch: MultitouchSupport symbols missing\n"); fflush(stdout); sleep(3600); return 1; }
    { int how; MTDeviceRef t = get_device(&how);
      printf("skeuse_mtwatch: started, device at start %p (method %d)\n", t, how); fflush(stdout); }
    /* a SpringBoard restart alone (backboardd surviving) also leaves touch dead until a power-cycle */
    pid_t last_bb = find_pid("backboardd"), last_sb = find_pid("SpringBoard");   /* the ones running at our start are left alone */
    int disp_tok = -1; uint64_t disp = 1; time_t off_since = 0;
    notify_register_check("com.apple.iokit.hid.displayStatus", &disp_tok);   /* backboardd posts 0/1 */
    for (unsigned n = 0;; n++) {
        usleep(500000);
        if (disp_tok >= 0) {   /* screen wake after a long sleep */
            uint64_t st = disp; notify_get_state(disp_tok, &st);
            if (st == 0 && disp != 0) off_since = time(NULL);
            if (st != 0 && disp == 0 && off_since) {
                long off = (long)(time(NULL) - off_since);
                if (off >= LONG_SLEEP && access("/private/var/tmp/skeuse_mtwatch_off", 0) != 0) {
                    char why[64]; snprintf(why, sizeof why, "screen on after %ld s off", off);
                    cycle(setpow, why);
                }
            }
            disp = st;
        }
        if (n % 4) continue;   /* pid check every 2 s */
        pid_t bb = find_pid("backboardd"), sb = find_pid("SpringBoard");
        int bb_new = bb > 0 && bb != last_bb, sb_new = sb > 0 && sb != last_sb;
        if (bb > 0) last_bb = bb;
        if (sb > 0) last_sb = sb;
        if (!bb_new && !sb_new) continue;
        const char *who = bb_new ? "backboardd" : "SpringBoard";
        pid_t p = bb_new ? bb : sb;
        sleep(3);   /* let MultitouchHID open the device and defer its detection mode */
        if (access("/private/var/tmp/skeuse_mtwatch_off", 0) == 0) continue;
        if (find_pid(who) != p) continue;
        char why[64]; snprintf(why, sizeof why, "%s pid %d started", who, (int)p);
        cycle(setpow, why);
    }
}
