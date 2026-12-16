/* Skeuse dev: loopback-only root shell on 127.0.0.1:2323, reached over USB (iproxy 2323 2323). No auth; remove from release builds. */
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
int main(void) {
    signal(SIGCHLD, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_len = sizeof a; a.sin_family = AF_INET; a.sin_port = htons(2323); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    while (bind(s, (struct sockaddr *)&a, sizeof a) < 0) sleep(1);
    listen(s, 4);
    for (;;) {
        int c = accept(s, 0, 0);
        if (c < 0) continue;
        if (fork() == 0) {
            dup2(c, 0); dup2(c, 1); dup2(c, 2); close(c); close(s);
            char *av[] = { "sh", 0 };
            char *ev[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin:/usr/libexec", "HOME=/var/root", "TERM=vt100", 0 };
            execve("/bin/bash", av, ev);
            _exit(1);
        }
        close(c);
    }
}
