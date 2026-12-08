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

/* cellular_qmi.c — Pure C QMI QMUX wire codec & 5-service parsers (CTL, DMS, NAS, WDS, UIM).
 * All multi-byte reads/writes use explicit little-endian byte operations (no unaligned casts), */

#include "cellular_qmi.h"

#include <stdio.h>
#include <string.h>

/* =========================================================================
 * Internal Helpers
 * ========================================================================= */

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int16_t rd_le16s(const uint8_t *p) {
    uint16_t u = rd_le16(p);
    int16_t s;
    memcpy(&s, &u, sizeof s);
    return s;
}

static int8_t rd_i8(uint8_t b) {
    int8_t s;
    memcpy(&s, &b, sizeof s);
    return s;
}

static void wr_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void copy_printable_ascii(char *dst, size_t dst_cap, const uint8_t *src, size_t len) {
    if (!dst || dst_cap == 0) return;
    size_t j = 0;
    for (size_t i = 0; i < len && j + 1u < dst_cap; i++) {
        uint8_t c = src[i];
        if (c == 0) break;
        if (c >= 0x20u && c < 0x7fu) {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

/* =========================================================================
 * Low-level QMUX & TLV Codec
 * ========================================================================= */

int qmi_frame_encode(uint8_t *out, size_t out_cap,
                     uint8_t svc, uint8_t cid, uint8_t msg_flags,
                     uint16_t tx_id, uint16_t msg_id,
                     const uint8_t *tlv, uint16_t tlv_len) {
    if (!out) return -1;
    if (tlv_len > 0 && !tlv) return -1;

    size_t hdr_len = (svc == QMI_SVC_CTL) ? QMI_CTL_HDR_LEN : QMI_SVC_HDR_LEN;
    size_t total = hdr_len + (size_t)tlv_len;
    if (total > out_cap || total - 1u > 0xffffu) return -1;

    out[0] = QMI_QMUX_IF_TYPE;
    wr_le16(out + 1, (uint16_t)(total - 1u));
    out[3] = 0x00u; /* control point -> service */
    out[4] = svc;
    out[5] = cid;

    if (svc == QMI_SVC_CTL) {
        out[6] = msg_flags;
        out[7] = (uint8_t)(tx_id & 0xffu);
        wr_le16(out + 8, msg_id);
        wr_le16(out + 10, tlv_len);
    } else {
        out[6] = msg_flags;
        wr_le16(out + 7, tx_id);
        wr_le16(out + 9, msg_id);
        wr_le16(out + 11, tlv_len);
    }

    if (tlv_len > 0) {
        memcpy(out + hdr_len, tlv, tlv_len);
    }
    return (int)total;
}

int qmi_frame_decode(const uint8_t *buf, size_t len, qmi_frame_t *frame) {
    if (!buf || !frame || len < QMI_CTL_HDR_LEN) return -1;
    if (buf[0] != QMI_QMUX_IF_TYPE) return -1;

    uint16_t qmux_len = rd_le16(buf + 1);
    size_t expected_total = (size_t)qmux_len + 1u;
    if (expected_total > len || expected_total < QMI_CTL_HDR_LEN) return -1;

    uint8_t svc = buf[4];
    size_t hdr_len = (svc == QMI_SVC_CTL) ? QMI_CTL_HDR_LEN : QMI_SVC_HDR_LEN;
    if (expected_total < hdr_len) return -1;

    uint16_t tlv_len;
    uint16_t tx_id;
    uint16_t msg_id;
    if (svc == QMI_SVC_CTL) {
        tx_id   = buf[7];
        msg_id  = rd_le16(buf + 8);
        tlv_len = rd_le16(buf + 10);
    } else {
        tx_id   = rd_le16(buf + 7);
        msg_id  = rd_le16(buf + 9);
        tlv_len = rd_le16(buf + 11);
    }

    if (hdr_len + (size_t)tlv_len > expected_total) return -1;

    frame->ctl_flags = buf[3];
    frame->svc       = svc;
    frame->cid       = buf[5];
    frame->msg_flags = buf[6];
    frame->tx_id     = tx_id;
    frame->msg_id    = msg_id;
    frame->tlv       = (tlv_len > 0) ? (buf + hdr_len) : NULL;
    frame->tlv_len   = tlv_len;
    return 0;
}

bool qmi_frame_is_response(const qmi_frame_t *f) {
    if (!f) return false;
    if (f->svc == QMI_SVC_CTL) return (f->msg_flags & QMI_CTL_FLAG_RSP) != 0;
    return (f->msg_flags & QMI_SVC_FLAG_RSP) != 0;
}

bool qmi_frame_is_indication(const qmi_frame_t *f) {
    if (!f) return false;
    if (f->svc == QMI_SVC_CTL) return (f->msg_flags & QMI_CTL_FLAG_IND) != 0;
    return (f->msg_flags & QMI_SVC_FLAG_IND) != 0;
}

int qmi_tlv_append(uint8_t *buf, size_t cap, size_t *off,
                   uint8_t tag, const void *val, uint16_t len) {
    if (!buf || !off) return -1;
    if (len > 0 && !val) return -1;
    if (*off > cap || (cap - *off) < (size_t)3u + (size_t)len) return -1;

    buf[*off] = tag;
    wr_le16(buf + *off + 1, len);
    if (len > 0) {
        memcpy(buf + *off + 3, val, len);
    }
    *off += (size_t)3u + (size_t)len;
    return 0;
}

int qmi_tlv_append_u8(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint8_t v) {
    return qmi_tlv_append(buf, cap, off, tag, &v, 1u);
}

int qmi_tlv_append_u16(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint16_t v) {
    uint8_t b[2];
    wr_le16(b, v);
    return qmi_tlv_append(buf, cap, off, tag, b, 2u);
}

int qmi_tlv_append_u32(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint32_t v) {
    uint8_t b[4];
    wr_le32(b, v);
    return qmi_tlv_append(buf, cap, off, tag, b, 4u);
}

const uint8_t *qmi_tlv_find(const uint8_t *buf, size_t len, uint8_t tag, uint16_t *out_len) {
    if (!buf || len == 0) return NULL;
    size_t off = 0;
    while (len - off >= 3u) {
        uint8_t t = buf[off];
        uint16_t l = rd_le16(buf + off + 1);
        off += 3u;
        if ((size_t)l > len - off) break;
        if (t == tag) {
            if (out_len) *out_len = l;
            return buf + off;
        }
        off += (size_t)l;
    }
    return NULL;
}

int qmi_parse_result(const uint8_t *tlv, size_t tlv_len, qmi_result_t *out_res) {
    uint16_t rlen = 0;
    const uint8_t *r = qmi_tlv_find(tlv, tlv_len, QMI_TLV_RESULT_CODE, &rlen);
    if (!r || rlen < 4u) return -1;
    uint16_t res = rd_le16(r);
    uint16_t err = rd_le16(r + 2);
    if (out_res) {
        out_res->result = res;
        out_res->error_code = err;
    }
    return (res == 0u) ? 0 : -1;
}

/* =========================================================================
 * 1. CTL Service (0x00)
 * ========================================================================= */

int qmi_ctl_build_get_client_id(uint8_t *tlv, size_t cap, uint8_t svc_type) {
    size_t off = 0;
    if (qmi_tlv_append_u8(tlv, cap, &off, 0x01u, svc_type) != 0) return -1;
    return (int)off;
}

int qmi_ctl_build_release_client_id(uint8_t *tlv, size_t cap, uint8_t svc_type, uint8_t cid) {
    size_t off = 0;
    uint8_t v[2] = { svc_type, cid };
    if (qmi_tlv_append(tlv, cap, &off, 0x01u, v, 2u) != 0) return -1;
    return (int)off;
}

int qmi_ctl_parse_get_client_id(const uint8_t *tlv, size_t len, uint8_t expected_svc, uint8_t *out_cid) {
    if (!out_cid) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t alen = 0;
    const uint8_t *a = qmi_tlv_find(tlv, len, 0x01u, &alen);
    if (!a || alen < 2u || a[0] != expected_svc || a[1] == 0u) return -1;
    *out_cid = a[1];
    return 0;
}

int qmi_ctl_parse_version_info(const uint8_t *tlv, size_t len, qmi_ctl_version_info_t *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t slen = 0;
    const uint8_t *s = qmi_tlv_find(tlv, len, 0x01u, &slen);
    if (!s || slen < 1u) return -1;

    uint8_t count = s[0];
    size_t pos = 1u;
    for (uint8_t i = 0; i < count && (size_t)slen - pos >= 5u; i++) {
        if (out->count < QMI_MAX_SERVICES) {
            out->entries[out->count].svc_type = s[pos];
            out->entries[out->count].major    = rd_le16(s + pos + 1);
            out->entries[out->count].minor    = rd_le16(s + pos + 3);
            out->count++;
        }
        pos += 5u;
    }
    return 0;
}

bool qmi_ctl_has_service(const qmi_ctl_version_info_t *v, uint8_t svc_type) {
    if (!v) return false;
    for (size_t i = 0; i < v->count && i < QMI_MAX_SERVICES; i++) {
        if (v->entries[i].svc_type == svc_type) return true;
    }
    return false;
}

/* =========================================================================
 * 2. DMS Service (0x02)
 * ========================================================================= */

int qmi_dms_build_set_op_mode(uint8_t *tlv, size_t cap, uint8_t op_mode) {
    size_t off = 0;
    if (qmi_tlv_append_u8(tlv, cap, &off, 0x01u, op_mode) != 0) return -1;
    return (int)off;
}

int qmi_dms_parse_serial_numbers(const uint8_t *tlv, size_t len, qmi_dms_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t tlen = 0;
    const uint8_t *v;
    v = qmi_tlv_find(tlv, len, 0x10u, &tlen);
    if (v) copy_printable_ascii(out->esn, sizeof out->esn, v, tlen);
    v = qmi_tlv_find(tlv, len, 0x11u, &tlen);
    if (v) copy_printable_ascii(out->imei, sizeof out->imei, v, tlen);
    v = qmi_tlv_find(tlv, len, 0x12u, &tlen);
    if (v) copy_printable_ascii(out->meid, sizeof out->meid, v, tlen);
    v = qmi_tlv_find(tlv, len, 0x13u, &tlen);
    if (v) copy_printable_ascii(out->imei_svn, sizeof out->imei_svn, v, tlen);
    return 0;
}

int qmi_dms_parse_rev_id(const uint8_t *tlv, size_t len, qmi_dms_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v) return -1;
    copy_printable_ascii(out->rev_id, sizeof out->rev_id, v, tlen);
    return 0;
}

int qmi_dms_parse_mfr(const uint8_t *tlv, size_t len, qmi_dms_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v) return -1;
    copy_printable_ascii(out->mfr, sizeof out->mfr, v, tlen);
    return 0;
}

int qmi_dms_parse_model(const uint8_t *tlv, size_t len, qmi_dms_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v) return -1;
    copy_printable_ascii(out->model, sizeof out->model, v, tlen);
    return 0;
}

int qmi_dms_parse_op_mode(const uint8_t *tlv, size_t len, qmi_dms_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v || tlen < 1u) return -1;
    out->op_mode = v[0];
    out->has_op_mode = true;
    return 0;
}

/* =========================================================================
 * 3. NAS Service (0x03)
 * ========================================================================= */

int qmi_nas_build_set_sys_sel_pref(uint8_t *tlv, size_t cap, uint16_t mode_pref, bool permanent) {
    size_t off = 0;
    if (qmi_tlv_append_u16(tlv, cap, &off, 0x11u, mode_pref) != 0) return -1;
    if (qmi_tlv_append_u8(tlv, cap, &off, 0x17u, permanent ? 0x01u : 0x00u) != 0) return -1;
    return (int)off;
}

int qmi_nas_build_get_signal_strength(uint8_t *tlv, size_t cap, uint16_t req_mask) {
    size_t off = 0;
    if (qmi_tlv_append_u16(tlv, cap, &off, 0x10u, req_mask) != 0) return -1;
    return (int)off;
}

int qmi_nas_parse_serving_system(const uint8_t *tlv, size_t len, bool is_ind, qmi_nas_serving_sys_t *out) {
    if (!out) return -1;
    if (!is_ind && qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t tlen = 0;
    const uint8_t *ss = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!ss || tlen < 5u) return -1;

    memset(out, 0, sizeof *out);
    out->reg_state    = ss[0];
    out->cs_attach    = ss[1];
    out->ps_attach    = ss[2];
    out->selected_net = ss[3];

    uint8_t rat_cnt = ss[4];
    out->rat = QMI_NAS_RAT_NONE;
    for (uint8_t i = 0; i < rat_cnt && (size_t)5u + i < tlen; i++) {
        uint8_t r = ss[5u + i];
        /* Prefer LTE if multiple RATs listed */
        if (out->rat == QMI_NAS_RAT_NONE || r == QMI_NAS_RAT_LTE) {
            out->rat = r;
        }
    }

    const uint8_t *roam = qmi_tlv_find(tlv, len, 0x10u, &tlen);
    if (roam && tlen >= 1u) {
        out->roaming = roam[0];
        out->has_roaming = true;
    }

    const uint8_t *plmn = qmi_tlv_find(tlv, len, 0x12u, &tlen);
    if (plmn && tlen >= 5u) {
        out->mcc = rd_le16(plmn);
        out->mnc = rd_le16(plmn + 2);
        uint8_t dlen = plmn[4];
        size_t avail = (size_t)tlen - 5u;
        size_t n = ((size_t)dlen < avail) ? (size_t)dlen : avail;
        copy_printable_ascii(out->operator_name, sizeof out->operator_name, plmn + 5, n);
        out->has_plmn = true;
    }

    const uint8_t *pcs = qmi_tlv_find(tlv, len, 0x1Au, &tlen);
    if (pcs && tlen >= 5u) {
        out->mnc_is_3digit = (pcs[4] != 0u);
    }

    return 0;
}

uint8_t qmi_nas_compute_bars(const qmi_nas_sig_info_t *sig) {
    if (!sig) return 0;
    if (sig->has_rsrp) {
        if (sig->rsrp_dbm >= -85)  return 5;
        if (sig->rsrp_dbm >= -95)  return 4;
        if (sig->rsrp_dbm >= -105) return 3;
        if (sig->rsrp_dbm >= -115) return 2;
        if (sig->rsrp_dbm >= -125) return 1;
        return 0;
    }
    if (sig->has_rssi) {
        if (sig->rssi_dbm >= -75)  return 5;
        if (sig->rssi_dbm >= -85)  return 4;
        if (sig->rssi_dbm >= -95)  return 3;
        if (sig->rssi_dbm >= -105) return 2;
        if (sig->rssi_dbm >= -113) return 1;
        return 0;
    }
    return 0;
}

int qmi_nas_parse_sig_info(const uint8_t *tlv, size_t len, bool is_ind, qmi_nas_sig_info_t *out) {
    if (!out) return -1;
    if (!is_ind && qmi_parse_result(tlv, len, NULL) != 0) return -1;

    memset(out, 0, sizeof *out);
    uint16_t tlen = 0;
    const uint8_t *v;
    bool got_any = false;

    /* TLV 0x14: LTE Signal Strength {i8 rssi, i8 rsrq, i16 rsrp, i16 snr} */
    v = qmi_tlv_find(tlv, len, 0x14u, &tlen);
    if (v && tlen >= 6u) {
        out->rat      = QMI_NAS_RAT_LTE;
        out->rssi_dbm = rd_i8(v[0]);
        out->has_rssi = true;
        out->rsrq_db  = rd_i8(v[1]);
        out->has_rsrq = true;
        out->rsrp_dbm = rd_le16s(v + 2);
        out->has_rsrp = true;
        out->snr_01db = rd_le16s(v + 4);
        out->has_snr  = true;
        got_any = true;
    } else if ((v = qmi_tlv_find(tlv, len, 0x13u, &tlen)) != NULL && tlen >= 3u) {
        /* TLV 0x13: WCDMA/UMTS {i8 rssi, i16 ecio} */
        out->rat       = QMI_NAS_RAT_UMTS;
        out->rssi_dbm  = rd_i8(v[0]);
        out->has_rssi  = true;
        out->ecio_05db = rd_le16s(v + 1);
        out->has_ecio  = true;
        got_any = true;
    } else if ((v = qmi_tlv_find(tlv, len, 0x11u, &tlen)) != NULL && tlen >= 1u) {
        /* TLV 0x11: GSM {i8 rssi} */
        out->rat      = QMI_NAS_RAT_GSM;
        out->rssi_dbm = rd_i8(v[0]);
        out->has_rssi = true;
        got_any = true;
    }

    if (!got_any) return -1;
    out->bars = qmi_nas_compute_bars(out);
    return 0;
}

int qmi_nas_parse_signal_strength(const uint8_t *tlv, size_t len, qmi_nas_sig_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    memset(out, 0, sizeof *out);
    uint16_t tlen = 0;
    const uint8_t *v;

    v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v || tlen < 2u) return -1;
    out->rssi_dbm = rd_i8(v[0]);
    out->has_rssi = true;
    out->rat      = v[1];

    v = qmi_tlv_find(tlv, len, 0x14u, &tlen);
    if (v && tlen >= 2u) {
        out->rsrq_db  = rd_i8(v[0]);
        out->has_rsrq = true;
    }
    v = qmi_tlv_find(tlv, len, 0x17u, &tlen);
    if (v && tlen >= 2u) {
        out->snr_01db = rd_le16s(v);
        out->has_snr  = true;
    }
    v = qmi_tlv_find(tlv, len, 0x18u, &tlen);
    if (v && tlen >= 2u) {
        out->rsrp_dbm = rd_le16s(v);
        out->has_rsrp = true;
    }

    out->bars = qmi_nas_compute_bars(out);
    return 0;
}

const char *qmi_nas_rat_name(uint8_t rat) {
    switch (rat) {
        case QMI_NAS_RAT_NONE:      return "NONE";
        case QMI_NAS_RAT_CDMA_1X:   return "CDMA_1X";
        case QMI_NAS_RAT_CDMA_EVDO: return "EVDO";
        case QMI_NAS_RAT_GSM:       return "GSM";
        case QMI_NAS_RAT_UMTS:      return "UMTS";
        case QMI_NAS_RAT_LTE:       return "LTE";
        default:                    return "UNKNOWN";
    }
}

const char *qmi_nas_reg_state_name(uint8_t reg_state) {
    switch (reg_state) {
        case QMI_NAS_REG_NOT_REGISTERED: return "NOT_REGISTERED";
        case QMI_NAS_REG_REGISTERED:     return "REGISTERED";
        case QMI_NAS_REG_SEARCHING:      return "SEARCHING";
        case QMI_NAS_REG_DENIED:         return "DENIED";
        default:                         return "UNKNOWN";
    }
}

/* =========================================================================
 * 4. WDS Service (0x01)
 * ========================================================================= */

int qmi_wds_build_start_network(uint8_t *tlv, size_t cap, const char *apn, uint8_t ip_family) {
    size_t off = 0;
    if (apn && apn[0] != '\0') {
        size_t alen = strlen(apn);
        if (alen > 100u) return -1;
        if (qmi_tlv_append(tlv, cap, &off, 0x14u, apn, (uint16_t)alen) != 0) return -1;
    }
    if (ip_family != QMI_WDS_IP_FAMILY_UNSPEC) {
        if (qmi_tlv_append_u8(tlv, cap, &off, 0x19u, ip_family) != 0) return -1;
    }
    return (int)off;
}

int qmi_wds_build_stop_network(uint8_t *tlv, size_t cap, uint32_t pkt_handle) {
    size_t off = 0;
    if (qmi_tlv_append_u32(tlv, cap, &off, 0x01u, pkt_handle) != 0) return -1;
    return (int)off;
}

int qmi_wds_build_get_current_settings(uint8_t *tlv, size_t cap, uint32_t req_mask) {
    size_t off = 0;
    if (qmi_tlv_append_u32(tlv, cap, &off, 0x10u, req_mask) != 0) return -1;
    return (int)off;
}

int qmi_wds_build_bind_mux_port(uint8_t *tlv, size_t cap, uint32_t ep_type, uint32_t iface_num, uint8_t mux_id) {
    size_t off = 0;
    uint8_t ep[8];
    wr_le32(ep, ep_type);
    wr_le32(ep + 4, iface_num);
    if (qmi_tlv_append(tlv, cap, &off, 0x10u, ep, 8u) != 0) return -1;
    if (qmi_tlv_append_u8(tlv, cap, &off, 0x11u, mux_id) != 0) return -1;
    if (qmi_tlv_append_u32(tlv, cap, &off, 0x13u, 1u) != 0) return -1; /* tethered client */
    return (int)off;
}

int qmi_wds_parse_start_network(const uint8_t *tlv, size_t len, qmi_wds_info_t *out) {
    if (!out) return -1;
    qmi_result_t res = {0, 0};
    int rc = qmi_parse_result(tlv, len, &res);

    uint16_t tlen = 0;
    const uint8_t *v;
    if (rc != 0) {
        v = qmi_tlv_find(tlv, len, 0x10u, &tlen);
        if (v && tlen >= 2u) out->call_end_reason = rd_le16(v);
        v = qmi_tlv_find(tlv, len, 0x11u, &tlen);
        if (v && tlen >= 4u) {
            out->verbose_end_type   = rd_le16(v);
            out->verbose_end_reason = rd_le16(v + 2);
        }
        return -1;
    }

    v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v || tlen < 4u) return -1;
    out->pkt_handle  = rd_le32(v);
    out->has_handle  = true;
    out->conn_status = QMI_WDS_CONN_CONNECTED;
    return 0;
}

int qmi_wds_parse_pkt_srvc_status(const uint8_t *tlv, size_t len, bool is_ind, qmi_wds_info_t *out) {
    if (!out) return -1;
    if (!is_ind && qmi_parse_result(tlv, len, NULL) != 0) return -1;
    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x01u, &tlen);
    if (!v || tlen < 1u) return -1;
    out->conn_status = v[0];
    return 0;
}

int qmi_wds_parse_current_settings(const uint8_t *tlv, size_t len, qmi_wds_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t tlen = 0;
    const uint8_t *v;

    v = qmi_tlv_find(tlv, len, 0x1Eu, &tlen);
    if (v && tlen >= 4u) {
        out->ipv4_addr = rd_le32(v);
        out->has_ipv4 = true;
    }
    v = qmi_tlv_find(tlv, len, 0x21u, &tlen);
    if (v && tlen >= 4u) out->ipv4_mask = rd_le32(v);
    v = qmi_tlv_find(tlv, len, 0x20u, &tlen);
    if (v && tlen >= 4u) out->ipv4_gw = rd_le32(v);
    v = qmi_tlv_find(tlv, len, 0x15u, &tlen);
    if (v && tlen >= 4u) out->ipv4_dns1 = rd_le32(v);
    v = qmi_tlv_find(tlv, len, 0x16u, &tlen);
    if (v && tlen >= 4u) out->ipv4_dns2 = rd_le32(v);

    v = qmi_tlv_find(tlv, len, 0x25u, &tlen);
    if (v && tlen >= 17u) {
        memcpy(out->ipv6_addr, v, 16u);
        out->ipv6_prefix_len = v[16];
        out->has_ipv6 = true;
    }
    v = qmi_tlv_find(tlv, len, 0x29u, &tlen);
    if (v && tlen >= 4u) {
        out->mtu = rd_le32(v);
        out->has_mtu = true;
    }
    v = qmi_tlv_find(tlv, len, 0x2Bu, &tlen);
    if (v && tlen >= 1u) {
        out->ip_family = v[0];
    }
    return 0;
}

void qmi_format_ipv4(uint32_t host_ip, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    snprintf(buf, cap, "%u.%u.%u.%u",
             (unsigned)((host_ip >> 24) & 0xffu),
             (unsigned)((host_ip >> 16) & 0xffu),
             (unsigned)((host_ip >> 8) & 0xffu),
             (unsigned)(host_ip & 0xffu));
}

/* =========================================================================
 * 5. UIM Service (0x0B)
 * ========================================================================= */

int qmi_uim_build_read_transparent(uint8_t *tlv, size_t cap, uint16_t file_id,
                                   const uint8_t *path, uint8_t path_len) {
    if (path_len > 16u || (path_len > 0 && !path)) return -1;
    size_t off = 0;

    /* TLV 0x01: Session Info {session_type=0 (Primary GW), aid_len=0} */
    uint8_t sess[2] = { 0x00u, 0x00u };
    if (qmi_tlv_append(tlv, cap, &off, 0x01u, sess, 2u) != 0) return -1;

    /* TLV 0x02: File ID {u16_le file_id, u8 path_len, u8 path[]} */
    uint8_t fid[19];
    wr_le16(fid, file_id);
    fid[2] = path_len;
    if (path_len > 0) memcpy(fid + 3, path, path_len);
    if (qmi_tlv_append(tlv, cap, &off, 0x02u, fid, (uint16_t)(3u + path_len)) != 0) return -1;

    /* TLV 0x03: Read Info {u16_le offset=0, u16_le length=0 (all)} */
    uint8_t rinfo[4] = { 0, 0, 0, 0 };
    if (qmi_tlv_append(tlv, cap, &off, 0x03u, rinfo, 4u) != 0) return -1;

    return (int)off;
}

int qmi_uim_build_verify_pin(uint8_t *tlv, size_t cap, uint8_t pin_id, const char *pin) {
    if (!pin) return -1;
    size_t plen = strlen(pin);
    if (plen < 4u || plen > 16u) return -1;

    size_t off = 0;
    uint8_t sess[2] = { 0x00u, 0x00u };
    if (qmi_tlv_append(tlv, cap, &off, 0x01u, sess, 2u) != 0) return -1;

    uint8_t pbuf[18];
    pbuf[0] = pin_id;
    pbuf[1] = (uint8_t)plen;
    memcpy(pbuf + 2, pin, plen);
    if (qmi_tlv_append(tlv, cap, &off, 0x02u, pbuf, (uint16_t)(2u + plen)) != 0) return -1;

    return (int)off;
}

int qmi_uim_parse_card_status(const uint8_t *tlv, size_t len, qmi_uim_info_t *out) {
    if (!out) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t tlen = 0;
    const uint8_t *cs = qmi_tlv_find(tlv, len, 0x10u, &tlen);
    if (!cs || tlen < 9u) return -1;

    /* Preserve previously read ICCID/IMSI if caller is refreshing status */
    out->card_state   = QMI_UIM_CARD_ABSENT;
    out->app_type     = QMI_UIM_APP_TYPE_UNKNOWN;
    out->app_state    = QMI_UIM_APP_UNKNOWN;
    out->pin1_state   = 0;
    out->pin1_retries = 0;
    out->puk1_retries = 0;
    out->sim_present  = false;
    out->sim_ready    = false;
    out->pin_required = false;
    out->puk_required = false;

    uint16_t gw_pri_idx = rd_le16(cs); /* low byte=card_idx, high byte=app_idx (0xFFFF if none) */
    uint8_t num_cards = cs[8];
    size_t pos = 9u;

    uint8_t target_card = (gw_pri_idx == 0xffffu) ? 0u : (uint8_t)(gw_pri_idx & 0xffu);
    uint8_t target_app  = (gw_pri_idx == 0xffffu) ? 0u : (uint8_t)((gw_pri_idx >> 8) & 0xffu);

    for (uint8_t c = 0; c < num_cards; c++) {
        if ((size_t)tlen - pos < 6u) return -1;
        uint8_t card_state = cs[pos];
        uint8_t num_apps   = cs[pos + 5];
        pos += 6u;

        if (c == target_card || (c == 0 && !out->sim_present)) {
            out->card_state  = card_state;
            out->sim_present = (card_state == QMI_UIM_CARD_PRESENT);
        }

        for (uint8_t a = 0; a < num_apps; a++) {
            if ((size_t)tlen - pos < 7u) return -1;
            uint8_t app_type  = cs[pos];
            uint8_t app_state = cs[pos + 1];
            uint8_t aid_len   = cs[pos + 6];
            pos += 7u;
            if ((size_t)tlen - pos < (size_t)aid_len + 7u) return -1;
            pos += aid_len;

            /* upin_replaces_pin1 (1B) + pin1 (3B) + pin2 (3B) */
            uint8_t pin1_state   = cs[pos + 1];
            uint8_t pin1_retries = cs[pos + 2];
            uint8_t puk1_retries = cs[pos + 3];
            pos += 7u;

            bool match = (c == target_card && a == target_app) ||
                         (gw_pri_idx == 0xffffu && c == 0 && a == 0);
            if (match) {
                out->app_type     = app_type;
                out->app_state    = app_state;
                out->pin1_state   = pin1_state;
                out->pin1_retries = pin1_retries;
                out->puk1_retries = puk1_retries;
                out->sim_ready    = (out->sim_present && app_state == QMI_UIM_APP_READY);
                out->pin_required = (out->sim_present && app_state == QMI_UIM_APP_PIN1_REQ);
                out->puk_required = (out->sim_present &&
                                     (app_state == QMI_UIM_APP_PUK1_REQ || app_state == QMI_UIM_APP_PIN1_BLOCKED));
            }
        }
    }
    return 0;
}

int qmi_uim_parse_read_transparent(const uint8_t *tlv, size_t len,
                                   uint8_t *out_data, size_t out_cap, size_t *out_len) {
    if (!out_data || !out_len) return -1;
    if (qmi_parse_result(tlv, len, NULL) != 0) return -1;

    uint16_t tlen = 0;
    const uint8_t *v = qmi_tlv_find(tlv, len, 0x11u, &tlen);
    if (!v || tlen < 2u) return -1;
    uint16_t dlen = rd_le16(v);
    if ((size_t)dlen > (size_t)tlen - 2u || (size_t)dlen > out_cap) return -1;
    if (dlen > 0) memcpy(out_data, v + 2, dlen);
    *out_len = dlen;
    return 0;
}

int qmi_uim_parse_verify_pin(const uint8_t *tlv, size_t len,
                             uint8_t *out_verify_left, uint8_t *out_unblock_left) {
    uint16_t tlen = 0;
    const uint8_t *r = qmi_tlv_find(tlv, len, 0x10u, &tlen);
    if (r && tlen >= 2u) {
        if (out_verify_left)  *out_verify_left  = r[0];
        if (out_unblock_left) *out_unblock_left = r[1];
    }
    return qmi_parse_result(tlv, len, NULL);
}

int qmi_uim_decode_iccid(const uint8_t *raw, size_t raw_len, char *out, size_t out_cap) {
    if (!raw || !out || out_cap < 2u || raw_len == 0) return -1;
    size_t j = 0;
    for (size_t i = 0; i < raw_len; i++) {
        uint8_t lo = raw[i] & 0x0fu;
        uint8_t hi = (raw[i] >> 4) & 0x0fu;
        if (lo <= 9u) {
            if (j + 1u >= out_cap) return -1;
            out[j++] = (char)('0' + lo);
        } else if (lo == 0x0fu) {
            break;
        } else {
            return -1;
        }
        if (hi <= 9u) {
            if (j + 1u >= out_cap) return -1;
            out[j++] = (char)('0' + hi);
        } else if (hi == 0x0fu) {
            break;
        } else {
            return -1;
        }
    }
    out[j] = '\0';
    return (j > 0) ? 0 : -1;
}

int qmi_uim_decode_imsi(const uint8_t *raw, size_t raw_len, char *out, size_t out_cap,
                        uint16_t *out_mcc, uint16_t *out_mnc) {
    /* 3GPP TS 31.102 EF_IMSI: byte 0 = length of IMSI bytes (typically 8),
     * byte 1 low nibble = parity/type (bit 3 = odd/even), high nibble = digit 1,
     * bytes 2..len = swapped BCD digits. */
    if (!raw || !out || out_cap < 7u || raw_len < 2u) return -1;
    uint8_t nbytes = raw[0];
    if (nbytes < 1u || (size_t)nbytes + 1u > raw_len) return -1;

    size_t j = 0;
    uint8_t d1 = (raw[1] >> 4) & 0x0fu;
    if (d1 > 9u) return -1;
    out[j++] = (char)('0' + d1);

    for (size_t i = 2u; i <= (size_t)nbytes; i++) {
        uint8_t lo = raw[i] & 0x0fu;
        uint8_t hi = (raw[i] >> 4) & 0x0fu;
        if (lo <= 9u) {
            if (j + 1u >= out_cap) return -1;
            out[j++] = (char)('0' + lo);
        } else if (lo == 0x0fu) {
            break;
        } else {
            return -1;
        }
        if (hi <= 9u) {
            if (j + 1u >= out_cap) return -1;
            out[j++] = (char)('0' + hi);
        } else if (hi == 0x0fu) {
            break;
        } else {
            return -1;
        }
    }
    out[j] = '\0';
    if (j < 6u) return -1;

    if (out_mcc) {
        *out_mcc = (uint16_t)((out[0] - '0') * 100 + (out[1] - '0') * 10 + (out[2] - '0'));
    }
    if (out_mnc) {
        /* Default 3-digit MNC for North America (MCC 310..316, 302), 2-digit otherwise */
        uint16_t mcc = (uint16_t)((out[0] - '0') * 100 + (out[1] - '0') * 10 + (out[2] - '0'));
        if ((mcc >= 310u && mcc <= 316u) || mcc == 302u) {
            *out_mnc = (uint16_t)((out[3] - '0') * 100 + (out[4] - '0') * 10 + (out[5] - '0'));
        } else {
            *out_mnc = (uint16_t)((out[3] - '0') * 10 + (out[4] - '0'));
        }
    }
    return 0;
}

const char *qmi_uim_sim_status_name(const qmi_uim_info_t *uim) {
    if (!uim || !uim->sim_present) return "NotInserted";
    if (uim->sim_ready)    return "Ready";
    if (uim->pin_required) return "PINLocked";
    if (uim->puk_required) return "PUKLocked";
    if (uim->card_state == QMI_UIM_CARD_ERROR) return "Error";
    return "Detected";
}
