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

/* libSkeuSEMobileActivation10Shim.dylib — arm64 shim for iOS 10.2.1 mobileactivationd on SkeuSE.
 * - Maps container_system_* -> /private/var/mobile/Library/Caches/com.apple.mobileactivationd */
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAD_CONTAINER_BASE   "/private/var/mobile/Library/Caches/com.apple.mobileactivationd"
#define OFF_SWITCH_PATH      "/private/var/tmp/skeuse_no_imsg10"
#define CONTAINER_ERROR_NONE 1ULL

typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef struct __CFDictionary *CFMutableDictionaryRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef unsigned char Boolean;
typedef int32_t OSStatus;

#define kCFStringEncodingUTF8 0x08000100U

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef theString, char *buffer, CFIndex bufferSize, CFStringEncoding encoding);
extern CFMutableDictionaryRef CFDictionaryCreateMutableCopy(CFAllocatorRef allocator, CFIndex capacity, CFDictionaryRef theDict);
extern const void *CFDictionaryGetValue(CFDictionaryRef theDict, const void *key);
extern void CFDictionarySetValue(CFMutableDictionaryRef theDict, const void *key, const void *value);
extern Boolean CFEqual(CFTypeRef cf1, CFTypeRef cf2);
extern void CFRelease(CFTypeRef cf);

extern const CFStringRef kSecAttrAccessible;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnly;
extern const CFStringRef kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate;

extern OSStatus SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result);
extern OSStatus SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result);
extern OSStatus SecItemDelete(CFDictionaryRef query);

extern CFTypeRef MGCopyAnswer(CFStringRef prop);
extern char *container_system_path_for_identifier(const char *identifier, uint64_t *error_out);
extern char *container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out);

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static const struct { \
        const void *replacement; \
        const void *replacee; \
    } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(uintptr_t)&_replacement, \
        (const void *)(uintptr_t)&_replacee \
    }

static int shim_disabled(void) {
    return access(OFF_SWITCH_PATH, F_OK) == 0;
}

static int ensure_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    return (mkdir(path, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int valid_group_id(const char *s) {
    if (!s || !*s) return 0;
    size_t len = 0;
    for (const char *p = s; *p; p++, len++) {
        if (len >= 96) return 0;
        char c = *p;
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
        if (c == '.' && p[1] == '.') return 0;
    }
    if (s[0] == '.') return 0;
    return 1;
}

static char *shim_container_system_path_for_identifier(const char *identifier, uint64_t *error_out) {
    if (shim_disabled()) {
        return container_system_path_for_identifier(identifier, error_out);
    }
    (void)identifier;
    if (ensure_dir(MAD_CONTAINER_BASE) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char *res = strdup(MAD_CONTAINER_BASE);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_path_for_identifier, container_system_path_for_identifier);

static char *shim_container_system_group_path_for_identifier(void *reserved, const char *group_id, uint64_t *error_out) {
    if (shim_disabled()) {
        return container_system_group_path_for_identifier(reserved, group_id, error_out);
    }
    (void)reserved;
    if (!valid_group_id(group_id) || ensure_dir(MAD_CONTAINER_BASE) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s", MAD_CONTAINER_BASE, group_id);
    if (n <= 0 || (size_t)n >= sizeof(path) || ensure_dir(path) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char *res = strdup(path);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_group_path_for_identifier, container_system_group_path_for_identifier);

static CFDictionaryRef rewrite_sec_accessible(CFDictionaryRef dict, int *did_copy) {
    *did_copy = 0;
    if (!dict || shim_disabled()) return dict;
    const void *val = CFDictionaryGetValue(dict, kSecAttrAccessible);
    if (!val || !CFEqual(val, kSecAttrAccessibleAlwaysThisDeviceOnlyPrivate)) {
        return dict;
    }
    CFMutableDictionaryRef mut = CFDictionaryCreateMutableCopy(NULL, 0, dict);
    if (!mut) return dict;
    CFDictionarySetValue(mut, kSecAttrAccessible, kSecAttrAccessibleAlwaysThisDeviceOnly);
    *did_copy = 1;
    return mut;
}

static OSStatus shim_SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(attributes, &copied);
    OSStatus st = SecItemAdd(eff, result);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemAdd, SecItemAdd);

static OSStatus shim_SecItemCopyMatching(CFDictionaryRef query, CFTypeRef *result) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(query, &copied);
    OSStatus st = SecItemCopyMatching(eff, result);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemCopyMatching, SecItemCopyMatching);

static OSStatus shim_SecItemDelete(CFDictionaryRef query) {
    int copied = 0;
    CFDictionaryRef eff = rewrite_sec_accessible(query, &copied);
    OSStatus st = SecItemDelete(eff);
    if (copied) CFRelease(eff);
    return st;
}
DYLD_INTERPOSE(shim_SecItemDelete, SecItemDelete);

static CFTypeRef shim_MGCopyAnswer(CFStringRef prop) {
    if (!shim_disabled() && prop) {
        char key[64];
        if (CFStringGetCString(prop, key, (CFIndex)sizeof(key), kCFStringEncodingUTF8)) {
            if (strcmp(key, "ProductVersion") == 0) {
                return CFStringCreateWithCString(NULL, "10.2.1", kCFStringEncodingUTF8);
            }
            if (strcmp(key, "BuildVersion") == 0) {
                return CFStringCreateWithCString(NULL, "14D27", kCFStringEncodingUTF8);
            }
        }
    }
    return MGCopyAnswer(prop);
}
DYLD_INTERPOSE(shim_MGCopyAnswer, MGCopyAnswer);

__attribute__((constructor))
static void mad_shim_init(void) {
    if (!shim_disabled()) {
        (void)ensure_dir(MAD_CONTAINER_BASE);
        fprintf(stderr, "[SkeuSEMobileActivation10Shim] active (os=10.2.1/14D27, base=%s)\n", MAD_CONTAINER_BASE);
    }
}
