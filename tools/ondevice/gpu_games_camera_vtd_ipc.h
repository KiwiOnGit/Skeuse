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

/* gpu_games_camera_vtd_ipc.h — Shared wire protocol between 32-bit armv7s H264H2
 * VideoToolbox plugins and 64-bit arm64 gpu_games_camera_vtd (AppleAVEH8 / AppleD5500). */
#ifndef SKEUSE_VTD_IPC_H
#define SKEUSE_VTD_IPC_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#define SKEUSE_VTD_SOCK_PATH    "/private/var/mobile/Library/Caches/skeuse_vtd.sock"
#define SKEUSE_VTD_OFF_PATH     "/private/var/tmp/skeuse_no_hwenc"

#define SKEUSE_VTD_MAGIC_REQ    0x51445456u /* 'VTDQ' */
#define SKEUSE_VTD_MAGIC_RSP    0x52445456u /* 'VTDR' */
#define SKEUSE_VTD_MAX_PAYLOAD  (4u << 20)  /* 4 MiB max compressed frame */
#define SKEUSE_VTD_MAX_AVCC     4096u
#define SKEUSE_VTD_MAX_DIM      4096u

enum {
    VTD_CMD_PING             = 0u,
    VTD_CMD_DEC_CREATE       = 1u,
    VTD_CMD_DEC_FRAME        = 2u,
    VTD_CMD_DEC_RELEASE_SURF = 3u,
    VTD_CMD_DEC_DESTROY      = 4u,
    VTD_CMD_ENC_CREATE       = 5u,
    VTD_CMD_ENC_FRAME        = 6u,
    VTD_CMD_ENC_DESTROY      = 7u,
};

typedef struct {
    uint32_t magic;
    uint32_t cmd;
    uint32_t session_id;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t payload_len;
} VtdReqHdr;

typedef struct {
    uint32_t magic;
    int32_t  status;
    uint32_t session_id;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t payload_len;
} VtdRspHdr;

static inline uint32_t vtd_pack_dims(uint32_t w, uint32_t h) {
    return ((w & 0xffffu) << 16) | (h & 0xffffu);
}

static inline void vtd_unpack_dims(uint32_t packed, uint32_t *w, uint32_t *h) {
    if (w) *w = (packed >> 16) & 0xffffu;
    if (h) *h = packed & 0xffffu;
}

static inline int vtd_validate_req_hdr(const VtdReqHdr *h) {
    if (!h) return -1;
    if (h->magic != SKEUSE_VTD_MAGIC_REQ) return -1;
    if (h->cmd > VTD_CMD_ENC_DESTROY) return -1;
    if (h->payload_len > SKEUSE_VTD_MAX_PAYLOAD) return -1;
    if (h->cmd == VTD_CMD_DEC_CREATE) {
        if (h->arg0 == 0u || h->arg0 > SKEUSE_VTD_MAX_DIM ||
            h->arg1 == 0u || h->arg1 > SKEUSE_VTD_MAX_DIM) return -1;
        if (h->payload_len < 7u || h->payload_len > SKEUSE_VTD_MAX_AVCC) return -1;
    } else if (h->cmd == VTD_CMD_ENC_CREATE) {
        uint32_t w = 0, ht = 0;
        vtd_unpack_dims(h->arg0, &w, &ht);
        if (w < 16u || w > SKEUSE_VTD_MAX_DIM || ht < 16u || ht > SKEUSE_VTD_MAX_DIM) return -1;
        if (h->payload_len != 0u) return -1;
    } else if (h->cmd == VTD_CMD_ENC_FRAME) {
        if (h->session_id == 0u || h->arg0 == 0u || h->payload_len != 0u) return -1;
    } else if (h->cmd == VTD_CMD_DEC_FRAME) {
        if (h->session_id == 0u || h->payload_len < 5u) return -1;
    }
    return 0;
}

static inline int vtd_validate_rsp_hdr(const VtdRspHdr *h) {
    if (!h) return -1;
    if (h->magic != SKEUSE_VTD_MAGIC_RSP) return -1;
    if (h->payload_len > SKEUSE_VTD_MAX_PAYLOAD) return -1;
    return 0;
}

/* Validate basic ISO 14496-15 avcC atom structure (returns 0 if valid, -1 otherwise). */
static inline int vtd_validate_avcc(const uint8_t *buf, size_t len,
                                    uint16_t *sps_len_out, uint16_t *pps_len_out) {
    if (!buf || len < 11u) return -1;
    if (buf[0] != 1u) return -1; /* configurationVersion == 1 */
    uint8_t num_sps = buf[5] & 0x1fu;
    if (num_sps == 0u) return -1;
    size_t pos = 6u;
    uint16_t first_sps = 0;
    for (uint8_t i = 0; i < num_sps; i++) {
        if (pos + 2u > len) return -1;
        uint16_t slen = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1u]);
        pos += 2u;
        if (slen == 0u || pos + slen > len) return -1;
        if (i == 0) first_sps = slen;
        pos += slen;
    }
    if (pos + 1u > len) return -1;
    uint8_t num_pps = buf[pos++];
    if (num_pps == 0u) return -1;
    uint16_t first_pps = 0;
    for (uint8_t i = 0; i < num_pps; i++) {
        if (pos + 2u > len) return -1;
        uint16_t plen = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1u]);
        pos += 2u;
        if (plen == 0u || pos + plen > len) return -1;
        if (i == 0) first_pps = plen;
        pos += plen;
    }
    if (sps_len_out) *sps_len_out = first_sps;
    if (pps_len_out) *pps_len_out = first_pps;
    return 0;
}

static inline int vtd_read_full(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    while (n > 0u) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += (size_t)r;
        n -= (size_t)r;
    }
    return 0;
}

static inline int vtd_write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    while (n > 0u) {
        ssize_t r = write(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += (size_t)r;
        n -= (size_t)r;
    }
    return 0;
}

#endif /* SKEUSE_VTD_IPC_H */
