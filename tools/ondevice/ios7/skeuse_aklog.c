/* Skeuse dev diagnostic: DYLD_INSERT_LIBRARIES interposer that logs every IOConnectCall* before and after it runs. */
#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
typedef uint32_t mach_port_t; typedef int kern_return_t;
extern kern_return_t IOConnectCallMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
extern kern_return_t IOConnectCallScalarMethod(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
extern kern_return_t IOConnectCallStructMethod(mach_port_t, uint32_t, const void *, size_t, void *, size_t *);
static void lg(const char *k, uint32_t conn, uint32_t sel, long a, long b) {
    char buf[96]; int n = 0; const char *s = k; while (*s) buf[n++] = *s++;
    long v[4] = {conn, sel, a, b};
    for (int i = 0; i < 4; i++) { buf[n++] = ' '; for (int j = 7; j >= 0; j--) buf[n++] = "0123456789abcdef"[((unsigned long)v[i] >> (4 * j)) & 15]; }
    buf[n++] = '\n';
    int fd = open("/private/var/log/aks_trace.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) { write(fd, buf, n); fsync(fd); close(fd); }
}
static kern_return_t m(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, const void *is, size_t isc, uint64_t *o, uint32_t *oc, void *os, size_t *osc) {
    lg("M>", c, s, ic, isc); kern_return_t r = IOConnectCallMethod(c, s, i, ic, is, isc, o, oc, os, osc); lg("M<", c, s, r, 0); return r; }
static kern_return_t sc(mach_port_t c, uint32_t s, const uint64_t *i, uint32_t ic, uint64_t *o, uint32_t *oc) {
    lg("S>", c, s, ic, 0); kern_return_t r = IOConnectCallScalarMethod(c, s, i, ic, o, oc); lg("S<", c, s, r, 0); return r; }
static kern_return_t st(mach_port_t c, uint32_t s, const void *is, size_t isc, void *os, size_t *osc) {
    lg("T>", c, s, isc, 0); kern_return_t r = IOConnectCallStructMethod(c, s, is, isc, os, osc); lg("T<", c, s, r, 0); return r; }
extern kern_return_t IOServiceOpen(uint32_t, mach_port_t, uint32_t, mach_port_t *);
extern uint32_t IOServiceGetMatchingService(mach_port_t, void *);
static kern_return_t so(uint32_t sv, mach_port_t t, uint32_t ty, mach_port_t *c) {
    lg("O>", sv, ty, 0, 0); kern_return_t r = IOServiceOpen(sv, t, ty, c); lg("O<", sv, ty, r, c ? *c : 0); return r; }
static uint32_t gm(mach_port_t mp, void *m) {
    lg("G>", 0, 0, 0, 0); uint32_t r = IOServiceGetMatchingService(mp, m); lg("G<", r, 0, 0, 0); return r; }
struct interpose { void *rep, *orig; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {
    {(void *)m, (void *)IOConnectCallMethod}, {(void *)sc, (void *)IOConnectCallScalarMethod},
    {(void *)st, (void *)IOConnectCallStructMethod},
    {(void *)so, (void *)IOServiceOpen}, {(void *)gm, (void *)IOServiceGetMatchingService}};
