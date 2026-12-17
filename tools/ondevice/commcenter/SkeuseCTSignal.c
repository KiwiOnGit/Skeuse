/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 * Co-authored (this file): Pavel Bibichenko
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */
#include "cellular_abi.h"

typedef void *xo;
static dispatch_queue_t queue;
static xo active;
static unsigned generation;
static unsigned delay = 1;
static void retry(void);
static int subscribe(void) {
    static void *ct, *x;
    if (!ct)
        ct = dlopen("/System/Library/Frameworks/CoreTelephony.framework/CoreTelephony",
                    RTLD_NOLOAD | RTLD_NOW);
    if (!ct)
        return 1;
    CFStringRef *sig = dlsym(ct, "kCTIndicatorsSignalStrengthNotification");
    CFStringRef *cell = dlsym(ct, "kCTRegistrationCellChangedNotification");
    CFStringRef *reg = dlsym(ct, "kCTRegistrationStatusChangedNotification");
    CFStringRef *name = dlsym(ct, "kCTRegistrationOperatorNameChangedNotification");
    CFStringRef *statusKey = dlsym(ct, "kCTRegistrationStatus");
    CFStringRef (*readStatus)(void) = dlsym(ct, "CTRegistrationGetStatus");
    if (!reg || !name || !statusKey || !readStatus || !*reg || !*name || !*statusKey)
        return 1;
    if (!sig || !cell || !*sig || !*cell)
        return 1;
    CFTypeRef (*decode)(xo) = dlsym(RTLD_DEFAULT, "_CFXPCCreateCFObjectFromXPCObject");
    if (!x)
        x = dlopen("/usr/lib/libSystem.B.dylib", RTLD_NOW);
#define FN(type, n, ...)                                                                                     \
    type (*n)(__VA_ARGS__) = dlsym(x, #n);                                                                   \
    if (!n)                                                                                                  \
    return 2
    FN(xo, xpc_connection_create_mach_service, const char *, void *, unsigned long long);
    FN(void, xpc_connection_set_event_handler, xo, void *);
    FN(void, xpc_connection_cancel, xo);
    FN(void, xpc_connection_resume, xo);
    FN(xo, xpc_dictionary_create, void *, void *, unsigned long);
    FN(void, xpc_dictionary_set_string, xo, const char *, const char *);
    FN(void, xpc_dictionary_set_int64, xo, const char *, int64_t);
    FN(int64_t, xpc_dictionary_get_int64, xo, const char *);
    FN(xo, xpc_dictionary_get_value, xo, const char *);
    FN(xo, xpc_get_type, xo);
    FN(void, xpc_connection_send_message, xo, xo);
    FN(void, xpc_release, xo);
    if (!decode)
        return 2;
    xo tmp = xpc_dictionary_create(NULL, NULL, 0);
    if (!tmp)
        return 2;
    xo dict = xpc_get_type(tmp);
    xpc_release(tmp);
    const char *service = "com.apple.commcenter.xpc";

    xo c = xpc_connection_create_mach_service(service, queue, 0);
    if (!c)
        return 3;
    active = c;
    ++generation;
    xpc_connection_set_event_handler(c, ^(xo e) {
      if (active != c)
          return;
      if (xpc_get_type(e) != dict) {
          active = NULL;
          ++generation;
          xpc_connection_cancel(c);
          xpc_release(c);
          retry();
          return;
      }
      delay = 1;
      int64_t id = xpc_dictionary_get_int64(e, "kNotificationEvent");
      if (id != 16 && id != 43 && id != 47 && id != 45)
          return;

      if (id == 47)
          ++generation;
      CFStringRef key = id == 16 ? *sig : id == 43 ? *cell : id == 47 ? *reg : id == 45 ? *name : NULL;
      if (!key)
          return;
      xo data = xpc_dictionary_get_value(e, "kNotificationDict");
      if (!data || xpc_get_type(data) != dict)
          return;
      CFTypeRef fields = decode(data);
      if (!fields)
          return;
      if (CFGetTypeID(fields) != CFDictionaryGetTypeID()) {
          CFRelease(fields);
          return;
      }
      dispatch_async(dispatch_get_main_queue(), ^{
        CFNotificationCenterPostNotification(CFNotificationCenterGetLocalCenter(), key, NULL,
                                             (CFDictionaryRef)fields, true);
        CFRelease(fields);
      });
    });
    xpc_connection_resume(c);
    xo who = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(who, "kRequest", "kWhois");
    xpc_dictionary_set_string(who, "kProgName", "SkeuseCTSignal");
    xpc_connection_send_message(c, who);
    xpc_release(who);
    // iOS 10 wire IDs for signal, cell, registration and operator name.
    const int ids[] = {16, 43, 47, 45};
    for (unsigned i = 0; i < sizeof(ids) / sizeof(*ids); i++) {
        xo m = xpc_dictionary_create(NULL, NULL, 0);
        xpc_dictionary_set_string(m, "kRequest", "kRegisterNotification");
        xpc_dictionary_set_int64(m, "kEvent", ids[i]);
        xpc_connection_send_message(c, m);
        xpc_release(m);
    }
    // Recover an already registered network if check-in raced the subscription.
    unsigned token = generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), queue, ^{
      if (token != generation)
          return;
      dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{
        CFStringRef state = readStatus();
        if (!state || !(CFEqual(state, CFSTR("kCTRegistrationStatusRegisteredHome")) ||
                        CFEqual(state, CFSTR("kCTRegistrationStatusRegisteredRoaming"))))
            return;
        CFDictionaryRef info =
            CFDictionaryCreate(NULL, (const void **)statusKey, (const void **)&state, 1,
                               &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (!info)
            return;
        dispatch_async(queue, ^{
          if (token != generation) {
              CFRelease(info);
              return;
          }
          dispatch_async(dispatch_get_main_queue(), ^{
            CFNotificationCenterPostNotification(CFNotificationCenterGetLocalCenter(), *reg, NULL, info,
                                                 true);
            CFRelease(info);
          });
        });
      });
    });
    return 0;
}
// Only this serial queue owns the connection and the retry timer.
static void retry(void) {
    unsigned seconds = delay;
    if (delay < 8)
        delay *= 2;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC), queue, ^{
      if (!active && subscribe())
          retry();
    });
}
__attribute__((constructor)) static void install(void) {
    if (kCFCoreFoundationVersionNumber >= 800 || strcmp(getprogname(), "SpringBoard"))
        return;
    queue = dispatch_queue_create("org.skeuse.signal", NULL);
    if (queue)
        dispatch_async(queue, ^{
          retry();
        });
}
