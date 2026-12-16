/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* iOS 7 only (the iOS 6 loader is ../skeuse_seploader.c, untouched). Loads /usr/standalone/firmware/sep-firmware.img4 into
 * AppleSEPManager (sel=7), tries the system keybag, and starts keybagd only if systembag.kb exists (keybagd reboots the
 * phone without one). The live SEP never reports its keystore endpoint on iOS 7, so skeuse_akoff.dylib (injected into every
 * launch daemon) fails AppleKeyStore opens at once instead of letting them block. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dlfcn.h>

typedef uint32_t mach_port_t, io_service_t, io_connect_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
extern void *IOServiceMatching(const char *name);
extern io_service_t IOServiceGetMatchingService(mach_port_t masterPort, void *matching);
extern kern_return_t IOServiceOpen(io_service_t service, mach_port_t owningTask, uint32_t type, io_connect_t *connect);
extern kern_return_t IOServiceClose(io_connect_t connect);
extern kern_return_t IOObjectRelease(io_service_t object);
extern kern_return_t IOConnectCallStructMethod(io_connect_t connection, uint32_t selector, const void *inputStruct, size_t inputStructCnt, void *outputStruct, size_t *outputStructCnt);

static void *read_file_all(const char *path, size_t *out_sz) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    off_t sz = lseek(fd, 0, SEEK_END);
    if (sz <= 0) { close(fd); return NULL; }
    lseek(fd, 0, SEEK_SET);
    void *buf = malloc((size_t)sz);
    if (!buf) { close(fd); return NULL; }
    size_t got = 0;
    while (got < (size_t)sz) {
        ssize_t r = read(fd, (char *)buf + got, (size_t)sz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    *out_sz = got;
    return buf;
}

#define SYSBAG "/private/var/keybags/systembag.kb"
#define KEYBAGD_PLIST "/System/Library/SkeuSELaunchDaemons/com.apple.mobile.keybagd.plist"

static void init_system_keybag(void) {
    int (*acc)(const char *, int) = (int (*)(const char *, int))dlsym(RTLD_DEFAULT, "access");
    if (acc && acc(SYSBAG, F_OK) == 0) { printf("skeuse_seploader: %s present\n", SYSBAG); return; }
    void *h = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_NOW);
    int (*create)(const void *, const char *) = h ? (int (*)(const void *, const char *))dlsym(h, "MKBKeyBagCreateSystem") : 0;
    if (!create) { printf("skeuse_seploader: MKBKeyBagCreateSystem not found\n"); return; }
    int (*mk)(const char *, mode_t) = (int (*)(const char *, mode_t))dlsym(RTLD_DEFAULT, "mkdir");
    if (mk) mk("/private/var/keybags", 0700);
    printf("skeuse_seploader: MKBKeyBagCreateSystem(no passcode) -> %d\n", create(0, "/private/var"));
}

static void start_keybagd(void) {
    int (*spawn)(int *, const char *, const void *, const void *, char *const[], char *const[]) =
        (int (*)(int *, const char *, const void *, const void *, char *const[], char *const[]))dlsym(RTLD_DEFAULT, "posix_spawn");
    int (*wait)(int, int *, int) = (int (*)(int, int *, int))dlsym(RTLD_DEFAULT, "waitpid");
    char *argv[] = { "/bin/launchctl", "load", KEYBAGD_PLIST, 0 };
    char *envp[] = { 0 };
    int pid = 0, status = -1;
    int rc = spawn ? spawn(&pid, argv[0], 0, 0, argv, envp) : -1;
    if (rc == 0 && wait) wait(pid, &status, 0);
    printf("skeuse_seploader: launchctl load keybagd -> spawn %d status %d\n", rc, status);
}

int main(void) {
    setvbuf(stdout, 0, _IONBF, 0);
    const char *path = "/usr/standalone/firmware/sep-firmware.img4";
    size_t got = 0;
    void *buf = read_file_all(path, &got);
    if (!buf) { printf("skeuse_seploader: open(%s) failed\n", path); return 1; }
    printf("skeuse_seploader: read %zu bytes from %s\n", got, path);

    io_service_t s = 0;
    for (int i = 0; i < 30; i++) {
        s = IOServiceGetMatchingService(0, IOServiceMatching("AppleSEPManager"));
        if (s) break;
        usleep(100000);
    }
    if (!s) { free(buf); printf("skeuse_seploader: AppleSEPManager not found\n"); return 1; }

    io_connect_t c = 0;
    kern_return_t kr = IOServiceOpen(s, mach_task_self_, 0, &c);
    printf("skeuse_seploader: IOServiceOpen -> 0x%x conn=0x%x\n", kr, c);
    if (kr == 0 && c) {
        kr = IOConnectCallStructMethod(c, 7, buf, got, 0, 0);
        printf("skeuse_seploader: loadSEP(sel=7) -> 0x%x\n", kr);
        IOServiceClose(c);
    }
    IOObjectRelease(s);
    free(buf);

    if (kr == 0) init_system_keybag();
    int (*acc)(const char *, int) = (int (*)(const char *, int))dlsym(RTLD_DEFAULT, "access");
    if (acc && acc(SYSBAG, F_OK) == 0) start_keybagd();  /* keybagd reboots the phone without a bag */
    return kr != 0;
}
