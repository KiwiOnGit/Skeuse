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

/* cellular_qmi.h — QMI QMUX wire codec, 5-service parsers (CTL, DMS, NAS, WDS, UIM),
 * and Stage 2 modem state machine for Project SkeuSE (MDM9625M / Mav10). */

#ifndef SKEUSE_CELLULAR_QMI_H
#define SKEUSE_CELLULAR_QMI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * QMI Service IDs & Framing Constants
 * ========================================================================= */

#define QMI_QMUX_IF_TYPE        0x01u
#define QMI_QMUX_HDR_LEN        6u
#define QMI_CTL_HDR_LEN         12u /* 6B QMUX + 6B CTL */
#define QMI_SVC_HDR_LEN         13u /* 6B QMUX + 7B SVC */

#define QMI_SVC_CTL             0x00u
#define QMI_SVC_WDS             0x01u
#define QMI_SVC_DMS             0x02u
#define QMI_SVC_NAS             0x03u
#define QMI_SVC_WMS             0x05u
#define QMI_SVC_UIM             0x0Bu
#define QMI_SVC_WDA             0x1Au

/* CTL flags (byte 6 when svc == QMI_SVC_CTL) */
#define QMI_CTL_FLAG_REQ        0x00u
#define QMI_CTL_FLAG_RSP        0x01u
#define QMI_CTL_FLAG_IND        0x02u

/* Service flags (byte 6 when svc != QMI_SVC_CTL) */
#define QMI_SVC_FLAG_REQ        0x00u
#define QMI_SVC_FLAG_RSP        0x02u
#define QMI_SVC_FLAG_IND        0x04u

/* Standard Result TLV */
#define QMI_TLV_RESULT_CODE     0x02u

/* CTL Message IDs */
#define QMI_CTL_GET_VERSION_INFO    0x0021u
#define QMI_CTL_GET_CLIENT_ID       0x0022u
#define QMI_CTL_RELEASE_CLIENT_ID   0x0023u
#define QMI_CTL_SYNC                0x0027u

/* DMS Message IDs */
#define QMI_DMS_GET_DEVICE_MFR      0x0021u
#define QMI_DMS_GET_DEVICE_MODEL_ID 0x0022u
#define QMI_DMS_GET_DEVICE_REV_ID   0x0023u
#define QMI_DMS_GET_SERIAL_NUMBERS  0x0025u
#define QMI_DMS_GET_OPERATING_MODE  0x002Du
#define QMI_DMS_SET_OPERATING_MODE  0x002Eu

/* DMS Operating Modes */
#define QMI_DMS_OP_ONLINE           0x00u
#define QMI_DMS_OP_LOW_POWER        0x01u
#define QMI_DMS_OP_FACTORY_TEST     0x02u
#define QMI_DMS_OP_OFFLINE          0x03u
#define QMI_DMS_OP_RESETTING        0x04u
#define QMI_DMS_OP_SHUTTING_DOWN    0x05u
#define QMI_DMS_OP_PERSISTENT_LPM   0x06u

/* NAS Message IDs */
#define QMI_NAS_GET_SIGNAL_STRENGTH 0x0020u
#define QMI_NAS_GET_SERVING_SYSTEM  0x0024u
#define QMI_NAS_SERVING_SYSTEM_IND  0x0024u
#define QMI_NAS_SET_SYS_SEL_PREF    0x0033u
#define QMI_NAS_GET_SYS_INFO        0x004Du
#define QMI_NAS_GET_SIG_INFO        0x004Fu
#define QMI_NAS_SIG_INFO_IND        0x0051u

/* NAS Registration States */
#define QMI_NAS_REG_NOT_REGISTERED  0x00u
#define QMI_NAS_REG_REGISTERED      0x01u
#define QMI_NAS_REG_SEARCHING       0x02u
#define QMI_NAS_REG_DENIED          0x03u
#define QMI_NAS_REG_UNKNOWN         0x04u

/* NAS Attach States */
#define QMI_NAS_ATTACH_UNKNOWN      0x00u
#define QMI_NAS_ATTACH_ATTACHED     0x01u
#define QMI_NAS_ATTACH_DETACHED     0x02u

/* NAS Radio Interfaces */
#define QMI_NAS_RAT_NONE            0x00u
#define QMI_NAS_RAT_CDMA_1X         0x01u
#define QMI_NAS_RAT_CDMA_EVDO       0x02u
#define QMI_NAS_RAT_GSM             0x04u
#define QMI_NAS_RAT_UMTS            0x05u
#define QMI_NAS_RAT_LTE             0x08u

/* NAS Mode Preference Bitmask (for SET_SYSTEM_SELECTION_PREFERENCE) */
#define QMI_NAS_MODE_PREF_GSM       0x0004u
#define QMI_NAS_MODE_PREF_UMTS      0x0008u
#define QMI_NAS_MODE_PREF_LTE       0x0010u
#define QMI_NAS_MODE_PREF_ALL_3GPP  (QMI_NAS_MODE_PREF_GSM | QMI_NAS_MODE_PREF_UMTS | QMI_NAS_MODE_PREF_LTE)

/* WDS Message IDs */
#define QMI_WDS_START_NETWORK_IF    0x0020u
#define QMI_WDS_STOP_NETWORK_IF     0x0021u
#define QMI_WDS_GET_PKT_SRVC_STATUS 0x0022u
#define QMI_WDS_PKT_SRVC_STATUS_IND 0x0022u
#define QMI_WDS_GET_CURRENT_SETTINGS 0x002Du
#define QMI_WDS_BIND_MUX_DATA_PORT  0x00A2u

/* WDS Packet Service Connection Status */
#define QMI_WDS_CONN_DISCONNECTED   0x01u
#define QMI_WDS_CONN_CONNECTED      0x02u
#define QMI_WDS_CONN_SUSPENDED      0x03u
#define QMI_WDS_CONN_AUTHENTICATING 0x04u

/* WDS IP Family */
#define QMI_WDS_IP_FAMILY_UNSPEC    0x00u
#define QMI_WDS_IP_FAMILY_IPV4      0x04u
#define QMI_WDS_IP_FAMILY_IPV6      0x06u

/* UIM Message IDs */
#define QMI_UIM_READ_TRANSPARENT    0x0020u
#define QMI_UIM_VERIFY_PIN          0x0026u
#define QMI_UIM_GET_CARD_STATUS     0x002Fu

/* UIM Card & App States */
#define QMI_UIM_CARD_ABSENT         0x00u
#define QMI_UIM_CARD_PRESENT        0x01u
#define QMI_UIM_CARD_ERROR          0x02u

#define QMI_UIM_APP_TYPE_UNKNOWN    0x00u
#define QMI_UIM_APP_TYPE_SIM        0x01u
#define QMI_UIM_APP_TYPE_USIM       0x02u

#define QMI_UIM_APP_UNKNOWN         0x00u
#define QMI_UIM_APP_DETECTED        0x01u
#define QMI_UIM_APP_PIN1_REQ        0x02u
#define QMI_UIM_APP_PUK1_REQ        0x03u
#define QMI_UIM_APP_PERSO_CHECK     0x04u
#define QMI_UIM_APP_PIN1_BLOCKED    0x05u
#define QMI_UIM_APP_ILLEGAL         0x06u
#define QMI_UIM_APP_READY           0x07u

/* Standard SIM Elementary Files */
#define QMI_UIM_EF_ICCID            0x2FE2u
#define QMI_UIM_EF_IMSI             0x6F07u

/* Default off-switch path */
#define CELLULAR_OFF_SWITCH_PATH    "/private/var/tmp/skeuse_no_bbd"
#define CELLULAR_SOCK_PATH          "/var/run/skeuse_bbd.sock"

/* =========================================================================
 * Decoded QMUX Frame & Service Structures
 * ========================================================================= */

typedef struct {
    uint8_t        ctl_flags;
    uint8_t        svc;
    uint8_t        cid;
    uint8_t        msg_flags;
    uint16_t       tx_id;
    uint16_t       msg_id;
    const uint8_t *tlv;
    uint16_t       tlv_len;
} qmi_frame_t;

typedef struct {
    uint16_t result;     /* 0 = SUCCESS, 1 = FAILURE */
    uint16_t error_code; /* QMI error code */
} qmi_result_t;

#define QMI_MAX_SERVICES 32u

typedef struct {
    uint8_t  svc_type;
    uint16_t major;
    uint16_t minor;
} qmi_svc_version_t;

typedef struct {
    size_t            count;
    qmi_svc_version_t entries[QMI_MAX_SERVICES];
} qmi_ctl_version_info_t;

typedef struct {
    char    imei[32];
    char    meid[32];
    char    imei_svn[16];
    char    esn[32];
    char    rev_id[128];
    char    mfr[64];
    char    model[64];
    uint8_t op_mode;
    bool    has_op_mode;
} qmi_dms_info_t;

typedef struct {
    uint8_t  reg_state;
    uint8_t  cs_attach;
    uint8_t  ps_attach;
    uint8_t  selected_net;
    uint8_t  rat;           /* primary active RAT (LTE/UMTS/GSM/NONE) */
    uint8_t  roaming;       /* 0=roaming, 1=home */
    bool     has_roaming;
    uint16_t mcc;
    uint16_t mnc;
    bool     mnc_is_3digit;
    bool     has_plmn;
    char     operator_name[64];
} qmi_nas_serving_sys_t;

typedef struct {
    int8_t  rssi_dbm;
    bool    has_rssi;
    int16_t rsrp_dbm;
    bool    has_rsrp;
    int8_t  rsrq_db;
    bool    has_rsrq;
    int16_t snr_01db;
    bool    has_snr;
    int16_t ecio_05db;
    bool    has_ecio;
    uint8_t rat;
    uint8_t bars; /* 0..5 */
} qmi_nas_sig_info_t;

typedef struct {
    uint8_t  conn_status;   /* QMI_WDS_CONN_* */
    uint32_t pkt_handle;
    bool     has_handle;
    uint16_t call_end_reason;
    uint16_t verbose_end_type;
    uint16_t verbose_end_reason;
    uint32_t ipv4_addr;     /* host byte order as returned by QMI WDS */
    uint32_t ipv4_mask;
    uint32_t ipv4_gw;
    uint32_t ipv4_dns1;
    uint32_t ipv4_dns2;
    bool     has_ipv4;
    uint8_t  ipv6_addr[16];
    uint8_t  ipv6_prefix_len;
    bool     has_ipv6;
    uint32_t mtu;
    bool     has_mtu;
    uint8_t  ip_family;
} qmi_wds_info_t;

typedef struct {
    uint8_t card_state;     /* QMI_UIM_CARD_* */
    uint8_t app_type;       /* QMI_UIM_APP_TYPE_* */
    uint8_t app_state;      /* QMI_UIM_APP_* */
    uint8_t pin1_state;
    uint8_t pin1_retries;
    uint8_t puk1_retries;
    bool    sim_present;
    bool    sim_ready;
    bool    pin_required;
    bool    puk_required;
    char    iccid[32];
    char    imsi[24];
    uint16_t sim_mcc;
    uint16_t sim_mnc;
} qmi_uim_info_t;

/* =========================================================================
 * Low-level QMUX & TLV Codec API
 * ========================================================================= */

/* Returns encoded frame length (>0) or -1 on error/overflow. */
int qmi_frame_encode(uint8_t *out, size_t out_cap,
                     uint8_t svc, uint8_t cid, uint8_t msg_flags,
                     uint16_t tx_id, uint16_t msg_id,
                     const uint8_t *tlv, uint16_t tlv_len);

/* Parses a raw QMUX buffer into `frame`. Returns 0 on success, -1 on malformed input. */
int qmi_frame_decode(const uint8_t *buf, size_t len, qmi_frame_t *frame);

bool qmi_frame_is_response(const qmi_frame_t *f);
bool qmi_frame_is_indication(const qmi_frame_t *f);

/* TLV builder: appends (tag, len, val) to buf[*off..cap]. Returns 0 or -1. */
int qmi_tlv_append(uint8_t *buf, size_t cap, size_t *off,
                   uint8_t tag, const void *val, uint16_t len);
int qmi_tlv_append_u8(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint8_t v);
int qmi_tlv_append_u16(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint16_t v);
int qmi_tlv_append_u32(uint8_t *buf, size_t cap, size_t *off, uint8_t tag, uint32_t v);

/* TLV lookup: returns pointer to value bytes (sets *out_len) or NULL if absent/truncated. */
const uint8_t *qmi_tlv_find(const uint8_t *buf, size_t len, uint8_t tag, uint16_t *out_len);

/* Checks TLV 0x02 result code. Returns 0 if result==0, -1 if missing/malformed/error. */
int qmi_parse_result(const uint8_t *tlv, size_t tlv_len, qmi_result_t *out_res);

/* =========================================================================
 * Service Request Builders & Response/Indication Parsers (5 Services)
 * ========================================================================= */

/* --- 1. CTL --- */
int qmi_ctl_build_get_client_id(uint8_t *tlv, size_t cap, uint8_t svc_type);
int qmi_ctl_build_release_client_id(uint8_t *tlv, size_t cap, uint8_t svc_type, uint8_t cid);
int qmi_ctl_parse_get_client_id(const uint8_t *tlv, size_t len, uint8_t expected_svc, uint8_t *out_cid);
int qmi_ctl_parse_version_info(const uint8_t *tlv, size_t len, qmi_ctl_version_info_t *out);
bool qmi_ctl_has_service(const qmi_ctl_version_info_t *v, uint8_t svc_type);

/* --- 2. DMS --- */
int qmi_dms_build_set_op_mode(uint8_t *tlv, size_t cap, uint8_t op_mode);
int qmi_dms_parse_serial_numbers(const uint8_t *tlv, size_t len, qmi_dms_info_t *out);
int qmi_dms_parse_rev_id(const uint8_t *tlv, size_t len, qmi_dms_info_t *out);
int qmi_dms_parse_mfr(const uint8_t *tlv, size_t len, qmi_dms_info_t *out);
int qmi_dms_parse_model(const uint8_t *tlv, size_t len, qmi_dms_info_t *out);
int qmi_dms_parse_op_mode(const uint8_t *tlv, size_t len, qmi_dms_info_t *out);

/* --- 3. NAS --- */
int qmi_nas_build_set_sys_sel_pref(uint8_t *tlv, size_t cap, uint16_t mode_pref, bool permanent);
int qmi_nas_build_get_signal_strength(uint8_t *tlv, size_t cap, uint16_t req_mask);
int qmi_nas_parse_serving_system(const uint8_t *tlv, size_t len, bool is_ind, qmi_nas_serving_sys_t *out);
int qmi_nas_parse_sig_info(const uint8_t *tlv, size_t len, bool is_ind, qmi_nas_sig_info_t *out);
int qmi_nas_parse_signal_strength(const uint8_t *tlv, size_t len, qmi_nas_sig_info_t *out);
uint8_t qmi_nas_compute_bars(const qmi_nas_sig_info_t *sig);
const char *qmi_nas_rat_name(uint8_t rat);
const char *qmi_nas_reg_state_name(uint8_t reg_state);

/* --- 4. WDS --- */
int qmi_wds_build_start_network(uint8_t *tlv, size_t cap, const char *apn, uint8_t ip_family);
int qmi_wds_build_stop_network(uint8_t *tlv, size_t cap, uint32_t pkt_handle);
int qmi_wds_build_get_current_settings(uint8_t *tlv, size_t cap, uint32_t req_mask);
int qmi_wds_build_bind_mux_port(uint8_t *tlv, size_t cap, uint32_t ep_type, uint32_t iface_num, uint8_t mux_id);
int qmi_wds_parse_start_network(const uint8_t *tlv, size_t len, qmi_wds_info_t *out);
int qmi_wds_parse_pkt_srvc_status(const uint8_t *tlv, size_t len, bool is_ind, qmi_wds_info_t *out);
int qmi_wds_parse_current_settings(const uint8_t *tlv, size_t len, qmi_wds_info_t *out);
void qmi_format_ipv4(uint32_t host_ip, char *buf, size_t cap);

/* --- 5. UIM --- */
int qmi_uim_build_read_transparent(uint8_t *tlv, size_t cap, uint16_t file_id,
                                   const uint8_t *path, uint8_t path_len);
int qmi_uim_build_verify_pin(uint8_t *tlv, size_t cap, uint8_t pin_id, const char *pin);
int qmi_uim_parse_card_status(const uint8_t *tlv, size_t len, qmi_uim_info_t *out);
int qmi_uim_parse_read_transparent(const uint8_t *tlv, size_t len,
                                   uint8_t *out_data, size_t out_cap, size_t *out_len);
int qmi_uim_parse_verify_pin(const uint8_t *tlv, size_t len,
                             uint8_t *out_verify_left, uint8_t *out_unblock_left);
int qmi_uim_decode_iccid(const uint8_t *raw, size_t raw_len, char *out, size_t out_cap);
int qmi_uim_decode_imsi(const uint8_t *raw, size_t raw_len, char *out, size_t out_cap,
                        uint16_t *out_mcc, uint16_t *out_mnc);
const char *qmi_uim_sim_status_name(const qmi_uim_info_t *uim);

/* =========================================================================
 * Stage 2 Modem State Machine (cellular_state.c)
 * ========================================================================= */

typedef enum {
    BB_STATE_OFF = 0,
    BB_STATE_POWERING,
    BB_STATE_HSIC_WAIT,
    BB_STATE_QMI_CTL,
    BB_STATE_SIM_CHECK,
    BB_STATE_REGISTERED,
    BB_STATE_DATA_UP,
    BB_STATE_ERROR
} cellular_state_t;

typedef struct {
    /* Return 0 on success, -1 on failure. */
    int (*power_on)(void *ctx);
    int (*enable_hsic)(void *ctx);
    int (*wait_hsic)(void *ctx, int timeout_sec, int *out_usb_pid, int *out_qmi_if);
    /* Send a complete encoded QMUX request and receive a matching response frame. */
    int (*qmi_exchange)(void *ctx,
                        uint8_t svc, uint8_t cid, uint16_t tx_id, uint16_t msg_id,
                        const uint8_t *req_tlv, uint16_t req_tlv_len,
                        uint8_t *rsp_tlv, size_t rsp_tlv_cap, size_t *rsp_tlv_len);
    /* Return true if the off-switch file is present. */
    bool (*off_switch_active)(void *ctx);
} cellular_transport_ops_t;

typedef struct {
    cellular_state_t      state;
    int                   last_error;
    char                  last_error_msg[96];
    bool                  off_switch_tripped;

    int                   powered_on;
    int                   hsic_enabled;
    int                   hsic_enumerated;
    int                   usb_pid;
    int                   qmi_if_num;

    /* Allocated QMI Client IDs (0 = not allocated) */
    uint8_t               cid_dms;
    uint8_t               cid_nas;
    uint8_t               cid_wds;
    uint8_t               cid_uim;
    uint16_t              next_tx_id;

    qmi_ctl_version_info_t ctl_versions;
    qmi_dms_info_t         dms;
    qmi_uim_info_t         uim;
    qmi_nas_serving_sys_t  nas_sys;
    qmi_nas_sig_info_t     nas_sig;
    qmi_wds_info_t         wds;
    char                   apn[64];
} cellular_modem_t;

const char *cellular_state_name(cellular_state_t st);
void cellular_modem_init(cellular_modem_t *m);

/* Run full Stage 2 bring-up: OFF -> POWERING -> HSIC_WAIT -> QMI_CTL -> SIM_CHECK -> REGISTERED. */
int cellular_modem_bringup(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                           void *ctx, int hsic_timeout_sec);

/* Poll NAS serving system + signal strength (safe to call periodically). */
int cellular_modem_refresh_network(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx);

/* Verify SIM PIN1 (never logs PIN). Re-runs SIM_CHECK -> REGISTERED on success. */
int cellular_modem_verify_pin(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                              void *ctx, const char *pin);

/* Start / stop WDS PDP data session (REGISTERED <-> DATA_UP). */
int cellular_modem_data_start(cellular_modem_t *m, const cellular_transport_ops_t *ops,
                              void *ctx, const char *apn, uint8_t ip_family);
int cellular_modem_data_stop(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx);

/* Release allocated QMI client IDs and transition cleanly to BB_STATE_OFF. */
void cellular_modem_shutdown(cellular_modem_t *m, const cellular_transport_ops_t *ops, void *ctx);

/* Serialize full Stage 2 modem status as JSON into `out`. Returns bytes written (excluding NUL). */
int cellular_modem_to_json(const cellular_modem_t *m, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* SKEUSE_CELLULAR_QMI_H */
