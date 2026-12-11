/* skeuse_cpu: per-process CPU sampler (no ps/top on device). usage: skeuse_cpu [secs] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <stdint.h>
typedef int (*lp_t)(uint32_t, uint32_t, void *, int);
typedef int (*pi_t)(int, int, uint64_t, void *, int);
typedef int (*pn_t)(int, void *, uint32_t);
struct ti { uint64_t vsz, rss, user, sys, tuser, tsys; int32_t pol, faults, pageins, cow, msgs_s, msgs_r, sysc_m, sysc_u, csw, threads, running, prio; };
#define N 1024
static int pids[N]; static uint64_t t0[N];
static uint64_t cpu(pi_t pi, int pid) { struct ti t; if (pi(pid, 4, 0, &t, sizeof t) <= 0) return 0; return t.user + t.sys + t.tuser + t.tsys; }
int main(int c, char **v) {
  int secs = c > 1 ? atoi(v[1]) : 5;
  void *h = dlopen("/usr/lib/libSystem.B.dylib", RTLD_NOW);
  lp_t lp = dlsym(h, "proc_listpids"); pi_t pi = dlsym(h, "proc_pidinfo"); pn_t pn = dlsym(h, "proc_name");
  if (!lp || !pi) { puts("no libproc"); return 1; }
  int n = lp(1, 0, pids, sizeof pids) / sizeof(int);
  for (int i = 0; i < n; i++) t0[i] = cpu(pi, pids[i]);
  sleep(secs);
  for (int i = 0; i < n; i++) { uint64_t d = cpu(pi, pids[i]) - t0[i]; if (!pids[i] || !d) continue; char nm[64] = "?"; if (pn) pn(pids[i], nm, sizeof nm); printf("%12llu %5d %s\n", (unsigned long long)d, pids[i], nm); }
  return 0;
}
