/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/* libSkeuSESiri10Shim.m — arm64 DYLD_INSERT_LIBRARIES shim for iOS 10.2.1 assistantd
 * 1. Rewrites Mach service names so skeuse_assistantd10 never collides with */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* --- Minimal CoreFoundation declarations --- */
typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef unsigned char Boolean;

#define kCFStringEncodingUTF8 0x08000100U

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef theString, char *buffer, CFIndex bufferSize, CFStringEncoding encoding);
extern CFMutableDictionaryRef CFDictionaryCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFDictionaryRef theDict);
extern const void *CFDictionaryGetValue(CFDictionaryRef theDict, const void *key);
extern void CFDictionarySetValue(CFMutableDictionaryRef theDict, const void *key, const void *value);
extern Boolean CFEqual(CFTypeRef cf1, CFTypeRef cf2);
extern void CFRelease(CFTypeRef cf);

/* --- Minimal ObjC runtime declarations --- */
typedef struct objc_class *Class;
typedef struct objc_object *id;
typedef struct objc_selector *SEL;
typedef struct objc_method *Method;
typedef id (*IMP)(id, SEL, ...);

extern Class objc_getClass(const char *name);
extern SEL sel_registerName(const char *str);
extern Method class_getInstanceMethod(Class cls, SEL name);
extern IMP method_setImplementation(Method m, IMP imp);

/* --- Minimal XPC & Security declarations --- */
typedef void *xpc_connection_t;
typedef void *dispatch_queue_t;
typedef int32_t OSStatus;

extern xpc_connection_t xpc_connection_create_mach_service(const char *name, dispatch_queue_t targetq, uint64_t flags);

extern const CFStringRef kSecAttrAccessible;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnly;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate;

extern OSStatus SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result);
extern OSStatus SecItemUpdate(CFDictionaryRef query, CFDictionaryRef attributesToUpdate);
extern OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result);

/* --- DYLD interpose helper --- */
#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static const struct { \
        const void *replacement; \
        const void *replacee; \
    } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(uintptr_t)&_replacement, \
        (const void *)(uintptr_t)&_replacee \
    }

#define SKEUSE_NO_SIRI_PATH "/private/var/tmp/skeuse_no_siri"

static int siri_shim_disabled(void) {
    return access(SKEUSE_NO_SIRI_PATH, F_OK) == 0;
}

/* Rewrites:
 * com.apple.assistant.<rest>  -> com.apple.assistant10.<rest> */
static int rewrite_mach_service_name(const char *name, char *out, size_t outsz) {
    static const struct {
        const char *from;
        size_t from_len;
        const char *to;
    } rules[] = {
        { "com.apple.assistant.",  20, "com.apple.assistant10."  },
        { "com.apple.assistantd.", 21, "com.apple.assistantd10." },
        { "com.apple.siri.",       15, "com.apple.siri10."       },
    };
    if (!name || !out || outsz == 0) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
        if (strncmp(name, rules[i].from, rules[i].from_len) == 0) {
            int n = snprintf(out, outsz, "%s%s", rules[i].to, name + rules[i].from_len);
            if (n > 0 && (size_t)n < outsz) {
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

/* --- 1. C-level XPC Mach service interpose --- */
static xpc_connection_t shim_xpc_connection_create_mach_service(
    const char *name, dispatch_queue_t targetq, uint64_t flags)
{
    if (!siri_shim_disabled() && name != NULL) {
        char rewritten[256];
        if (rewrite_mach_service_name(name, rewritten, sizeof(rewritten))) {
            fprintf(stderr, "[SkeuSESiri10Shim] xpc mach: %s -> %s\n", name, rewritten);
            return xpc_connection_create_mach_service(rewritten, targetq, flags);
        }
    }
    return xpc_connection_create_mach_service(name, targetq, flags);
}
DYLD_INTERPOSE(shim_xpc_connection_create_mach_service, xpc_connection_create_mach_service);

/* --- 2. NSXPCListener / NSXPCConnection ObjC method swizzles --- */
typedef id (*listener_init_fn)(id, SEL, id);
typedef id (*conn_init_fn)(id, SEL, id, unsigned long);

static listener_init_fn orig_listener_init = NULL;
static conn_init_fn orig_conn_init = NULL;

static CFStringRef maybe_rewrite_cfstring(id nsstr) {
    if (!nsstr || siri_shim_disabled()) {
        return NULL;
    }
    char orig[256];
    if (!CFStringGetCString((CFStringRef)nsstr, orig, (CFIndex)sizeof(orig), kCFStringEncodingUTF8)) {
        return NULL;
    }
    char rewritten[256];
    if (!rewrite_mach_service_name(orig, rewritten, sizeof(rewritten))) {
        return NULL;
    }
    fprintf(stderr, "[SkeuSESiri10Shim] NSXPC mach: %s -> %s\n", orig, rewritten);
    return CFStringCreateWithCString(NULL, rewritten, kCFStringEncodingUTF8);
}

static id shim_listener_initWithMachServiceName(id self, SEL _cmd, id name) {
    CFStringRef rewritten = maybe_rewrite_cfstring(name);
    if (rewritten) {
        id ret = orig_listener_init(self, _cmd, (id)rewritten);
        CFRelease(rewritten);
        return ret;
    }
    return orig_listener_init(self, _cmd, name);
}

static id shim_conn_initWithMachServiceName_options(id self, SEL _cmd, id name, unsigned long options) {
    CFStringRef rewritten = maybe_rewrite_cfstring(name);
    if (rewritten) {
        id ret = orig_conn_init(self, _cmd, (id)rewritten, options);
        CFRelease(rewritten);
        return ret;
    }
    return orig_conn_init(self, _cmd, name, options);
}

/* --- 3. Keychain kSecAttrAccessible* compatibility interpose --- */
static CFDictionaryRef rewrite_sec_accessible(CFDictionaryRef dict, int *did_copy) {
    *did_copy = 0;
    if (!dict || siri_shim_disabled()) {
        return dict;
    }
    const void *val = CFDictionaryGetValue(dict, (const void *)kSecAttrAccessible);
    if (!val) {
        return dict;
    }
    if (val == (const void *)kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate ||
        (kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate != NULL &&
         CFEqual((CFTypeRef)val, (CFTypeRef)kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate))) {
        CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(NULL, 0, dict);
        if (copy) {
            CFDictionarySetValue(copy, (const void *)kSecAttrAccessible,
                                 (const void *)kSecAttrAccessibleAlwaysThisDeviceOnly);
            *did_copy = 1;
            return copy;
        }
    }
    return dict;
}

static OSStatus shim_SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef fixed = rewrite_sec_accessible(attributes, &copied);
    OSStatus st = SecItemAdd(fixed, result);
    if (copied) {
        CFRelease(fixed);
    }
    return st;
}
DYLD_INTERPOSE(shim_SecItemAdd, SecItemAdd);

static OSStatus shim_SecItemUpdate(CFDictionaryRef query, CFDictionaryRef attributesToUpdate) {
    int q_copied = 0, a_copied = 0;
    CFDictionaryRef fixed_q = rewrite_sec_accessible(query, &q_copied);
    CFDictionaryRef fixed_a = rewrite_sec_accessible(attributesToUpdate, &a_copied);
    OSStatus st = SecItemUpdate(fixed_q, fixed_a);
    if (q_copied) {
        CFRelease(fixed_q);
    }
    if (a_copied) {
        CFRelease(fixed_a);
    }
    return st;
}
DYLD_INTERPOSE(shim_SecItemUpdate, SecItemUpdate);

static OSStatus shim_SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef fixed = rewrite_sec_accessible(query, &copied);
    OSStatus st = SecItemCopyMatching(fixed, result);
    if (copied) {
        CFRelease(fixed);
    }
    return st;
}
DYLD_INTERPOSE(shim_SecItemCopyMatching, SecItemCopyMatching);

/* --- Constructor: install ObjC swizzles --- */
__attribute__((constructor))
static void skeuse_siri10_shim_init(void) {
    if (siri_shim_disabled()) {
        fprintf(stderr, "[SkeuSESiri10Shim] disabled by %s\n", SKEUSE_NO_SIRI_PATH);
        return;
    }

    Class listenerCls = objc_getClass("NSXPCListener");
    if (listenerCls) {
        Method m = class_getInstanceMethod(listenerCls, sel_registerName("initWithMachServiceName:"));
        if (m) {
            orig_listener_init = (listener_init_fn)method_setImplementation(
                m, (IMP)shim_listener_initWithMachServiceName);
            fprintf(stderr, "[SkeuSESiri10Shim] hooked -[NSXPCListener initWithMachServiceName:]\n");
        }
    } else {
        fprintf(stderr, "[SkeuSESiri10Shim] WARNING: NSXPCListener class not found\n");
    }

    Class connCls = objc_getClass("NSXPCConnection");
    if (connCls) {
        Method m = class_getInstanceMethod(connCls, sel_registerName("initWithMachServiceName:options:"));
        if (m) {
            orig_conn_init = (conn_init_fn)method_setImplementation(
                m, (IMP)shim_conn_initWithMachServiceName_options);
            fprintf(stderr, "[SkeuSESiri10Shim] hooked -[NSXPCConnection initWithMachServiceName:options:]\n");
        }
    }
}
