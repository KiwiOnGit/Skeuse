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

/* siri2_bridge.m — arm64 skeuse_siribridge2 daemon (iOS 10.2.1 arm64ul)
 * Project SkeuSE — Round 21 Delegation 2, Area A (siri2) */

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

#include "siri2_sa_mapper.h"

/* Private on iOS SDK headers but verified exported in DSC64 */
extern xpc_connection_t skeuse_xpc_connection_create_mach_service(
    const char *name, dispatch_queue_t targetq, uint64_t flags)
    __asm__("_xpc_connection_create_mach_service");

/* Verified in DSC64 CoreFoundation: 0x18159acc8 and 0x18159a788 */
extern CFTypeRef _CFXPCCreateCFObjectFromXPCObject(xpc_object_t xobj);
extern xpc_object_t _CFXPCCreateXPCObjectFromCFObject(CFTypeRef cfobj);

#define SKEUSE_SIRI_OFFSWITCH_PATH "/private/var/tmp/skeuse_no_siri"
#define SKEUSE_AUDIO32_PATH        "/usr/libexec/skeuse_siri_audio32_2"
#define SKEUSE_AUDIO32_FALLBACK    "/usr/libexec/skeuse_siri_audio32"

/* iOS 6 DKMessage wire envelope keys (verified in DSC32 AssistantServices 0x33ce7d84) */
static const char *const kDKNameKey    = "kDKMessageNameKey";
static const char *const kDKInfoKey    = "kDKMessageInfoKey";
static const char *const kDKBarrierKey = "kDKMessageBarrierKey";

extern char **environ;

static bool siri_offswitch_active(void) {
    return access(SKEUSE_SIRI_OFFSWITCH_PATH, F_OK) == 0;
}

static const char *resolve_audio32_helper(void) {
    if (access(SKEUSE_AUDIO32_PATH, X_OK) == 0) return SKEUSE_AUDIO32_PATH;
    if (access(SKEUSE_AUDIO32_FALLBACK, X_OK) == 0) return SKEUSE_AUDIO32_FALLBACK;
    return NULL;
}

static void bridge_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void bridge_log(const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[skeuse_siribridge2] ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    fflush(stderr);
}

/* --- Dynamic resolution of iOS 10.2.1 AssistantServices & SAObjects --- */

typedef id (*af_xpc_iface_fn)(void);

typedef struct {
    void *handle;
    void *sa_handle;
    af_xpc_iface_fn client_service;
    af_xpc_iface_fn client_delegate;
    af_xpc_iface_fn dictation_service;
    af_xpc_iface_fn dictation_delegate;
    af_xpc_iface_fn settings_service;
} af_interfaces_t;

static af_interfaces_t g_af = {0};

static void load_assistant_services_interfaces(void) {
    if (!g_af.handle) {
        g_af.handle = dlopen(
            "/System/Library/PrivateFrameworks/AssistantServices.framework/AssistantServices",
            RTLD_LAZY | RTLD_LOCAL);
        if (!g_af.handle) {
            bridge_log("note: AssistantServices.framework not loaded (%s)", dlerror() ?: "unknown");
        } else {
            g_af.client_service     = (af_xpc_iface_fn)dlsym(g_af.handle, "AFClientServiceXPCInterface");
            g_af.client_delegate    = (af_xpc_iface_fn)dlsym(g_af.handle, "AFClientServiceDelegateXPCInterface");
            g_af.dictation_service  = (af_xpc_iface_fn)dlsym(g_af.handle, "AFDictationServiceXPCInterface");
            g_af.dictation_delegate = (af_xpc_iface_fn)dlsym(g_af.handle, "AFDictationServiceDelegateXPCInterface");
            g_af.settings_service   = (af_xpc_iface_fn)dlsym(g_af.handle, "AFSettingsServiceXPCInterface");
        }
    }
    if (!g_af.sa_handle) {
        g_af.sa_handle = dlopen(
            "/System/Library/PrivateFrameworks/SAObjects.framework/SAObjects",
            RTLD_LAZY | RTLD_LOCAL);
    }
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

/* --- DKMessage XPC <-> NSDictionary helpers (exact DSC32 wire format) --- */

static NSDictionary *decode_dk_info(xpc_object_t msg) {
    if (!msg || xpc_get_type(msg) != XPC_TYPE_DICTIONARY) return nil;
    xpc_object_t info = xpc_dictionary_get_value(msg, kDKInfoKey);
    if (!info) return nil;

    /* Primary iOS 6 DKMessage format (DSC32 0x33ce7e44): _CFXPCCreateCFObjectFromXPCObject */
    if (xpc_get_type(info) == XPC_TYPE_DICTIONARY) {
        CFTypeRef cf = _CFXPCCreateCFObjectFromXPCObject(info);
        if (cf) {
            id obj = (__bridge_transfer id)cf;
            if ([obj isKindOfClass:[NSDictionary class]]) {
                return (NSDictionary *)obj;
            }
        }
        return nil;
    }

    /* Defensive fallback if a caller sends bplist in XPC_TYPE_DATA */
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

static xpc_object_t build_dk_xpc_message(const char *name, NSDictionary *info) {
    xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
    if (!msg) return NULL;
    if (name) {
        xpc_dictionary_set_string(msg, kDKNameKey, name);
    }
    if (info && info.count > 0) {
        /* Exact iOS 6 DKMessage format (DSC32 0x33ce7f32): _CFXPCCreateXPCObjectFromCFObject */
        xpc_object_t xinfo = _CFXPCCreateXPCObjectFromCFObject((__bridge CFDictionaryRef)info);
        if (xinfo) {
            xpc_dictionary_set_value(msg, kDKInfoKey, xinfo);
        }
    }
    return msg;
}

static void send_dk_message(xpc_connection_t peer, const char *name, NSDictionary *info) {
    if (!peer || !name) return;
    xpc_object_t msg = build_dk_xpc_message(name, info);
    if (!msg) return;
    xpc_connection_send_message(peer, msg);
}

static void send_dk_message_with_reply(xpc_connection_t peer,
                                       dispatch_queue_t q,
                                       const char *name,
                                       NSDictionary *info,
                                       void (^handler)(NSDictionary *replyInfo)) {
    if (!peer || !name) {
        if (handler) handler(nil);
        return;
    }
    xpc_object_t msg = build_dk_xpc_message(name, info);
    if (!msg) {
        if (handler) handler(nil);
        return;
    }
    xpc_connection_send_message_with_reply(peer, msg, q, ^(xpc_object_t reply) {
        NSDictionary *rinfo = (reply && xpc_get_type(reply) == XPC_TYPE_DICTIONARY)
            ? decode_dk_info(reply) : nil;
        if (handler) handler(rinfo);
    });
}

static void send_dk_reply_obj(xpc_connection_t peer, xpc_object_t reply, NSDictionary *info) {
    if (!peer || !reply) return;
    if (info && info.count > 0) {
        xpc_object_t xinfo = _CFXPCCreateXPCObjectFromCFObject((__bridge CFDictionaryRef)info);
        if (xinfo) {
            xpc_dictionary_set_value(reply, kDKInfoKey, xinfo);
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

static NSDictionary *downmap_ace_nsdict(NSDictionary *src, siri2_sa_map_stats_t *stats) {
    if (!src) return nil;
    CFDictionaryRef mapped = siri2_sa_downmap_dict((__bridge CFDictionaryRef)src, stats);
    if (!mapped) return nil;
    return (__bridge_transfer NSDictionary *)mapped;
}

/* Build an iOS 10 AceObject (SACommandSucceeded or reply dict) for requestDidReceiveCommand:reply:. */
static id make_ios10_ace_reply(NSDictionary *replyDict, NSString *commandAceId) {
    NSDictionary *dict = replyDict;
    if (![dict isKindOfClass:[NSDictionary class]] || dict.count == 0) {
        NSMutableDictionary *succ = [NSMutableDictionary dictionaryWithDictionary:@{
            @"$class": @"SACommandSucceeded",
            @"$group": @"com.apple.ace.system",
            @"aceId": [[NSUUID UUID] UUIDString]
        }];
        if (commandAceId.length) {
            succ[@"refId"] = commandAceId;
        }
        dict = succ;
    }

    Class aceCls = NSClassFromString(@"AceObject");
    if (aceCls) {
        SEL sel = NSSelectorFromString(@"aceObjectWithDictionary:context:");
        if ([aceCls respondsToSelector:sel]) {
            id aceObj = ((id (*)(id, SEL, id, id))objc_msgSend)(aceCls, sel, dict, nil);
            if (aceObj) {
                /* Wrap in AFXPCWrapper if available (matches AFClientServiceDelegateXPCInterface) */
                Class wrapCls = NSClassFromString(@"AFXPCWrapper");
                if (wrapCls) {
                    SEL wsel = NSSelectorFromString(@"initWithXPCObject:");
                    (void)wsel;
                }
                return aceObj;
            }
        }
    }
    return nil;
}

/* Convert iOS 10 AFPhrase / AFSpeechToken / SASRecognition objects into exact
 * iOS 6 AFSpeechPhrase dkPlistRepresentation arrays (verified in DSC32 */
static NSDictionary *serialize_token_for_ios6(id tok) {
    if ([tok isKindOfClass:[NSDictionary class]]) {
        NSDictionary *d = (NSDictionary *)tok;
        NSMutableDictionary *t = [NSMutableDictionary dictionary];
        if (d[@"text"]) t[@"text"] = d[@"text"];
        t[@"confidence"] = d[@"confidence"] ?: (d[@"confidenceScore"] ?: @(1000));
        t[@"startTime"] = d[@"startTime"] ?: @(0.0);
        t[@"endTime"] = d[@"endTime"] ?: @(0.0);
        t[@"removeSpaceBefore"] = d[@"removeSpaceBefore"] ?: @(NO);
        t[@"removeSpaceAfter"] = d[@"removeSpaceAfter"] ?: @(NO);
        return t;
    }
    NSMutableDictionary *t = [NSMutableDictionary dictionary];
    SEL textSel = NSSelectorFromString(@"text");
    if ([tok respondsToSelector:textSel]) {
        id v = ((id (*)(id, SEL))objc_msgSend)(tok, textSel);
        if ([v isKindOfClass:[NSString class]]) t[@"text"] = v;
    }
    SEL confSel = NSSelectorFromString(@"confidenceScore");
    if ([tok respondsToSelector:confSel]) {
        NSInteger c = ((NSInteger (*)(id, SEL))objc_msgSend)(tok, confSel);
        t[@"confidence"] = @(c);
    } else {
        t[@"confidence"] = @(1000);
    }
    SEL stSel = NSSelectorFromString(@"startTime");
    if ([tok respondsToSelector:stSel]) {
        double d = ((double (*)(id, SEL))objc_msgSend)(tok, stSel);
        t[@"startTime"] = @(d);
    } else {
        t[@"startTime"] = @(0.0);
    }
    SEL etSel = NSSelectorFromString(@"endTime");
    if ([tok respondsToSelector:etSel]) {
        double d = ((double (*)(id, SEL))objc_msgSend)(tok, etSel);
        t[@"endTime"] = @(d);
    } else {
        t[@"endTime"] = @(0.0);
    }
    SEL rsbSel = NSSelectorFromString(@"removeSpaceBefore");
    if ([tok respondsToSelector:rsbSel]) {
        BOOL b = ((BOOL (*)(id, SEL))objc_msgSend)(tok, rsbSel);
        t[@"removeSpaceBefore"] = @(b);
    } else {
        t[@"removeSpaceBefore"] = @(NO);
    }
    SEL rsaSel = NSSelectorFromString(@"removeSpaceAfter");
    if ([tok respondsToSelector:rsaSel]) {
        BOOL b = ((BOOL (*)(id, SEL))objc_msgSend)(tok, rsaSel);
        t[@"removeSpaceAfter"] = @(b);
    } else {
        t[@"removeSpaceAfter"] = @(NO);
    }
    return t;
}

static NSArray *serialize_phrases_for_ios6(NSArray *phrases) {
    if (![phrases isKindOfClass:[NSArray class]]) return nil;
    NSMutableArray *out = [NSMutableArray arrayWithCapacity:phrases.count];
    for (id item in phrases) {
        if ([item isKindOfClass:[NSDictionary class]]) {
            NSDictionary *d = (NSDictionary *)item;
            if (d[@"interpretations"]) {
                [out addObject:d];
                continue;
            }
        }
        /* AFPhrase -> interpretations -> tokens */
        SEL interpSel = NSSelectorFromString(@"interpretations");
        if ([item respondsToSelector:interpSel]) {
            id interps = ((id (*)(id, SEL))objc_msgSend)(item, interpSel);
            NSMutableArray *interpOut = [NSMutableArray array];
            if ([interps isKindOfClass:[NSArray class]]) {
                for (id interp in (NSArray *)interps) {
                    SEL tokSel = NSSelectorFromString(@"tokens");
                    NSMutableArray *tokOut = [NSMutableArray array];
                    if ([interp respondsToSelector:tokSel]) {
                        id toks = ((id (*)(id, SEL))objc_msgSend)(interp, tokSel);
                        if ([toks isKindOfClass:[NSArray class]]) {
                            for (id tok in (NSArray *)toks) {
                                [tokOut addObject:serialize_token_for_ios6(tok)];
                            }
                        }
                    }
                    [interpOut addObject:@{@"tokens": tokOut}];
                }
            }
            BOOL lowConf = NO;
            SEL lcSel = NSSelectorFromString(@"isLowConfidence");
            if ([item respondsToSelector:lcSel]) {
                lowConf = ((BOOL (*)(id, SEL))objc_msgSend)(item, lcSel);
            }
            [out addObject:@{
                @"interpretations": interpOut,
                @"isLowConfidence": @(lowConf)
            }];
            continue;
        }
        /* Bare token or string -> wrap into single-phrase dkPlistRepresentation */
        NSDictionary *tokDict = [item isKindOfClass:[NSString class]]
            ? @{@"text": item, @"confidence": @(1000), @"startTime": @(0.0), @"endTime": @(0.0),
                @"removeSpaceBefore": @(NO), @"removeSpaceAfter": @(NO)}
            : serialize_token_for_ios6(item);
        [out addObject:@{
            @"interpretations": @[@{@"tokens": @[tokDict]}],
            @"isLowConfidence": @(NO)
        }];
    }
    return out;
}

/* Convert SASSpeechRecognized AceObject dict -> iOS 6 AFSpeechPhrase dkPlistRepresentation array */
static NSArray *phrases_from_sas_speech_recognized(NSDictionary *sasDict) {
    NSArray *rawPhrases = sasDict[@"recognition"][@"phrases"];
    if (![rawPhrases isKindOfClass:[NSArray class]]) return nil;
    NSMutableArray *out = [NSMutableArray arrayWithCapacity:rawPhrases.count];
    for (id p in rawPhrases) {
        if (![p isKindOfClass:[NSDictionary class]]) continue;
        NSArray *interps = ((NSDictionary *)p)[@"interpretations"];
        NSMutableArray *interpOut = [NSMutableArray array];
        if ([interps isKindOfClass:[NSArray class]]) {
            for (id interp in interps) {
                if (![interp isKindOfClass:[NSDictionary class]]) continue;
                NSArray *toks = ((NSDictionary *)interp)[@"tokens"];
                NSMutableArray *tokOut = [NSMutableArray array];
                if ([toks isKindOfClass:[NSArray class]]) {
                    for (id tok in toks) {
                        [tokOut addObject:serialize_token_for_ios6(tok)];
                    }
                }
                [interpOut addObject:@{@"tokens": tokOut}];
            }
        }
        NSNumber *lc = ((NSDictionary *)p)[@"lowConfidenceReporting"];
        [out addObject:@{
            @"interpretations": interpOut,
            @"isLowConfidence": @(lc ? lc.boolValue : NO)
        }];
    }
    return out;
}

/* --- Per-client bridge session (iOS 6 XPC peer <-> iOS 10 NSXPCConnection) --- */

@interface SkeuSESiri2Session : NSObject
@property (nonatomic, copy) NSString *serviceKind;
@property (nonatomic, strong) id nsxpc;
@property (nonatomic, assign) pid_t audioPid;
@property (nonatomic, copy) NSString *activeCafPath;
@property (nonatomic, copy) NSString *pendingLanguage;
@property (nonatomic, assign) BOOL pendingIsDictation;
@property (nonatomic, assign) BOOL sentRecordingBegin;
@end

@implementation SkeuSESiri2Session {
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
        _pendingLanguage = @"en-US";
        [self connectBackend];
    }
    return self;
}

- (void)cleanupTempCaf {
    if (self.activeCafPath.length) {
        unlink(self.activeCafPath.UTF8String);
        self.activeCafPath = nil;
    }
}

- (void)dealloc {
    [self stopAudioHelper:YES];
    [self cleanupTempCaf];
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

    __weak SkeuSESiri2Session *weakSelf = self;
    [conn setInterruptionHandler:^{
        bridge_log("backend %s interrupted", machName.UTF8String);
    }];
    [conn setInvalidationHandler:^{
        SkeuSESiri2Session *strongSelf = weakSelf;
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

/* --- 32-bit AudioQueue helper lifecycle (live mic capture for Siri & Dictation) --- */

- (void)stopAudioHelper:(BOOL)cancel {
    if (self.audioPid > 0) {
        kill(self.audioPid, cancel ? SIGTERM : SIGUSR1);
    }
}

- (void)startAudioCaptureForDictation:(BOOL)isDictation language:(NSString *)lang {
    if (siri_offswitch_active()) return;

    self.pendingIsDictation = isDictation;
    self.pendingLanguage = lang.length ? lang : @"en-US";
    self.sentRecordingBegin = NO;

    const char *helper = resolve_audio32_helper();
    if (!helper) {
        bridge_log("audio32 helper missing; requesting direct assistantd10 recording");
        id proxy = [self remoteProxy];
        if (isDictation) {
            SEL sel = NSSelectorFromString(@"startDictationWithLanguageCode:options:speechOptions:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, id, id, id))objc_msgSend)(proxy, sel, self.pendingLanguage, nil, nil);
            }
        } else {
            SEL sel = NSSelectorFromString(@"startRequestWithInfo:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, id))objc_msgSend)(proxy, sel, nil);
            }
        }
        return;
    }

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        bridge_log("pipe() failed: %d", errno);
        send_dk_message(_peer, "kACMessageSpeechRecordingDidFail",
                        @{@"kAFMessageErrorKey": @"pipe_failed"});
        return;
    }

    [self cleanupTempCaf];
    _seq++;
    NSString *cafPath = [NSString stringWithFormat:@"/tmp/skeuse_siri2_%s_%d_%u.caf",
                         isDictation ? "dict" : "siri", (int)getpid(), _seq];
    self.activeCafPath = cafPath;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addclose(&fa, pipefd[0]);
    posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, pipefd[1]);

    char *argv[] = {
        (char *)helper,
        (char *)"--mode",
        (char *)(isDictation ? "dictation" : "siri"),
        (char *)"--out",
        (char *)cafPath.UTF8String,
        NULL
    };

    pid_t pid = -1;
    int rc = posix_spawn(&pid, helper, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pipefd[1]);

    if (rc != 0) {
        close(pipefd[0]);
        bridge_log("posix_spawn(%s) failed: %d", helper, rc);
        send_dk_message(_peer, "kACMessageSpeechRecordingDidFail",
                        @{@"kAFMessageErrorKey": @"spawn_failed"});
        return;
    }

    self.audioPid = pid;
    send_dk_message(_peer, "kACMessageSpeechRecordingWillBegin", nil);

    int read_fd = pipefd[0];
    NSString *langCopy = [self.pendingLanguage copy];
    __weak SkeuSESiri2Session *weakSelf = self;
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        FILE *fp = fdopen(read_fd, "r");
        char line[160];
        BOOL sawFail = NO;
        int failCode = 0;

        if (fp) {
            while (fgets(line, sizeof(line), fp)) {
                float avg = -60.0f, peak = -60.0f;
                int errc = 0;
                if (strncmp(line, "BEGIN", 5) == 0) {
                    SkeuSESiri2Session *s = weakSelf;
                    if (s && !s.sentRecordingBegin) {
                        s.sentRecordingBegin = YES;
                        send_dk_message(s->_peer, "kACMessageSpeechRecordingDidBegin", nil);
                    }
                } else if (sscanf(line, "PWR %f %f", &avg, &peak) == 2) {
                    SkeuSESiri2Session *s = weakSelf;
                    if (s) {
                        if (!s.sentRecordingBegin) {
                            s.sentRecordingBegin = YES;
                            send_dk_message(s->_peer, "kACMessageSpeechRecordingDidBegin", nil);
                        }
                        send_dk_message(s->_peer, "kACMessageSpeechLevelUpdate", @{
                            @"kACSpeechLevelUpdateAveragePowerKey": @(avg),
                            @"kACSpeechLevelUpdatePeakPowerKey": @(peak)
                        });
                    }
                } else if (sscanf(line, "FAIL %d", &errc) == 1) {
                    sawFail = YES;
                    failCode = errc;
                }
            }
            fclose(fp);
        } else {
            close(read_fd);
        }

        int status = 0;
        waitpid(pid, &status, 0);

        SkeuSESiri2Session *s = weakSelf;
        if (!s) return;
        dispatch_async(s->_queue, ^{
            s.audioPid = -1;
            if (sawFail) {
                send_dk_message(s->_peer, "kACMessageSpeechRecordingDidFail", @{
                    @"kAFMessageErrorKey": [NSString stringWithFormat:@"audio32_err_%d", failCode]
                });
                return;
            }
            send_dk_message(s->_peer, "kACMessageSpeechRecordingDidEnd", nil);
            struct stat stbuf;
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                stat(cafPath.UTF8String, &stbuf) == 0 && stbuf.st_size > 68) {
                if (isDictation) {
                    [s startDictationWithFileURLString:cafPath language:langCopy];
                } else {
                    [s startSpeechWithFileURLString:cafPath];
                }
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

- (void)startDictationWithFileURLString:(NSString *)pathOrUrl language:(NSString *)lang {
    if (!pathOrUrl.length) return;
    NSURL *url = [pathOrUrl hasPrefix:@"file://"]
        ? [NSURL URLWithString:pathOrUrl]
        : [NSURL fileURLWithPath:pathOrUrl];
    NSString *langCode = lang.length ? lang : @"en-US";
    id proxy = [self remoteProxy];

    /* Dynamically instantiate AFDictationOptions (verified safe with nil at
     * assistantd10 0x1000edc8c, but passing a real instance satisfies downstream
     * dictation session metadata queries cleanly). */
    id dictOpts = nil;
    Class optsCls = NSClassFromString(@"AFDictationOptions");
    if (optsCls) {
        dictOpts = [[optsCls alloc] init];
        SEL setLangSel = NSSelectorFromString(@"setLanguageCodeOverride:");
        if (dictOpts && [dictOpts respondsToSelector:setLangSel]) {
            ((void (*)(id, SEL, id))objc_msgSend)(dictOpts, setLangSel, langCode);
        }
    }

    /* Verified in DSC64 @protocol AFDictationService & assistantd10 0x1000f1dc4 */
    SEL sel = NSSelectorFromString(@"_startDictationWithURL:isNarrowBand:language:options:");
    if (proxy && [proxy respondsToSelector:sel]) {
        bridge_log("forwarding _startDictationWithURL: %s (lang=%s opts=%s)",
                   url.path.UTF8String ?: "", langCode.UTF8String,
                   dictOpts ? "AFDictationOptions" : "nil");
        ((void (*)(id, SEL, id, BOOL, id, id))objc_msgSend)(proxy, sel, url, NO, langCode, dictOpts);
    } else {
        bridge_log("warning: dictation proxy missing _startDictationWithURL:isNarrowBand:language:options:");
        [self startSpeechWithFileURLString:pathOrUrl];
    }
}

/* --- iOS 6 C-XPC -> iOS 10.2.1 NSXPC message dispatcher --- */

- (void)handleIncomingXPC:(xpc_object_t)msg {
    if (siri_offswitch_active()) {
        bridge_log("off-switch active; dropping incoming XPC message");
        return;
    }

    /* Exact iOS 6 DKMessage needsReply check (DSC32 0x33ce7e9e): xpc_dictionary_create_reply */
    xpc_object_t reply = xpc_dictionary_create_reply(msg);
    const char *name = xpc_dictionary_get_string(msg, kDKNameKey);
    if (!name) {
        if (reply || xpc_dictionary_get_bool(msg, kDKBarrierKey)) {
            send_dk_reply_obj(_peer, reply, @{});
        }
        return;
    }

    NSDictionary *info = decode_dk_info(msg);
    id proxy = [self remoteProxy];
    BOOL isDictationSvc = [self.serviceKind isEqualToString:@"dictation"];

    bridge_log("[%s] <- %s (needsReply=%d)", self.serviceKind.UTF8String, name, reply != NULL);

    if (strcmp(name, "kAFMessagePreheat") == 0) {
        if (isDictationSvc) {
            SEL sel = NSSelectorFromString(@"preheat");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
            }
        } else {
            SEL sel = NSSelectorFromString(@"preheatWithStyle:forOptions:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, NSInteger, id))objc_msgSend)(proxy, sel, 0, nil);
            }
        }
    } else if (strcmp(name, "kAFMessageStartSpeechRequest") == 0) {
        [self startAudioCaptureForDictation:NO language:self.pendingLanguage];
    } else if (strcmp(name, "_kAFMessageStartSpeechWithURL") == 0) {
        NSString *urlStr = info[@"_kAFStartSpeechWithURLURLStringKey"];
        [self startSpeechWithFileURLString:urlStr];
    } else if (strcmp(name, "kAFMessageStartDictation") == 0) {
        NSString *lang = info[@"kAFStartDictationLanguageCodeKey"];
        [self startAudioCaptureForDictation:YES language:lang];
    } else if (strcmp(name, "_kAFMessageStartDictationWithURL") == 0) {
        NSString *urlStr = info[@"_kAFStartDictationWithURLURLStringKey"];
        NSString *lang   = info[@"_kAFStartDictationWithURLLanguageKey"];
        if (urlStr.length) {
            [self startDictationWithFileURLString:urlStr language:lang];
        } else {
            [self startAudioCaptureForDictation:YES language:lang];
        }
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
        [self cleanupTempCaf];
        SEL sel = NSSelectorFromString(@"endSession");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageClearContext") == 0 ||
               strcmp(name, "kAFMessageClearAndSetApplicationContext") == 0) {
        SEL sel = NSSelectorFromString(@"clearContext");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL))objc_msgSend)(proxy, sel);
        }
    } else if (strcmp(name, "kAFMessageSetLockState") == 0) {
        BOOL locked = [info[@"kAFSetLockStateIsLockedKey"] boolValue];
        BOOL screen = [info[@"kAFSetScreenIsLockedKey"] boolValue];
        SEL sel = NSSelectorFromString(@"setLockState:showingLockScreen:");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, BOOL, BOOL))objc_msgSend)(proxy, sel, locked, screen);
        }
    } else if (strcmp(name, "kAFMessageGenericAceCommand") == 0) {
        NSDictionary *cmdDict = info[@"kAFGenericAceCommandInfoKey"];
        SEL sel = NSSelectorFromString(@"performGenericAceCommand:interruptOutstandingRequest:reply:");
        if (proxy && cmdDict && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, id, BOOL, void (^)(BOOL)))objc_msgSend)(
                proxy, sel, cmdDict, NO, ^(BOOL conflict) {
                    if (reply) {
                        send_dk_reply_obj(self->_peer, reply, @{
                            @"kAFGenericAceCommandConflictReplyKey": @(conflict)
                        });
                    }
                });
            return;
        }
    } else if (strcmp(name, "kAFMessageFetchSupportedLanguagesWithReply") == 0 ||
               strcmp(name, "kAFMessageGetSupportedLanguages") == 0) {
        SEL sel = NSSelectorFromString(@"fetchSupportedLanguagesWithReply:");
        if (proxy && [proxy respondsToSelector:sel] && reply) {
            ((void (*)(id, SEL, void (^)(NSArray *)))objc_msgSend)(proxy, sel, ^(NSArray *langs) {
                NSArray *res = (langs.count > 0) ? langs : @[@"en-US"];
                send_dk_reply_obj(self->_peer, reply, @{
                    @"kAFFetchSupportedLanguagesLanguagesReplyKey": res
                });
            });
            return;
        }
        if (reply) {
            send_dk_reply_obj(_peer, reply, @{
                @"kAFFetchSupportedLanguagesLanguagesReplyKey": @[@"en-US"]
            });
            return;
        }
    } else if (strcmp(name, "kAFMessageSetPreferences") == 0) {
        NSNumber *asst = info[@"kAFSetPreferencesAssistantEnabledKey"];
        NSNumber *dict = info[@"kAFSetPreferencesDictationEnabledKey"];
        if (asst) {
            SEL sel = NSSelectorFromString(@"setAssistantEnabled:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, BOOL))objc_msgSend)(proxy, sel, asst.boolValue);
            }
        }
        if (dict) {
            SEL sel = NSSelectorFromString(@"setDictationEnabled:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, BOOL))objc_msgSend)(proxy, sel, dict.boolValue);
            }
        }
    } else if (strcmp(name, "kAFMessageSetLanguage") == 0) {
        NSString *lang = info[@"kAFSetLanguageCodeKey"];
        if (lang.length) {
            self.pendingLanguage = lang;
            SEL sel = NSSelectorFromString(@"setLanguage:withCompletion:");
            if (proxy && [proxy respondsToSelector:sel]) {
                ((void (*)(id, SEL, id, void (^)(void)))objc_msgSend)(proxy, sel, lang, ^{});
            }
        }
    } else if (strcmp(name, "kAFMessageRetrieveAccounts") == 0) {
        if (reply) {
            send_dk_reply_obj(_peer, reply, @{@"kAFRetrieveAccountsReplyInfoKey": @[]});
            return;
        }
    } else if (strcmp(name, "kAFMessageRequestStateUpdate") == 0 && !isDictationSvc) {
        SEL sel = NSSelectorFromString(@"requestStateUpdateWithReply:");
        if (proxy && [proxy respondsToSelector:sel]) {
            ((void (*)(id, SEL, void (^)(BOOL)))objc_msgSend)(proxy, sel, ^(BOOL shouldSpeak) {
                send_dk_message(self->_peer, "kACMessageStateUpdate", @{
                    @"kACStateUpdateShouldSpeakKey": @(shouldSpeak)
                });
            });
        } else {
            send_dk_message(_peer, "kACMessageStateUpdate", @{
                @"kACStateUpdateShouldSpeakKey": @(YES)
            });
        }
    }

    if (reply) {
        send_dk_reply_obj(_peer, reply, @{});
    }
}

/* =========================================================================
 * iOS 10.2.1 @protocol AFClientServiceDelegate callbacks -> iOS 6 C-XPC
 * Exact selectors verified in DSC64 AssistantServices __objc_protolist
 * ========================================================================= */

- (void)requestDidReceiveCommand:(id)command reply:(void (^)(id))reply {
    NSDictionary *raw = extract_ace_dict(command);
    siri2_sa_map_stats_t st = {0};
    NSDictionary *mapped = downmap_ace_nsdict(raw, &st);
    NSString *aceId = [mapped[@"aceId"] isKindOfClass:[NSString class]] ? mapped[@"aceId"] : nil;

    bridge_log("requestDidReceiveCommand: class=%s seen=%zu pass=%zu explicit=%zu fallback=%zu unwrap=%zu fixup=%zu",
               [mapped[@"$class"] isKindOfClass:[NSString class]] ? ((NSString *)mapped[@"$class"]).UTF8String : "?",
               st.objects_seen, st.passed_through, st.downmapped_explicit,
               st.downmapped_fallback, st.unwrapped, st.fixups_applied);

    if (!mapped) {
        if (reply) reply(make_ios10_ace_reply(nil, aceId));
        return;
    }

    NSError *err = nil;
    NSData *bp = [NSPropertyListSerialization dataWithPropertyList:mapped
                                                            format:NSPropertyListBinaryFormat_v1_0
                                                           options:0
                                                             error:&err];
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    /* AFCommand -initWithMessage: (DSC32 0x33cebea8) deserializes bplist kACDoCommandDataKey */
    if (bp) info[@"kACDoCommandDataKey"] = bp;
    info[@"kACDoCommandInfoKey"] = mapped;

    /* Send with XPC reply so AFConnection (DSC32 0x33ce8c82) sets needsReply=YES
     * and returns SpringBoard's SACommandSucceeded/Failed via sendReplyCommand: (0x33ceb1c0). */
    send_dk_message_with_reply(_peer, _queue, "kACMessageDoCommand", info, ^(NSDictionary *replyInfo) {
        NSDictionary *aceReplyDict = replyInfo[@"kACDoCommandReplyInfoKey"];
        if (reply) {
            reply(make_ios10_ace_reply(aceReplyDict, aceId));
        }
    });
}

- (void)requestDidFinish {
    [self cleanupTempCaf];
    send_dk_message(_peer, "kACMessageRequestCompleted", nil);
}

- (void)requestDidFailWithError:(NSError *)error requestClass:(NSString *)requestClass {
    [self cleanupTempCaf];
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    if (error) info[@"kAFMessageErrorKey"] = error.localizedDescription ?: @"error";
    if (requestClass) info[@"kACMessageRequestErrorRequestClassKey"] = requestClass;
    send_dk_message(_peer, "kACMessageRequestError", info);
}

- (void)requestRequestedOpenURL:(NSURL *)url reply:(void (^)(BOOL))reply {
    if (!url.absoluteString.length) {
        if (reply) reply(NO);
        return;
    }
    send_dk_message_with_reply(_peer, _queue, "kACMessageOpenURL", @{
        @"kACOpenURLInfoKey": url.absoluteString
    }, ^(NSDictionary *replyInfo) {
        BOOL ok = replyInfo ? [replyInfo[@"kACOpenURLSuccessReplyKey"] boolValue] : YES;
        if (reply) reply(ok);
    });
}

- (void)requestRequestedOpenApplicationWithBundleID:(NSString *)bundleID
                                                URL:(NSURL *)url
                                              reply:(void (^)(BOOL))reply {
    (void)bundleID;
    [self requestRequestedOpenURL:url reply:reply];
}

- (void)requestRequestedDismissAssistant {
    send_dk_message(_peer, "kACMessageDismissAssistant", nil);
}

- (void)shouldSpeakChanged:(BOOL)shouldSpeak {
    send_dk_message(_peer, "kACMessageStateUpdate", @{
        @"kACStateUpdateShouldSpeakKey": @(shouldSpeak)
    });
}

- (void)audioSessionIDChanged:(uint32_t)sessionID { (void)sessionID; }
- (void)acousticIDRequestWillStart {}
- (void)musicWasDetected {}
- (void)acousticIDRequestDidFinishWithSuccess:(BOOL)success { (void)success; }
- (void)setUserActivityInfo:(NSDictionary *)info webpageURL:(NSURL *)url { (void)info; (void)url; }
- (void)invalidateCurrentUserActivity {}
- (void)cacheImage:(id)img { (void)img; }
- (void)getBulletinContext:(void (^)(NSArray *))reply { if (reply) reply(@[]); }
- (void)speechRecordingDidChangeAVRecordRoute:(NSString *)route { (void)route; }
- (void)speechRecordingStartpointDetected {}
- (void)speechRecordingPerformTwoShotPromptWithType:(NSInteger)type reply:(void (^)(double, double))reply {
    (void)type;
    if (reply) reply(0.0, 0.0);
}
- (void)speechRecognizedAdditionalInterpretation:(id)interp refId:(NSString *)refId { (void)interp; (void)refId; }
- (void)speechRecognizedPartialResult:(id)partial { (void)partial; }
- (void)speechRecordingDidUpdateRecognitionPhrases:(NSArray *)p utterances:(NSArray *)u refId:(NSString *)r {
    (void)p; (void)u; (void)r;
}
- (void)speechRecordingDidFinishRecognitionUpdateWithError:(NSError *)err { (void)err; }
- (void)speechRecordingDidRecognizePhrases:(NSArray *)p utterances:(NSArray *)u { (void)p; (void)u; }
- (void)speechRecordingWillBeginRecognitionUpdateForTask:(NSString *)t { (void)t; }
- (void)aceConnectionWillRetryOnError:(NSError *)err { (void)err; }
- (void)audioSessionDidBeginInterruption {}
- (void)audioSessionDidEndInterruption:(BOOL)shouldResume { (void)shouldResume; }

/* Shared between AFClientServiceDelegate & AFDictationServiceDelegate */
- (void)speechRecordingWillBeginWithLevelsSharedMem:(id)shmem {
    (void)shmem;
    send_dk_message(_peer, "kACMessageSpeechRecordingWillBegin", nil);
}

- (void)speechRecordingDidBegin {
    send_dk_message(_peer, "kACMessageSpeechRecordingDidBegin", nil);
}

- (void)speechRecordingDidBeginOnAVRecordRoute:(NSString *)route {
    (void)route;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidBegin", nil);
}

- (void)speechRecordingDidEnd {
    send_dk_message(_peer, "kACMessageSpeechRecordingDidEnd", nil);
}

- (void)speechRecordingDidCancel {
    send_dk_message(_peer, "kACMessageSpeechRecordingDidCancel", nil);
}

- (void)speechRecordingDidFail:(NSError *)error {
    [self cleanupTempCaf];
    NSDictionary *info = error ? @{@"kAFMessageErrorKey": error.localizedDescription ?: @"error"} : nil;
    send_dk_message(_peer, "kACMessageSpeechRecordingDidFail", info);
}

- (void)speechRecognized:(id)speech {
    NSDictionary *raw = extract_ace_dict(speech);
    NSDictionary *mapped = downmap_ace_nsdict(raw, NULL);
    NSArray *phrases = phrases_from_sas_speech_recognized(mapped);
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    if (phrases) info[@"kACSpeechRecognizedPhrasesKey"] = phrases;
    send_dk_message(_peer, "kACMessageSpeechRecognized", info);
}

- (void)speechRecognitionDidFail:(NSError *)error {
    [self cleanupTempCaf];
    NSDictionary *info = error ? @{@"kAFMessageErrorKey": error.localizedDescription ?: @"error"} : nil;
    send_dk_message(_peer, "kACMessageSpeechRecognitionFailed", info);
}

/* =========================================================================
 * iOS 10.2.1 @protocol AFDictationServiceDelegate callbacks -> iOS 6 C-XPC
 * Exact selectors verified in DSC64 AssistantServices __objc_protolist
 * ========================================================================= */

- (void)speechDidRecognizePhrases:(NSArray *)phrases
                 usingSpeechModel:(NSString *)model
                correctionContext:(NSDictionary *)correctionContext {
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    NSArray *serialized = serialize_phrases_for_ios6(phrases);
    if (serialized) info[@"kACSpeechRecognizedPhrasesKey"] = serialized;
    if (model) info[@"kACSpeechRecognizedModelKey"] = model;
    if ([correctionContext isKindOfClass:[NSDictionary class]]) {
        info[@"kACSpeechRecognizedCorrectionContextKey"] = correctionContext;
    }
    send_dk_message(_peer, "kACMessageSpeechRecognized", info);
}

- (void)speechDidRecognizeTokens:(NSArray *)tokens usingSpeechModel:(NSString *)model {
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    NSArray *serialized = serialize_phrases_for_ios6(tokens);
    if (serialized) info[@"kACSpeechRecognizedPhrasesKey"] = serialized;
    if (model) info[@"kACSpeechRecognizedModelKey"] = model;
    send_dk_message(_peer, "kACMessageSpeechRecognized", info);
}

- (void)speechDidRecognizeTranscriptionObjects:(NSArray *)objs usingSpeechModel:(NSString *)model {
    [self speechDidRecognizeTokens:objs usingSpeechModel:model];
}

- (void)speechDidProcessAudioDuration:(double)duration { (void)duration; }
- (void)speechDidFinishWritingAudioFile:(NSURL *)url error:(NSError *)err { (void)url; (void)err; }
- (void)speechDidReceiveSearchResults:(NSArray *)r recognitionText:(NSString *)t stable:(BOOL)s final:(BOOL)f {
    (void)r; (void)t; (void)s; (void)f;
}

- (void)speechRecognitionDidFinishWithError:(NSError *)error {
    [self cleanupTempCaf];
    if (error) {
        send_dk_message(_peer, "kACMessageSpeechRecognitionFailed", @{
            @"kAFMessageErrorKey": error.localizedDescription ?: @"error"
        });
    } else {
        send_dk_message(_peer, "kACMessageRequestCompleted", nil);
    }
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
        SkeuSESiri2Session *session = [[SkeuSESiri2Session alloc]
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

/* --- On-device self-test --- */

static int run_self_test(void) {
    printf("skeuse_siribridge2 --self-test\n");
    printf("  off-switch (%s): %s\n", SKEUSE_SIRI_OFFSWITCH_PATH,
           siri_offswitch_active() ? "ACTIVE (disabled)" : "inactive");
    printf("  iOS 6 SAObjects allowlist: %zu classes\n", siri2_sa_allowlist_count());
    if (siri2_sa_allowlist_count() != SIRI2_SA_IOS6_CLASS_COUNT) {
        fprintf(stderr, "FAIL: allowlist count mismatch\n");
        return 1;
    }

    /* Test 1: DKMessage _CFXPCCreateXPCObjectFromCFObject / FromXPCObject round-trip */
    NSDictionary *dkSample = @{
        @"kACStateUpdateShouldSpeakKey": @(YES),
        @"kACSpeechRecognizedPhrasesKey": @[
            @{
                @"interpretations": @[@{
                    @"tokens": @[@{
                        @"text": @"hello", @"confidence": @(950),
                        @"startTime": @(0.1), @"endTime": @(0.5),
                        @"removeSpaceBefore": @(NO), @"removeSpaceAfter": @(NO)
                    }]
                }],
                @"isLowConfidence": @(NO)
            }
        ]
    };
    xpc_object_t xmsg = build_dk_xpc_message("kACMessageSpeechRecognized", dkSample);
    NSDictionary *decoded = decode_dk_info(xmsg);
    if (!decoded || ![decoded[@"kACStateUpdateShouldSpeakKey"] boolValue] ||
        ![decoded[@"kACSpeechRecognizedPhrasesKey"] isKindOfClass:[NSArray class]]) {
        fprintf(stderr, "FAIL: DKMessage _CFXPCCreate* round-trip failed\n");
        return 2;
    }
    printf("  DKMessage CFXPC round-trip: PASS\n");

    /* Test 2: 8-domain SAObjects down-mapper */
    NSDictionary *sample = @{
        @"$class": @"SAUIAddViews",
        @"views": @[
            @{@"$class": @"SAWeatherTVObject", @"view": @"DAILY"},
            @{@"$class": @"SAStockSnippet", @"stocks": @[@{@"$class": @"SAStockObject", @"symbol": @"AAPL"}]},
            @{@"$class": @"SATimerTimerShow"},
            @{@"$class": @"SAAlarmAlarmShow"},
            @{@"$class": @"SASmsGroupSearch"},
            @{@"$class": @"SAPhoneCallEmergencySnippet"},
            @{@"$class": @"SAUILaunchAppWithParameters", @"appBundleId": @"com.apple.Maps"},
            @{
                @"$class": @"SAWebSnippet",
                @"webSearch": @{
                    @"$class": @"SAWebObject",
                    @"results": @{
                        @"$class": @"SAWebWebSearchResult",
                        @"webResults": @[@{@"$class": @"SAWebWebResult", @"title": @"Test", @"url": @"https://example.com"}]
                    }
                }
            }
        ]
    };
    siri2_sa_map_stats_t st = {0};
    NSDictionary *mapped = downmap_ace_nsdict(sample, &st);
    if (!mapped || st.passed_through < 3 || st.downmapped_explicit < 6) {
        fprintf(stderr, "FAIL: 8-domain down-mapper self-test failed (pass=%zu explicit=%zu)\n",
                st.passed_through, st.downmapped_explicit);
        return 3;
    }
    printf("  8-domain down-mapper: PASS (seen=%zu pass=%zu explicit=%zu fixup=%zu)\n",
           st.objects_seen, st.passed_through, st.downmapped_explicit, st.fixups_applied);

    load_assistant_services_interfaces();
    printf("  NSXPCConnection: %s\n", NSClassFromString(@"NSXPCConnection") ? "present" : "MISSING");
    printf("  AFDictationOptions: %s\n", NSClassFromString(@"AFDictationOptions") ? "present" : "missing");
    printf("  AceObject: %s\n", NSClassFromString(@"AceObject") ? "present" : "missing");
    printf("  AssistantServices XPC interfaces: client=%s c_dlg=%s dict=%s d_dlg=%s settings=%s\n",
           g_af.client_service ? "ok" : "missing",
           g_af.client_delegate ? "ok" : "missing",
           g_af.dictation_service ? "ok" : "missing",
           g_af.dictation_delegate ? "ok" : "missing",
           g_af.settings_service ? "ok" : "missing");
    const char *helper = resolve_audio32_helper();
    printf("  audio32 helper: %s\n", helper ? helper : "(not installed yet)");
    printf("PASS: skeuse_siribridge2 self-test complete\n");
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

        dispatch_queue_t q = dispatch_queue_create("com.skeuse.siribridge2", DISPATCH_QUEUE_SERIAL);
        start_listener("com.apple.assistant.client",    @"client",    q);
        start_listener("com.apple.assistant.dictation", @"dictation", q);
        start_listener("com.apple.assistant.settings",  @"settings",  q);
        start_listener("com.apple.assistant.sync",      @"sync",      q);

        bridge_log("ready (allowlist=%zu classes, off-switch=%s)",
                   siri2_sa_allowlist_count(), SKEUSE_SIRI_OFFSWITCH_PATH);
        dispatch_main();
    }
    return 0;
}
