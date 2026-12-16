/* installd only: bypass MISValidateSignature / MISValidateSignatureAndCopyInfo for unsigned/ad-hoc IPAs (Veteris/AppSync). */
#include <stddef.h>
#include <stdint.h>
#include <dlfcn.h>

typedef const void *CFTypeRef;
extern int MISValidateSignature(CFTypeRef, CFTypeRef);
extern int MISValidateSignatureAndCopyInfo(CFTypeRef, CFTypeRef, CFTypeRef *);

static CFTypeRef make_fake_info(void) {
    CFTypeRef (*dictCreate)(CFTypeRef, long, const void *, const void *) = dlsym(RTLD_DEFAULT, "CFDictionaryCreateMutable");
    void (*dictSet)(CFTypeRef, CFTypeRef, CFTypeRef) = dlsym(RTLD_DEFAULT, "CFDictionarySetValue");
    CFTypeRef (*strCreate)(CFTypeRef, const char *, uint32_t) = dlsym(RTLD_DEFAULT, "CFStringCreateWithCString");
    void *kcb = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryKeyCallBacks");
    void *vcb = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryValueCallBacks");
    if (!dictCreate || !dictSet || !strCreate) return NULL;
    CFTypeRef d = dictCreate(NULL, 0, kcb, vcb);
    if (!d) return NULL;
    CFTypeRef k = strCreate(NULL, "SignerIdentity", 0x08000100);
    CFTypeRef v = strCreate(NULL, "Apple iPhone OS Application Signing", 0x08000100);
    if (k && v) dictSet(d, k, v);
    return d;
}

static int my_mis_validate(CFTypeRef path, CFTypeRef opts) {
    (void)path; (void)opts;
    return 0;
}

static int my_mis_validate_info(CFTypeRef path, CFTypeRef opts, CFTypeRef *info) {
    int r = MISValidateSignatureAndCopyInfo(path, opts, info);
    if (r != 0) {
        if (info && !*info) *info = make_fake_info();
        return 0;
    }
    return 0;
}

struct interpose { void *rep, *orig; };
__attribute__((used, section("__DATA,__interpose"))) static struct interpose tab[] = {
    {(void *)my_mis_validate, (void *)MISValidateSignature},
    {(void *)my_mis_validate_info, (void *)MISValidateSignatureAndCopyInfo},
};
