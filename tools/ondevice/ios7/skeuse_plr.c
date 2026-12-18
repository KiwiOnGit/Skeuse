/* Dev tool: creates an AVPlayer and an AVSystemController, printing how long each takes (CoreMedia player rendezvous with mediaserverd). */
#include <stdio.h>
#include <dlfcn.h>
#include <time.h>
typedef void *id;
extern id objc_getClass(const char *); extern id sel_registerName(const char *); extern id objc_msgSend(id, id, ...);
static double now(void) { struct timespec t; clock_gettime(0, &t); return t.tv_sec + t.tv_nsec / 1e9; }
int main(void) {
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2); dlopen("/System/Library/PrivateFrameworks/Celestial.framework/Celestial", 2);
    double t = now(); id p = objc_msgSend(objc_msgSend(objc_getClass("AVPlayer"), sel_registerName("alloc")), sel_registerName("init"));
    printf("AVPlayer %p %.2fs\n", p, now() - t); t = now();
    id s = objc_msgSend(objc_getClass("AVSystemController"), sel_registerName("sharedAVSystemController")); printf("AVSystemController %p %.2fs\n", s, now() - t);
    return 0;
}
