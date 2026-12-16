/* Dev tool: skeuse_snd <file> [ringtone-volume]: plays a file as an alert sound; optionally sets the Ringtone category volume first. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
extern void *objc_msgSend(void *, void *, ...); extern void *objc_getClass(const char *); extern void *sel_registerName(const char *);
int main(int c, char **v) {
    void *at = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", 2);
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    void *av = dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2);
    if (!at || !cf || !av || c < 2) return 1;
    if (c > 2) {
        void *sc = objc_msgSend(objc_getClass("AVSystemController"), sel_registerName("sharedAVSystemController"));
        void *cat = objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Ringtone");
        float vol = atof(v[2]);
        union { float f; int i; } u = { vol };
        int ok = ((int (*)(void *, void *, float, void *))objc_msgSend)(sc, sel_registerName("setVolumeTo:forCategory:"), vol, cat);
        printf("setVolume %.4f ok=%d\n", vol, ok); (void)u;
    }
    void *(*mk)(void *, const char *, long, int) = dlsym(cf, "CFURLCreateFromFileSystemRepresentation");
    void *url = mk(0, v[1], strlen(v[1]), 0);
    unsigned id = 0;
    int (*cr)(void *, unsigned *) = dlsym(at, "AudioServicesCreateSystemSoundID");
    void (*pa)(unsigned) = dlsym(at, "AudioServicesPlayAlertSound");
    int r = cr(url, &id); printf("create %d id=%u\n", r, id);
    pa(id); sleep(6);
    return 0;
}
