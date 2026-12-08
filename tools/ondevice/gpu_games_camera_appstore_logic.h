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

/* gpu_games_camera_appstore_logic.h — Pure-C host-testable App Store URL, storefront,
 * bag-key, JS redirect, and bag-cert SHA-256 verification logic. */
#ifndef SKEUSE_APPSTORE_LOGIC_H
#define SKEUSE_APPSTORE_LOGIC_H

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t SKEUSE_BAG_CERT_CLEAN_SHA256[32] = {
    0xab, 0xb1, 0xce, 0x9e, 0xca, 0xc0, 0x1e, 0x2c, 0x17, 0x1b, 0x18, 0x97, 0x97, 0x8c, 0xdd, 0xa8,
    0x50, 0x11, 0xe3, 0xb1, 0x94, 0xf6, 0x82, 0x07, 0x03, 0x31, 0x5b, 0xe3, 0x0e, 0x2f, 0xe7, 0x72
};
static const uint8_t SKEUSE_BAG_CERT_MANGLED_SHA256[32] = {
    0xc5, 0xb5, 0x11, 0x10, 0xc9, 0x49, 0xbf, 0x24, 0x51, 0x9c, 0x1a, 0x81, 0x67, 0x7a, 0x79, 0x2e,
    0xe3, 0xaf, 0x71, 0x2d, 0x3f, 0x91, 0x3e, 0x06, 0xcc, 0xab, 0xb0, 0x96, 0x5b, 0x69, 0x1b, 0x29
};
#define SKEUSE_BAG_CERT_CLEAN_LEN   842u
#define SKEUSE_BAG_CERT_MANGLED_LEN 1263u

static inline const char *as_strcasestr(const char *hay, const char *needle) {
    if (!hay || !needle) return NULL;
    size_t nlen = strlen(needle);
    if (nlen == 0) return hay;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return p;
    }
    return NULL;
}

static inline int as_replace_first(const char *in, const char *from, const char *to,
                                   int ci, char *out, size_t out_cap) {
    if (!in || !from || !to || !out || out_cap == 0) return 0;
    const char *hit = ci ? as_strcasestr(in, from) : strstr(in, from);
    if (!hit) return 0;
    size_t pre = (size_t)(hit - in);
    size_t flen = strlen(from);
    size_t tlen = strlen(to);
    size_t post = strlen(hit + flen);
    if (pre + tlen + post + 1 > out_cap) return -1;
    memcpy(out, in, pre);
    memcpy(out + pre, to, tlen);
    memcpy(out + pre + tlen, hit + flen, post + 1);
    return 1;
}

/* Rule 1: dead bag hosts -> init.itunes.apple.com (only for /bag.xml or /WebObjects/MZInit.woa/) */
static inline int as_fix_bag_host(const char *url, char *out, size_t out_cap) {
    if (!url) return 0;
    if (!strstr(url, "/bag.xml") && !strstr(url, "/WebObjects/MZInit.woa/")) return 0;
    int r = as_replace_first(url, "://ax.init.itunes.apple.com/", "://init.itunes.apple.com/", 1, out, out_cap);
    if (r != 0) return r;
    return as_replace_first(url, "://phobos.apple.com/", "://init.itunes.apple.com/", 1, out, out_cap);
}

/* Rule 2: bag keys (authenticateAccount trailing '/', p2-panda-search MZStore -> MZSearch) */
static inline int as_fix_bag_value(const char *key, const char *val, char *out, size_t out_cap) {
    if (!key || !val || !out || out_cap == 0) return 0;
    if (strcmp(key, "authenticateAccount") == 0) {
        size_t n = strlen(val);
        if (n > 0 && val[n - 1] != '/') {
            if (n + 2 > out_cap) return -1;
            memcpy(out, val, n);
            out[n] = '/';
            out[n + 1] = '\0';
            return 1;
        }
        return 0;
    }
    if (strcmp(key, "p2-panda-search") == 0) {
        return as_replace_first(val, "/MZStore.woa/wa/search", "/MZSearch.woa/wa/search", 0, out, out_cap);
    }
    return 0;
}

/* Rule 3: storefront ",22" -> ",16" as whole token; optional signed-out fallback */
static inline int as_fix_storefront(const char *sf, const char *bag_sf_id, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return -1;
    if (!sf || sf[0] == '\0') {
        const char *base = (bag_sf_id && bag_sf_id[0] != '\0') ? bag_sf_id : "143441-1";
        size_t blen = strlen(base);
        if (blen + 4 > out_cap) return -1;
        memcpy(out, base, blen);
        memcpy(out + blen, ",16", 4);
        return 1;
    }
    const char *p = strstr(sf, ",22");
    while (p) {
        char next = p[3];
        if (!(next >= '0' && next <= '9')) {
            size_t pre = (size_t)(p - sf);
            size_t post = strlen(p + 3);
            if (pre + 3 + post + 1 > out_cap) return -1;
            memcpy(out, sf, pre);
            memcpy(out + pre, ",16", 3);
            memcpy(out + pre + 3, p + 3, post + 1);
            return 1;
        }
        p = strstr(p + 3, ",22");
    }
    return 0;
}

/* Rule 7: storefront JS redirect (dv6->dv7, k6->k7), excluding search.itunes.apple.com */
static inline int as_rewrite_storefront_js(const char *url, char *out, size_t out_cap) {
    if (!url) return 0;
    if (as_strcasestr(url, "://search.itunes.apple.com/")) return 0;
    int r = as_replace_first(url, "dv6-storefront-p6bootstrap.js", "dv7-storefront-p7bootstrap.js", 0, out, out_cap);
    if (r != 0) return r;
    return as_replace_first(url, "k6-storefront-p6bootstrap.js", "k7-storefront-p7bootstrap.js", 0, out, out_cap);
}

/* Rule 8: pinned bag-cert match check */
static inline int as_match_pinned_bag_cert(size_t cert_len, const uint8_t sha256[32]) {
    if (!sha256) return 0;
    if (cert_len == SKEUSE_BAG_CERT_CLEAN_LEN) {
        return memcmp(sha256, SKEUSE_BAG_CERT_CLEAN_SHA256, 32) == 0 ? 1 : 0;
    }
    if (cert_len == SKEUSE_BAG_CERT_MANGLED_LEN) {
        return memcmp(sha256, SKEUSE_BAG_CERT_MANGLED_SHA256, 32) == 0 ? 1 : 0;
    }
    return 0;
}

#endif /* SKEUSE_APPSTORE_LOGIC_H */
