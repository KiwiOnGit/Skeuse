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

/* cellular_state.c — Stage 2 MDM9625M modem state machine & QMI orchestrator.
 * State progression: */

#include "cellular_qmi.h"

#include <stdio.h>
#include <string.h>

static uint16_t next_tx(cellular_modem_t *m) {
    m->next_tx_id++;
    if (m->next_tx_id == 0u) m->next_tx_id = 1u;
    return m->next_tx_id;
}

static void set_error(cellular_modem_t *m, int code, const char *msg) {
    m->last_error = code;
    if (msg) {
        snprintf(m->last_error_msg, sizeof m->last_error_msg, "%s", msg);
    } else {
        m->last_error_msg[0] = '\0';
    }
}

const char *cellular_state_name(cellular_state_t st) {
    switch (st) {
        case BB_STATE_OFF:        return "OFF";
        case BB_STATE_POWERING:   return "POWERING";
        case BB_STATE_HSIC_WAIT:  return "HSIC_WAIT";
        case BB_STATE_QMI_CTL:    return "QMI_CTL";
        case BB_STATE_SIM_CHECK:  return "SIM_CHECK";
        case BB_STATE_REGISTERED: return "REGISTERED";
        case BB_STATE_DATA_UP:    return "DATA_UP";
        case BB_STATE_ERROR:      return "ERROR";
        default:                  return "UNKNOWN";
    }
}

void cellular_modem_init(cellular_modem_t *m) {
    if (!m) return;
    memset(m, 0, sizeof *m);
    m->state = BB_STATE_OFF;
    m->qmi_if_num = -1;
    m->next_tx_id = 1u;
    m->wds.conn_status = QMI_WDS_CONN_DISCONNECTED;
}

static int alloc_cid(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx,
                     uint8_t svc, uint8_t *out_cid) {
    uint8_t req[16];
    uint8_t rsp[128];
    size_t rlen = 0;
    int tlen = qmi_ctl_build_get_client_id(req, sizeof req, svc);
    if (tlen < 0) return -1;

    uint16_t tx = (uint16_t)(next_tx(m) & 0xffu);
    if (tx == 0u) tx = 1u;
    if (ops->qmi_exchange(ctx, QMI_SVC_CTL, 0u, tx, QMI_CTL_GET_CLIENT_ID,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) != 0) {
        return -1;
    }
    return qmi_ctl_parse_get_client_id(rsp, rlen, svc, out_cid);
}

static void release_cid(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx,
                        uint8_t svc, uint8_t *cid) {
    if (!cid || *cid == 0u || !ops || !ops->qmi_exchange) return;
    uint8_t req[16];
    uint8_t rsp[128];
    size_t rlen = 0;
    int tlen = qmi_ctl_build_release_client_id(req, sizeof req, svc, *cid);
    if (tlen >= 0) {
        uint16_t tx = (uint16_t)(next_tx(m) & 0xffu);
        if (tx == 0u) tx = 1u;
        (void)ops->qmi_exchange(ctx, QMI_SVC_CTL, 0u, tx, QMI_CTL_RELEASE_CLIENT_ID,
                                req, (uint16_t)tlen, rsp, sizeof rsp, &rlen);
    }
    *cid = 0u;
}

static int query_dms_identity(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx) {
    if (m->cid_dms == 0u) return -1;
    uint8_t rsp[512];
    size_t rlen = 0;

    if (ops->qmi_exchange(ctx, QMI_SVC_DMS, m->cid_dms, next_tx(m), QMI_DMS_GET_SERIAL_NUMBERS,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        (void)qmi_dms_parse_serial_numbers(rsp, rlen, &m->dms);
    }
    if (ops->qmi_exchange(ctx, QMI_SVC_DMS, m->cid_dms, next_tx(m), QMI_DMS_GET_DEVICE_REV_ID,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        (void)qmi_dms_parse_rev_id(rsp, rlen, &m->dms);
    }
    if (ops->qmi_exchange(ctx, QMI_SVC_DMS, m->cid_dms, next_tx(m), QMI_DMS_GET_OPERATING_MODE,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        (void)qmi_dms_parse_op_mode(rsp, rlen, &m->dms);
    }
    return (m->dms.imei[0] || m->dms.rev_id[0]) ? 0 : -1;
}

static int run_sim_check(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx) {
    m->state = BB_STATE_SIM_CHECK;
    if (m->cid_uim == 0u) return -1;

    uint8_t req[64];
    uint8_t rsp[512];
    size_t rlen = 0;

    if (ops->qmi_exchange(ctx, QMI_SVC_UIM, m->cid_uim, next_tx(m), QMI_UIM_GET_CARD_STATUS,
                          NULL, 0, rsp, sizeof rsp, &rlen) != 0) {
        set_error(m, -10, "UIM_GET_CARD_STATUS failed");
        return -1;
    }
    if (qmi_uim_parse_card_status(rsp, rlen, &m->uim) != 0) {
        set_error(m, -11, "UIM_GET_CARD_STATUS parse failed");
        return -1;
    }

    if (!m->uim.sim_present) {
        return 0; /* Stay in SIM_CHECK (SIM not inserted) */
    }

    /* EF_ICCID (0x2FE2 under MF 0x3F00) is readable even if PIN1 is locked */
    static const uint8_t mf_path[2] = { 0x00u, 0x3Fu };
    int tlen = qmi_uim_build_read_transparent(req, sizeof req, QMI_UIM_EF_ICCID, mf_path, sizeof mf_path);
    if (tlen >= 0 &&
        ops->qmi_exchange(ctx, QMI_SVC_UIM, m->cid_uim, next_tx(m), QMI_UIM_READ_TRANSPARENT,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) == 0) {
        uint8_t raw[32];
        size_t raw_len = 0;
        if (qmi_uim_parse_read_transparent(rsp, rlen, raw, sizeof raw, &raw_len) == 0) {
            (void)qmi_uim_decode_iccid(raw, raw_len, m->uim.iccid, sizeof m->uim.iccid);
        }
    }

    if (!m->uim.sim_ready) {
        return 0; /* Stay in SIM_CHECK (PIN/PUK required) */
    }

    /* EF_IMSI (0x6F07 under MF 0x3F00 / ADF_USIM 0x7FFF) */
    static const uint8_t usim_path[4] = { 0x00u, 0x3Fu, 0xFFu, 0x7Fu };
    tlen = qmi_uim_build_read_transparent(req, sizeof req, QMI_UIM_EF_IMSI, usim_path, sizeof usim_path);
    if (tlen >= 0 &&
        ops->qmi_exchange(ctx, QMI_SVC_UIM, m->cid_uim, next_tx(m), QMI_UIM_READ_TRANSPARENT,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) == 0) {
        uint8_t raw[32];
        size_t raw_len = 0;
        if (qmi_uim_parse_read_transparent(rsp, rlen, raw, sizeof raw, &raw_len) == 0) {
            (void)qmi_uim_decode_imsi(raw, raw_len, m->uim.imsi, sizeof m->uim.imsi,
                                      &m->uim.sim_mcc, &m->uim.sim_mnc);
        }
    }

    /* Ensure modem is ONLINE (not LPM) */
    if (m->cid_dms != 0u && (!m->dms.has_op_mode || m->dms.op_mode != QMI_DMS_OP_ONLINE)) {
        tlen = qmi_dms_build_set_op_mode(req, sizeof req, QMI_DMS_OP_ONLINE);
        if (tlen >= 0 &&
            ops->qmi_exchange(ctx, QMI_SVC_DMS, m->cid_dms, next_tx(m), QMI_DMS_SET_OPERATING_MODE,
                              req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) == 0 &&
            qmi_parse_result(rsp, rlen, NULL) == 0) {
            m->dms.op_mode = QMI_DMS_OP_ONLINE;
            m->dms.has_op_mode = true;
        }
    }

    /* Prefer LTE + UMTS + GSM (critical on 2026 LTE-only networks) */
    if (m->cid_nas != 0u) {
        tlen = qmi_nas_build_set_sys_sel_pref(req, sizeof req, QMI_NAS_MODE_PREF_ALL_3GPP, false);
        if (tlen >= 0) {
            (void)ops->qmi_exchange(ctx, QMI_SVC_NAS, m->cid_nas, next_tx(m), QMI_NAS_SET_SYS_SEL_PREF,
                                    req, (uint16_t)tlen, rsp, sizeof rsp, &rlen);
        }
    }

    return cellular_modem_refresh_network(m, ops, ctx);
}

int cellular_modem_refresh_network(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx) {
    if (!m || !ops || !ops->qmi_exchange || m->cid_nas == 0u) return -1;

    uint8_t rsp[512];
    size_t rlen = 0;

    if (ops->qmi_exchange(ctx, QMI_SVC_NAS, m->cid_nas, next_tx(m), QMI_NAS_GET_SERVING_SYSTEM,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        if (qmi_nas_parse_serving_system(rsp, rlen, false, &m->nas_sys) == 0) {
            /* 2026 LTE-only carriers: PS attached counts as registered even if CS is detached */
            bool reg = (m->nas_sys.reg_state == QMI_NAS_REG_REGISTERED) ||
                       (m->nas_sys.ps_attach == QMI_NAS_ATTACH_ATTACHED);
            if (reg && m->state != BB_STATE_DATA_UP) {
                m->state = BB_STATE_REGISTERED;
            }
        }
    }

    if (ops->qmi_exchange(ctx, QMI_SVC_NAS, m->cid_nas, next_tx(m), QMI_NAS_GET_SIG_INFO,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        if (qmi_nas_parse_sig_info(rsp, rlen, false, &m->nas_sig) != 0) {
            /* Fallback to legacy NAS_GET_SIGNAL_STRENGTH */
            uint8_t req[16];
            int tlen = qmi_nas_build_get_signal_strength(req, sizeof req, 0x00ffu);
            if (tlen >= 0 &&
                ops->qmi_exchange(ctx, QMI_SVC_NAS, m->cid_nas, next_tx(m), QMI_NAS_GET_SIGNAL_STRENGTH,
                                  req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) == 0) {
                (void)qmi_nas_parse_signal_strength(rsp, rlen, &m->nas_sig);
            }
        }
    }

    return 0;
}

int cellular_modem_bringup(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                           void *ctx, int hsic_timeout_sec) {
    if (!m || !ops) return -1;

    if (ops->off_switch_active && ops->off_switch_active(ctx)) {
        m->off_switch_tripped = true;
        m->state = BB_STATE_OFF;
        set_error(m, -1, "off-switch active");
        return -1;
    }
    m->off_switch_tripped = false;
    set_error(m, 0, "");

    /* 1. POWERING */
    m->state = BB_STATE_POWERING;
    if (!ops->power_on || ops->power_on(ctx) != 0) {
        m->state = BB_STATE_ERROR;
        set_error(m, -2, "power_on failed");
        return -1;
    }
    m->powered_on = 1;

    if (ops->enable_hsic && ops->enable_hsic(ctx) == 0) {
        m->hsic_enabled = 1;
    }

    /* 2. HSIC_WAIT */
    m->state = BB_STATE_HSIC_WAIT;
    int pid = 0, if_num = -1;
    if (!ops->wait_hsic || ops->wait_hsic(ctx, hsic_timeout_sec, &pid, &if_num) != 0) {
        m->state = BB_STATE_ERROR;
        set_error(m, -3, "HSIC enumeration timeout");
        return -1;
    }
    m->hsic_enumerated = 1;
    m->usb_pid = pid;
    m->qmi_if_num = if_num;

    /* 3. QMI_CTL: Service discovery & Client ID allocation */
    m->state = BB_STATE_QMI_CTL;
    if (!ops->qmi_exchange) {
        m->state = BB_STATE_ERROR;
        set_error(m, -4, "missing qmi_exchange");
        return -1;
    }

    uint8_t rsp[512];
    size_t rlen = 0;
    uint16_t tx = (uint16_t)(next_tx(m) & 0xffu);
    if (tx == 0u) tx = 1u;
    if (ops->qmi_exchange(ctx, QMI_SVC_CTL, 0u, tx, QMI_CTL_GET_VERSION_INFO,
                          NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
        (void)qmi_ctl_parse_version_info(rsp, rlen, &m->ctl_versions);
    }

    if (alloc_cid(m, ops, ctx, QMI_SVC_DMS, &m->cid_dms) != 0) {
        m->state = BB_STATE_ERROR;
        set_error(m, -5, "QMI_CTL_GET_CLIENT_ID(DMS) failed");
        return -1;
    }
    (void)alloc_cid(m, ops, ctx, QMI_SVC_UIM, &m->cid_uim);
    (void)alloc_cid(m, ops, ctx, QMI_SVC_NAS, &m->cid_nas);
    (void)alloc_cid(m, ops, ctx, QMI_SVC_WDS, &m->cid_wds);

    if (query_dms_identity(m, ops, ctx) != 0) {
        m->state = BB_STATE_ERROR;
        set_error(m, -6, "DMS identity query failed");
        return -1;
    }

    /* 4. SIM_CHECK -> REGISTERED */
    if (m->cid_uim != 0u) {
        (void)run_sim_check(m, ops, ctx);
    } else if (m->cid_nas != 0u) {
        (void)cellular_modem_refresh_network(m, ops, ctx);
    }

    return 0;
}

int cellular_modem_verify_pin(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                              void *ctx, const char *pin) {
    if (!m || !ops || !ops->qmi_exchange || !pin || m->cid_uim == 0u) return -1;
    if (ops->off_switch_active && ops->off_switch_active(ctx)) {
        m->off_switch_tripped = true;
        return -1;
    }

    uint8_t req[64];
    uint8_t rsp[256];
    size_t rlen = 0;
    int tlen = qmi_uim_build_verify_pin(req, sizeof req, 1u, pin);
    if (tlen < 0) return -1;

    int ex = ops->qmi_exchange(ctx, QMI_SVC_UIM, m->cid_uim, next_tx(m), QMI_UIM_VERIFY_PIN,
                               req, (uint16_t)tlen, rsp, sizeof rsp, &rlen);
    /* Wipe PIN buffer from stack immediately */
    volatile uint8_t *vp = req;
    for (size_t i = 0; i < sizeof req; i++) vp[i] = 0;

    if (ex != 0) return -1;

    uint8_t vleft = m->uim.pin1_retries;
    uint8_t uleft = m->uim.puk1_retries;
    int rc = qmi_uim_parse_verify_pin(rsp, rlen, &vleft, &uleft);
    m->uim.pin1_retries = vleft;
    m->uim.puk1_retries = uleft;
    if (rc != 0) {
        set_error(m, -12, "SIM PIN verification failed");
        return -1;
    }

    /* Re-run SIM check to read IMSI and advance to REGISTERED */
    return run_sim_check(m, ops, ctx);
}

int cellular_modem_data_start(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                              void *ctx, const char *apn, uint8_t ip_family) {
    if (!m || !ops || !ops->qmi_exchange || m->cid_wds == 0u) return -1;
    if (ops->off_switch_active && ops->off_switch_active(ctx)) {
        m->off_switch_tripped = true;
        return -1;
    }
    if (m->state != BB_STATE_REGISTERED && m->state != BB_STATE_DATA_UP) {
        set_error(m, -20, "modem not registered");
        return -1;
    }

    uint8_t req[160];
    uint8_t rsp[512];
    size_t rlen = 0;

    int tlen = qmi_wds_build_start_network(req, sizeof req, apn, ip_family);
    if (tlen < 0) return -1;

    if (ops->qmi_exchange(ctx, QMI_SVC_WDS, m->cid_wds, next_tx(m), QMI_WDS_START_NETWORK_IF,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) != 0) {
        set_error(m, -21, "WDS_START_NETWORK_INTERFACE transport failed");
        return -1;
    }

    if (qmi_wds_parse_start_network(rsp, rlen, &m->wds) != 0) {
        set_error(m, -22, "WDS_START_NETWORK_INTERFACE rejected");
        return -1;
    }

    if (apn) {
        snprintf(m->apn, sizeof m->apn, "%s", apn);
    }

    /* Query IPv4/IPv6/DNS/MTU settings */
    tlen = qmi_wds_build_get_current_settings(req, sizeof req, 0x0000A710u);
    if (tlen >= 0 &&
        ops->qmi_exchange(ctx, QMI_SVC_WDS, m->cid_wds, next_tx(m), QMI_WDS_GET_CURRENT_SETTINGS,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) == 0) {
        (void)qmi_wds_parse_current_settings(rsp, rlen, &m->wds);
    }

    m->state = BB_STATE_DATA_UP;
    return 0;
}

int cellular_modem_data_stop(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx) {
    if (!m || !ops || !ops->qmi_exchange || m->cid_wds == 0u || !m->wds.has_handle) return -1;

    uint8_t req[32];
    uint8_t rsp[256];
    size_t rlen = 0;

    int tlen = qmi_wds_build_stop_network(req, sizeof req, m->wds.pkt_handle);
    if (tlen < 0) return -1;

    if (ops->qmi_exchange(ctx, QMI_SVC_WDS, m->cid_wds, next_tx(m), QMI_WDS_STOP_NETWORK_IF,
                          req, (uint16_t)tlen, rsp, sizeof rsp, &rlen) != 0 ||
        qmi_parse_result(rsp, rlen, NULL) != 0) {
        set_error(m, -23, "WDS_STOP_NETWORK_INTERFACE failed");
        return -1;
    }

    m->wds.has_handle = false;
    m->wds.pkt_handle = 0;
    m->wds.conn_status = QMI_WDS_CONN_DISCONNECTED;
    m->wds.has_ipv4 = false;
    m->wds.has_ipv6 = false;
    if (m->state == BB_STATE_DATA_UP) {
        m->state = BB_STATE_REGISTERED;
    }
    return 0;
}

void cellular_modem_shutdown(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx) {
    if (!m) return;
    if (m->state == BB_STATE_DATA_UP && ops) {
        (void)cellular_modem_data_stop(m, ops, ctx);
    }
    if (ops) {
        release_cid(m, ops, ctx, QMI_SVC_WDS, &m->cid_wds);
        release_cid(m, ops, ctx, QMI_SVC_NAS, &m->cid_nas);
        release_cid(m, ops, ctx, QMI_SVC_UIM, &m->cid_uim);
        release_cid(m, ops, ctx, QMI_SVC_DMS, &m->cid_dms);
    }
    m->state = BB_STATE_OFF;
}

int cellular_modem_to_json(const cellular_modem_t *m, char *out, size_t cap) {
    if (!m || !out || cap == 0) return -1;

    char ip[20] = "", mask[20] = "", gw[20] = "", dns1[20] = "", dns2[20] = "";
    if (m->wds.has_ipv4) {
        qmi_format_ipv4(m->wds.ipv4_addr, ip, sizeof ip);
        qmi_format_ipv4(m->wds.ipv4_mask, mask, sizeof mask);
        qmi_format_ipv4(m->wds.ipv4_gw,   gw,   sizeof gw);
        qmi_format_ipv4(m->wds.ipv4_dns1, dns1, sizeof dns1);
        qmi_format_ipv4(m->wds.ipv4_dns2, dns2, sizeof dns2);
    }

    int n = snprintf(out, cap,
        "{\"state\":\"%s\",\"off_switch\":%s,\"last_error\":%d,\"last_error_msg\":\"%s\","
        "\"hw\":{\"powered_on\":%d,\"hsic_enabled\":%d,\"hsic_enumerated\":%d,\"usb_pid\":%d,\"qmi_if\":%d},"
        "\"ctl\":{\"services\":%zu,\"cids\":{\"dms\":%u,\"uim\":%u,\"nas\":%u,\"wds\":%u}},"
        "\"dms\":{\"imei\":\"%s\",\"meid\":\"%s\",\"imei_svn\":\"%s\",\"rev_id\":\"%s\",\"op_mode\":%u},"
        "\"uim\":{\"status\":\"%s\",\"present\":%s,\"ready\":%s,\"pin1_retries\":%u,\"iccid\":\"%s\",\"imsi\":\"%s\"},"
        "\"nas\":{\"reg\":\"%s\",\"cs_attach\":%u,\"ps_attach\":%u,\"rat\":\"%s\",\"mcc\":%u,\"mnc\":%u,"
        "\"operator\":\"%s\",\"rssi\":%d,\"rsrp\":%d,\"rsrq\":%d,\"bars\":%u},"
        "\"wds\":{\"status\":%u,\"apn\":\"%s\",\"ipv4\":\"%s\",\"mask\":\"%s\",\"gw\":\"%s\","
        "\"dns1\":\"%s\",\"dns2\":\"%s\",\"mtu\":%u}}",
        cellular_state_name(m->state),
        m->off_switch_tripped ? "true" : "false",
        m->last_error, m->last_error_msg,
        m->powered_on, m->hsic_enabled, m->hsic_enumerated, m->usb_pid, m->qmi_if_num,
        m->ctl_versions.count, m->cid_dms, m->cid_uim, m->cid_nas, m->cid_wds,
        m->dms.imei, m->dms.meid, m->dms.imei_svn, m->dms.rev_id, (unsigned)m->dms.op_mode,
        qmi_uim_sim_status_name(&m->uim),
        m->uim.sim_present ? "true" : "false",
        m->uim.sim_ready ? "true" : "false",
        (unsigned)m->uim.pin1_retries, m->uim.iccid, m->uim.imsi,
        qmi_nas_reg_state_name(m->nas_sys.reg_state),
        (unsigned)m->nas_sys.cs_attach, (unsigned)m->nas_sys.ps_attach,
        qmi_nas_rat_name(m->nas_sys.rat),
        (unsigned)m->nas_sys.mcc, (unsigned)m->nas_sys.mnc,
        m->nas_sys.operator_name,
        (int)m->nas_sig.rssi_dbm, (int)m->nas_sig.rsrp_dbm, (int)m->nas_sig.rsrq_db,
        (unsigned)m->nas_sig.bars,
        (unsigned)m->wds.conn_status, m->apn, ip, mask, gw, dns1, dns2, (unsigned)m->wds.mtu);

    if (n < 0) return -1;
    if ((size_t)n >= cap) return (int)(cap - 1u);
    return n;
}
