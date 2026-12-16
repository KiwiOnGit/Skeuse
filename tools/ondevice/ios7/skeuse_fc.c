/* Dev tool: prints the CoreAnimation render server's frame counter once a second (does the display compositor keep rendering?). */
#include <stdio.h>
#include <dlfcn.h>
#include <unistd.h>
int main(void) {
    dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", 2);
    unsigned (*fc)(unsigned) = dlsym((void *)-2, "CARenderServerGetFrameCounter");
    if (!fc) { puts("no CARenderServerGetFrameCounter"); return 1; }
    for (int i = 0; i < 10; i++) { printf("frame counter %u\n", fc(0)); fflush(stdout); sleep(1); }
    return 0;
}
