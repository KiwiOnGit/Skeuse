/* Skeuse dev probe: static pid 1 (no dyld). Remounts / rw, logs to /skeuse_boot.log, forks+execs /sbin/launchd.dyn, logs its wait status. */
typedef unsigned int u32;
#ifndef ROOTDEV
#define ROOTDEV "/dev/disk0s1s1"
#endif
static int sc(int n, int a, int b, int c, int d) {
    register int r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c, r3 __asm__("r3") = d, r12 __asm__("r12") = n;
    __asm__ volatile("svc #0x80" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r12) : "memory", "cc");
    return r0;
}
static char buf[512]; static int bl;
static void put(const char *t) { while (*t) buf[bl++] = *t++; }
static void hx(u32 v) { for (int i = 0; i < 8; i++) buf[bl++] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15]; buf[bl++] = ' '; }
static void flush(void) {
    int fd = sc(5, (int)"/skeuse_boot.log", 0x209, 0644, 0);
    sc(4, fd, (int)buf, bl, 0); sc(95, fd, 0, 0, 0); sc(6, fd, 0, 0, 0); bl = 0;
}
void cmain(int *sp) {
    int argc = sp[1]; char **argv = (char **)(sp + 2);  /* entered as the dylinker: [mach_header, argc, argv...] */ char **envp = argv + argc + 1;
    u32 ma[8] = {(u32)ROOTDEV, 0xffffffff, 0xffffffff, 0, 0, 0, 0, 0};
    put("PROBE pid="); hx(sc(20, 0, 0, 0, 0));
    put("remount="); hx(sc(167, (int)"hfs", (int)"/", 0x10000, (int)ma));
    int nul = sc(5, (int)"/dev/null", 1, 0, 0);
    put("c4090="); hx(sc(4, nul, 0xffff4090, 1, 0));
    put("c1090="); hx(sc(4, nul, 0xffff1090, 1, 0));
    u32 a[2] = {0, 0};
    put("sr="); hx(sc(294, (int)a, 0, 0, 0)); hx(a[0]);
    put("\n"); flush();
    int pid = sc(2, 0, 0, 0, 0);
    if (pid == 0) { sc(59, (int)"/sbin/launchd.dyn", (int)argv, (int)envp, 0); sc(1, 0x7e, 0, 0, 0); }
    int st = 0;
    put("child="); hx(pid);
    put("wait="); hx(sc(7, -1, (int)&st, 0, 0)); put("status="); hx(st); put("\n"); flush();
    for (;;) sc(93, 0, 0, 0, 0);
}
__asm__(".arm\n.globl _start\n_start:\n mov r0, sp\n bic sp, sp, #7\n bl _cmain\n");
