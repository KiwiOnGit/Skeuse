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

/* icloud_imessage_diag.c — Credential-Free, Non-Identifying iOS 6 Diagnostic CLI
 * Target: armv7s-apple-ios6.0 (Project SkeuSE, iPhone SE iPhone8,4) */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ---- Minimal Darwin armv7s POSIX / Mach / CF / Security ABI declarations ---- */

typedef int32_t OSStatus;
typedef uint32_t mach_port_t;
typedef int32_t kern_return_t;
typedef const void *CFTypeRef;
typedef const void *CFAllocatorRef;
typedef const void *CFStringRef;
typedef void *SSLContextRef;
typedef const void *SSLConnectionRef;
typedef void *SecTrustRef;
typedef void *SecCertificateRef;
typedef uint16_t SSLCipherSuite;
typedef uint32_t SecTrustResultType;
typedef int32_t SSLProtocol;
typedef int32_t SSLSessionOption;
typedef long ssize_t;
typedef int64_t off_t;
typedef long time_t;

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
    long tm_gmtoff;
    char *tm_zone;
};

struct timeval {
    long tv_sec;
    int32_t tv_usec;
};

struct addrinfo {
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    uint32_t ai_addrlen;
    char *ai_canonname;
    void *ai_addr;
    struct addrinfo *ai_next;
};

/* POSIX / libc */
extern void *__stdoutp;
extern int printf(const char *fmt, ...);
extern int puts(const char *s);
extern int snprintf(char *buf, size_t n, const char *fmt, ...);
extern int fflush(void *stream);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, size_t n);
extern size_t strlen(const char *s);
extern char *strstr(const char *hay, const char *needle);
extern char *strchr(const char *s, int c);
extern void *memcpy(void *dst, const void *src, size_t n);
extern int memcmp(const void *a, const void *b, size_t n);
extern void *memset(void *dst, int c, size_t n);
extern void *malloc(size_t n);
extern void free(void *p);
extern int open(const char *path, int oflag, ...);
extern ssize_t read(int fd, void *buf, size_t n);
extern off_t lseek(int fd, off_t off, int whence);
extern int close(int fd);
extern int access(const char *path, int mode);
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *sym);
extern int dlclose(void *handle);
extern char *dlerror(void);
extern int *__error(void);
extern char *strerror(int errnum);
extern time_t time(time_t *t);
extern struct tm *gmtime(const time_t *t);

/* Mach / Bootstrap */
extern mach_port_t bootstrap_port;
extern mach_port_t mach_task_self_;
extern kern_return_t bootstrap_look_up(mach_port_t bp, const char *service_name, mach_port_t *sp);
extern kern_return_t mach_port_deallocate(mach_port_t task, mach_port_t name);

/* BSD Sockets */
extern int getaddrinfo(const char *host, const char *serv, const struct addrinfo *hints, struct addrinfo **res);
extern void freeaddrinfo(struct addrinfo *ai);
extern const char *gai_strerror(int ecode);
extern int socket(int domain, int type, int proto);
extern int connect(int s, const void *addr, uint32_t addrlen);
extern int setsockopt(int s, int level, int optname, const void *optval, uint32_t optlen);
extern ssize_t send(int s, const void *buf, size_t len, int flags);
extern ssize_t recv(int s, void *buf, size_t len, int flags);

/* CoreFoundation */
extern void CFRelease(CFTypeRef cf);
extern int CFStringGetCString(CFStringRef str, char *buf, long bufSize, uint32_t encoding);

/* Security / SecureTransport */
typedef OSStatus (*SSLReadFunc)(SSLConnectionRef conn, void *data, size_t *dataLength);
typedef OSStatus (*SSLWriteFunc)(SSLConnectionRef conn, const void *data, size_t *dataLength);

extern SSLContextRef SSLCreateContext(CFAllocatorRef alloc, int protocolSide, int connectionType);
extern OSStatus SSLSetIOFuncs(SSLContextRef ctx, SSLReadFunc readFunc, SSLWriteFunc writeFunc);
extern OSStatus SSLSetConnection(SSLContextRef ctx, SSLConnectionRef conn);
extern OSStatus SSLSetPeerDomainName(SSLContextRef ctx, const char *peerName, size_t peerNameLen);
extern OSStatus SSLSetProtocolVersionMin(SSLContextRef ctx, SSLProtocol minVersion);
extern OSStatus SSLSetProtocolVersionMax(SSLContextRef ctx, SSLProtocol maxVersion);
extern OSStatus SSLSetSessionOption(SSLContextRef ctx, SSLSessionOption option, bool value);
extern OSStatus SSLHandshake(SSLContextRef ctx);
extern OSStatus SSLGetNegotiatedProtocolVersion(SSLContextRef ctx, SSLProtocol *protocol);
extern OSStatus SSLGetNegotiatedCipher(SSLContextRef ctx, SSLCipherSuite *cipherSuite);
extern OSStatus SSLCopyPeerTrust(SSLContextRef ctx, SecTrustRef *trust);
extern OSStatus SSLClose(SSLContextRef ctx);
extern OSStatus SecTrustEvaluate(SecTrustRef trust, SecTrustResultType *result);
extern long SecTrustGetCertificateCount(SecTrustRef trust);
extern SecCertificateRef SecTrustGetCertificateAtIndex(SecTrustRef trust, long ix);
extern CFStringRef SecCertificateCopySubjectSummary(SecCertificateRef cert);

/* Constants */
#define O_RDONLY        0x0000
#define SEEK_END        2
#define F_OK            0
#define R_OK            4
#define RTLD_LAZY       0x1
#define AF_UNSPEC       0
#define SOCK_STREAM     1
#define SOL_SOCKET      0xffff
#define SO_SNDTIMEO     0x1005
#define SO_RCVTIMEO     0x1006
#define EINTR           4
#define EAGAIN          35
#define kCFStringEncodingUTF8 0x08000100u

#define kSSLClientSide  1
#define kSSLStreamType  0
#define kTLSProtocol1   4
#define kTLSProtocol11  7
#define kTLSProtocol12  8
#define kSSLSessionOptionBreakOnServerAuth 0

#define errSecSuccess           0
#define errSSLWouldBlock       -9803
#define errSSLClosedGraceful   -9805
#define errSSLClosedAbort      -9806
#define errSSLPeerAuthCompleted -9841

/* ---- Small base64 + DER X.509 Validity (notBefore/notAfter) parser ---- */
/* Parses ONLY the X.509 Validity dates (UTCTime / GeneralizedTime);
 * never inspects or prints subject/CN/serial/public-key material. */

static int b64_val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static size_t b64_decode(const char *src, size_t src_len, uint8_t *dst, size_t dst_cap) {
    uint32_t acc = 0;
    int bits = 0;
    size_t out = 0;
    for (size_t i = 0; i < src_len; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '=') break;
        int v = b64_val(c);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out < dst_cap) dst[out++] = (uint8_t)((acc >> bits) & 0xffu);
        }
    }
    return out;
}

static int der_read_tlv(const uint8_t *buf, size_t len, size_t *pos,
                        uint8_t *tag_out, const uint8_t **val_out, size_t *vlen_out) {
    if (*pos >= len) return 0;
    uint8_t tag = buf[(*pos)++];
    if (*pos >= len) return 0;
    uint8_t lb = buf[(*pos)++];
    size_t vlen = 0;
    if ((lb & 0x80u) == 0) {
        vlen = lb;
    } else {
        uint8_t nbytes = lb & 0x7fu;
        if (nbytes == 0 || nbytes > 4 || *pos + nbytes > len) return 0;
        for (uint8_t i = 0; i < nbytes; i++) {
            vlen = (vlen << 8) | buf[(*pos)++];
        }
    }
    if (*pos + vlen > len) return 0;
    *tag_out = tag;
    *val_out = buf + *pos;
    *vlen_out = vlen;
    *pos += vlen;
    return 1;
}

static int parse_2d(const uint8_t *p) {
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -1;
    return (p[0] - '0') * 10 + (p[1] - '0');
}

/* Parses UTCTime (0x17, YYMMDDHHMMSSZ) or GeneralizedTime (0x18, YYYYMMDDHHMMSSZ). */
static int parse_x509_time(uint8_t tag, const uint8_t *val, size_t vlen,
                           int *yr, int *mo, int *dy) {
    if (tag == 0x17 && vlen >= 12) {
        int yy = parse_2d(val);
        int mm = parse_2d(val + 2);
        int dd = parse_2d(val + 4);
        if (yy < 0 || mm < 1 || mm > 12 || dd < 1 || dd > 31) return 0;
        *yr = (yy >= 50) ? (1900 + yy) : (2000 + yy);
        *mo = mm;
        *dy = dd;
        return 1;
    }
    if (tag == 0x18 && vlen >= 14) {
        int c1 = parse_2d(val);
        int c2 = parse_2d(val + 2);
        int mm = parse_2d(val + 4);
        int dd = parse_2d(val + 6);
        if (c1 < 0 || c2 < 0 || mm < 1 || mm > 12 || dd < 1 || dd > 31) return 0;
        *yr = c1 * 100 + c2;
        *mo = mm;
        *dy = dd;
        return 1;
    }
    return 0;
}

static int x509_extract_validity(const uint8_t *der, size_t der_len,
                                 int *nb_y, int *nb_m, int *nb_d,
                                 int *na_y, int *na_m, int *na_d) {
    size_t pos = 0;
    uint8_t tag = 0;
    const uint8_t *cert_val = NULL;
    size_t cert_len = 0;
    if (!der_read_tlv(der, der_len, &pos, &tag, &cert_val, &cert_len) || tag != 0x30)
        return 0;

    /* TBSCertificate SEQUENCE */
    size_t cpos = 0;
    const uint8_t *tbs_val = NULL;
    size_t tbs_len = 0;
    if (!der_read_tlv(cert_val, cert_len, &cpos, &tag, &tbs_val, &tbs_len) || tag != 0x30)
        return 0;

    /* Walk TBSCertificate fields: [0] version (optional), serial, sigAlg, issuer, validity */
    size_t tpos = 0;
    const uint8_t *fval = NULL;
    size_t flen = 0;
    if (!der_read_tlv(tbs_val, tbs_len, &tpos, &tag, &fval, &flen)) return 0;
    if (tag == 0xa0) {
        /* Explicit version present; next is serialNumber */
        if (!der_read_tlv(tbs_val, tbs_len, &tpos, &tag, &fval, &flen)) return 0;
    }
    /* Skip signatureAlgorithm, issuer */
    if (!der_read_tlv(tbs_val, tbs_len, &tpos, &tag, &fval, &flen)) return 0;
    if (!der_read_tlv(tbs_val, tbs_len, &tpos, &tag, &fval, &flen)) return 0;
    /* Validity SEQUENCE */
    const uint8_t *vseq = NULL;
    size_t vseq_len = 0;
    if (!der_read_tlv(tbs_val, tbs_len, &tpos, &tag, &vseq, &vseq_len) || tag != 0x30)
        return 0;

    size_t vpos = 0;
    const uint8_t *t1 = NULL, *t2 = NULL;
    size_t l1 = 0, l2 = 0;
    uint8_t tag1 = 0, tag2 = 0;
    if (!der_read_tlv(vseq, vseq_len, &vpos, &tag1, &t1, &l1)) return 0;
    if (!der_read_tlv(vseq, vseq_len, &vpos, &tag2, &t2, &l2)) return 0;
    if (!parse_x509_time(tag1, t1, l1, nb_y, nb_m, nb_d)) return 0;
    if (!parse_x509_time(tag2, t2, l2, na_y, na_m, na_d)) return 0;
    return 1;
}

static int compare_ymd(int y1, int m1, int d1, int y2, int m2, int d2) {
    if (y1 != y2) return (y1 < y2) ? -1 : 1;
    if (m1 != m2) return (m1 < m2) ? -1 : 1;
    if (d1 != d2) return (d1 < d2) ? -1 : 1;
    return 0;
}

static void get_utc_ymd(int *y, int *m, int *d) {
    time_t now = time(NULL);
    struct tm *t = gmtime(&now);
    if (t) {
        *y = t->tm_year + 1900;
        *m = t->tm_mon + 1;
        *d = t->tm_mday;
    } else {
        *y = 2026; *m = 1; *d = 1;
    }
}

static int read_file_bounded(const char *path, uint8_t **buf_out, size_t *len_out, size_t max_bytes) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    off_t sz = lseek(fd, 0, SEEK_END);
    if (sz < 0) { close(fd); return -1; }
    if (lseek(fd, 0, 0) < 0) { close(fd); return -1; }
    size_t to_read = (size_t)sz;
    if (to_read > max_bytes) to_read = max_bytes;
    uint8_t *buf = (uint8_t *)malloc(to_read + 1);
    if (!buf) { close(fd); return -1; }
    size_t got = 0;
    while (got < to_read) {
        ssize_t r = read(fd, buf + got, to_read - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    buf[got] = 0;
    *buf_out = buf;
    *len_out = got;
    return 0;
}

static off_t get_file_size(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    off_t sz = lseek(fd, 0, SEEK_END);
    close(fd);
    return sz;
}

static void report_pem_cert_expiry(const char *label, const char *path) {
    uint8_t *data = NULL;
    size_t len = 0;
    if (read_file_bounded(path, &data, &len, 65536) != 0) {
        printf("  %-36s : MISSING (%s)\n", label, path);
        return;
    }
    const char *beg = strstr((const char *)data, "-----BEGIN CERTIFICATE-----");
    const char *end = beg ? strstr(beg, "-----END CERTIFICATE-----") : NULL;
    if (!beg || !end) {
        printf("  %-36s : PRESENT (%lu B, non-PEM or no CERT block)\n", label, (unsigned long)len);
        free(data);
        return;
    }
    beg += 27;
    uint8_t der[8192];
    size_t dlen = b64_decode(beg, (size_t)(end - beg), der, sizeof(der));
    int nby = 0, nbm = 0, nbd = 0, nay = 0, nam = 0, nad = 0;
    if (x509_extract_validity(der, dlen, &nby, &nbm, &nbd, &nay, &nam, &nad)) {
        int cy = 0, cm = 0, cd = 0;
        get_utc_ymd(&cy, &cm, &cd);
        const char *state = "VALID";
        if (compare_ymd(cy, cm, cd, nby, nbm, nbd) < 0) state = "NOT_YET_VALID";
        else if (compare_ymd(cy, cm, cd, nay, nam, nad) > 0) state = "EXPIRED";
        printf("  %-36s : PRESENT (%lu B) %04d-%02d-%02d .. %04d-%02d-%02d [%s]\n",
               label, (unsigned long)len, nby, nbm, nbd, nay, nam, nad, state);
    } else {
        printf("  %-36s : PRESENT (%lu B, X.509 parse failed)\n", label, (unsigned long)len);
    }
    free(data);
}

/* ---- Mode 1: --local ---- */

static int run_local_diag(void) {
    printf("=== icloud_imessage_diag --local (credential-free, non-identifying) ===\n");

    int cy = 0, cm = 0, cd = 0;
    get_utc_ymd(&cy, &cm, &cd);
    printf("System UTC date: %04d-%02d-%02d\n\n", cy, cm, cd);

    /* 1. Local Daemon Mach Services */
    printf("[1] Mach Services (bootstrap_look_up)\n");
    static const struct {
        const char *daemon;
        const char *service;
    } services[] = {
        { "apsd",             "com.apple.apsd" },
        { "imagent",          "com.apple.imagent.embedded.auth" },
        { "accountsd",        "com.apple.accountsd.accountmanager" },
        { "absinthed",        "com.apple.absinthed" },
        { "fairplayd.N41",    "com.apple.fairplayd" },
        { "ubd",              "com.apple.ubd.system-push" },
        { "securityd",        "com.apple.securityd" },
        { "lockdownd",        "com.apple.lockdown.host_watcher" },
        { "keybagd",          "com.apple.mobile.keybagd" },
        { "AppleIDAuthAgent", "com.apple.coreservices.appleid.authentication" },
        { "adid (optional)",  "com.apple.adid" },
    };
    for (size_t i = 0; i < sizeof(services) / sizeof(services[0]); i++) {
        mach_port_t port = 0;
        kern_return_t kr = bootstrap_look_up(bootstrap_port, services[i].service, &port);
        if (kr == 0 && port != 0) {
            printf("  %-18s %-45s : OK (port 0x%x)\n", services[i].daemon, services[i].service, port);
            mach_port_deallocate(mach_task_self_, port);
        } else {
            printf("  %-18s %-45s : NOT_REGISTERED (kr=%d)\n", services[i].daemon, services[i].service, kr);
        }
    }

    /* 2. TrustStore.sqlite3 */
    printf("\n[2] TrustStore (/var/Keychains/TrustStore.sqlite3)\n");
    {
        const char *ts_path = "/var/Keychains/TrustStore.sqlite3";
        uint8_t *hdr = NULL;
        size_t hlen = 0;
        off_t full_sz = get_file_size(ts_path);
        if (full_sz < 0) {
            printf("  TrustStore.sqlite3                   : MISSING or UNREADABLE\n");
        } else if (read_file_bounded(ts_path, &hdr, &hlen, 32) == 0 &&
                   hlen >= 16 && memcmp(hdr, "SQLite format 3\0", 16) == 0) {
            printf("  TrustStore.sqlite3                   : OK (%lld B, valid SQLite3 header)\n",
                   (long long)full_sz);
            free(hdr);
        } else {
            printf("  TrustStore.sqlite3                   : PRESENT (%lld B, unexpected header)\n",
                   (long long)full_sz);
            if (hdr) free(hdr);
        }
    }

    /* 3. Lockdown Files, Activation Record & CA PEMs (ZERO keys/serials/UDIDs printed!) */
    printf("\n[3] Lockdown Activation & PEM Presence/Expiry (redacted: no keys/IDs)\n");
    printf("  %-36s : %s\n", "/var/run/lockdown.sock",
           access("/var/run/lockdown.sock", F_OK) == 0 ? "PRESENT" : "MISSING");

    static const struct {
        const char *label;
        const char *path;
        int check_pem_header;
    } lfiles[] = {
        { "data_ark.plist",             "/var/root/Library/Lockdown/data_ark.plist", 0 },
        { "device_private_key.pem",     "/var/root/Library/Lockdown/device_private_key.pem", 1 },
        { "device_public_key.pem",      "/var/root/Library/Lockdown/device_public_key.pem", 1 },
        { "activation_record.plist",    "/var/root/Library/Lockdown/activation_records/activation_record.plist", 0 },
        { "wildcard_record.plist",      "/var/root/Library/Lockdown/activation_records/wildcard_record.plist", 0 },
    };
    for (size_t i = 0; i < sizeof(lfiles) / sizeof(lfiles[0]); i++) {
        off_t sz = get_file_size(lfiles[i].path);
        if (sz < 0) {
            printf("  %-36s : MISSING\n", lfiles[i].label);
            continue;
        }
        if (lfiles[i].check_pem_header) {
            /* Read only first 48 bytes to check PEM header type — never print key data! */
            uint8_t *hdr = NULL;
            size_t hlen = 0;
            const char *kind = "unknown";
            if (read_file_bounded(lfiles[i].path, &hdr, &hlen, 48) == 0) {
                if (strstr((const char *)hdr, "BEGIN RSA PRIVATE KEY")) kind = "RSA PRIVATE KEY PEM";
                else if (strstr((const char *)hdr, "BEGIN PRIVATE KEY")) kind = "PKCS8 PRIVATE KEY PEM";
                else if (strstr((const char *)hdr, "BEGIN PUBLIC KEY")) kind = "PUBLIC KEY PEM";
                else if (strstr((const char *)hdr, "BEGIN RSA PUBLIC KEY")) kind = "RSA PUBLIC KEY PEM";
                memset(hdr, 0, hlen);
                free(hdr);
            }
            printf("  %-36s : PRESENT (%lld B, %s)\n", lfiles[i].label, (long long)sz, kind);
        } else {
            printf("  %-36s : PRESENT (%lld B)\n", lfiles[i].label, (long long)sz);
        }
    }

    /* Check activation_record.plist key presence & DeviceCertificate expiry (no IDs printed) */
    {
        const char *ar_path = "/var/root/Library/Lockdown/activation_records/activation_record.plist";
        uint8_t *ar = NULL;
        size_t ar_len = 0;
        if (read_file_bounded(ar_path, &ar, &ar_len, 131072) == 0) {
            const char *s = (const char *)ar;
            int has_dc  = strstr(s, "DeviceCertificate") != NULL;
            int has_at  = strstr(s, "AccountToken") != NULL;
            int has_atc = strstr(s, "AccountTokenCertificate") != NULL;
            int has_wt  = strstr(s, "WildcardTicket") != NULL;
            printf("  activation_record.plist keys         : DeviceCert=%d AccountToken=%d AccountTokenCert=%d Wildcard=%d\n",
                   has_dc, has_at, has_atc, has_wt);
            free(ar);
        }
    }

    /* System Lockdown CA PEMs */
    report_pem_cert_expiry("System/Lockdown/iPhoneCA.pem",
                           "/System/Library/Lockdown/iPhoneCA.pem");
    report_pem_cert_expiry("System/Lockdown/iPhoneDeviceCA.pem",
                           "/System/Library/Lockdown/iPhoneDeviceCA.pem");
    report_pem_cert_expiry("System/Lockdown/iPhoneActivation.pem",
                           "/System/Library/Lockdown/iPhoneActivation.pem");

    /* 4. liblockdown lockdown_copy_identity() availability */
    printf("\n[4] liblockdown.dylib (lockdown_copy_identity availability)\n");
    {
        void *h = dlopen("/usr/lib/liblockdown.dylib", RTLD_LAZY);
        if (!h) {
            printf("  dlopen(/usr/lib/liblockdown.dylib)   : FAILED (%s)\n", dlerror());
        } else {
            typedef void *(*fn_connect)(void);
            typedef void  (*fn_disconnect)(void *);
            typedef CFTypeRef (*fn_copy_id)(void *);
            fn_connect p_connect = (fn_connect)dlsym(h, "lockdown_connect");
            fn_disconnect p_disconnect = (fn_disconnect)dlsym(h, "lockdown_disconnect");
            fn_copy_id p_copy_id = (fn_copy_id)dlsym(h, "lockdown_copy_identity");
            printf("  symbols                              : connect=%s disconnect=%s copy_identity=%s\n",
                   p_connect ? "OK" : "MISSING",
                   p_disconnect ? "OK" : "MISSING",
                   p_copy_id ? "OK" : "MISSING");
            if (p_connect && p_disconnect && p_copy_id) {
                void *conn = p_connect();
                if (!conn) {
                    printf("  lockdown_connect()                   : FAILED (NULL)\n");
                } else {
                    CFTypeRef ident = p_copy_id(conn);
                    if (ident) {
                        printf("  lockdown_copy_identity()             : AVAILABLE (non-NULL SecIdentityRef)\n");
                        CFRelease(ident);
                    } else {
                        printf("  lockdown_copy_identity()             : NULL (no activation DeviceCertificate)\n");
                    }
                    p_disconnect(conn);
                }
            }
            dlclose(h);
        }
    }

    fflush(__stdoutp);
    return 0;
}

/* ---- Mode 2: --apns-tls ---- */

static OSStatus st_read_func(SSLConnectionRef conn, void *data, size_t *dataLength) {
    int fd = *(const int *)conn;
    size_t want = *dataLength;
    size_t got = 0;
    while (got < want) {
        ssize_t r = recv(fd, (uint8_t *)data + got, want - got, 0);
        if (r > 0) {
            got += (size_t)r;
        } else if (r == 0) {
            *dataLength = got;
            return (got > 0) ? errSecSuccess : errSSLClosedGraceful;
        } else {
            int e = *__error();
            if (e == EINTR) continue;
            *dataLength = got;
            return (e == EAGAIN) ? errSSLWouldBlock : errSSLClosedAbort;
        }
    }
    *dataLength = got;
    return errSecSuccess;
}

static OSStatus st_write_func(SSLConnectionRef conn, const void *data, size_t *dataLength) {
    int fd = *(const int *)conn;
    size_t want = *dataLength;
    size_t sent = 0;
    while (sent < want) {
        ssize_t w = send(fd, (const uint8_t *)data + sent, want - sent, 0);
        if (w > 0) {
            sent += (size_t)w;
        } else {
            int e = *__error();
            if (e == EINTR) continue;
            *dataLength = sent;
            return (e == EAGAIN) ? errSSLWouldBlock : errSSLClosedAbort;
        }
    }
    *dataLength = sent;
    return errSecSuccess;
}

static const char *proto_name(SSLProtocol p) {
    switch (p) {
        case 2: return "SSL 3.0";
        case 4: return "TLS 1.0";
        case 7: return "TLS 1.1";
        case 8: return "TLS 1.2";
        default: return "UNKNOWN";
    }
}

static const char *cipher_name(SSLCipherSuite c) {
    switch (c) {
        case 0x002f: return "TLS_RSA_WITH_AES_128_CBC_SHA";
        case 0x0035: return "TLS_RSA_WITH_AES_256_CBC_SHA";
        case 0x003c: return "TLS_RSA_WITH_AES_128_CBC_SHA256";
        case 0x003d: return "TLS_RSA_WITH_AES_256_CBC_SHA256";
        case 0xc009: return "TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA";
        case 0xc00a: return "TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA";
        case 0xc013: return "TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA";
        case 0xc014: return "TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA";
        case 0xc023: return "TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256";
        case 0xc024: return "TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA384";
        case 0xc027: return "TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256";
        case 0xc028: return "TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA384";
        default: return "OTHER";
    }
}

static const char *trust_result_name(SecTrustResultType r) {
    switch (r) {
        case 0: return "Invalid";
        case 1: return "Proceed (TRUSTED)";
        case 2: return "Confirm";
        case 3: return "Deny";
        case 4: return "Unspecified (TRUSTED)";
        case 5: return "RecoverableTrustFailure (UNTRUSTED)";
        case 6: return "FatalTrustFailure (UNTRUSTED)";
        case 7: return "OtherError";
        default: return "Unknown";
    }
}

static int probe_tls_endpoint(const char *host, const char *peer_name, const char *port) {
    printf("\n--- TLS Probe: %s:%s (peer=%s, no client cert, no credentials, no IDs) ---\n", host, port, peer_name);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    int gai = getaddrinfo(host, port, &hints, &res);
    if (gai != 0 || !res) {
        printf("  DNS/getaddrinfo : FAILED (%s)\n", gai_strerror(gai));
        return 1;
    }

    int fd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv;
        tv.tv_sec = 10;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0) {
        printf("  TCP connect     : FAILED (%s)\n", strerror(*__error()));
        return 1;
    }
    printf("  TCP connect     : OK\n");

    SSLContextRef ctx = SSLCreateContext(NULL, kSSLClientSide, kSSLStreamType);
    if (!ctx) {
        printf("  SSLCreateContext: FAILED\n");
        close(fd);
        return 1;
    }

    SSLSetIOFuncs(ctx, st_read_func, st_write_func);
    SSLSetConnection(ctx, &fd);
    SSLSetPeerDomainName(ctx, peer_name, strlen(peer_name));
    SSLSetProtocolVersionMin(ctx, kTLSProtocol1);
    SSLSetProtocolVersionMax(ctx, kTLSProtocol12);
    /* Break right after server authentication so we evaluate SecTrust without
     * ever sending a client certificate or application data. */
    SSLSetSessionOption(ctx, kSSLSessionOptionBreakOnServerAuth, true);

    OSStatus st;
    do {
        st = SSLHandshake(ctx);
    } while (st == errSSLWouldBlock);

    SSLProtocol neg_proto = 0;
    SSLCipherSuite neg_cipher = 0;
    SSLGetNegotiatedProtocolVersion(ctx, &neg_proto);
    SSLGetNegotiatedCipher(ctx, &neg_cipher);

    printf("  SSLHandshake    : status=%d (%s)\n",
           (int)st,
           (st == errSSLPeerAuthCompleted) ? "errSSLPeerAuthCompleted (server auth ready)"
           : (st == errSecSuccess) ? "errSecSuccess" : "ERROR");
    printf("  TLS version     : %s (%d)\n", proto_name(neg_proto), (int)neg_proto);
    printf("  Cipher suite    : 0x%04x (%s)\n", (unsigned)neg_cipher, cipher_name(neg_cipher));

    SecTrustRef trust = NULL;
    OSStatus tst = SSLCopyPeerTrust(ctx, &trust);
    if (tst == errSecSuccess && trust) {
        SecTrustResultType tres = 0;
        OSStatus ev = SecTrustEvaluate(trust, &tres);
        long count = SecTrustGetCertificateCount(trust);
        printf("  SecTrustEvaluate: status=%d result=%u (%s), chain_len=%ld\n",
               (int)ev, (unsigned)tres, trust_result_name(tres), count);
        for (long i = 0; i < count && i < 6; i++) {
            SecCertificateRef c = SecTrustGetCertificateAtIndex(trust, i);
            if (!c) continue;
            CFStringRef sum = SecCertificateCopySubjectSummary(c);
            char sbuf[256];
            sbuf[0] = 0;
            if (sum) {
                CFStringGetCString(sum, sbuf, (long)sizeof(sbuf), kCFStringEncodingUTF8);
                CFRelease(sum);
            }
            printf("    cert[%ld]       : %s\n", i, sbuf[0] ? sbuf : "(unnamed)");
        }
        CFRelease(trust);
    } else {
        printf("  SSLCopyPeerTrust: FAILED (status=%d)\n", (int)tst);
    }

    SSLClose(ctx);
    CFRelease(ctx);
    close(fd);
    fflush(__stdoutp);
    return (st == errSSLPeerAuthCompleted || st == errSecSuccess) ? 0 : 1;
}

static int run_apns_tls_diag(void) {
    printf("=== icloud_imessage_diag --apns-tls (credential-free, non-identifying) ===\n");
    int rc1 = probe_tls_endpoint("1-courier.push.apple.com", "courier.push.apple.com", "5223");
    int rc2 = probe_tls_endpoint("init.ess.apple.com", "init.ess.apple.com", "443");
    return (rc1 == 0 && rc2 == 0) ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("Usage: icloud_imessage_diag [--local | --apns-tls | --all]");
        puts("  --local     Check local Mach services, TrustStore, Lockdown PEMs/records, liblockdown.");
        puts("  --apns-tls  Plain TLS 1.2 + SecTrust probe to 1-courier.push.apple.com:5223 & init.ess.apple.com:443.");
        puts("  --all       Run both --local and --apns-tls.");
        return 2;
    }

    int do_local = 0, do_tls = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--local") == 0) do_local = 1;
        else if (strcmp(argv[i], "--apns-tls") == 0) do_tls = 1;
        else if (strcmp(argv[i], "--all") == 0) { do_local = 1; do_tls = 1; }
        else {
            printf("Unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    int rc = 0;
    if (do_local) rc |= run_local_diag();
    if (do_tls) rc |= run_apns_tls_diag();
    return rc;
}
