/* CVMCompiler only (cvmsCompAgent plist): logs the client's bitcode memory-entry mapping. */
#include <string.h>
extern const char *getprogname(void);
extern int snprintf(char *, unsigned long, const char *, ...); extern int open(const char *, int, ...); extern long write(int, const void *, unsigned long); extern int close(int);
static const int getenv_touch = 1;
extern int vm_map(unsigned, unsigned *, unsigned, unsigned, int, unsigned, unsigned, int, int, int, int);
static int cvm_vmmap(unsigned t, unsigned *a, unsigned sz, unsigned mask, int fl, unsigned obj, unsigned off, int cp, int cur, int max, int inh) {
    int r = vm_map(t, a, sz, mask, fl, obj, off, cp, cur, max, inh);
    char b[160]; int l = snprintf(b, sizeof b, "vm_map sz=%x off=%x fl=%x obj=%x rc=%d addr=%x\n", sz, off, fl, obj, r, r ? 0 : *a);
    int f = open("/var/log/skeuse_cvm.log", 0x209, 0666); if (f >= 0) { write(f, b, l); close(f); }
    return r;
}
struct interpose { void *r, *o; };
static void lg(const char *b, int l) { int f = open("/var/log/skeuse_cvm.log", 0x209, 0666); if (f >= 0) { write(f, b, l); close(f); } }
extern int mach_vm_remap(unsigned, unsigned long long *, unsigned long long, unsigned long long, int, unsigned, unsigned long long, int, int *, int *, int);
static int cvm_remap(unsigned t, unsigned long long *a, unsigned long long sz, unsigned long long mask, int fl, unsigned st, unsigned long long sa, int cp, int *cur, int *max, int inh) {
    int r = mach_vm_remap(t, a, sz, mask, fl, st, sa, cp, cur, max, inh); char b[160]; int l = snprintf(b, sizeof b, "remap sz=%llx src=%llx fl=%x cp=%d rc=%d addr=%llx\n", sz, sa, fl, cp, r, r ? 0ULL : *a); lg(b, l); return r; }
extern int mach_make_memory_entry_64(unsigned, unsigned long long *, unsigned long long, int, unsigned *, unsigned);
static int cvm_me(unsigned t, unsigned long long *sz, unsigned long long off, int perm, unsigned *obj, unsigned parent) {
    int r = mach_make_memory_entry_64(t, sz, off, perm, obj, parent); char b[160]; int l = snprintf(b, sizeof b, "make_entry sz=%llx off=%llx perm=%x rc=%d\n", *sz, off, perm, r); lg(b, l); return r; }
extern void *mmap(void *, unsigned long, int, int, int, long long);
static void *cvm_mmap(void *a, unsigned long l, int p, int f, int fd, long long o) { void *r = mmap(a, l, p, f, fd, o); char b[160]; int n = snprintf(b, sizeof b, "mmap len=%lx prot=%x fl=%x fd=%d -> %p\n", l, p, f, fd, r); lg(b, n); return r; }

extern int mach_vm_map(unsigned, unsigned long long *, unsigned long long, unsigned long long, int, unsigned, unsigned long long, int, int, int, int);
static int cvm_map(unsigned t, unsigned long long *a, unsigned long long sz, unsigned long long mask, int fl, unsigned obj, unsigned long long off, int cp, int cur, int max, int inh) {
    int r = mach_vm_map(t, a, sz, mask, fl, obj, off, cp, cur, max, inh);
    if (obj) {
        long mo = -1; if (!r) { unsigned char *p = (unsigned char *)(unsigned long)*a; for (unsigned long i = 0; i + 4 <= sz && i < 0x8000; i++) if ((p[i] == 'B' && p[i+1] == 'C' && p[i+2] == 0xC0 && p[i+3] == 0xDE) || (p[i] == 0xDE && p[i+1] == 0xC0 && p[i+2] == 0x17 && p[i+3] == 0x0B)) { mo = i; break; } }
        if (!r && getenv_touch) { volatile unsigned char *q = (unsigned char *)(unsigned long)*a; unsigned long last = 0; for (unsigned long i = 0; i < sz; i += 0x1000) { last = i; if (!(i & 0xFFFFF)) { char t[64]; int n = snprintf(t, sizeof t, "touch %lx\n", i); int g = open("/var/log/skeuse_cvm.log", 0x209, 0666); if (g >= 0) { write(g, t, n); close(g); } } (void)q[i]; } (void)last; }
        char b[160]; int l = snprintf(b, sizeof b, "map sz=%llx off=%llx fl=%x rc=%d addr=%llx magic@%ld\n", sz, off, fl, r, r ? 0ULL : *a, mo);
        int f = open("/var/log/skeuse_cvm.log", 0x209, 0666); if (f >= 0) { write(f, b, l); close(f); }
    }
    return r;
}
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {{(void *)cvm_map, (void *)mach_vm_map}, {(void *)cvm_vmmap, (void *)vm_map}, {(void *)cvm_remap, (void *)mach_vm_remap}, {(void *)cvm_me, (void *)mach_make_memory_entry_64}, {(void *)cvm_mmap, (void *)mmap}};
