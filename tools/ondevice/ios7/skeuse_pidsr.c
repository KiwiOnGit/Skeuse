// pidsr <pid> s|r: pid_suspend/pid_resume, prints the result
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
extern int pid_suspend(int); extern int pid_resume(int);
int main(int c, char **v)
{
    setvbuf(stdout, 0, _IONBF, 0);
    if (c < 3) return 1;
    int p = atoi(v[1]), r = v[2][0] == 's' ? pid_suspend(p) : pid_resume(p);
    printf("rc=%d errno=%d\n", r, errno);
    return 0;
}
