/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* skeuse_ctping [service] [request]: one iOS 6 libxpc request to CommCenter, prints the reply.
 * skeuse_ctping -: sends to itself and dumps the raw iOS 6 wire bytes (handshake, then message). */
#include <stdio.h>
#include <dlfcn.h>

typedef void *xo;
typedef unsigned int mport;
extern mport bootstrap_port;
extern int bootstrap_check_in(mport, const char *, mport *);
extern int mach_msg(void *, int, unsigned, unsigned, mport, unsigned, mport);
extern int pthread_create(void *, void *, void *(*)(void *), void *);

static mport g_sniff;
static void *sniff(void *a) {  /* raw iOS 6 wire bytes: handshake, then the message */
    (void)a;
    static unsigned char b[4096];
    mport rp = g_sniff;
    for (int n = 0; n < 2; n++) {
    if (mach_msg(b, 2 /* RCV */, 0, sizeof b, rp, 0, 0)) return 0;
    if (n == 0) rp = *(mport *)(b + 28);  /* handshake moves us the client's message port */
    unsigned sz = *(unsigned *)(b + 4);
    printf("raw msg size %u id 0x%x bits 0x%x\n", sz, *(unsigned *)(b + 20), *(unsigned *)b);
    for (unsigned i = 0; i < sz && i < 512; i++) printf("%02x%s", b[i], (i % 32 == 31) ? "\n" : "");
    printf("\n");
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *svc = argc > 1 ? argv[1] : "com.apple.commcenter.xpc";
    const char *req = argc > 2 ? argv[2] : "kPostponementGetStatus";
    void *x = dlopen("/usr/lib/libSystem.B.dylib", RTLD_NOW);
    xo (*mk)(const char *, void *, unsigned long long) = (xo (*)(const char *, void *, unsigned long long))dlsym(x, "xpc_connection_create_mach_service");
    void (*seth)(xo, void *) = (void (*)(xo, void *))dlsym(x, "xpc_connection_set_event_handler");
    void (*resume)(xo) = (void (*)(xo))dlsym(x, "xpc_connection_resume");
    xo (*dict)(void *, void *, unsigned long) = (xo (*)(void *, void *, unsigned long))dlsym(x, "xpc_dictionary_create");
    void (*sets)(xo, const char *, const char *) = (void (*)(xo, const char *, const char *))dlsym(x, "xpc_dictionary_set_string");
    xo (*sync)(xo, xo) = (xo (*)(xo, xo))dlsym(x, "xpc_connection_send_message_with_reply_sync");
    char *(*desc)(xo) = (char *(*)(xo))dlsym(x, "xpc_copy_description");
    if (!mk || !sync) { printf("libxpc symbols missing\n"); return 1; }
    if (argc > 1 && argv[1][0] == '-') {
        svc = "com.skeuse.ctping.sniff";
        if (bootstrap_check_in(bootstrap_port, svc, &g_sniff)) { printf("check_in failed\n"); return 1; }
        static char th[64];
        pthread_create(th, 0, sniff, 0);
    }
    xo c = mk(svc, 0, 0);
    seth(c, ^(xo e) { (void)e; });
    resume(c);
    xo m = dict(0, 0, 0);
    sets(m, "kRequest", req);
    if (g_sniff) { void (*send)(xo, xo) = (void (*)(xo, xo))dlsym(x, "xpc_connection_send_message"); send(c, m);
        void (*sl)(unsigned) = (void (*)(unsigned))dlsym(x, "sleep"); sl(2); return 0; }
    xo r = sync(c, m);
    printf("%s %s -> %s\n", svc, req, r ? desc(r) : "(null)");
    return 0;
}
