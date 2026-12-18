/* Skeuse dev: rx PATH MODE SIZE - write exactly SIZE bytes from stdin to PATH (binary upload through the rsh socket). */
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/stat.h>
int main(int c, char **v) {
    if (c != 4) return 2;
    long n = atol(v[3]); char b[8192];
    unlink(v[1]);
    int f = open(v[1], O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (f < 0) return 1;
    while (n > 0) { ssize_t r = read(0, b, n > (long)sizeof b ? sizeof b : n); if (r <= 0) return 3; write(f, b, r); n -= r; }
    close(f); chmod(v[1], strtol(v[2], 0, 8)); fsync(f);
    return 0;
}
