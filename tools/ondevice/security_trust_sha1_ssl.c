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

/* security_trust_sha1_ssl.c — Reject SHA-1 leaf/intermediate certificates for SSL-policy
 * SecTrustEvaluate() calls on iOS 6.1.4, while exempting: */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdbool.h>

/* ---- Minimal strict ASN.1 DER X.509 signatureAlgorithm OID extractor ---- */

static bool der_read_tlv(const uint8_t *buf, size_t len, size_t *pos,
                         uint8_t *out_tag, const uint8_t **out_val, size_t *out_vlen) {
    if (!buf || !pos || *pos >= len) return false;
    uint8_t tag = buf[(*pos)++];
    if (*pos >= len) return false;
    uint8_t lb = buf[(*pos)++];
    size_t vlen = 0;
    if ((lb & 0x80u) == 0) {
        vlen = lb;
    } else {
        uint8_t nbytes = lb & 0x7fu;
        /* Reject indefinite length (0) and >4-byte lengths (or >len). */
        if (nbytes == 0 || nbytes > 4 || nbytes > len - *pos) return false;
        for (uint8_t i = 0; i < nbytes; i++) {
            vlen = (vlen << 8) | buf[(*pos)++];
        }
    }
    if (vlen > len - *pos) return false;
    *out_tag = tag;
    *out_val = buf + *pos;
    *out_vlen = vlen;
    *pos += vlen;
    return true;
}

/* Returns true if the DER-encoded X.509 Certificate's outer signatureAlgorithm
 * (Certificate.signatureAlgorithm.algorithm OID) is a SHA-1 signature OID: */
static bool x509_der_is_sha1_sig(const uint8_t *der, size_t der_len, bool *parse_err) {
    if (parse_err) *parse_err = false;
    if (!der || der_len == 0) {
        if (parse_err) *parse_err = true;
        return false;
    }
    size_t pos = 0;
    uint8_t tag = 0;
    const uint8_t *cert_val = NULL, *tbs_val = NULL, *sigalg_val = NULL, *oid_val = NULL;
    size_t cert_len = 0, tbs_len = 0, sigalg_len = 0, oid_len = 0;

    /* Certificate ::= SEQUENCE { tbsCertificate, signatureAlgorithm, signatureValue } */
    if (!der_read_tlv(der, der_len, &pos, &tag, &cert_val, &cert_len) || tag != 0x30) {
        if (parse_err) *parse_err = true;
        return false;
    }
    size_t cpos = 0;
    /* 1. tbsCertificate (SEQUENCE) */
    if (!der_read_tlv(cert_val, cert_len, &cpos, &tag, &tbs_val, &tbs_len) || tag != 0x30) {
        if (parse_err) *parse_err = true;
        return false;
    }
    /* 2. signatureAlgorithm (SEQUENCE { algorithm OID, parameters ANY OPTIONAL }) */
    if (!der_read_tlv(cert_val, cert_len, &cpos, &tag, &sigalg_val, &sigalg_len) || tag != 0x30) {
        if (parse_err) *parse_err = true;
        return false;
    }
    size_t apos = 0;
    if (!der_read_tlv(sigalg_val, sigalg_len, &apos, &tag, &oid_val, &oid_len) || tag != 0x06) {
        if (parse_err) *parse_err = true;
        return false;
    }

    static const uint8_t oid_sha1_rsa[]     = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x05};
    static const uint8_t oid_sha1_rsa_alt[] = {0x2b, 0x0e, 0x03, 0x02, 0x1d};
    static const uint8_t oid_sha1_ecdsa[]   = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x01};
    static const uint8_t oid_sha1_dsa[]     = {0x2a, 0x86, 0x48, 0xce, 0x38, 0x04, 0x03};

    if (oid_len == sizeof(oid_sha1_rsa)     && memcmp(oid_val, oid_sha1_rsa,     oid_len) == 0) return true;
    if (oid_len == sizeof(oid_sha1_rsa_alt) && memcmp(oid_val, oid_sha1_rsa_alt, oid_len) == 0) return true;
    if (oid_len == sizeof(oid_sha1_ecdsa)   && memcmp(oid_val, oid_sha1_ecdsa,   oid_len) == 0) return true;
    if (oid_len == sizeof(oid_sha1_dsa)     && memcmp(oid_val, oid_sha1_dsa,     oid_len) == 0) return true;
    return false;
}

static bool policy_oid_cstr_is_ssl(const char *oid) {
    if (!oid) return false;
    return (strcmp(oid, "sslServer") == 0 || strcmp(oid, "sslClient") == 0);
}

#ifndef SKEUSE_SHA1_SELFTEST

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#define OFF_PATH_NEW    "/private/var/mobile/Library/Caches/com.skeuse.flags/skeuse_no_sha1_reject"
#define OFF_PATH_LEGACY "/private/var/tmp/skeuse_no_sha1_reject"

/* Verified iOS 6.1.4 32-bit struct offsets (Security.framework DSC32): */
#define SECTRUST_POLICIES_OFF 0x10u  /* _SecTrustCreateWithCertificates 0x32ea969a, _SecTrustSetPolicies 0x32ea97a8 */
#define SECPOLICY_OID_OFF     0x08u  /* _SecPolicyCreate 0x32ea59ae, SecPolicyDescribe 0x32ea6c9e */

/* SecTrustResultType constants (Security/SecTrust.h) */
enum {
    kSecTrustResultProceed_                 = 1,
    kSecTrustResultUnspecified_             = 4,
    kSecTrustResultRecoverableTrustFailure_ = 5,
};

typedef const void *CFTypeRef_;
typedef const void *CFArrayRef_;
typedef const void *CFDataRef_;
typedef const void *CFStringRef_;
typedef void       *SecTrustRef_;
typedef void       *SecCertificateRef_;
typedef long        CFIndex_;
typedef int32_t     OSStatus_;
typedef uint32_t    SecTrustResultType_;

/* Resolved dynamically via dlsym to keep libSkeuSECompat import table unchanged. */
static struct {
    int inited;
    int disabled;
    unsigned long (*trustGetTypeID)(void);
    unsigned long (*policyGetTypeID)(void);
    CFIndex_ (*trustGetCertCount)(SecTrustRef_);
    SecCertificateRef_ (*trustGetCertAtIndex)(SecTrustRef_, CFIndex_);
    CFDataRef_ (*certCopyData)(SecCertificateRef_);
    const uint8_t *(*dataGetBytePtr)(CFDataRef_);
    CFIndex_ (*dataGetLength)(CFDataRef_);
    void (*cfRelease)(CFTypeRef_);
    unsigned long (*cfGetTypeID)(CFTypeRef_);
    unsigned long (*cfArrayGetTypeID)(void);
    unsigned long (*cfStringGetTypeID)(void);
    CFIndex_ (*cfArrayGetCount)(CFArrayRef_);
    const void *(*cfArrayGetValueAtIndex)(CFArrayRef_, CFIndex_);
    int (*cfStringGetCString)(CFStringRef_, char *, CFIndex_, uint32_t);
    OSStatus_ (*origTrustEvaluate)(SecTrustRef_, SecTrustResultType_ *);
} G;

static bool kill_switch_active(void) {
    int fd = open(OFF_PATH_NEW, O_RDONLY);
    if (fd >= 0) { close(fd); return true; }
    fd = open(OFF_PATH_LEGACY, O_RDONLY);
    if (fd >= 0) { close(fd); return true; }
    return false;
}

static void init_once(void) {
    if (G.inited) return;
    G.inited = 1;
    if (kill_switch_active()) { G.disabled = 1; return; }
    *(void **)&G.trustGetTypeID         = dlsym(RTLD_DEFAULT, "SecTrustGetTypeID");
    *(void **)&G.policyGetTypeID        = dlsym(RTLD_DEFAULT, "SecPolicyGetTypeID");
    *(void **)&G.trustGetCertCount      = dlsym(RTLD_DEFAULT, "SecTrustGetCertificateCount");
    *(void **)&G.trustGetCertAtIndex    = dlsym(RTLD_DEFAULT, "SecTrustGetCertificateAtIndex");
    *(void **)&G.certCopyData           = dlsym(RTLD_DEFAULT, "SecCertificateCopyData");
    *(void **)&G.dataGetBytePtr         = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
    *(void **)&G.dataGetLength          = dlsym(RTLD_DEFAULT, "CFDataGetLength");
    *(void **)&G.cfRelease              = dlsym(RTLD_DEFAULT, "CFRelease");
    *(void **)&G.cfGetTypeID            = dlsym(RTLD_DEFAULT, "CFGetTypeID");
    *(void **)&G.cfArrayGetTypeID       = dlsym(RTLD_DEFAULT, "CFArrayGetTypeID");
    *(void **)&G.cfStringGetTypeID      = dlsym(RTLD_DEFAULT, "CFStringGetTypeID");
    *(void **)&G.cfArrayGetCount        = dlsym(RTLD_DEFAULT, "CFArrayGetCount");
    *(void **)&G.cfArrayGetValueAtIndex = dlsym(RTLD_DEFAULT, "CFArrayGetValueAtIndex");
    *(void **)&G.cfStringGetCString     = dlsym(RTLD_DEFAULT, "CFStringGetCString");
    *(void **)&G.origTrustEvaluate      = dlsym(RTLD_NEXT,    "SecTrustEvaluate");
}

static bool policy_is_ssl(CFTypeRef_ pol) {
    if (!pol || !G.cfGetTypeID || !G.policyGetTypeID || !G.cfStringGetTypeID || !G.cfStringGetCString)
        return false;
    if (G.cfGetTypeID(pol) != G.policyGetTypeID()) return false;
    CFStringRef_ oid = *(const CFStringRef_ *)((const uint8_t *)pol + SECPOLICY_OID_OFF);
    if (!oid || G.cfGetTypeID(oid) != G.cfStringGetTypeID()) return false;
    char buf[32];
    buf[0] = '\0';
    if (!G.cfStringGetCString(oid, buf, (CFIndex_)sizeof(buf), 0x08000100u /* kCFStringEncodingUTF8 */))
        return false;
    return policy_oid_cstr_is_ssl(buf);
}

static bool trust_has_ssl_policy(SecTrustRef_ trust) {
    if (!trust || !G.cfGetTypeID || !G.trustGetTypeID || !G.cfArrayGetTypeID ||
        !G.cfArrayGetCount || !G.cfArrayGetValueAtIndex)
        return false;
    if (G.cfGetTypeID(trust) != G.trustGetTypeID()) return false;
    CFArrayRef_ policies = *(const CFArrayRef_ *)((const uint8_t *)trust + SECTRUST_POLICIES_OFF);
    if (!policies || G.cfGetTypeID(policies) != G.cfArrayGetTypeID()) return false;
    CFIndex_ n = G.cfArrayGetCount(policies);
    for (CFIndex_ i = 0; i < n; i++) {
        if (policy_is_ssl(G.cfArrayGetValueAtIndex(policies, i))) return true;
    }
    return false;
}

OSStatus_ skeuse_SecTrustEvaluate(SecTrustRef_ trust, SecTrustResultType_ *result) {
    init_once();
    if (!G.origTrustEvaluate) return -50;
    OSStatus_ st = G.origTrustEvaluate(trust, result);
    if (st != 0 || !result || G.disabled || !trust) return st;
    if (*result != kSecTrustResultProceed_ && *result != kSecTrustResultUnspecified_) return st;
    if (!trust_has_ssl_policy(trust)) return st;
    if (!G.trustGetCertCount || !G.trustGetCertAtIndex || !G.certCopyData ||
        !G.dataGetBytePtr || !G.dataGetLength || !G.cfRelease) return st;

    CFIndex_ count = G.trustGetCertCount(trust);
    /* Inspect leaf + intermediates only (0 .. count - 2); exempt self-signed root anchor (count - 1). */
    for (CFIndex_ i = 0; i + 1 < count; i++) {
        SecCertificateRef_ cert = G.trustGetCertAtIndex(trust, i);
        if (!cert) continue;
        CFDataRef_ der = G.certCopyData(cert);
        if (!der) continue;
        const uint8_t *bytes = G.dataGetBytePtr(der);
        CFIndex_ len = G.dataGetLength(der);
        bool parse_err = false;
        bool is_sha1 = (bytes && len > 0) ? x509_der_is_sha1_sig(bytes, (size_t)len, &parse_err) : false;
        G.cfRelease(der);
        if (is_sha1) {
            *result = kSecTrustResultRecoverableTrustFailure_;
            return st;
        }
    }
    return st;
}

/* Standard dyld interpose table (active when built standalone with -DSKEUSE_SHA1_INTERPOSE). */
#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { const void *replacement; const void *replacee; } \
    _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_replacement, (const void *)(unsigned long)&_replacee \
    };

extern OSStatus_ SecTrustEvaluate(SecTrustRef_, SecTrustResultType_ *) __attribute__((weak_import));

#ifdef SKEUSE_SHA1_INTERPOSE
DYLD_INTERPOSE(skeuse_SecTrustEvaluate, SecTrustEvaluate)
#endif

#else /* SKEUSE_SHA1_SELFTEST */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>

static void build_fake_cert(uint8_t *out, size_t *out_len, const uint8_t *oid, size_t oid_len, size_t tbs_pad) {
    /* Build SEQUENCE { SEQUENCE { 0x05 0x00 ... }, SEQUENCE { OID <oid> }, BIT STRING { 0x00 } }
     * with optional large TBS (>128 B) to exercise multi-byte DER lengths (0x81 / 0x82). */
    size_t tbs_body_len = 2 + tbs_pad;
    size_t tbs_hdr_len = (tbs_body_len < 128) ? 2 : (tbs_body_len < 256 ? 3 : 4);
    size_t sigalg_total = 2 + 2 + oid_len;
    size_t sigval_total = 3;
    size_t cert_body_len = tbs_hdr_len + tbs_body_len + sigalg_total + sigval_total;
    size_t cert_hdr_len = (cert_body_len < 128) ? 2 : (cert_body_len < 256 ? 3 : 4);
    size_t p = 0;

    out[p++] = 0x30;
    if (cert_hdr_len == 2) { out[p++] = (uint8_t)cert_body_len; }
    else if (cert_hdr_len == 3) { out[p++] = 0x81; out[p++] = (uint8_t)cert_body_len; }
    else { out[p++] = 0x82; out[p++] = (uint8_t)(cert_body_len >> 8); out[p++] = (uint8_t)cert_body_len; }

    out[p++] = 0x30;
    if (tbs_hdr_len == 2) { out[p++] = (uint8_t)tbs_body_len; }
    else if (tbs_hdr_len == 3) { out[p++] = 0x81; out[p++] = (uint8_t)tbs_body_len; }
    else { out[p++] = 0x82; out[p++] = (uint8_t)(tbs_body_len >> 8); out[p++] = (uint8_t)tbs_body_len; }
    out[p++] = 0x05; out[p++] = 0x00;
    memset(out + p, 0xaa, tbs_pad); p += tbs_pad;

    out[p++] = 0x30; out[p++] = (uint8_t)(2 + oid_len);
    out[p++] = 0x06; out[p++] = (uint8_t)oid_len;
    memcpy(out + p, oid, oid_len); p += oid_len;

    out[p++] = 0x03; out[p++] = 0x01; out[p++] = 0x00;
    *out_len = p;
}

int main(void) {
    uint8_t buf[1024];
    size_t len = 0;
    bool err = false;

    const uint8_t sha1_rsa[]     = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x05};
    const uint8_t sha1_rsa_alt[] = {0x2b, 0x0e, 0x03, 0x02, 0x1d};
    const uint8_t sha1_ecdsa[]   = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x01};
    const uint8_t sha1_dsa[]     = {0x2a, 0x86, 0x48, 0xce, 0x38, 0x04, 0x03};
    const uint8_t sha256_rsa[]   = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
    const uint8_t sha256_ecdsa[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02};

    /* 1. All 4 SHA-1 OIDs (short + 2-byte 0x82 DER lengths) */
    build_fake_cert(buf, &len, sha1_rsa, sizeof(sha1_rsa), 0);
    assert(x509_der_is_sha1_sig(buf, len, &err) == true && !err);

    build_fake_cert(buf, &len, sha1_rsa_alt, sizeof(sha1_rsa_alt), 300);
    assert(x509_der_is_sha1_sig(buf, len, &err) == true && !err);

    build_fake_cert(buf, &len, sha1_ecdsa, sizeof(sha1_ecdsa), 150);
    assert(x509_der_is_sha1_sig(buf, len, &err) == true && !err);

    build_fake_cert(buf, &len, sha1_dsa, sizeof(sha1_dsa), 0);
    assert(x509_der_is_sha1_sig(buf, len, &err) == true && !err);

    /* 2. SHA-256 OIDs must NOT trigger SHA-1 rejection */
    build_fake_cert(buf, &len, sha256_rsa, sizeof(sha256_rsa), 300);
    assert(x509_der_is_sha1_sig(buf, len, &err) == false && !err);

    build_fake_cert(buf, &len, sha256_ecdsa, sizeof(sha256_ecdsa), 150);
    assert(x509_der_is_sha1_sig(buf, len, &err) == false && !err);

    /* 3. Exact SSL policy OID matching (no substring false positives) */
    assert(policy_oid_cstr_is_ssl("sslServer") == true);
    assert(policy_oid_cstr_is_ssl("sslClient") == true);
    assert(policy_oid_cstr_is_ssl("BasicX509") == false);
    assert(policy_oid_cstr_is_ssl("CodeSigning") == false);
    assert(policy_oid_cstr_is_ssl("sslServerExtra") == false);
    assert(policy_oid_cstr_is_ssl(NULL) == false);

    /* 4. Fuzz/truncation edge cases under ASan + UBSan (every prefix 0..len-1) */
    build_fake_cert(buf, &len, sha1_rsa, sizeof(sha1_rsa), 260);
    for (size_t pref = 0; pref < len; pref++) {
        uint8_t *copy = pref ? (uint8_t *)malloc(pref) : NULL;
        if (copy) memcpy(copy, buf, pref);
        (void)x509_der_is_sha1_sig(copy, pref, &err);
        free(copy);
    }
    /* Indefinite length, >4-byte length, integer overflow length */
    const uint8_t bad1[] = {0x30, 0x80, 0x00, 0x00};
    const uint8_t bad2[] = {0x30, 0x85, 0x01, 0x02, 0x03, 0x04, 0x05};
    const uint8_t bad3[] = {0x30, 0x84, 0xff, 0xff, 0xff, 0xff};
    assert(x509_der_is_sha1_sig(bad1, sizeof(bad1), &err) == false && err == true);
    assert(x509_der_is_sha1_sig(bad2, sizeof(bad2), &err) == false && err == true);
    assert(x509_der_is_sha1_sig(bad3, sizeof(bad3), &err) == false && err == true);

    printf("security_trust_sha1_ssl ASan/UBSan selftest: ALL CASES + %zu TRUNCATION PREFIXES PASSED!\n", len);
    return 0;
}

#endif
