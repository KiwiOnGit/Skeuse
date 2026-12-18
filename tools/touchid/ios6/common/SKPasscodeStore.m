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

#import "SKPasscodeStore.h"
#include <CommonCrypto/CommonKeyDerivation.h>
#include <CommonCrypto/CommonDigest.h>
#include <Security/SecRandom.h>
#include <notify.h>
#include <sys/stat.h>

#define SK_DIR  @"/var/mobile/Library/SkeuseTouchID"
#define SK_FILE @"/var/mobile/Library/SkeuseTouchID/passcode.plist"
#define SK_ROUNDS 20000

static NSData *derive(NSString *pc, NSData *salt, unsigned rounds) {
    NSData *pw = [pc dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char out[32];
    if (CCKeyDerivationPBKDF(kCCPBKDF2, pw.bytes, pw.length, salt.bytes, salt.length, kCCPRFHmacAlgSHA256, rounds, out, sizeof out)) return nil;
    return [NSData dataWithBytes:out length:sizeof out];
}
static NSDictionary *load(void) { return [NSDictionary dictionaryWithContentsOfFile:SK_FILE]; }

BOOL SKPasscodeIsSet(void) {
    NSDictionary *d = load();
    return [[d objectForKey:@"hash"] isKindOfClass:[NSData class]] && [[d objectForKey:@"salt"] isKindOfClass:[NSData class]];
}

BOOL SKPasscodeVerify(NSString *pc) {
    NSDictionary *d = load();
    NSData *salt = [d objectForKey:@"salt"], *hash = [d objectForKey:@"hash"];
    if (![pc isKindOfClass:[NSString class]] || ![salt isKindOfClass:[NSData class]] || ![hash isKindOfClass:[NSData class]]) return NO;
    NSData *h = derive(pc, salt, [[d objectForKey:@"rounds"] unsignedIntValue] ?: SK_ROUNDS);
    if (h.length != hash.length) return NO;
    const unsigned char *a = h.bytes, *b = hash.bytes; unsigned char diff = 0;
    for (NSUInteger i = 0; i < h.length; i++) diff |= a[i] ^ b[i];   // constant time
    return diff == 0;
}

BOOL SKPasscodeSet(NSString *pc) {
    BOOL ok;
    if (![pc isKindOfClass:[NSString class]] || !pc.length) {
        ok = ![[NSFileManager defaultManager] fileExistsAtPath:SK_FILE] || [[NSFileManager defaultManager] removeItemAtPath:SK_FILE error:NULL];
    } else {
        unsigned char s[16];
        if (SecRandomCopyBytes(kSecRandomDefault, sizeof s, s)) return NO;
        NSData *salt = [NSData dataWithBytes:s length:sizeof s];
        NSData *h = derive(pc, salt, SK_ROUNDS);
        if (!h) return NO;
        [[NSFileManager defaultManager] createDirectoryAtPath:SK_DIR withIntermediateDirectories:YES
                                                   attributes:[NSDictionary dictionaryWithObject:[NSNumber numberWithShort:0700] forKey:NSFilePosixPermissions] error:NULL];
        NSDictionary *d = [NSDictionary dictionaryWithObjectsAndKeys:salt, @"salt", h, @"hash", [NSNumber numberWithUnsignedInt:SK_ROUNDS], @"rounds",
                           [NSNumber numberWithUnsignedInteger:pc.length], @"length",
                           [NSNumber numberWithBool:[pc rangeOfCharacterFromSet:[[NSCharacterSet decimalDigitCharacterSet] invertedSet]].location == NSNotFound], @"numeric", nil];
        ok = [d writeToFile:SK_FILE atomically:YES];
        if (ok) chmod([SK_FILE fileSystemRepresentation], 0600);
    }
    notify_post(SK_PASSCODE_CHANGED);
    return ok;
}

int SKPasscodeUnlockScreenType(void) {
    NSDictionary *d = load();
    if (![[d objectForKey:@"hash"] isKindOfClass:[NSData class]] || ![d objectForKey:@"numeric"]) return -1;
    BOOL numeric = [[d objectForKey:@"numeric"] boolValue];
    return numeric && [[d objectForKey:@"length"] unsignedIntValue] == 4 ? 0 : numeric ? 1 : 2;
}
