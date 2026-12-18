/* Skeuse dev diagnostic: every few seconds dump the IORegistry properties of AppleSEPManager and AppleKeyStore to stderr (a log file). */
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
typedef uint32_t mach_port_t, io_service_t, io_registry_entry_t; typedef int kern_return_t;
extern void *IOServiceMatching(const char *);
extern io_service_t IOServiceGetMatchingService(mach_port_t, void *);
extern kern_return_t IORegistryEntryCreateCFProperties(io_registry_entry_t, void **, void *, uint32_t);
extern kern_return_t IOObjectRelease(uint32_t);
extern void CFShow(const void *);
extern void CFRelease(const void *);
extern void *kCFAllocatorDefault;
static void dump(const char *cls) {
    io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching(cls));
    fprintf(stderr, "== %s service=0x%x\n", cls, s);
    if (s) { void *p = 0; if (IORegistryEntryCreateCFProperties(s, &p, 0, 0) == 0 && p) { CFShow(p); CFRelease(p); } IOObjectRelease(s); }
}
extern int sysctlbyname(const char *, void *, size_t *, void *, size_t);
extern int *__error(void);
static char kbuf[1 << 20];
static void kmsg(void) {
    static const char *names[] = { "kern.msgbuf", "debug.msgbuf", "kern.log", 0 };
    for (int k = 0; names[k]; k++) {
        size_t n = sizeof kbuf;
        int r = sysctlbyname(names[k], kbuf, &n, 0, 0);
        fprintf(stderr, "== %s -> %d errno=%d n=%zu\n", names[k], r, r ? *__error() : 0, n);
        if (r == 0) { fwrite(kbuf, 1, n < sizeof kbuf ? n : sizeof kbuf, stderr); return; }
    }
}
int main(void) {
    setvbuf(stderr, 0, _IONBF, 0);
    for (int i = 0; i < 24; i++) {
        if (i == 1 || i == 6 || i == 23) kmsg();
        fprintf(stderr, "---- t=%ds\n", i * 5);
        dump("AppleSEPManager"); dump("AppleKeyStore"); dump("AppleSEPKeyStore");
        sleep(5);
    }
    return 0;
}
