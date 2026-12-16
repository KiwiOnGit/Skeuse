/* Dev tool: skeuse_pooltest: does a CVPixelBufferPool recycle buffers (IOSurface use-count selectors)? */
#include <stdio.h>
#include <dlfcn.h>
#include <stdio.h>
typedef void *id; typedef void *SEL; extern id objc_msgSend(id, SEL, ...); extern id objc_getClass(const char *); extern SEL sel_registerName(const char *);
typedef int (*poolcreate_t)(void *, void *, void *, void **); typedef int (*poolbuf_t)(void *, void *, void **);
static void *L(const char *n) { void *h = dlopen(0, 2); void *p = dlsym(h, n); if (!p) { printf("missing %s\n", n); } return p; }
#define F(r, n, a) static r (*n) a

int main(void) {
    dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", 2); dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", 2);
    dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface", 2); dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    int (*CVPixelBufferPoolCreate)(void *, void *, void *, void **) = L("CVPixelBufferPoolCreate"); int (*CVPixelBufferPoolCreatePixelBuffer)(void *, void *, void **) = L("CVPixelBufferPoolCreatePixelBuffer");
    void *(*CVPixelBufferGetIOSurface)(void *) = L("CVPixelBufferGetIOSurface"); unsigned (*IOSurfaceGetID)(void *) = L("IOSurfaceGetID");
    int (*IOSurfaceIsInUse)(void *) = L("IOSurfaceIsInUse"); int (*IOSurfaceGetUseCount)(void *) = L("IOSurfaceGetUseCount"); void (*CFRelease)(void *) = L("CFRelease");
    id d = objc_msgSend(objc_msgSend(objc_getClass("NSMutableDictionary"), sel_registerName("alloc")), sel_registerName("init"));
    id n640 = objc_msgSend(objc_getClass("NSNumber"), sel_registerName("numberWithInt:"), 640), n480 = objc_msgSend(objc_getClass("NSNumber"), sel_registerName("numberWithInt:"), 480);
    id nf = objc_msgSend(objc_getClass("NSNumber"), sel_registerName("numberWithInt:"), 0x34323076);
    id ios = objc_msgSend(objc_getClass("NSDictionary"), sel_registerName("dictionary"));
    objc_msgSend(d, sel_registerName("setObject:forKey:"), n640, objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Width"));
    objc_msgSend(d, sel_registerName("setObject:forKey:"), n480, objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Height"));
    objc_msgSend(d, sel_registerName("setObject:forKey:"), nf, objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "PixelFormatType"));
    objc_msgSend(d, sel_registerName("setObject:forKey:"), ios, objc_msgSend(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "IOSurfaceProperties"));
    void *pool = 0; int r = CVPixelBufferPoolCreate(0, 0, d, &pool); printf("pool rc=%d\n", r);
    unsigned ids[40]; int distinct = 0;
    for (int i = 0; i < 20; i++) {
        void *pb = 0; r = CVPixelBufferPoolCreatePixelBuffer(0, pool, &pb); if (r) { printf("create rc=%d\n", r); break; }
        void *s = CVPixelBufferGetIOSurface(pb); unsigned id_ = IOSurfaceGetID(s); int seen = 0;
        for (int k = 0; k < distinct; k++) if (ids[k] == id_) seen = 1; if (!seen) ids[distinct++] = id_;
        if (i < 3) printf("i=%d id=%u inuse=%d uc=%d\n", i, id_, IOSurfaceIsInUse(s), IOSurfaceGetUseCount(s));
        CFRelease(pb);
    }
    printf("distinct surfaces over 20 alloc/release: %d\n", distinct); return 0;
}
