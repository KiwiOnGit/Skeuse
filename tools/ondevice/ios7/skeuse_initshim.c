/* Skeuse dev shim: pid 1 that logs commpage/shared-region state to /dev/console and /skeuse_boot.log, then execs /sbin/launchd.real. */
#ifndef RAWDEV
#define RAWDEV "/dev/rdisk0s1s3"
#endif
#ifndef ROOTDEV
#define ROOTDEV "/dev/disk0s1s1"
#endif
typedef unsigned int u32;
static int sc(int n, int a, int b, int c, int d) {
    register int r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c, r3 __asm__("r3") = d, r12 __asm__("r12") = n;
    __asm__ volatile("svc #0x80" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r12) : "memory", "cc");
    return r0;
}
static int getenv_stub(void) { return 1; }
static int fd1 = -1, fd2 = -1;
static void out(const char *s, int n) { if (fd1 >= 0) sc(4, fd1, (int)s, n, 0); if (fd2 >= 0) sc(4, fd2, (int)s, n, 0); }
static void str(const char *s) { int n = 0; while (s[n]) n++; out(s, n); }
static void hex(u32 v) { char b[9]; for (int i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15]; b[8] = ' '; out(b, 9); }
static char buf[1024] __attribute__((aligned(512))); static int bl;
static void put(const char *t) { while (*t) buf[bl++] = *t++; }
static void hx(u32 v) { for (int i = 0; i < 8; i++) buf[bl++] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15]; buf[bl++] = ' '; }
/* raw write of the log to sector 0 of an unused HFS partition (no mount needed); read back via ramdisk */
static int rf, rw;
static void raw(void) { int f = rf = sc(5, (int)RAWDEV, 1, 0, 0); if (f >= 0) { rw = sc(4, f, (int)buf, 1024, 0); sc(95, f, 0, 0, 0); sc(6, f, 0, 0, 0); } }
int main(int argc, char **argv, char **envp) {
    int nul = sc(5, (int)"/dev/null", 1, 0, 0);
    put("SHIM "); hx(sc(20, 0, 0, 0, 0)); raw();
    put("c4090="); hx(sc(4, nul, 0xffff4090, 1, 0));
    put("c1090="); hx(sc(4, nul, 0xffff1090, 1, 0));
    u32 a[2] = {0, 0};
    put("sr="); hx(sc(294, (int)a, 0, 0, 0)); hx(a[0]);
    u32 ma[8] = {(u32)ROOTDEV, 0xffffffff, 0xffffffff, 0, 0, 0, 0, 0};
    put("remount="); hx(sc(167, (int)"hfs", (int)"/", 0x10000, (int)ma));  /* root is read-only here; same as launchd's mount -uw / */
    int fd = sc(5, (int)"/skeuse_boot.log", 0x209, 0644, 0);
    put("open="); hx(fd);
    put("rawopen="); hx(rf); put("rawwr="); hx(rw); put("\n"); raw();
    sc(4, fd, (int)buf, bl, 0);
    sc(4, 2, (int)buf, bl, 0); sc(95, fd, 0, 0, 0);
    sc(59, (int)"/sbin/launchd.real", (int)argv, (int)envp, 0);
    sc(1, 0x7f, 0, 0, 0);
    return 1;
}
