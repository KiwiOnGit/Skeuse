/* Dev tool: skeuse_lsp bundle-id: prints what LaunchServices knows about the app. */
#include <stdio.h>
#include <dlfcn.h>
typedef void *id;
extern id objc_getClass(const char *); extern id sel_registerName(const char *); extern id objc_msgSend(id, id, ...);
static const char *cs(id s) { return s ? ((const char *(*)(id, id))objc_msgSend)(s, sel_registerName("UTF8String")) : "(nil)"; }
int main(int argc, char **argv) {
    dlopen("/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices", 2); dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", 2);
    id b = ((id (*)(id, id, const char *))objc_msgSend)(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), argv[1]);
    id p = ((id (*)(id, id, id))objc_msgSend)(objc_getClass("LSApplicationProxy"), sel_registerName("applicationProxyForIdentifier:"), b);
    printf("proxy=%p id=%s name=%s\n", p, cs(objc_msgSend(p, sel_registerName("applicationIdentifier"))), cs(objc_msgSend(p, sel_registerName("localizedName"))));
    printf("url=%s\n", cs(objc_msgSend(objc_msgSend(p, sel_registerName("bundleURL")), sel_registerName("absoluteString"))));
    return 0;
}
