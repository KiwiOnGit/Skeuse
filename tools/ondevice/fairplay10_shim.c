/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* libSkeuSEFairPlay10.dylib: arm64 shim for iOS 10.2.1 fairplayd.H2 (skeuse_fairplayd10) under iOS 6.
 * The binary binds its imports with addends (slot = function + addend), so DYLD_INTERPOSE never matches;
 * patch the slots directly (addresses from tools/macho_binds.py, 14D27 only). Per-process effects:
 * - container_system_path_for_identifier -> /private/var/skeuse/containers/<id> (no containermanagerd)
 * - open(SystemVersion.plist) -> iOS 10 copy at SKEUSE_SYSVER
 * - every other import it uses before exiting is logged to /private/var/tmp/skeuse_fp10.log */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <mach-o/dyld.h>

#define LOGP "/private/var/tmp/skeuse_fp10.log"
#define BASE "/private/var/skeuse/containers"
#define SYSVER "/usr/share/skeuse/SystemVersion10.plist"

static void L(const char *fmt, ...) {
    char b[600];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    int fd = open(LOGP, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0 && n > 0) { (void)write(fd, b, (size_t)n); (void)write(fd, "\n", 1); }
    if (fd >= 0) close(fd);
}

typedef struct { uint64_t va, add; void *orig; } slot_t;
#define SLOT(a, b) { (a), (b), 0 }
static slot_t S_open = SLOT(0x1011886f8, 0x1f2a313b), S_lstat = SLOT(0x101189778, 0x644e5eab),
    S_odp = SLOT(0x101185d58, 0x51a900f), S_ptrace = SLOT(0x101189c48, 0x3dce4143),
    S_mg = SLOT(0x1011896b0, 0x10ca3b8e), S_iorp = SLOT(0x101187e00, 0x5b477f52),
    S_pidpath = SLOT(0x101189c78, 0x1468d90b), S_cont = SLOT(0x101185ee0, 0x33091256),
    S_kq = SLOT(0x10118b040, 0x51e66ca), S_chk = SLOT(0x1011864e8, 0x7f75cf8f), S_lu = SLOT(0x10118c950, 2);

static const char *redir(const char *p) {
    return p && !strcmp(p, "/System/Library/CoreServices/SystemVersion.plist") && !access(SYSVER, R_OK) ? SYSVER : p;
}

static int h_open(const char *p, int fl, int mode) {
    const char *q = redir(p);
    int r = ((int (*)(const char *, int, int))S_open.orig)(q, fl, mode);
    L("open(%s%s, 0x%x) -> %d", p ? p : "?", q != p ? " [redirected]" : "", fl, r);
    return r;
}
static int h_lstat(const char *p, void *st) {
    int r = ((int (*)(const char *, void *))S_lstat.orig)(p, st);
    L("lstat(%s) -> %d", p ? p : "?", r);
    return r;
}
static int h_odp(const char *p, int fl, int cls, int dpf, int mode) {
    int r = ((int (*)(const char *, int, int, int, int))S_odp.orig)(p, fl, cls, dpf, mode);
    L("open_dprotected_np(%s, 0x%x) -> %d", p ? p : "?", fl, r);
    return r;
}
static int h_ptrace(int req, int pid, void *addr, int data) {
    int r = ((int (*)(int, int, void *, int))S_ptrace.orig)(req, pid, addr, data);
    L("ptrace(%d) -> %d", req, r);
    return r;
}
static void *h_mg(void *key) {
    void *r = ((void *(*)(void *))S_mg.orig)(key);
    char k[96] = "?";
    int (*get)(void *, char *, long, uint32_t) = (int (*)(void *, char *, long, uint32_t))dlsym(RTLD_DEFAULT, "CFStringGetCString");
    if (get) get(key, k, sizeof k, 0x08000100);
    L("MGCopyAnswer(%s) -> %s", k, r ? "value" : "NULL");
    return r;
}
static uint32_t h_iorp(uint32_t mp, const char *path) {
    uint32_t r = ((uint32_t (*)(uint32_t, const char *))S_iorp.orig)(mp, path);
    L("IORegistryEntryFromPath(%s) -> 0x%x", path ? path : "?", r);
    return r;
}
static int h_pidpath(int pid, void *buf, uint32_t sz) {
    int r = ((int (*)(int, void *, uint32_t))S_pidpath.orig)(pid, buf, sz);
    L("proc_pidpath(%d) -> %d %s", pid, r, r > 0 ? (char *)buf : "");
    return r;
}
static char *h_cont(const char *id, uint64_t *err) {
    char p[256];
    snprintf(p, sizeof p, BASE "/%s", id ? id : "x");
    mkdir(BASE, 0755);
    mkdir(p, 0755);
    if (err) *err = 1;
    L("container_system_path_for_identifier(%s) -> %s", id ? id : "?", p);
    return strdup(p);
}
static int h_kq(void) { int r = ((int (*)(void))S_kq.orig)(); L("kqueue() -> %d", r); return r; }
static int h_chk(unsigned bp, const char *n, unsigned *sp) {
    int r = ((int (*)(unsigned, const char *, unsigned *))S_chk.orig)(bp, n, sp);
    L("bootstrap_check_in(%s) -> %d", n ? n : "?", r);
    return r;
}
static int h_lu(unsigned bp, const char *n, unsigned *sp) {
    int r = ((int (*)(unsigned, const char *, unsigned *))S_lu.orig)(bp, n, sp);
    L("bootstrap_look_up(%s) -> %d", n ? n : "?", r);
    return r;
}

static void hook(intptr_t slide, slot_t *s, void *fn, const char *name) {
    uint64_t *p = (uint64_t *)(uintptr_t)(slide + s->va);
    s->orig = (void *)(uintptr_t)(*p - s->add);
    *p = (uint64_t)(uintptr_t)fn + s->add;
    (void)name;
}

static void at_exit(void) { L("atexit"); }

__attribute__((constructor)) static void fp10_init(void) {
    intptr_t sl = _dyld_get_image_vmaddr_slide(0);
    L("--- fp10 shim pid=%d slide=0x%lx", getpid(), (long)sl);
    hook(sl, &S_open, h_open, "open");        hook(sl, &S_lstat, h_lstat, "lstat");
    hook(sl, &S_odp, h_odp, "odp");           hook(sl, &S_ptrace, h_ptrace, "ptrace");
    hook(sl, &S_mg, h_mg, "mg");              hook(sl, &S_iorp, h_iorp, "iorp");
    hook(sl, &S_pidpath, h_pidpath, "pidpath"); hook(sl, &S_cont, h_cont, "cont");
    hook(sl, &S_kq, h_kq, "kq");              hook(sl, &S_chk, h_chk, "chk");
    hook(sl, &S_lu, h_lu, "lu");
    atexit(at_exit);
}
