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

/* siri_bridge.m — arm64 skeuse_siribridge daemon (iOS 10.2.1 arm64ul)
 * Project SkeuSE — Area 1 (Siri Bridge, Stage 2) */

#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#import <objc/message.h>
#import <objc/runtime.h>

#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xpc/xpc.h>

#include "siri_sa_mapper.h"

/* Private on iOS SDK headers but exported by iOS libxpc (verified in DSC64) */
extern xpc_connection_t skeuse_xpc_connection_create_mach_service(
    const char *name, dispatch_queue_t targetq, uint64_t flags)
    __asm__("_xpc_connection_create_mach_service");

#define SKEUSE_SIRI_OFFSWITCH_PATH "/private/var/tmp/skeuse_no_siri"
#define SKEUSE_AUDIO32_PATH        "/usr/libexec/skeuse_siri_audio32"

/* iOS 6 DKMessage wire envelope keys (verified in DSC32 AssistantServices) */
static const char *const kDKNameKey       = "kDKMessageNameKey";
static const char *const kDKInfoKey       = "kDKMessageInfoKey";
static const char *const kDKNeedsReplyKey = "needsReply";

extern char **environ;

static bool siri_offswitch_active(void) {
    return access(SKEUSE_SIRI_OFFSWITCH_PATH, F_OK) == 0;
}

static void bridge_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void bridge_log(const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[skeuse_siribridge] ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    fflush(stderr);
}

/* --- Dynamic resolution of iOS 10.2.1 AssistantServices XPC interfaces --- */

typedef id (*af_xpc_iface_fn)(void);

typedef struct {
    void *handle;
    af_xpc_iface_fn client_service;
    af_xpc_iface_fn client_delegate;
    af_xpc_iface_fn dictation_service;
    af_xpc_iface_fn dictation_delegate;
    af_xpc_iface_fn settings_service;
} af_interfaces_t;

static af_interfaces_t g_af = {0};

static void load_assistant_services_interfaces(void) {
    if (g_af.handle) return;
    g_af.handle = dlopen(
        "/System/Library/PrivateFrameworks/AssistantServices.framework/AssistantServices",
        RTLD_LAZY | RTLD_LOCAL);
    if (!g_af.handle) {
        bridge_log("note: AssistantServices.framework not loaded (%s)", dlerror() ?: "unknown");
        return;
    }
    g_af.client_service     = (af_xpc_iface_fn)dlsym(g_af.handle, "AFClientServiceXPCInterface");
    g_af.client_delegate    = (af_xpc_iface_fn)dlsym(g_af.handle, "AFClientServiceDelegateXPCInterface");
    g_af.dictation_service  = (af_xpc_iface_fn)dlsym(g_af.handle, "AFDictationServiceXPCInterface");
    g_af.dictation_delegate = (af_xpc_iface_fn)dlsym(g_af.handle, "AFDictationServiceDelegateXPCInterface");
    g_af.settings_service   = (af_xpc_iface_fn)dlsym(g_af.handle, "AFSettingsServiceXPCInterface");
}

/* --- Minimal NSXPCConnection interface declarations (no iOS SDK required) --- */

@interface SkeuSENSXPCConnectionStub : NSObject
- (instancetype)initWithMachServiceName:(NSString *)name options:(NSUInteger)options;
- (void)setRemoteObjectInterface:(id)iface;
- (void)setExportedInterface:(id)iface;
- (void)setExportedObject:(id)obj;
- (void)setInterruptionHandler:(void (^)(void))handler;
- (void)setInvalidationHandler:(void (^)(void))handler;
- (void)resume;
- (void)invalidate;
- (id)remoteObjectProxy;
- (id)remoteObjectProxyWithErrorHandler:(void (^)(NSError *error))handler;
@end

/* --- XPC <-> NSDictionary/bplist helpers --- */

static NSDictionary *decode_dk_info(xpc_object_t msg) {
    if (!msg || xpc_get_type(msg) != XPC_TYPE_DICTIONARY) return nil;
    xpc_object_t info = xpc_dictionary_get_value(msg, kDKInfoKey);
    if (!info) return nil;
    if (xpc_get_type(info) == XPC_TYPE_DATA) {
        size_t len = xpc_data_get_length(info);
        const void *ptr = xpc_data_get_bytes_ptr(info);
        if (!ptr || len == 0) return nil;
        NSData *data = [NSData dataWithBytes:ptr length:len];
        NSError *err = nil;
        id plist = [NSPropertyListSerialization propertyListWithData:data
                                                             options:NSPropertyListImmutable
                                                              format:NULL
                                                               error:&err];
        if ([plist isKindOfClass:[NSDictionary class]]) {
            return (NSDictionary *)plist;
        }
    }
    return nil;
}

static void send_dk_message(xpc_connection_t peer, const char *name, NSDictionary *info) {
    if (!peer || !name) return;
    xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
    if (!msg) return;
    xpc_dictionary_set_string(msg, kDKNameKey, name);
    if (info) {
        NSError *err = nil;
        NSData *bp = [NSPropertyListSerialization dataWithPropertyList:info
                                                                format:NSPropertyListBinaryFormat_v1_0
                                                               options:0
                                                                 error:&err];
        if (bp && bp.length > 0) {
            xpc_dictionary_set_data(msg, kDKInfoKey, bp.bytes, bp.length);
        }
    }
    xpc_connection_send_message(peer, msg);
}

static void send_dk_reply(xpc_connection_t peer, xpc_object_t req, NSDictionary *info) {
    if (!peer || !req) return;
    xpc_object_t reply = xpc_dictionary_create_reply(req);
    if (!reply) return;
    if (info) {
        NSError *err = nil;
        NSData *bp = [NSPropertyListSerialization dataWithPropertyList:info
                                                                format:NSPropertyListBinaryFormat_v1_0
                                                               options:0
                                                                 error:&err];
        if (bp && bp.length > 0) {
            xpc_dictionary_set_data(reply, kDKInfoKey, bp.bytes, bp.length);
        }
    }
    xpc_connection_send_message(peer, reply);
}

/* Extract NSDictionary from an AceObject (or AFXPCWrapper wrapping one). */
static NSDictionary *extract_ace_dict(id obj) {
    if (!obj) return nil;
    if ([obj isKindOfClass:[NSDictionary class]]) {
        return (NSDictionary *)obj;
    }
    SEL wrappedSel = NSSelectorFromString(@"wrappedObject");
    if ([obj respondsToSelector:wrappedSel]) {
        id inner = ((id (*)(id, SEL))objc_msgSend)(obj, wrappedSel);
        if (inner) obj = inner;
    }
    SEL dictSel = NSSelectorFromString(@"dictionary");
    if ([obj respondsToSelector:dictSel]) {
        id d = ((id (*)(id, SEL))objc_msgSend)(obj, dictSel);
        if ([d isKindOfClass:[NSDictionary class]]) {
            return (NSDictionary *)d;
        }
    }
    return nil;
}

static NSDictionary *downmap_ace_nsdict(NSDictionary *src, siri_sa_map_stats_t *stats) {
    if (!src) return nil;
    CFDictionaryRef mapped = siri_sa_downmap_dict((__bridge CFDictionaryRef)src, stats);
    if (!mapped) return nil;
    return (__bridge_transfer NSDictionary *)mapped;
}

/* --- Per-client bridge session (iOS 6 XPC peer <-> iOS 10 NSXPCConnection) --- */

@interface SkeuSESiriSession : NSObject
@property (nonatomic, copy) NSString *serviceKind;
@property (nonatomic, strong) id nsxpc;
@property (nonatomic, assign) pid_t audioPid;
@property (nonatomic, copy) NSString *activeCafPath;
@end

@implementation SkeuSESiriSession {
    xpc_connection_t _peer;
    dispatch_queue_t _queue;
    uint32_t _seq;
}

- (instancetype)initWithPeer:(xpc_connection_t)peer
                 serviceKind:(NSString *)kind
                       queue:(dispatch_queue_t)queue {
    self = [super init];
    if (self) {
        _peer = peer;
        _serviceKind = [kind copy];
        _queue = queue;
        _audioPid = -1;
        [self connectBackend];
    }
    return self;
}

- (void)dealloc {
    [self stopAudioHelper:YES];
    if (self.nsxpc) {
        [(SkeuSENSXPCConnectionStub *)self.nsxpc invalidate];
        self.nsxpc = nil;
    }
    _peer = nil;
}

- (void)connectBackend {
    Class nsxpcCls = NSClassFromString(@"NSXPCConnection");
    if (!nsxpcCls) {
        bridge_log("error: NSXPCConnection class unavailable");
        return;
    }
    NSString *machName = [NSString stringWithFormat:@"com.apple.assistant10.%@", self.serviceKind];
    SkeuSENSXPCConnectionStub *conn = [(SkeuSENSXPCConnectionStub *)[nsxpcCls alloc]
        initWithMachServiceName:machName options:0];
    if (!conn) {
        bridge_log("error: failed to create NSXPCConnection for %s", machName.UTF8String);
        return;
    }

    if ([self.serviceKind isEqualToString:@"client"]) {
        if (g_af.client_service)  [conn setRemoteObjectInterface:g_af.client_service()];
        if (g_af.client_delegate) [conn setExportedInterface:g_af.client_delegate()];
        [conn setExportedObject:self];
    } else if ([self.serviceKind isEqualToString:@"dictation"]) {
        if (g_af.dictation_service)  [conn setRemoteObjectInterface:g_af.dictation_service()];
        if (g_af.dictation_delegate) [conn setExportedInterface:g_af.dictation_delegate()];
        [conn setExportedObject:self];
    } else if ([self.serviceKind isEqualToString:@"settings"]) {
        if (g_af.settings_service) [conn setRemoteObjectInterface:g_af.settings_service()];
    }

    __weak SkeuSESiriSession *weakSelf = self;
    [conn setInterruptionHandler:^{
        bridge_log("backend %s interrupted", machName.UTF8String);
    }];
    [conn setInvalidationHandler:^{
        SkeuSESiriSession *strongSelf = weakSelf;
        if (strongSelf) {
            bridge_log("backend %s invalidated", machName.UTF8String);
            strongSelf.nsxpc = nil;
        }
    }];
    [conn resume];
    self.nsxpc = conn;
}

- (id)remoteProxy {
    if (!self.nsxpc) {
        [self connectBackend];
    }
    if (!self.nsxpc) return nil;
    return [(SkeuSENSXPCConnectionStub *)self.nsxpc remoteObjectProxyWithErrorHandler:^(NSError *err) {
        bridge_log("NSXPC remote error (%s): %ld",
                   self.serviceKind.UTF8String, (long)err.code);
    }];
}

/* --- 32-bit AudioQueue helper lifecycle (Stage 3 audio path) --- */

- (void)stopAudioHelper:(BOOL)cancel {
    if (self.audioPid > 0) {
        kill(self.audioPid, cancel ? SIGTERM : SIGUSR1);
    }
}

- (void)startAudioCaptureAndForward {
    if (siri_offswitch_active()) return;

    if (access(SKEUSE_AUDIO32_PATH, X_OK) != 0) {
        bridge_log("audio32 helper missing at %s; requesting direct assistantd10 recording",
                   SKEUSE_AUDIO32_PATH);
        id proxy = [self remoteProxy];
        SEL sel = NSSelectorFromString(@"startRequestWithInfo:");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, id))objc_msgSend)(proxy, sel, nil);
        }
        return;
    }

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        bridge_log("pipe() failed: %d", errno);
        return;
    }

    _seq++;
    NSString *cafPath = [NSString stringWithFormat:@"/tmp/skeuse_siri_%d_%u.caf",
                         (int)getpid(), _seq];
    self.activeCafPath = cafPath;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addclose(&fa, pipefd[0]);
    posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, pipefd[1]);

    char *argv[] = {
        (char *)SKEUSE_AUDIO32_PATH,
        (char *)"--out",
        (char *)cafPath.UTF8String,
        (char *)"--max-sec",
        (char *)"12",
        NULL
    };

    pid_t pid = -1;
    int rc = posix_spawn(&pid, SKEUSE_AUDIO32_PATH, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pipefd[1]);

    if (rc != 0) {
        close(pipefd[0]);
        bridge_log("posix_spawn(%s) failed: %d", SKEUSE_AUDIO32_PATH, rc);
        send_dk_message(_peer, "kACMessageSpeechRecordingDidFail", nil);
        return;
    }

    self.audioPid = pid;
    send_dk_message(_peer, "kACMessageSpeechRecordingWillBegin", nil);
    send_dk_message(_peer, "kACMessageSpeechRecordingDidBegin", nil);

    int read_fd = pipefd[0];
    __weak SkeuSESiriSession *weakSelf = self;
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        FILE *fp = fdopen(read_fd, "r");
        char line[128];
        if (fp) {
            while (fgets(line, sizeof(line), fp)) {
                float avg = -60.0f, peak = -60.0f;
                if (sscanf(line, "PWR %f %f", &avg, &peak) == 2) {
                    SkeuSESiriSession *s = weakSelf;
                    if (s) {
                        send_dk_message(s->_peer, "kACMessageSpeechLevelUpdate", @{
                            @"kACSpeechLevelUpdateAveragePowerKey": @(avg),
                            @"kACSpeechLevelUpdatePeakPowerKey": @(peak)
                        });
                    }
                }
            }
            fclose(fp);
        } else {
            close(read_fd);
        }

        int status = 0;
        waitpid(pid, &status, 0);

        SkeuSESiriSession *s = weakSelf;
        if (!s) return;
        dispatch_async(s->_queue, ^{
            s.audioPid = -1;
            send_dk_message(s->_peer, "kACMessageSpeechRecordingDidEnd", nil);
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                access(cafPath.UTF8String, R_OK) == 0) {
                [s startSpeechWithFileURLString:cafPath];
            } else {
                send_dk_message(s->_peer, "kACMessageSpeechRecordingDidCancel", nil);
            }
        });
    });
}

- (void)startSpeechWithFileURLString:(NSString *)pathOrUrl {
    if (!pathOrUrl.length) return;
    NSURL *url = [pathOrUrl hasPrefix:@"file://"]
        ? [NSURL URLWithString:pathOrUrl]
        : [NSURL fileURLWithPath:pathOrUrl];
    id proxy = [self remoteProxy];
    SEL sel = NSSelectorFromString(@"_startSpeechWithURL:isNarrowBand:");
    if (proxy && [proxy respondsToSelector:sel]) {
        bridge_log("forwarding _startSpeechWithURL: %s", url.path.UTF8String ?: "");
        ((void (*)(id, SEL, id, BOOL))objc_msgSend)(proxy, sel, url, NO);
    } else {
        bridge_log("warning: backend proxy missing _startSpeechWithURL:isNarrowBand:");
    }
}

/* --- iOS 6 C-XPC -> iOS 10.2.1 NSXPC message dispatcher --- */

- (void)handleIncomingXPC:(xpc_object_t)msg {
    if (siri_offswitch_active()) {
        bridge_log("off-switch active; dropping incoming XPC message");
        return;
    }
    const char *name = xpc_dictionary_get_string(msg, kDKNameKey);
    if (!name) return;
    NSDictionary *info = decode_dk_info(msg);
    BOOL needsReply = xpc_dictionary_get_bool(msg, kDKNeedsReplyKey);
    id proxy = [self remoteProxy];

    bridge_log("[%s] <- %s", self.serviceKind.UTF8String, name);

    if (strcmp(name, "kAFMessagePreheat") == 0) {
        SEL sel = NSSelectorFromString(@"preheatWithStyle:forOptions:");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, NSInteger, id))objc_msgSend)(proxy, sel, 0, nil);
        }
    } else if (strcmp(name, "kAFMessageStartSpeechRequest") == 0) {
        [self startAudioCaptureAndForward];
    } else if (strcmp(name, "_kAFMessageStartSpeechWithURL") == 0) {
        NSString *urlStr = info[@"_kAFStartSpeechWithURLURLStringKey"];
        [self startSpeechWithFileURLString:urlStr];
    } else if (strcmp(name, "kAFMessageStopSpeech") == 0) {
        if (self.audioPid > 0) {
            [self stopAudioHelper:NO];
        } else {
            SEL sel = NSSelectorFromString(@"stopSpeechWithOptions:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, id))objc_msgSend)(proxy, sel, nil);
            }
        }
    } else if (strcmp(name, "kAFMessageCancelSpeech") == 0) {
        [self stopAudioHelper:YES];
        SEL sel = NSSelectorFromString(@"cancelSpeech");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageCancelRequest") == 0) {
        [self stopAudioHelper:YES];
        SEL sel = NSSelectorFromString(@"cancelRequest");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageEndSession") == 0) {
        [self stopAudioHelper:YES];
        SEL sel = NSSelectorFromString(@"endSession");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageClearContext") == 0) {
        SEL sel = NSSelectorFromString(@"clearContext");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageGenericAceCommand") == 0) {
        NSDictionary *cmdDict = info[@"kAFGenericAceCommandInfoKey"];
        SEL sel = NSSelectorFromString(@"performGenericAceCommand:interruptOutstandingRequest:reply:");
        if (proxy && cmdDict && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, id, BOOL, void (^)(BOOL)))objc_msgSend)(
                proxy, sel, cmdDict, NO, ^(BOOL conflict) {
                    if (needsReply) {
                        send_dk_reply(self->_peer, msg, @{
                            @"kAFGenericAceCommandConflictReplyKey": @(conflict)
                        });
                    }
                });
            return;
        }
    } else if (strcmp(name, "kAFMessageStartDictation") == 0 ||
               strcmp(name, "_kAFMessageStartDictationWithURL") == 0) {
        NSString *urlStr = info[@"_kAFStartDictationWithURLURLStringKey"];
        if (urlStr.length) {
            [self startSpeechWithFileURLString:urlStr];
        } else {
            [self startAudioCaptureAndForward];
        }
    } else if (strcmp(name, "kAFMessageFetchSupportedLanguagesWithReply") == 0 ||
               strcmp(name, "kAFMessageGetSupportedLanguages") == 0) {
        if (needsReply) {
            send_dk_reply(_peer, msg, @{
                @"kAFFetchSupportedLanguagesLanguagesReplyKey": @[@"en-US"]
            });
            return;
        }
    }

    if (needsReply) {
        send_dk_reply(_peer, msg, @{});
    }
}

/* --- iOS 10.2.1 AFClientServiceDelegate callbacks -> iOS 6 C-XPC --- */

- (void)adSpeechRecordingWillBeginWithSessionUUID:(NSUUID *)uuid {
    (void)uuid;
    send_dk_message(_peer, "kACMessageSpeechRecordingWillBegin", nil);
}

- (void)adSpeechRecordingDidBeginOnAVRecordRoute:(NSString *)route sessionUUID:(NSUUID *)uuid {
    (void)route; (void)uuid;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidBegin", nil);
}

- (void)adSpeechRecordingDidEndWithSessionUUID:(NSUUID *)uuid {
    (void)uuid;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidEnd", nil);
}

- (void)adSpeechRecordingDidCancelWithSessionUUID:(NSUUID *)uuid {
    (void)uuid;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidCancel", nil);
}

- (void)adSpeechRecordingDidFail:(NSError *)error sessionUUID:(NSUUID *)uuid {
    (void)uuid;
    NSDictionary *info = error ? @{@"kAFMessageErrorKey": error.localizedDescription ?: @"error"} : nil;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidFail", info);
}

- (void)adSpeechRecordingDidUpdateAveragePower:(float)avg peakPower:(float)peak {
    send_dk_message(_peer, "kACMessageSpeechLevelUpdate", @{
        @"kACSpeechLevelUpdateAveragePowerKey": @(avg),
        @"kACSpeechLevelUpdatePeakPowerKey": @(peak)
    });
}

- (void)adSpeechRecognized:(id)speech usingSpeechModel:(NSString *)model sessionUUID:(NSUUID *)uuid {
    (void)uuid;
    NSDictionary *raw = extract_ace_dict(speech);
    NSDictionary *mapped = downmap_ace_nsdict(raw, NULL);
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    if (mapped[@"recognition"][@"phrases"]) {
        info[@"kACSpeechRecognizedPhrasesKey"] = mapped[@"recognition"][@"phrases"];
    }
    if (model) {
        info[@"kACSpeechRecognizedModelKey"] = model;
    }
    send_dk_message(_peer, "kACMessageSpeechRecognized", info);
}

- (void)adRequestDidReceiveCommand:(id)command reply:(void (^)(id, NSError *))reply {
    NSDictionary *raw = extract_ace_dict(command);
    siri_sa_map_stats_t st = {0};
    NSDictionary *mapped = downmap_ace_nsdict(raw, &st);
    bridge_log("adRequestDidReceiveCommand: seen=%zu pass=%zu explicit=%zu fallback=%zu unwrap=%zu",
               st.objects_seen, st.passed_through, st.downmapped_explicit,
               st.downmapped_fallback, st.unwrapped);

    if (mapped) {
        NSError *err = nil;
        NSData *bp = [NSPropertyListSerialization dataWithPropertyList:mapped
                                                                format:NSPropertyListBinaryFormat_v1_0
                                                               options:0
                                                                 error:&err];
        NSMutableDictionary *info = [NSMutableDictionary dictionary];
        info[@"kACDoCommandInfoKey"] = mapped;
        if (bp) info[@"kACDoCommandDataKey"] = bp;
        send_dk_message(_peer, "kACMessageDoCommand", info);
    }

    if (reply) {
        reply(nil, nil);
    }
}

- (void)adRequestDidCompleteWithSuccess:(BOOL)success error:(NSError *)error {
    if (success) {
        send_dk_message(_peer, "kACMessageRequestCompleted", nil);
    } else {
        NSDictionary *info = error ? @{@"kAFMessageErrorKey": error.localizedDescription ?: @"error"} : nil;
        send_dk_message(_peer, "kACMessageRequestError", info);
    }
}

- (void)adRequestRequestedOpenURL:(NSURL *)url completion:(void (^)(BOOL))completion {
    if (url.absoluteString) {
        send_dk_message(_peer, "kACMessageOpenURL", @{
            @"kACOpenURLInfoKey": url.absoluteString
        });
    }
    if (completion) completion(YES);
}

- (void)adRequestRequestedDismissAssistant {
    send_dk_message(_peer, "kACMessageDismissAssistant", nil);
}

- (void)adShouldSpeakStateDidChange:(BOOL)shouldSpeak {
    send_dk_message(_peer, "kACMessageStateUpdate", @{@"shouldSpeak": @(shouldSpeak)});
}

@end

/* --- Mach service listener setup --- */

static void start_listener(const char *mach_name, NSString *kind, dispatch_queue_t q) {
    xpc_connection_t listener = skeuse_xpc_connection_create_mach_service(
        mach_name, q, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener) {
        bridge_log("error: failed to bind Mach service %s", mach_name);
        return;
    }

    xpc_connection_set_event_handler(listener, ^(xpc_object_t event) {
        if (xpc_get_type(event) != XPC_TYPE_CONNECTION) return;
        xpc_connection_t peer = (xpc_connection_t)event;
        SkeuSESiriSession *session = [[SkeuSESiriSession alloc]
            initWithPeer:peer serviceKind:kind queue:q];

        xpc_connection_set_target_queue(peer, q);
        xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
            if (xpc_get_type(msg) == XPC_TYPE_DICTIONARY) {
                [session handleIncomingXPC:msg];
            } else if (xpc_get_type(msg) == XPC_TYPE_ERROR) {
                bridge_log("[%s] peer closed", kind.UTF8String);
            }
        });
        xpc_connection_resume(peer);
    });

    xpc_connection_resume(listener);
    bridge_log("listening on %s -> com.apple.assistant10.%s", mach_name, kind.UTF8String);
}

/* --- One-line on-device self-test --- */

static int run_self_test(void) {
    printf("skeuse_siribridge --self-test\n");
    printf("  off-switch (%s): %s\n", SKEUSE_SIRI_OFFSWITCH_PATH,
           siri_offswitch_active() ? "ACTIVE (disabled)" : "inactive");
    printf("  iOS 6 SAObjects allowlist: %zu classes\n", siri_sa_allowlist_count());
    if (siri_sa_allowlist_count() != SIRI_SA_IOS6_CLASS_COUNT) {
        fprintf(stderr, "FAIL: allowlist count mismatch\n");
        return 1;
    }

    NSDictionary *sample = @{
        @"$class": @"SAUIAddViews",
        @"views": @[
            @{
                @"$class": @"SAWeatherTVObject",
                @"view": @"DAILY"
            },
            @{
                @"$class": @"SAAnswerDomainObjectSnippet",
                @"answers": @[
                    @{
                        @"$class": @"SAAnswerDomainObject",
                        @"title": @"Ping",
                        @"directAnswer": @{@"$class": @"SAAnswerDirectAnswer", @"answer": @"OK"}
                    }
                ]
            }
        ]
    };
    siri_sa_map_stats_t st = {0};
    NSDictionary *mapped = downmap_ace_nsdict(sample, &st);
    if (!mapped || st.passed_through != 1 || st.downmapped_explicit != 2) {
        fprintf(stderr, "FAIL: down-mapper self-test failed\n");
        return 2;
    }
    printf("  down-mapper: PASS (seen=%zu pass=%zu explicit=%zu)\n",
           st.objects_seen, st.passed_through, st.downmapped_explicit);

    load_assistant_services_interfaces();
    printf("  NSXPCConnection: %s\n", NSClassFromString(@"NSXPCConnection") ? "present" : "MISSING");
    printf("  AssistantServices XPC interfaces: client=%s delegate=%s\n",
           g_af.client_service ? "ok" : "missing",
           g_af.client_delegate ? "ok" : "missing");
    printf("PASS: skeuse_siribridge self-test complete\n");
    return 0;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc > 1 && strcmp(argv[1], "--self-test") == 0) {
            return run_self_test();
        }

        if (siri_offswitch_active()) {
            bridge_log("off-switch %s present; exiting cleanly", SKEUSE_SIRI_OFFSWITCH_PATH);
            return 0;
        }

        signal(SIGPIPE, SIG_IGN);
        load_assistant_services_interfaces();

        dispatch_queue_t q = dispatch_queue_create("com.skeuse.siribridge", DISPATCH_QUEUE_SERIAL);
        start_listener("com.apple.assistant.client",    @"client",    q);
        start_listener("com.apple.assistant.dictation", @"dictation", q);
        start_listener("com.apple.assistant.settings",  @"settings",  q);
        start_listener("com.apple.assistant.sync",      @"sync",      q);

        bridge_log("ready (allowlist=%zu classes, off-switch=%s)",
                   siri_sa_allowlist_count(), SKEUSE_SIRI_OFFSWITCH_PATH);
        dispatch_main();
    }
    return 0;
}
