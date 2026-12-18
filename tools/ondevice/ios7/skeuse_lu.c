/* Dev tool: skeuse_lu service...: bootstrap_look_up each name and print the result. */
#include <stdio.h>
#include <mach/mach.h>
extern kern_return_t bootstrap_look_up(mach_port_t, const char *, mach_port_t *);
extern mach_port_t bootstrap_port;
int main(int c, char **v) { for (int i = 1; i < c; i++) { mach_port_t p = 0; int r = bootstrap_look_up(bootstrap_port, v[i], &p); printf("%s -> %d\n", v[i], r); } return 0; }
