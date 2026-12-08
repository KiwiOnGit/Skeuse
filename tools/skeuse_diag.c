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

#include <stdint.h>
#include <stddef.h>

extern int open(const char *path, int oflag, ...);
extern int close(int fd);
extern long write(int fd, const void *buf, size_t nbyte);
extern int fcntl(int fd, int cmd, ...);
extern void sync(void);
extern unsigned int sleep(unsigned int seconds);
extern int sysctl(int *name, unsigned int namelen, void *oldp, size_t *oldlenp, void *newp, size_t newlen);
extern int snprintf(char *str, size_t size, const char *fmt, ...);
extern void _exit(int status);
extern int reboot(int howto);
extern int strcmp(const char *a, const char *b);
extern void *malloc(size_t sz);
extern void free(void *p);

extern uint32_t mach_task_self_;
extern int task_for_pid(uint32_t target_tport, int pid, uint32_t *t);
extern int task_threads(uint32_t target_task, uint32_t **act_list, uint32_t *act_listCnt);
extern int thread_get_state(uint32_t target_act, int flavor, uint32_t *old_state, uint32_t *old_stateCnt);
extern int vm_read_overwrite(uint32_t target_task, uint32_t address, uint32_t size, uint32_t data, uint32_t *outsize);

#define O_WRONLY 0x0001
#define O_CREAT  0x0200
#define O_APPEND 0x0008
#define F_FULLFSYNC 51
#define KINFO_PROC_SZ 492
#define ARM_THREAD_STATE 1
#define ARM_THREAD_STATE_COUNT 17

static void dump_task_threads(int fd, int pid, const char *name) {
    char line[256];
    uint32_t task = 0;
    int kr = task_for_pid(mach_task_self_, pid, &task);
    int n = snprintf(line, sizeof(line), "\n--- %s[%d] task_for_pid kr=%d task=0x%x ---\n", name, pid, kr, task);
    if (n > 0) write(fd, line, (size_t)n);
    if (kr != 0) return;

    uint32_t *threads = NULL;
    uint32_t tcnt = 0;
    kr = task_threads(task, &threads, &tcnt);
    n = snprintf(line, sizeof(line), "  task_threads kr=%d count=%u\n", kr, tcnt);
    if (n > 0) write(fd, line, (size_t)n);
    if (kr != 0) return;

    for (uint32_t i = 0; i < tcnt && i < 16; i++) {
        uint32_t st[ARM_THREAD_STATE_COUNT];
        uint32_t sc = ARM_THREAD_STATE_COUNT;
        kr = thread_get_state(threads[i], ARM_THREAD_STATE, st, &sc);
        if (kr == 0) {
            /* r0..r12, sp(13), lr(14), pc(15), cpsr(16) */
            n = snprintf(line, sizeof(line),
                         "  thr[%u]: pc=0x%08x lr=0x%08x sp=0x%08x r7=0x%08x r0=0x%08x\n",
                         i, st[15], st[14], st[13], st[7], st[0]);
            if (n > 0) write(fd, line, (size_t)n);
            /* Walk r7 frame chain up to 10 frames */
            uint32_t fp = st[7];
            for (int f = 0; f < 10 && fp >= 0x1000 && (fp & 3) == 0; f++) {
                uint32_t pair[2] = {0, 0};
                uint32_t outsz = 0;
                if (vm_read_overwrite(task, fp, 8, (uint32_t)(uintptr_t)pair, &outsz) != 0 || outsz != 8)
                    break;
                n = snprintf(line, sizeof(line), "    bt[%d]: 0x%08x (fp=0x%08x)\n", f, pair[1], fp);
                if (n > 0) write(fd, line, (size_t)n);
                if (pair[0] <= fp) break;
                fp = pair[0];
            }
        }
    }
}

int main(void) {
    sleep(25);
    int fd = open("/var/log/skeuse_stacks.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    int mib[4] = { 1, 14, 0, 0 };
    size_t sz = 0;

    if (fd >= 0 && sysctl(mib, 3, NULL, &sz, NULL, 0) == 0 && sz > 0 && sz < 1024 * 1024) {
        uint8_t *buf = (uint8_t *)malloc(sz);
        if (buf) {
            if (sysctl(mib, 3, buf, &sz, NULL, 0) == 0) {
                size_t cnt = sz / KINFO_PROC_SZ;
                char hdr[128];
                int hn = snprintf(hdr, sizeof(hdr), "=== SKEUSE_DIAG v2 procs=%zu ===\n", cnt);
                if (hn > 0) write(fd, hdr, (size_t)hn);
                for (size_t i = 0; i < cnt; i++) {
                    uint8_t *kp = buf + i * KINFO_PROC_SZ;
                    int32_t pid = *(int32_t *)(kp + 24);
                    char comm[17];
                    for (int j = 0; j < 16; j++) comm[j] = (char)kp[163 + j];
                    comm[16] = 0;
                    int pn = snprintf(hdr, sizeof(hdr), "  pid=%d %s\n", (int)pid, comm);
                    if (pn > 0) write(fd, hdr, (size_t)pn);
                }
                for (size_t i = 0; i < cnt; i++) {
                    uint8_t *kp = buf + i * KINFO_PROC_SZ;
                    int32_t pid = *(int32_t *)(kp + 24);
                    char comm[17];
                    for (int j = 0; j < 16; j++) comm[j] = (char)kp[163 + j];
                    comm[16] = 0;
                    if (strcmp(comm, "backboardd") == 0 ||
                        strcmp(comm, "SpringBoard") == 0 ||
                        strcmp(comm, "lockdownd") == 0 ||
                        strcmp(comm, "Setup") == 0 ||
                        strcmp(comm, "PurpleBuddy") == 0) {
                        dump_task_threads(fd, (int)pid, comm);
                    }
                }
            }
            free(buf);
        }
    }
    if (fd >= 0) {
        fcntl(fd, F_FULLFSYNC);
        close(fd);
    }
    int cfd = open("/dev/console", O_WRONLY);
    if (cfd >= 0) {
        write(cfd, "\n=== SKEUSE_DIAG DONE (FLUSHED TO NAND) ===\n", 44);
        close(cfd);
    }
    sync();
    reboot(0);
    _exit(0);
    return 0;
}
