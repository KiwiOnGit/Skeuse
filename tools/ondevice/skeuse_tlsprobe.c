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

/* skeuse_tlsprobe: which TLS version does iOS 6 CFNetwork offer? (iServices: r14 found NSURLConnection fails
 * every Apple HTTPS endpoint with -9824/-9836 while raw SecureTransport negotiates TLS 1.2 fine.) */
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

extern const CFStringRef kCFStreamPropertySSLSettings;
extern const CFStringRef kCFStreamSSLValidatesCertificateChain;
extern CFTypeRef CFHTTPMessageCreateRequest(CFAllocatorRef, CFStringRef, CFURLRef, CFStringRef);
extern CFReadStreamRef CFReadStreamCreateForHTTPRequest(CFAllocatorRef, CFTypeRef);

static void report_error(const char *what, CFErrorRef e) {
    if (!e) { printf("%s: no error object\n", what); return; }
    char dom[128] = "?";
    CFStringGetCString(CFErrorGetDomain(e), dom, sizeof dom, kCFStringEncodingUTF8);
    printf("%s: error domain %s code %ld\n", what, dom, (long)CFErrorGetCode(e));
    CFRelease(e);
}

static CFDictionaryRef no_validate(void) {
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(d, kCFStreamSSLValidatesCertificateChain, kCFBooleanFalse);
    return d;
}

static int drain(CFReadStreamRef rs) {
    UInt8 buf[1024];
    long total = 0;
    for (;;) {
        CFIndex n = CFReadStreamRead(rs, buf, sizeof buf - 1);
        if (n < 0) { report_error("read", CFReadStreamCopyError(rs)); return 1; }
        if (n == 0) break;
        if (total == 0) { buf[n > 300 ? 300 : n] = 0; printf("reply: %s\n", (char *)buf); }
        total += n;
    }
    printf("read %ld bytes, EOF\n", total);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "stream")) {
        CFStringRef host = CFStringCreateWithCString(NULL, argv[2], kCFStringEncodingUTF8);
        UInt32 port = 0;
        for (const char *p = argv[3]; *p >= '0' && *p <= '9'; p++) port = port * 10 + (UInt32)(*p - '0');
        CFReadStreamRef rs; CFWriteStreamRef ws;
        CFStreamCreatePairWithSocketToHost(NULL, host, port, &rs, &ws);
        CFReadStreamSetProperty(rs, kCFStreamPropertySocketSecurityLevel, kCFStreamSocketSecurityLevelNegotiatedSSL);
        CFWriteStreamSetProperty(ws, kCFStreamPropertySocketSecurityLevel, kCFStreamSocketSecurityLevelNegotiatedSSL);
        CFDictionaryRef ssl = no_validate();
        CFReadStreamSetProperty(rs, kCFStreamPropertySSLSettings, ssl);
        CFWriteStreamSetProperty(ws, kCFStreamPropertySSLSettings, ssl);
        if (!CFReadStreamOpen(rs) || !CFWriteStreamOpen(ws)) { printf("open failed\n"); return 1; }
        static const char req[] = "GET / HTTP/1.0\r\n\r\n";
        if (CFWriteStreamWrite(ws, (const UInt8 *)req, (CFIndex)strlen(req)) < 0) {
            report_error("write", CFWriteStreamCopyError(ws)); return 1;
        }
        return drain(rs);
    }
    if (argc >= 3 && !strcmp(argv[1], "http")) {
        CFStringRef s = CFStringCreateWithCString(NULL, argv[2], kCFStringEncodingUTF8);
        CFURLRef url = CFURLCreateWithString(NULL, s, NULL);
        if (!url) { printf("bad url\n"); return 1; }
        CFTypeRef msg = CFHTTPMessageCreateRequest(NULL, CFSTR("GET"), url, CFSTR("HTTP/1.1"));
        CFReadStreamRef rs = CFReadStreamCreateForHTTPRequest(NULL, msg);
        if (argc < 4 || strcmp(argv[3], "validate")) CFReadStreamSetProperty(rs, kCFStreamPropertySSLSettings, no_validate());
        if (!CFReadStreamOpen(rs)) { report_error("open", CFReadStreamCopyError(rs)); return 1; }
        return drain(rs);
    }
    printf("usage: %s stream <host> <port> | http <https-url> [validate]\n", argv[0]);
    return 2;
}
