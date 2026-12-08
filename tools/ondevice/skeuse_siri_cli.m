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

/* skeuse_siri_cli.m — Stage 1 standalone arm64 CLI tester for skeuse_assistantd10
 * Connects to com.apple.assistant10.client via NSXPCConnection using */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>

/* --- Minimal CoreFoundation declarations --- */
typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef long CFIndex;
typedef uint32_t CFStringEncoding;
typedef unsigned char Boolean;

#define kCFStringEncodingUTF8 0x08000100U

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc, const char *cStr, CFStringEncoding encoding);
extern Boolean CFStringGetCString(CFStringRef theString, char *buffer, CFIndex bufferSize, CFStringEncoding encoding);
extern void CFRelease(CFTypeRef cf);

/* --- Minimal libdispatch declarations --- */
typedef void *dispatch_semaphore_t;
typedef uint64_t dispatch_time_t;

#define DISPATCH_TIME_NOW  0ULL
#define NSEC_PER_SEC       1000000000ULL

extern dispatch_semaphore_t dispatch_semaphore_create(long value);
extern long dispatch_semaphore_wait(dispatch_semaphore_t dsema, dispatch_time_t timeout);
extern long dispatch_semaphore_signal(dispatch_semaphore_t dsema);
extern dispatch_time_t dispatch_time(dispatch_time_t when, int64_t delta);

/* --- Minimal ObjC runtime declarations --- */
typedef struct objc_class *Class;
typedef struct objc_object *id;
typedef struct objc_selector *SEL;
typedef void (*IMP)(void);

extern Class objc_getClass(const char *name);
extern SEL sel_registerName(const char *str);
extern Class objc_allocateClassPair(Class superclass, const char *name, size_t extraBytes);
extern bool class_addMethod(Class cls, SEL name, IMP imp, const char *types);
extern void objc_registerClassPair(Class cls);
extern Class object_getClass(id obj);
extern const char *class_getName(Class cls);
extern id objc_msgSend(id, SEL, ...);

#define SEND0(ret, obj, sel) \
    ((ret (*)(id, SEL))(void *)objc_msgSend)((id)(obj), sel_registerName(sel))
#define SEND1(ret, obj, sel, a1) \
    ((ret (*)(id, SEL, __typeof__(a1)))(void *)objc_msgSend)((id)(obj), sel_registerName(sel), (a1))
#define SEND2(ret, obj, sel, a1, a2) \
    ((ret (*)(id, SEL, __typeof__(a1), __typeof__(a2)))(void *)objc_msgSend)((id)(obj), sel_registerName(sel), (a1), (a2))

typedef id (*af_interface_fn)(void);

/* --- Shared CLI state --- */
static dispatch_semaphore_t g_done_sem = NULL;
static volatile int g_status = 1;
static volatile int g_cmd_count = 0;

static void print_obj_desc(const char *prefix, id obj) {
    if (!obj) {
        printf("%s: (nil)\n", prefix);
        fflush(stdout);
        return;
    }
    const char *cls_name = class_getName(object_getClass(obj));
    id desc = SEND0(id, obj, "description");
    char buf[4096];
    if (desc && CFStringGetCString((CFStringRef)desc, buf, (CFIndex)sizeof(buf), kCFStringEncodingUTF8)) {
        printf("%s [%s]: %s\n", prefix, cls_name ? cls_name : "?", buf);
    } else {
        printf("%s [%s]: <unprintable>\n", prefix, cls_name ? cls_name : "?");
    }
    fflush(stdout);
}

/* --- AFClientServiceDelegate callbacks --- */
static void dlg_recordingWillBegin(id self, SEL _cmd, id uuid) {
    (void)self; (void)_cmd;
    print_obj_desc("[delegate] adSpeechRecordingWillBeginWithSessionUUID", uuid);
}

static void dlg_recordingDidBegin(id self, SEL _cmd, id route, id uuid) {
    (void)self; (void)_cmd; (void)uuid;
    print_obj_desc("[delegate] adSpeechRecordingDidBeginOnAVRecordRoute", route);
}

static void dlg_recordingDidEnd(id self, SEL _cmd, id uuid) {
    (void)self; (void)_cmd;
    print_obj_desc("[delegate] adSpeechRecordingDidEndWithSessionUUID", uuid);
}

static void dlg_recordingDidCancel(id self, SEL _cmd, id uuid) {
    (void)self; (void)_cmd;
    print_obj_desc("[delegate] adSpeechRecordingDidCancelWithSessionUUID", uuid);
}

static void dlg_recordingDidFail(id self, SEL _cmd, id err, id uuid) {
    (void)self; (void)_cmd; (void)uuid;
    print_obj_desc("[delegate] adSpeechRecordingDidFail", err);
    g_status = 2;
    if (g_done_sem) {
        dispatch_semaphore_signal(g_done_sem);
    }
}

static void dlg_speechRecognized(id self, SEL _cmd, id speech, id model, id uuid) {
    (void)self; (void)_cmd; (void)model; (void)uuid;
    print_obj_desc("[delegate] adSpeechRecognized", speech);
}

static void dlg_speechRecognizedPartial(id self, SEL _cmd, id partial, id model) {
    (void)self; (void)_cmd; (void)model;
    print_obj_desc("[delegate] adSpeechRecognizedPartialResult", partial);
}

static void dlg_didReceiveCommand(id self, SEL _cmd, id cmdWrapper, id replyBlock) {
    (void)self; (void)_cmd;
    g_cmd_count++;
    id obj = cmdWrapper;
    if (obj && SEND1(bool, obj, "respondsToSelector:", sel_registerName("wrappedObject"))) {
        id unwrapped = SEND0(id, obj, "wrappedObject");
        if (unwrapped) {
            obj = unwrapped;
        }
    }
    print_obj_desc("[delegate] adRequestDidReceiveCommand", obj);
    if (obj && SEND1(bool, obj, "respondsToSelector:", sel_registerName("dictionary"))) {
        id dict = SEND0(id, obj, "dictionary");
        print_obj_desc("  -> AceObject.dictionary", dict);
    }
    if (replyBlock) {
        void (^blk)(id, id) = (void (^)(id, id))replyBlock;
        blk(NULL, NULL);
    }
}

static void dlg_didComplete(id self, SEL _cmd, bool success, id err) {
    (void)self; (void)_cmd;
    printf("[delegate] adRequestDidCompleteWithSuccess: %s\n", success ? "YES" : "NO");
    if (err) {
        print_obj_desc("  -> error", err);
    }
    fflush(stdout);
    g_status = success ? 0 : 3;
    if (g_done_sem) {
        dispatch_semaphore_signal(g_done_sem);
    }
}

static void dlg_dismissAssistant(id self, SEL _cmd) {
    (void)self; (void)_cmd;
    printf("[delegate] adRequestRequestedDismissAssistant\n");
    fflush(stdout);
}

static void dlg_shouldSpeakChanged(id self, SEL _cmd, bool shouldSpeak) {
    (void)self; (void)_cmd;
    printf("[delegate] adShouldSpeakStateDidChange: %s\n", shouldSpeak ? "YES" : "NO");
    fflush(stdout);
}

static id make_delegate_instance(void) {
    Class base = objc_getClass("NSObject");
    if (!base) {
        return NULL;
    }
    Class cls = objc_getClass("SkeuSESiriCLIDelegate");
    if (!cls) {
        cls = objc_allocateClassPair(base, "SkeuSESiriCLIDelegate", 0);
        if (!cls) {
            return NULL;
        }
        class_addMethod(cls, sel_registerName("adSpeechRecordingWillBeginWithSessionUUID:"),
                        (IMP)dlg_recordingWillBegin, "v@:@");
        class_addMethod(cls, sel_registerName("adSpeechRecordingDidBeginOnAVRecordRoute:sessionUUID:"),
                        (IMP)dlg_recordingDidBegin, "v@:@@");
        class_addMethod(cls, sel_registerName("adSpeechRecordingDidEndWithSessionUUID:"),
                        (IMP)dlg_recordingDidEnd, "v@:@");
        class_addMethod(cls, sel_registerName("adSpeechRecordingDidCancelWithSessionUUID:"),
                        (IMP)dlg_recordingDidCancel, "v@:@");
        class_addMethod(cls, sel_registerName("adSpeechRecordingDidFail:sessionUUID:"),
                        (IMP)dlg_recordingDidFail, "v@:@@");
        class_addMethod(cls, sel_registerName("adSpeechRecognized:usingSpeechModel:sessionUUID:"),
                        (IMP)dlg_speechRecognized, "v@:@@@");
        class_addMethod(cls, sel_registerName("adSpeechRecognizedPartialResult:usingSpeechModel:"),
                        (IMP)dlg_speechRecognizedPartial, "v@:@@");
        class_addMethod(cls, sel_registerName("adRequestDidReceiveCommand:reply:"),
                        (IMP)dlg_didReceiveCommand, "v@:@@?");
        class_addMethod(cls, sel_registerName("adRequestDidCompleteWithSuccess:error:"),
                        (IMP)dlg_didComplete, "v@:B@");
        class_addMethod(cls, sel_registerName("adRequestRequestedDismissAssistant"),
                        (IMP)dlg_dismissAssistant, "v@:");
        class_addMethod(cls, sel_registerName("adShouldSpeakStateDidChange:"),
                        (IMP)dlg_shouldSpeakChanged, "v@:B");
        objc_registerClassPair(cls);
    }
    id inst = SEND0(id, (id)cls, "alloc");
    return SEND0(id, inst, "init");
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [--ping | --audio <path.caf>] [--narrowband] [--service <name>] [--timeout <sec>]\n",
            prog);
}

int main(int argc, char **argv) {
    int mode_audio = 0;
    bool narrowband = false;
    const char *audio_path = NULL;
    const char *service_name = "com.apple.assistant10.client";
    int timeout_sec = -1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ping") == 0) {
            mode_audio = 0;
        } else if (strcmp(argv[i], "--audio") == 0 && i + 1 < argc) {
            mode_audio = 1;
            audio_path = argv[++i];
        } else if (strcmp(argv[i], "--narrowband") == 0) {
            narrowband = true;
        } else if (strcmp(argv[i], "--service") == 0 && i + 1 < argc) {
            service_name = argv[++i];
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            timeout_sec = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (argv[i][0] != '-' && !audio_path) {
            mode_audio = 1;
            audio_path = argv[i];
        } else {
            usage(argv[0]);
            return 64;
        }
    }

    if (timeout_sec <= 0) {
        timeout_sec = mode_audio ? 30 : 15;
    }

    if (mode_audio) {
        if (!audio_path || access(audio_path, R_OK) != 0) {
            fprintf(stderr, "skeuse_siri_cli: audio file not readable: %s\n",
                    audio_path ? audio_path : "(null)");
            return 66;
        }
    }

    /* Load Foundation + AssistantServices from dyld_shared_cache_arm64 */
    void *h_found = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_NOW | RTLD_GLOBAL);
    if (!h_found) {
        fprintf(stderr, "skeuse_siri_cli: dlopen Foundation failed: %s\n", dlerror());
        return 10;
    }
    void *h_af = dlopen("/System/Library/PrivateFrameworks/AssistantServices.framework/AssistantServices",
                        RTLD_NOW | RTLD_GLOBAL);
    if (!h_af) {
        fprintf(stderr, "skeuse_siri_cli: dlopen AssistantServices failed: %s\n", dlerror());
        return 11;
    }

    af_interface_fn get_svc_iface = (af_interface_fn)dlsym(h_af, "AFClientServiceXPCInterface");
    af_interface_fn get_dlg_iface = (af_interface_fn)dlsym(h_af, "AFClientServiceDelegateXPCInterface");
    if (!get_svc_iface || !get_dlg_iface) {
        fprintf(stderr, "skeuse_siri_cli: missing AFClientService*XPCInterface symbols\n");
        return 12;
    }

    Class connCls = objc_getClass("NSXPCConnection");
    Class urlCls = objc_getClass("NSURL");
    if (!connCls || !urlCls) {
        fprintf(stderr, "skeuse_siri_cli: NSXPCConnection or NSURL class missing\n");
        return 13;
    }

    id delegate = make_delegate_instance();
    if (!delegate) {
        fprintf(stderr, "skeuse_siri_cli: failed to instantiate delegate\n");
        return 14;
    }

    CFStringRef svcCF = CFStringCreateWithCString(NULL, service_name, kCFStringEncodingUTF8);
    id conn = SEND0(id, (id)connCls, "alloc");
    conn = SEND2(id, conn, "initWithMachServiceName:options:", (id)svcCF, (unsigned long)0);
    CFRelease(svcCF);
    if (!conn) {
        fprintf(stderr, "skeuse_siri_cli: initWithMachServiceName:options: returned nil\n");
        return 15;
    }

    SEND1(void, conn, "setRemoteObjectInterface:", get_svc_iface());
    SEND1(void, conn, "setExportedInterface:", get_dlg_iface());
    SEND1(void, conn, "setExportedObject:", delegate);

    g_done_sem = dispatch_semaphore_create(0);

    void (^on_interrupt)(void) = ^{
        fprintf(stderr, "[xpc] connection interrupted (%s)\n", service_name);
    };
    void (^on_invalidate)(void) = ^{
        fprintf(stderr, "[xpc] connection invalidated (%s)\n", service_name);
        if (g_done_sem) {
            dispatch_semaphore_signal(g_done_sem);
        }
    };
    SEND1(void, conn, "setInterruptionHandler:", (id)on_interrupt);
    SEND1(void, conn, "setInvalidationHandler:", (id)on_invalidate);
    SEND0(void, conn, "resume");

    void (^on_proxy_err)(id) = ^(id err) {
        print_obj_desc("[xpc] remoteObjectProxyWithErrorHandler", err);
        g_status = 4;
        if (g_done_sem) {
            dispatch_semaphore_signal(g_done_sem);
        }
    };
    id proxy = SEND1(id, conn, "remoteObjectProxyWithErrorHandler:", (id)on_proxy_err);
    if (!proxy) {
        fprintf(stderr, "skeuse_siri_cli: remoteObjectProxyWithErrorHandler returned nil\n");
        SEND0(void, conn, "invalidate");
        return 16;
    }

    if (!mode_audio) {
        printf("skeuse_siri_cli: pinging %s via _barrierWithReply: (timeout %ds)...\n",
               service_name, timeout_sec);
        fflush(stdout);
        void (^barrier_reply)(void) = ^{
            printf("skeuse_siri_cli: PING OK (%s responded to _barrierWithReply:)\n", service_name);
            fflush(stdout);
            g_status = 0;
            dispatch_semaphore_signal(g_done_sem);
        };
        SEND1(void, proxy, "_barrierWithReply:", (id)barrier_reply);
    } else {
        printf("skeuse_siri_cli: sending %s to %s via _startSpeechWithURL:isNarrowBand:%s (timeout %ds)...\n",
               audio_path, service_name, narrowband ? "YES" : "NO", timeout_sec);
        fflush(stdout);
        CFStringRef pathCF = CFStringCreateWithCString(NULL, audio_path, kCFStringEncodingUTF8);
        id fileURL = SEND1(id, (id)urlCls, "fileURLWithPath:", (id)pathCF);
        CFRelease(pathCF);
        if (!fileURL) {
            fprintf(stderr, "skeuse_siri_cli: NSURL fileURLWithPath: returned nil\n");
            SEND0(void, conn, "invalidate");
            return 17;
        }
        SEND2(void, proxy, "_startSpeechWithURL:isNarrowBand:", fileURL, narrowband);
    }

    dispatch_time_t dl = dispatch_time(DISPATCH_TIME_NOW, (int64_t)timeout_sec * (int64_t)NSEC_PER_SEC);
    long timed_out = dispatch_semaphore_wait(g_done_sem, dl);
    if (timed_out != 0) {
        fprintf(stderr, "skeuse_siri_cli: timed out after %ds (commands received: %d)\n",
                timeout_sec, (int)g_cmd_count);
        g_status = 124;
    } else if (mode_audio) {
        printf("skeuse_siri_cli: done (status=%d, commands=%d)\n", (int)g_status, (int)g_cmd_count);
        SEND0(void, proxy, "endSession");
    }

    SEND0(void, conn, "invalidate");
    return (int)g_status;
}
