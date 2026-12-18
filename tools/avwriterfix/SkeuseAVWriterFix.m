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

// SkeuseAVWriterFix: some older apps (games with a built-in screen recorder) crash at launch because
// Skeuse's H.264 encoder rejects the AverageBitRate compression property, so
// -[AVAssetWriterInput initWithMediaType:outputSettings:sourceFormatHint:] throws
// NSInvalidArgumentException. We catch it and retry on a fresh instance without the rejected
// compression properties (first just AverageBitRate, then all of them). No effect unless iOS
// would have thrown. Off switch: /private/var/tmp/skeuse_avwfix_off
#import <Foundation/Foundation.h>
#include <objc/runtime.h>
#include <syslog.h>
#include <unistd.h>

static IMP orig_init;
typedef id (*init_t)(id, SEL, id, id, const void *);

static id my_init(id self, SEL _cmd, id type, NSDictionary *settings, const void *hint) {
  Class cls = object_getClass(self);
  @try {
    return ((init_t)orig_init)(self, _cmd, type, settings, hint);
  } @catch (NSException *e) {
    NSString *r = [e reason];
    if (![[e name] isEqualToString:NSInvalidArgumentException] || !settings ||
        [r rangeOfString:@"Compression property"].location == NSNotFound) @throw;
    syslog(LOG_NOTICE, "SkeuseAVWriterFix: %s", [r UTF8String]);
    NSMutableDictionary *s = [settings mutableCopy];
    NSMutableDictionary *cp = [[s objectForKey:@"AVVideoCompressionPropertiesKey"] mutableCopy];
    for (int pass = 0; pass < 2; pass++) {
      if (pass == 0) {
        if (!cp) continue;
        [cp removeObjectForKey:@"AverageBitRate"];
        if ([cp count]) [s setObject:cp forKey:@"AVVideoCompressionPropertiesKey"];
        else [s removeObjectForKey:@"AVVideoCompressionPropertiesKey"];
      } else {
        [s removeObjectForKey:@"AVVideoCompressionPropertiesKey"];
      }
      @try {
        id n = ((init_t)orig_init)([cls alloc], _cmd, type, s, hint);
        syslog(LOG_NOTICE, "SkeuseAVWriterFix: retried without %s, ok",
               pass ? "compression properties" : "AverageBitRate");
        [cp release]; [s release];
        return n;
      } @catch (NSException *e2) {
        syslog(LOG_NOTICE, "SkeuseAVWriterFix: retry %d failed: %s", pass, [[e2 reason] UTF8String]);
      }
    }
    [cp release]; [s release];
    @throw;
  }
}

__attribute__((constructor)) static void init(void) {
  if (access("/private/var/tmp/skeuse_avwfix_off", F_OK) == 0) return;
  Class c = objc_getClass("AVAssetWriterInput");
  Method m = c ? class_getInstanceMethod(c, sel_registerName("initWithMediaType:outputSettings:sourceFormatHint:")) : NULL;
  if (m) orig_init = method_setImplementation(m, (IMP)my_init);
}
