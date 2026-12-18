/* Dev tool: skeuse_open bundle-id: opens an app through LSApplicationWorkspace. */
#include <stdio.h>
#include <dlfcn.h>
typedef void *id;
extern id objc_getClass(const char *); extern id sel_registerName(const char *); extern id objc_msgSend(id, id, ...);
int main(int argc, char **argv) {
    dlopen("/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices", 2); dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", 2);
    id ws = objc_msgSend(objc_getClass("LSApplicationWorkspace"), sel_registerName("defaultWorkspace"));
    id (*sn)(id, id, const char *) = (void *)objc_msgSend; id b = sn(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), argv[1]);
    char r = ((char (*)(id, id, id))objc_msgSend)(ws, sel_registerName("openApplicationWithBundleID:"), b);
    printf("open %s -> %d\n", argv[1], r); return 0;
}
