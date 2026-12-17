/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* BTServer fixes for AirPods (armv7s, iOS 6.1.4, MobileBluetooth-85.10.1). Injected only into BTServer
 * (DYLD_INSERT_LIBRARIES in com.apple.BTServer.plist). Off switch: /private/var/tmp/skeuse_no_btfix.
 *
 * Both bugs were found and described by Dane Bentley (ios6-airpods-fix, MIT) on an iPod touch 4; the code
 * addresses below are this armv7s build's.
 *
 * 1. A2DP clock. The send loop writes the RTP timestamp from a global (0x15c794) and the caller adds the
 *    packet's duration afterwards; nothing moves it while no audio is sent. A song change or a pause leaves a
 *    silent gap with the stream open, so every later packet is that far behind real time and AirPods drop them
 *    all. Before each packet we set the global to a sample clock (1024 per AAC frame, 44.1 kHz) that jumps across
 *    a gap. A stream start zeroes the global, which restarts the clock.
 * 2. Hands-free battery report. AirPods end every AT command with CR except AT+IPHONEACCEV, which arrives as a
 *    frame with no terminator. The parser (state, bytes, length) holds it, never answers OK, and the AirPods
 *    drop the channel after 10 s. A command still open (state+0xc == 3) when its frame ends is closed with CR.
 *
 * Substrate's MSHookFunction does nothing on this kernel, so this carries its own Thumb-2 hooker (see
 * skeuse_veteris.c): the first bytes of the target are replaced by `ldr.w pc,[pc,#0]; .word repl`, and a trampoline
 * in a reserved __TEXT page runs the copied bytes and jumps back. Code pages are made writable with vm_protect. */
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

extern const char *getprogname(void);

enum {
    kBuildPacket = 0x11aa8,
    kTimestamp = 0x15c794,
    kParse = 0xef5b4,
    kRate = 44100,
    kFrame = 1024,
    kInCommand = 3,
};
static const double kGap = .1;   /* seconds; packets normally leave every 23 ms, in small bursts */

__asm__(".section __TEXT,__skeuse_btr,regular,pure_instructions\n.p2align 14\n.globl _skeuse_bt_pool\n_skeuse_bt_pool:\n.space 16384\n.text\n");
extern unsigned char skeuse_bt_pool[16384];   /* a whole 16 KB kernel page: vm_protect works on those, so no running code may share it */
static unsigned g_used;

typedef int (*vm_protect_t)(unsigned, unsigned long, unsigned long, int, int);

/* Replace the Thumb function at `fn` (4-aligned) with `repl`; `n` bytes (8 or 10, ending on an instruction
 * boundary, all position independent) are copied to the trampoline returned in *orig. */
static int hook(const uint8_t *fn, void *repl, void **orig, unsigned n) {
    vm_protect_t vp = (vm_protect_t)dlsym(RTLD_DEFAULT, "vm_protect");
    unsigned *task = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
    void (*ic)(void *, unsigned long) = (void (*)(void *, unsigned long))dlsym(RTLD_DEFAULT, "sys_icache_invalidate");
    if (!vp || !task || !ic || ((uintptr_t)fn & 3) || g_used + 32 > sizeof skeuse_bt_pool) return 0;

    uint8_t *tr = skeuse_bt_pool + g_used;
    if (vp(*task, (unsigned long)skeuse_bt_pool, 0x4000, 0, 0x7 | 0x10)) return 0;
    g_used += 32;
    memcpy(tr, fn, n);
    for (unsigned i = n; i < 12; i += 2) { tr[i] = 0x00; tr[i + 1] = 0xbf; }   /* nop */
    static const uint8_t jump[4] = { 0xdf, 0xf8, 0x00, 0xf0 };                  /* ldr.w pc, [pc, #0] */
    memcpy(tr + 12, jump, 4);
    uint32_t back = (uint32_t)(uintptr_t)fn + n + 1;
    memcpy(tr + 16, &back, 4);
    vp(*task, (unsigned long)skeuse_bt_pool, 0x4000, 0, 0x5);
    ic(tr, 32);

    unsigned long page = (unsigned long)fn & ~0xfffUL;
    if (vp(*task, page, 0x2000, 0, 0x7 | 0x10)) return 0;
    uint8_t *f = (uint8_t *)fn;
    uint32_t r = (uint32_t)(uintptr_t)repl;
    memcpy(f, jump, 4);
    memcpy(f + 4, &r, 4);
    vp(*task, page, 0x2000, 0, 0x5);
    ic(f, 8);
    *orig = (void *)((uintptr_t)tr | 1u);
    return 1;
}

static int (*orig_build)(int, int, int, int, int, int, int, int);
static volatile uint32_t *gTimestamp;
static uint32_t gWritten, gClock;
static uint64_t gLast;
static double gTicks;
static uint64_t (*mach_time)(void);

static int clock_build(int a, int b, int c, int d, int e, int f, int g, int h) {
    uint64_t now = mach_time();
    uint32_t seen = *gTimestamp;
    if (!gLast || seen < gWritten) {
        gClock = 0;   /* a new stream: the send loop set the global back to 0 */
    } else {
        double away = (now - gLast) * gTicks;
        gClock += kFrame;
        if (away > kGap) {
            gClock += (uint32_t)((away - (double)kFrame / kRate) * kRate);
            syslog(LOG_NOTICE, "skeuse_btfix: %.2f s without audio, timestamp moved on", away);
        }
    }
    gLast = now;
    *gTimestamp = gWritten = gClock;
    return orig_build(a, b, c, d, e, f, g, h);
}

static int (*orig_parse)(uint8_t *, const uint8_t *, uint32_t);

static int line_end_parse(uint8_t *state, const uint8_t *bytes, uint32_t length) {
    int result = orig_parse(state, bytes, length);
    if (result == 0 && state[0xc] == kInCommand) {
        static const uint8_t cr = '\r';
        result = orig_parse(state, &cr, 1);
        syslog(LOG_NOTICE, "skeuse_btfix: closed an AT command that arrived without CR");
    }
    return result;
}

__attribute__((constructor)) static void skeuse_btfix_init(void) {
    const char *prog = getprogname();
    if (!prog || strcmp(prog, "BTServer") != 0) return;
    if (access("/private/var/tmp/skeuse_no_btfix", F_OK) == 0) return;

    intptr_t (*get_slide)(uint32_t) = (intptr_t (*)(uint32_t))dlsym(RTLD_DEFAULT, "_dyld_get_image_vmaddr_slide");
    if (!get_slide) return;
    intptr_t slide = get_slide(0);
    const uint8_t *build = (const uint8_t *)(kBuildPacket + slide);
    const uint8_t *parse = (const uint8_t *)(kParse + slide);
    /* push {r4-r7,lr}; add r7,sp,#0xc; sub sp,#0x24; movw r5; movw r4,#0xacb4 ... movt r4,#0x14 (the global, pc-relative) */
    static const uint8_t build_head[] = { 0xf0, 0xb5, 0x03, 0xaf, 0x89, 0xb0, 0x47, 0xf2, 0x90, 0x25 };
    static const uint8_t build_lo[] = { 0x4a, 0xf6, 0xb4, 0x44 }, build_hi[] = { 0xc0, 0xf2, 0x14, 0x04 };
    /* push {r4-r7,lr}; add r7,sp,#0xc; push.w {r8,sl,fp}; sub sp,#4; mov r4,r0 */
    static const uint8_t parse_head[] = { 0xf0, 0xb5, 0x03, 0xaf, 0x2d, 0xe9, 0x00, 0x0d, 0x81, 0xb0, 0x04, 0x46 };

    if (!memcmp(build, build_head, sizeof build_head) && !memcmp(build + 0x1c, build_lo, 4) &&
        !memcmp(build + 0x24, build_hi, 4)) {
        struct { uint32_t numer, denom; } tb;
        int (*tbinfo)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "mach_timebase_info");
        mach_time = (uint64_t (*)(void))dlsym(RTLD_DEFAULT, "mach_absolute_time");
        if (!tbinfo || !mach_time || tbinfo(&tb) || !tb.denom) return;
        gTicks = (double)tb.numer / tb.denom / 1e9;
        gTimestamp = (volatile uint32_t *)(kTimestamp + slide);
        syslog(LOG_NOTICE, hook(build, (void *)clock_build, (void **)&orig_build, 10)
               ? "skeuse_btfix: A2DP clock loaded" : "skeuse_btfix: A2DP clock hook failed");
    } else {
        syslog(LOG_NOTICE, "skeuse_btfix: unknown BTServer build, A2DP clock not loaded");
    }
    if (!memcmp(parse, parse_head, sizeof parse_head)) {
        syslog(LOG_NOTICE, hook(parse, (void *)line_end_parse, (void **)&orig_parse, 8)
               ? "skeuse_btfix: AT line end loaded" : "skeuse_btfix: AT line end hook failed");
    } else {
        syslog(LOG_NOTICE, "skeuse_btfix: unknown BTServer build, AT line end not loaded");
    }
}
