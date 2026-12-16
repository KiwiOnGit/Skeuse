// kctest: SecItemAdd + SecItemCopyMatching of a generic password; prints OSStatus values
#include <stdio.h>
#include <stdint.h>
typedef const void *CFTypeRef; typedef void *CFMutableDictionaryRef;
extern const CFTypeRef kCFAllocatorDefault, kCFBooleanTrue, kSecClass, kSecClassGenericPassword, kSecAttrService, kSecAttrAccount, kSecValueData,
    kSecReturnData, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlock, kCFTypeDictionaryKeyCallBacks, kCFTypeDictionaryValueCallBacks;
extern CFMutableDictionaryRef CFDictionaryCreateMutable(CFTypeRef, long, const void *, const void *);
extern void CFDictionarySetValue(CFMutableDictionaryRef, CFTypeRef, CFTypeRef);
extern CFTypeRef CFStringCreateWithCString(CFTypeRef, const char *, uint32_t);
extern CFTypeRef CFDataCreate(CFTypeRef, const uint8_t *, long);
extern int SecItemAdd(CFTypeRef, CFTypeRef *), SecItemCopyMatching(CFTypeRef, CFTypeRef *), SecItemDelete(CFTypeRef);
static CFMutableDictionaryRef q(int withdata, int ret, int acc) {
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(d, kSecAttrService, CFStringCreateWithCString(kCFAllocatorDefault, "skeuse.test", 0x08000100));
    CFDictionarySetValue(d, kSecAttrAccount, CFStringCreateWithCString(kCFAllocatorDefault, "acct", 0x08000100));
    if (withdata) CFDictionarySetValue(d, kSecValueData, CFDataCreate(kCFAllocatorDefault, (const uint8_t *)"secret", 6));
    if (ret) CFDictionarySetValue(d, kSecReturnData, kCFBooleanTrue);
    if (acc) CFDictionarySetValue(d, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlock);
    return d;
}
int main(void) {
    setvbuf(stdout, 0, _IONBF, 0);
    CFTypeRef r = 0;
    printf("delete %d\n", SecItemDelete(q(0, 0, 0)));
    printf("add(plain) %d\n", SecItemAdd(q(1, 0, 0), 0));
    printf("get %d\n", SecItemCopyMatching(q(0, 1, 0), &r));
    printf("delete %d\n", SecItemDelete(q(0, 0, 0)));
    printf("add(afu) %d\n", SecItemAdd(q(1, 0, 1), 0));
    printf("get %d\n", SecItemCopyMatching(q(0, 1, 0), &r));
    printf("delete %d\n", SecItemDelete(q(0, 0, 0)));
    return 0;
}
