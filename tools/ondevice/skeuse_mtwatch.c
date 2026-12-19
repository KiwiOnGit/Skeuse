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

/* skeuse_mtwatch: touch controller power management for Skeuse on the iPhone SE.
 * iOS 6 MultitouchHID powers the N1 touch IC off for screen sleep and back on at wake, then waits for
 * "device bootloaded" before it applies its detection mode. On Skeuse that power switching depends on
 * DisablePowerForUILock (libSkeuSECompat's skeuse_mtpower); when it does not take effect, the IC is never
 * power-cycled, "bootloaded" never comes and touch is dead after a wake (seen on Skeuse v1.2.8: no
 * dpmuLDOSelect=0x2 toggles from backboardd at all). So do it here:
 *  - display off  -> touch IC power off (also keeps it from wedging when the LCD LDO drops under it)
 *  - display on   -> touch IC power off/on, on EVERY wake however short (a 1 s lock/unlock used to be missed)
 *  - backboardd or SpringBoard restart -> power-cycle once, ~3 s later.
 * Runs without libSkeuSECompat (its plist clears DYLD_INSERT_LIBRARIES): with it injected,
 * IOServiceGetMatchingServices fails with 0xE00002C7 in this job and no device is found.
 * Off switch: /private/var/tmp/skeuse_mtwatch_off */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <notify.h>
#include <time.h>
#include <poll.h>
#include <stdint.h>
/* stdout goes to the log file in the launchd plist */
#define LOG(...) do { printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)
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
/* touch IC state straight from the driver: isPowerEnabled and getReport(0x70) (see skeuse_mtstate) */
static void ic_state(char *buf, size_t len) {
    static void *iok;
    if (!iok) iok = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    uint32_t *master = iok ? dlsym(iok, "kIOMasterPortDefault") : NULL;
    void *(*matching)(const char *) = iok ? dlsym(iok, "IOServiceMatching") : NULL;
    uint32_t (*getsvc)(uint32_t, void *) = iok ? dlsym(iok, "IOServiceGetMatchingService") : NULL;
    int (*open_)(uint32_t, uint32_t, uint32_t, uint32_t *) = iok ? dlsym(iok, "IOServiceOpen") : NULL;
    int (*call)(uint32_t, uint32_t, const void *, size_t, void *, size_t *) = iok ? dlsym(iok, "IOConnectCallStructMethod") : NULL;
    int (*close_)(uint32_t) = iok ? dlsym(iok, "IOServiceClose") : NULL;
    int (*rel)(uint32_t) = iok ? dlsym(iok, "IOObjectRelease") : NULL;
    extern uint32_t mach_task_self_;
    if (!master || !matching || !getsvc || !open_ || !call) { snprintf(buf, len, "no IOKit"); return; }
    uint32_t sv = getsvc(*master, matching("AppleMultitouchN1SPI")), c = 0;
    if (!sv || open_(sv, mach_task_self_, 0, &c)) { snprintf(buf, len, "open failed"); if (sv && rel) rel(sv); return; }
    uint32_t in[130], out[130]; size_t n = 0x204;
    memset(in, 0, sizeof in); memset(out, 0, sizeof out); in[0] = 3;
    int r1 = call(c, 4, in, 0x204, out, &n); uint32_t pw = out[1];
    memset(in, 0, sizeof in); memset(out, 0, sizeof out); in[0] = 0x70; n = 0x208;
    int r2 = call(c, 1, in, 0x208, out, &n);
    snprintf(buf, len, "power %#x/%u report70 %#x/%08x", r1, pw, r2, out[0]);
    if (close_) close_(c); if (rel) rel(sv);
}
static void log_health(MTDeviceRef d, const char *when) {
    int (*alive)(MTDeviceRef) = dlsym(mth, "MTDeviceIsAlive"), (*ready)(MTDeviceRef) = dlsym(mth, "MTDeviceDriverIsReady");
    int (*avail)(MTDeviceRef) = dlsym(mth, "MTDeviceIsAvailable"), (*crit)(MTDeviceRef, unsigned *) = dlsym(mth, "MTDeviceGetCriticalErrors");
    unsigned e = 0; if (crit) crit(d, &e);
    char ic[96]; ic_state(ic, sizeof ic);
    LOG("skeuse_mtwatch: %s: alive %d available %d ready %d criticalErrors 0x%x, IC %s", when,
           alive ? alive(d) : -1, avail ? avail(d) : -1, ready ? ready(d) : -1, e, ic);
}
static MTDeviceRef dev;   /* opened once and kept (each MTDeviceCreate* opens a new driver client) */
static MTDeviceRef device(int fresh) {
    int tries = 0, how = 0;
    if (fresh) dev = NULL;   /* old one leaks on purpose: releasing a device MultitouchHID shares is not worth the risk */
    for (; !dev && tries < 10; tries++) { if ((dev = get_device(&how))) break; sleep(1); }
    if (!dev) LOG("skeuse_mtwatch: no multitouch device after %d tries", tries);
    return dev;
}
static int cycle(int (*setpow)(MTDeviceRef, int), const char *why, int log_state) {
    MTDeviceRef d = device(0);
    if (!d) return -1;
    if (log_state) log_health(d, why);
    int a = setpow(d, 0);
    usleep(100000);
    int b = setpow(d, 1);
    LOG("skeuse_mtwatch: %s, touch controller power-cycled (%d,%d)", why, a, b);
    return 0;
}

int main(void) {
    void *h = mth = dlopen("/System/Library/PrivateFrameworks/MultitouchSupport.framework/MultitouchSupport", RTLD_NOW);
    create = h ? dlsym(h, "MTDeviceCreateDefault") : NULL;
    createList = h ? dlsym(h, "MTDeviceCreateList") : NULL;
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_NOW);
    arrCount = cf ? dlsym(cf, "CFArrayGetCount") : NULL;
    arrGet = cf ? dlsym(cf, "CFArrayGetValueAtIndex") : NULL;
    int (*setpow)(MTDeviceRef, int) = h ? dlsym(h, "MTDevicePowerSetEnabled") : NULL;
    if ((!create && !createList) || !setpow) { LOG("skeuse_mtwatch: MultitouchSupport symbols missing"); sleep(3600); return 1; }
    { int how; MTDeviceRef t = get_device(&how);
      LOG("skeuse_mtwatch: started, device at start %p (method %d)", t, how);
      dev = t; }
    /* backboardd or SpringBoard restarting both leave touch dead until a power-cycle (SpringBoard: seen
     * 2026-12-18, backboardd survived, touches went to the dead SpringBoard's port until a reset). */
    pid_t last_bb = find_pid("backboardd"), last_sb = find_pid("SpringBoard");   /* the ones running at our start are left alone */
    int disp_tok = -1, disp_fd = -1, fd_tok = -1; uint64_t disp = 1; time_t off_since = 0;
    notify_register_check("com.apple.iokit.hid.displayStatus", &disp_tok);
    /* wake up the moment backboardd posts a display change, not on the next poll */
    notify_register_file_descriptor("com.apple.iokit.hid.displayStatus", &disp_fd, 0, &fd_tok);
    time_t last_pid_check = 0;
    if (disp_tok >= 0) notify_get_state(disp_tok, &disp);
    for (unsigned n = 0;; n++) {
        int posts = 0;
        if (disp_fd >= 0) {
            struct pollfd pf = { disp_fd, POLLIN, 0 };
            while (poll(&pf, 1, posts ? 0 : 2000) > 0 && (pf.revents & POLLIN)) {   /* drain: count every post */
                int t; if (read(disp_fd, &t, sizeof t) != sizeof t) break;
                posts++;
            }
        } else usleep(500000);
        if (disp_tok >= 0) {
            uint64_t st = disp; notify_get_state(disp_tok, &st);
            int off = access("/private/var/tmp/skeuse_mtwatch_off", 0) == 0;
            /* backboardd posts only on a change, so a post that finds the screen on is a wake even if we
             * never saw the "off" in between (lock+unlock inside one poll) */
            int woke = st != 0 && (disp == 0 || posts > 0);
            if (st == 0 && disp != 0) {
                off_since = time(NULL);
                if (!off && device(0)) {
                    int a = setpow(dev, 0);
                    LOG("skeuse_mtwatch: screen off, touch controller powered off (%d)", a);
                }
            } else if (woke && !off) {
                char why[64]; snprintf(why, sizeof why, "screen on after %ld s off", off_since ? (long)(time(NULL) - off_since) : -1L);
                cycle(setpow, why, 0);
            }
            disp = st;
        }
        if (time(NULL) - last_pid_check < 2) continue;   /* pid check every 2 s */
        last_pid_check = time(NULL);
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
        if (bb_new) device(1);   /* new backboardd: take a fresh device handle */
        cycle(setpow, why, 1);
    }
}
