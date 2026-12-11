/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* Read-only: raw AppleKeyStore lock state, iOS 6 shape (sel 17/14, scalar out) and iOS 10 shape (sel 17, DER out). */
#include <stdio.h>
#include <stdint.h>
#include <dlfcn.h>

typedef uint32_t mach_port_t, io_service_t, io_connect_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
extern void *IOServiceMatching(const char *name);
extern io_service_t IOServiceGetMatchingService(mach_port_t, void *);
extern kern_return_t IOServiceOpen(io_service_t, mach_port_t, uint32_t, io_connect_t *);
typedef kern_return_t (*callM_t)(io_connect_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);

int main(void) {
    callM_t callM = (callM_t)dlsym(RTLD_DEFAULT, "IOConnectCallMethod");
    io_connect_t c = 0;
    if (!callM || IOServiceOpen(IOServiceGetMatchingService(0, IOServiceMatching("AppleKeyStore")), mach_task_self_, 0, &c) || !c) { printf("open failed\n"); return 1; }
    uint32_t sels[2] = { 17, 14 };
    for (int i = 0; i < 2; i++) {
        uint64_t out[4] = { 0 }; uint32_t n = 1;
        kern_return_t kr = callM(c, sels[i], 0, 0, 0, 0, out, &n, 0, 0);
        printf("sel %u () -> 0x%x n=%u state=0x%llx\n", sels[i], kr, n, out[0]);
        for (int64_t h = -1; h <= 1; h++) {
            uint64_t in[1] = { (uint64_t)h }; out[0] = 0; n = 1;
            kr = callM(c, sels[i], in, 1, 0, 0, out, &n, 0, 0);
            printf("sel %u (h=%lld) -> 0x%x n=%u state=0x%llx\n", sels[i], h, kr, n, out[0]);
        }
    }
    /* iOS 10 shape: sel 17, 1 scalar in (bag handle), DER struct out. */
    for (int64_t h = -2; h <= 1; h++) {
        static unsigned char buf[4096]; size_t sz = sizeof(buf);
        uint64_t in[1] = { (uint64_t)h };
        kern_return_t kr = callM(c, 17, in, 1, 0, 0, 0, 0, buf, &sz);
        printf("sel 17 iOS10 (h=%lld) -> 0x%x %zu B:", h, kr, kr ? 0 : sz);
        for (size_t i = 0; !kr && i < sz && i < 160; i++) printf(" %02x", buf[i]);
        printf("\n");
    }
    return 0;
}
