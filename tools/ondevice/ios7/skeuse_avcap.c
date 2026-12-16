/* Dev tool: skeuse_avcap [preset] [seconds]: starts an AVCaptureSession with a video data output and counts frames (no UI needed). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <unistd.h>
typedef void *id; typedef void *SEL;
extern id objc_msgSend(id, SEL, ...); extern id objc_getClass(const char *); extern SEL sel_registerName(const char *);
extern id objc_allocateClassPair(id, const char *, unsigned long); extern int class_addMethod(id, SEL, void *, const char *); extern void objc_registerClassPair(id);
extern id dispatch_queue_create(const char *, void *);
static volatile int frames;
static void got(id self, SEL _c, id out, id sb, id conn) {
    frames++;
    if (frames == 5 || frames == 60) {
        void *(*gi)(void *) = dlsym((void *)-2, "CMSampleBufferGetImageBuffer"); int (*lk)(void *, int) = dlsym((void *)-2, "CVPixelBufferLockBaseAddress");
        void *(*ba)(void *, unsigned long) = dlsym((void *)-2, "CVPixelBufferGetBaseAddressOfPlane"); unsigned long (*bp)(void *, unsigned long) = dlsym((void *)-2, "CVPixelBufferGetBytesPerRowOfPlane");
        unsigned long (*ph)(void *, unsigned long) = dlsym((void *)-2, "CVPixelBufferGetHeightOfPlane"); unsigned long (*pw)(void *, unsigned long) = dlsym((void *)-2, "CVPixelBufferGetWidthOfPlane");
        void *pb = gi ? gi(sb) : 0; if (!pb) { printf("frame %d: no image buffer\n", frames); return; }
        lk(pb, 1); unsigned char *y = ba(pb, 0); unsigned long W = pw(pb, 0), H = ph(pb, 0), B = bp(pb, 0), sum = 0, mn = 255, mx = 0;
        for (unsigned long r = 0; r < H; r += 4) for (unsigned long c = 0; c < W; c += 4) { unsigned v = y[r * B + c]; sum += v; if (v < mn) mn = v; if (v > mx) mx = v; }
        printf("frame %d: %lux%lu luma mean=%lu min=%lu max=%lu\n", frames, W, H, sum / ((H / 4) * (W / 4)), mn, mx); fflush(stdout);
    }
}
#define S(x) sel_registerName(x)
#define M(o, s, ...) objc_msgSend(o, S(s), ##__VA_ARGS__)
static id str(const char *c) { return M(objc_getClass("NSString"), "stringWithUTF8String:", c); }
int main(int argc, char **argv) {
    dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", 2);
    dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", 2);
    const char *preset = argc > 1 ? argv[1] : "AVCaptureSessionPreset640x480"; int secs = argc > 2 ? atoi(argv[2]) : 5;
    id pool = M(M(objc_getClass("NSAutoreleasePool"), "alloc"), "init");
    id dev = M(objc_getClass("AVCaptureDevice"), "defaultDeviceWithMediaType:", str("vide"));
    printf("device=%p\n", dev); if (!dev) return 2;
    id err = 0; id in = objc_msgSend(objc_getClass("AVCaptureDeviceInput"), S("deviceInputWithDevice:error:"), dev, &err);
    printf("input=%p err=%p\n", in, err); if (!in) return 3;
    id ses = M(M(objc_getClass("AVCaptureSession"), "alloc"), "init");
    M(ses, "setSessionPreset:", str(preset));
    M(ses, "addInput:", in);
    id out = M(M(objc_getClass("AVCaptureVideoDataOutput"), "alloc"), "init");
    id cls = objc_allocateClassPair(objc_getClass("NSObject"), "SkAvDelegate", 0);
    class_addMethod(cls, S("captureOutput:didOutputSampleBuffer:fromConnection:"), (void *)got, "v@:@@@"); objc_registerClassPair(cls);
    id del = M(M(cls, "alloc"), "init");
    id q = dispatch_queue_create("skavq", 0);
    if (argc > 3 && argv[3][0] == 'n') objc_msgSend(out, S("setAlwaysDiscardsLateVideoFrames:"), 0);
    if (argc > 4) { id num = M(objc_getClass("NSNumber"), "numberWithInt:", (id)(long)strtol(argv[4], 0, 0)); id k = str("PixelFormatType");
        id vs = M(objc_getClass("NSDictionary"), "dictionaryWithObject:forKey:", num, k); M(out, "setVideoSettings:", vs); }
    M(out, "setSampleBufferDelegate:queue:", del, q);
    M(ses, "addOutput:", out);
    printf("start preset=%s\n", preset); fflush(stdout);
    if (getenv("AVCAP_PREVIEW")) { dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", 2); id pl = M(objc_getClass("AVCaptureVideoPreviewLayer"), "layerWithSession:", ses); printf("preview layer %p\n", pl); fflush(stdout); }
    id sout = 0;
    if (getenv("AVCAP_STILL")) { sout = M(M(objc_getClass("AVCaptureStillImageOutput"), "alloc"), "init"); if (getenv("AVCAP_STILLFMT")) { id num = M(objc_getClass("NSNumber"), "numberWithInt:", (id)(long)strtol(getenv("AVCAP_STILLFMT"), 0, 0)); id vs = M(objc_getClass("NSDictionary"), "dictionaryWithObject:forKey:", num, str("PixelFormatType")); M(sout, "setOutputSettings:", vs); }
        M(ses, "addOutput:", sout); }
    M(ses, "startRunning");
    extern int CFRunLoopRunInMode(void *, double, int); extern void *kCFRunLoopDefaultMode;
    if (getenv("AVCAP_TORCH")) { id e = 0; printf("lock=%d hasTorch=%d\n", (int)(long)objc_msgSend(dev, S("lockForConfiguration:"), &e), (int)(long)M(dev, "hasTorch"));
        printf("torch ok=%d\n", ((int (*)(id, SEL, float, id *))objc_msgSend)(dev, S("setTorchModeOnWithLevel:error:"), 0.5f, &e)); fflush(stdout); }
    if (sout) {
        id e = 0; objc_msgSend(dev, S("lockForConfiguration:"), &e);
        printf("flash avail=%d\n", (int)(long)M(dev, "isFlashAvailable")); objc_msgSend(dev, S("setFlashMode:"), (id)(long)atoi(getenv("AVCAP_STILL"))); /* 0 off 1 on 2 auto */
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2.0, 0);
        id conn = objc_msgSend(sout, S("connectionWithMediaType:"), str("vide")); printf("conn %p\n", conn); fflush(stdout);
        objc_msgSend(sout, S("captureStillImageAsynchronouslyFromConnection:completionHandler:"), conn, ^(id sb, id er) { printf("still sb=%p err=%p %s\n", sb, er, er ? (const char *)objc_msgSend(objc_msgSend(er, sel_registerName("description")), sel_registerName("UTF8String")) : ""); fflush(stdout); });
    }
    for (int i = 0; i < secs; i++) { CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, 0); printf("t=%d frames=%d running=%d\n", i + 1, frames, (int)(long)M(ses, "isRunning")); fflush(stdout); }
    M(ses, "stopRunning"); printf("done frames=%d\n", frames); (void)pool;
    return 0;
}
