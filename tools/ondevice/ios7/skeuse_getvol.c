/* Dev tool (silent): skeuse_getvol: reads the Ringtone / Audio/Video category volumes, sets Ringtone to 0.5 and reads again, then restores. */
#include <stdio.h>
#include <dlfcn.h>
extern void *objc_msgSend(void *, void *, ...); extern void *objc_getClass(const char *); extern void *sel_registerName(const char *);
static void *S(const char *s) { return objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), s); }
int main(void) {
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2);
    void *sc = objc_msgSend(objc_getClass("AVSystemController"), sel_registerName("sharedAVSystemController"));
    const char *cats[] = {"Ringtone", "Audio/Video"}; float orig = -1;
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < 2; i++) { float v = -9; int ok = ((int (*)(void *, void *, float *, void *))objc_msgSend)(sc, sel_registerName("getVolume:forCategory:"), &v, S(cats[i]));
            printf("pass %d %s ok=%d vol=%.4f\n", pass, cats[i], ok, v); if (pass == 0 && i == 0) orig = v; }
        if (pass == 0) printf("set 0.5 ok=%d\n", ((int (*)(void *, void *, float, void *))objc_msgSend)(sc, sel_registerName("setVolumeTo:forCategory:"), 0.5f, S("Ringtone")));
        if (pass == 1) printf("restore ok=%d\n", ((int (*)(void *, void *, float, void *))objc_msgSend)(sc, sel_registerName("setVolumeTo:forCategory:"), orig, S("Ringtone")));
    }
    return 0;
}
