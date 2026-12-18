/* Dev tool: draws a blurred CIImage-backed UIImage, the path SpringBoard's wallpaper treatment takes into CVMCompiler. */
#include <stdio.h>
#include <dlfcn.h>
#include <signal.h>
#include <unistd.h>
typedef void *id; typedef struct { float x, y, w, h; } R;
extern id objc_getClass(const char *); extern id sel_registerName(const char *); extern id objc_msgSend(id, id, ...);
extern id CFStringCreateWithCString(void *, const char *, int);
#define S(x) sel_registerName(x)
#define CS(x) CFStringCreateWithCString(0, x, 0x08000100)
static void crh(int sg, siginfo_t *si, void *uc) {
    unsigned *r = (unsigned *)(((char **)uc)[7] + 12); printf("SIG %d addr %p pc %x lr %x chain:", sg, si->si_addr, r[15], r[14]);
    for (unsigned *fp = (unsigned *)r[7]; fp && ((unsigned)fp & 3) == 0; fp = (unsigned *)fp[0]) printf(" %x", fp[1]);
    printf("\n"); fflush(stdout); _exit(1);
}
int main(void) {
    struct sigaction a = {0}; a.sa_sigaction = crh; a.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &a, 0); sigaction(SIGBUS, &a, 0);
    dlopen("/System/Library/Frameworks/CoreImage.framework/CoreImage", 2); dlopen("/System/Library/Frameworks/UIKit.framework/UIKit", 2);
    id col = objc_msgSend(objc_getClass("CIColor"), S("colorWithString:"), CS("0.2 0.4 0.8 1"));
    id rg = objc_msgSend(objc_getClass("CIFilter"), S("filterWithName:"), CS("CIRandomGenerator")); (void)col;
    id img = objc_msgSend(rg, S("outputImage"));
    id f = objc_msgSend(objc_getClass("CIFilter"), S("filterWithName:"), CS("CIGaussianBlur"));
    objc_msgSend(f, S("setValue:forKey:"), img, CS("inputImage"));
    id out = objc_msgSend(f, S("outputImage"));
    id cc = objc_msgSend(objc_getClass("CIFilter"), S("filterWithName:"), CS("CIColorControls")); objc_msgSend(cc, S("setValue:forKey:"), out, CS("inputImage"));
    objc_msgSend(cc, S("setValue:forKey:"), objc_msgSend(objc_getClass("NSNumber"), S("numberWithInt:"), 3), CS("inputSaturation")); out = objc_msgSend(cc, S("outputImage"));
    void (*ub)(float, float, int, float) = dlsym(RTLD_DEFAULT, "UIGraphicsBeginImageContextWithOptions"); void (*ue)(void) = dlsym(RTLD_DEFAULT, "UIGraphicsEndImageContext");
    ub(320, 568, 0, 2);
    id ui = objc_msgSend(objc_getClass("UIImage"), S("imageWithCIImage:"), out); printf("ui %p\n", ui); fflush(stdout);
    R r = {0, 0, 320, 568}; objc_msgSend(ui, S("drawInRect:"), r);
    printf("drawn\n"); ue();
    return 0;
}
