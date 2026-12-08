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

/* cellular2_ccbridge.c — Minimal CommCenter-compatible CoreTelephony XPC shim
 * for Project SkeuSE (iOS 6.1.4 armv7s, Round 21b cellular2). */

#include "cellular2_ct_state.h"
#include "cellular2_pdp.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

/* =========================================================================
 * Minimal Opaque XPC / Dispatch / Notify Declarations (zero-SDK build)
 * All symbols verified against iOS 6.1.4 dyld_shared_cache_armv7s libSystem.B.dylib.
 * ========================================================================= */

typedef void *dispatch_queue_t;
typedef void *xpc_object_t;
typedef xpc_object_t xpc_connection_t;
typedef const struct _xpc_type_s *xpc_type_t;
typedef void (^xpc_handler_t)(xpc_object_t object);

#define XPC_CONNECTION_MACH_SERVICE_LISTENER (1u << 0)

extern const struct _xpc_type_s _xpc_type_connection;
extern const struct _xpc_type_s _xpc_type_dictionary;
extern const struct _xpc_type_s _xpc_type_error;
#define XPC_TYPE_CONNECTION (&_xpc_type_connection)
#define XPC_TYPE_DICTIONARY (&_xpc_type_dictionary)
#define XPC_TYPE_ERROR      (&_xpc_type_error)

extern dispatch_queue_t dispatch_queue_create(const char *label, void *attr);
extern void dispatch_main(void);

extern xpc_type_t xpc_get_type(xpc_object_t object);
extern xpc_object_t xpc_retain(xpc_object_t object);
extern void xpc_release(xpc_object_t object);
extern xpc_connection_t xpc_connection_create_mach_service(const char *name,
                                                           dispatch_queue_t targetq,
                                                           uint64_t flags);
extern void xpc_connection_set_event_handler(xpc_connection_t conn, xpc_handler_t handler);
extern void xpc_connection_resume(xpc_connection_t conn);
extern void xpc_connection_cancel(xpc_connection_t conn);
extern void xpc_connection_send_message(xpc_connection_t conn, xpc_object_t message);

extern xpc_object_t xpc_dictionary_create(const char *const *keys,
                                          const xpc_object_t *values, size_t count);
extern xpc_object_t xpc_dictionary_create_reply(xpc_object_t original);
extern const char *xpc_dictionary_get_string(xpc_object_t xdict, const char *key);
extern bool xpc_dictionary_get_bool(xpc_object_t xdict, const char *key);
extern int64_t xpc_dictionary_get_int64(xpc_object_t xdict, const char *key);
extern xpc_object_t xpc_dictionary_get_value(xpc_object_t xdict, const char *key);
extern void xpc_dictionary_set_string(xpc_object_t xdict, const char *key, const char *value);
extern void xpc_dictionary_set_int64(xpc_object_t xdict, const char *key, int64_t value);
extern void xpc_dictionary_set_bool(xpc_object_t xdict, const char *key, bool value);
extern void xpc_dictionary_set_value(xpc_object_t xdict, const char *key, xpc_object_t value);

extern uint32_t notify_post(const char *name);

/* =========================================================================
 * cellular_bbd2 UNIX Socket Protocol (matches cellular_bbd2.c)
 * ========================================================================= */

#define MAGIC_REQ           0x51444242u /* 'BBDQ' */
#define MAGIC_RSP           0x52444242u /* 'BBDR' */
#define OP_PING             1u
#define OP_GET_STATUS       2u
#define OP_REPROBE          3u
#define OP_REFRESH_NET      4u
#define OP_SIM_VERIFY_PIN   5u
#define OP_DATA_START       6u
#define OP_DATA_STOP        7u

#define MAX_PEERS           32u
#define POLL_INTERVAL_SEC   5u

#define LOG(...) do { fprintf(stderr, "cellular2_ccbridge: " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* =========================================================================
 * Global State
 * ========================================================================= */

static cellular2_ct_state_t g_ct;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static xpc_connection_t g_peers[MAX_PEERS];
static volatile sig_atomic_t g_stop = 0;
static bool g_force_honest_only = false;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static bool off_switch_active(void) {
    return (access(CELLULAR2_BBD_OFF_SWITCH, F_OK) == 0) ||
           (access(CELLULAR2_CC_OFF_SWITCH, F_OK) == 0);
}

/* =========================================================================
 * cellular_bbd2 UNIX Socket Client
 * ========================================================================= */

static int read_full(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < n) {
        ssize_t w = write(fd, p + sent, n - sent);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) return -1;
        sent += (size_t)w;
    }
    return 0;
}

static int bbd_rpc(uint32_t op, const void *payload, uint32_t payload_len,
                   uint32_t *out_status, char *out_json, size_t out_cap) {
    if (g_force_honest_only || off_switch_active()) return -1;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct timeval tv;
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un sun;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    snprintf(sun.sun_path, sizeof(sun.sun_path), "%s", CELLULAR2_BBD_SOCK_PATH);

    if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
        close(fd);
        return -1;
    }

    uint32_t req_hdr[3] = { MAGIC_REQ, op, payload_len };
    if (write_full(fd, req_hdr, sizeof(req_hdr)) != 0 ||
        (payload_len > 0 && write_full(fd, payload, payload_len) != 0)) {
        close(fd);
        return -1;
    }

    uint32_t rsp_hdr[3] = { 0, 0, 0 };
    if (read_full(fd, rsp_hdr, sizeof(rsp_hdr)) != 0 || rsp_hdr[0] != MAGIC_RSP) {
        close(fd);
        return -1;
    }
    if (out_status) *out_status = rsp_hdr[1];

    uint32_t rlen = rsp_hdr[2];
    if (rlen > 0) {
        if (!out_json || out_cap == 0 || rlen >= out_cap) {
            close(fd);
            return -1;
        }
        if (read_full(fd, out_json, rlen) != 0) {
            close(fd);
            return -1;
        }
        out_json[rlen] = '\0';
    } else if (out_json && out_cap > 0) {
        out_json[0] = '\0';
    }

    close(fd);
    return 0;
}

/* =========================================================================
 * PDP Hooks (bind cellular2_pdp -> cellular_bbd2 WDS + optional configd)
 * ========================================================================= */

static bool pdp_hook_off_switch(void *ctx) {
    (void)ctx;
    return off_switch_active();
}

static int pdp_hook_wds_start(void *ctx, const char *apn, uint8_t ip_family,
                              uint32_t *out_pkt_handle, uint16_t *out_cer) {
    (void)ctx;
    (void)ip_family;
    if (out_cer) *out_cer = 0;
    uint32_t st = 1;
    char json[2048];
    if (bbd_rpc(OP_DATA_START, apn, (uint32_t)strlen(apn), &st, json, sizeof(json)) != 0 ||
        st != 0) {
        return -1;
    }
    if (out_pkt_handle) *out_pkt_handle = 1u; /* bbd2 owns actual QMI pkt_handle */
    return 0;
}

static int pdp_hook_wds_settings(void *ctx, uint32_t pkt_handle, cellular2_pdp_addr_t *out_addr) {
    (void)ctx;
    (void)pkt_handle;
    if (!out_addr) return -1;
    uint32_t st = 1;
    char json[2048];
    if (bbd_rpc(OP_GET_STATUS, NULL, 0, &st, json, sizeof(json)) != 0 || st != 0) {
        return -1;
    }
    /* Actual IPv4/DNS parsing from bbd2 WDS section happens once live QMI WDS is verified. */
    memset(out_addr, 0, sizeof(*out_addr));
    out_addr->mtu = CELLULAR2_PDP_DEFAULT_MTU;
    return -1; /* Honest: refuse to report ACTIVE without real WDS IPv4/IPv6 from modem */
}

static int pdp_hook_wds_stop(void *ctx, uint32_t pkt_handle) {
    (void)ctx;
    (void)pkt_handle;
    uint32_t st = 1;
    char json[1024];
    if (bbd_rpc(OP_DATA_STOP, NULL, 0, &st, json, sizeof(json)) != 0 || st != 0) {
        return -1;
    }
    return 0;
}

static const cellular2_pdp_hooks_t g_pdp_hooks = {
    .off_switch_active        = pdp_hook_off_switch,
    .wda_set_data_format      = NULL,
    .wds_bind_mux_port        = NULL,
    .wds_start_network        = pdp_hook_wds_start,
    .wds_get_current_settings = pdp_hook_wds_settings,
    .wds_stop_network         = pdp_hook_wds_stop,
    .iface_bring_up           = NULL,
    .iface_bring_down         = NULL,
    .configd_publish          = NULL,
    .configd_clear            = NULL,
    .on_state_change          = NULL
};

/* =========================================================================
 * Peer Tracking & Notification Broadcast (XPC + Darwin notify_post)
 * ========================================================================= */

static void peer_add_locked(xpc_connection_t conn) {
    for (size_t i = 0; i < MAX_PEERS; i++) {
        if (g_peers[i] == conn) return;
    }
    for (size_t i = 0; i < MAX_PEERS; i++) {
        if (!g_peers[i]) {
            g_peers[i] = (xpc_connection_t)xpc_retain(conn);
            return;
        }
    }
}

static void peer_remove_locked(xpc_connection_t conn) {
    for (size_t i = 0; i < MAX_PEERS; i++) {
        if (g_peers[i] == conn) {
            xpc_release(g_peers[i]);
            g_peers[i] = NULL;
            return;
        }
    }
}

static void broadcast_xpc_event_locked(const char *event_name, xpc_object_t dict) {
    xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
    if (!msg) return;
    xpc_dictionary_set_string(msg, CT_KEY_NOTIF_EVENT, event_name);
    if (dict) {
        xpc_dictionary_set_value(msg, CT_KEY_NOTIF_DICT, dict);
    }
    for (size_t i = 0; i < MAX_PEERS; i++) {
        if (g_peers[i]) {
            xpc_connection_send_message(g_peers[i], msg);
        }
    }
    xpc_release(msg);
}

static void emit_notifications_locked(uint32_t mask) {
    if (mask == CT_NOTIFY_NONE) return;

    if (mask & CT_NOTIFY_SIM_STATUS) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTSIMSupportSIMStatus",
                                      cellular2_ct_sim_status_str(g_ct.sim_status));
            broadcast_xpc_event_locked(CT_NOTIF_SIM_STATUS, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_SIM_TRAY) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTSIMSupportSIMTrayStatus",
                                      cellular2_ct_sim_tray_str(g_ct.sim_tray));
            broadcast_xpc_event_locked(CT_NOTIF_SIM_TRAY, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_REG_STATUS) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTRegistrationStatus",
                                      cellular2_ct_reg_status_str(g_ct.reg_status));
            broadcast_xpc_event_locked(CT_NOTIF_REG_STATUS, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_OPERATOR) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTRegistrationOperatorName", g_ct.operator_name);
            broadcast_xpc_event_locked(CT_NOTIF_OPERATOR_NAME, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_SIGNAL) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_int64(d, "kCTIndicatorsSignalStrength", (int64_t)g_ct.signal_bars);
            xpc_dictionary_set_int64(d, "kCTIndicatorsGradedSignalStrength", (int64_t)g_ct.signal_bars);
            xpc_dictionary_set_int64(d, "kCTIndicatorsRawSignalStrength", (int64_t)g_ct.raw_rssi_dbm);
            broadcast_xpc_event_locked(CT_NOTIF_SIGNAL_STRENGTH, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_DATA_STATUS) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTRegistrationDataStatus",
                                      cellular2_ct_data_status_str(&g_ct));
            xpc_dictionary_set_string(d, "kCTRegistrationDataIndicator",
                                      cellular2_ct_data_indicator_str(g_ct.data_indicator));
            broadcast_xpc_event_locked(CT_NOTIF_DATA_STATUS, d);
            xpc_release(d);
        }
    }
    if (mask & CT_NOTIFY_POSTPONEMENT) {
        xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
        if (d) {
            xpc_dictionary_set_string(d, "kCTPostponementStatus",
                                      cellular2_ct_postponement_str(g_ct.postponement));
            broadcast_xpc_event_locked(CT_NOTIF_POSTPONEMENT, d);
            xpc_release(d);
        }
    }

    (void)notify_post(CT_DARWIN_NOTIFY_STATUS);
    (void)notify_post(CT_DARWIN_NOTIFY_COMMCENTER);
}

/* =========================================================================
 * XPC Request Handler (iOS 6 CoreTelephony.framework RPCs)
 * ========================================================================= */

static void handle_xpc_request_locked(xpc_object_t req, xpc_object_t reply) {
    const char *op = xpc_dictionary_get_string(req, CT_KEY_REQUEST);
    xpc_object_t args = xpc_dictionary_get_value(req, CT_KEY_ARGS);
    if (!op) {
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, EINVAL);
        return;
    }

    /* 1. Equipment Info (honest: only populate if genuine hardware value exists) */
    if (strcmp(op, "kCopyMobileEquipmentInfo") == 0 ||
        strcmp(op, "kRadioModuleGetProperty") == 0) {
        if (g_ct.imei[0] != '\0') {
            xpc_dictionary_set_string(reply, "kCTMobileEquipmentInfoIMEI", g_ct.imei);
            xpc_dictionary_set_string(reply, "kRadioModuleImei", g_ct.imei);
        }
        if (g_ct.meid[0] != '\0') {
            xpc_dictionary_set_string(reply, "kCTMobileEquipmentInfoMEID", g_ct.meid);
        }
        if (g_ct.baseband_version[0] != '\0') {
            xpc_dictionary_set_string(reply, "kRadioModuleFirmwareVersion", g_ct.baseband_version);
        }
        xpc_dictionary_set_bool(reply, "kRadioModulePowered",
                                g_ct.modem_status == CT_MODEM_READY && !g_ct.airplane_mode);
        xpc_dictionary_set_bool(reply, "kRadioModuleValid", g_ct.modem_status == CT_MODEM_READY);
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }

    /* 2. Postponement status (both iOS 6 typo `kPostponemenGetStatus` and fixed spelling) */
    if (strcmp(op, "kPostponemenGetStatus") == 0 ||
        strcmp(op, "kPostponementGetStatus") == 0) {
        xpc_dictionary_set_string(reply, "kCTPostponementStatus",
                                  cellular2_ct_postponement_str(g_ct.postponement));
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }

    /* 3. SIM status & identifiers */
    if (strcmp(op, "kSIMGetStatus") == 0) {
        xpc_dictionary_set_string(reply, "kCTSIMSupportSIMStatus",
                                  cellular2_ct_sim_status_str(g_ct.sim_status));
        xpc_dictionary_set_string(reply, "kCTSIMSupportSIMTrayStatus",
                                  cellular2_ct_sim_tray_str(g_ct.sim_tray));
        xpc_dictionary_set_int64(reply, "kCTSIMSupportSIMPINEntryAttemptsRemainingCount",
                                 (int64_t)g_ct.pin1_retries);
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }
    if (strcmp(op, "kSIMCopyICCID") == 0) {
        if (g_ct.iccid[0] != '\0') {
            xpc_dictionary_set_string(reply, "kCTSIMSupportIntegratedCircuitCardIdentity", g_ct.iccid);
            xpc_dictionary_set_string(reply, "kCTMobileEquipmentInfoICCID", g_ct.iccid);
        }
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, g_ct.iccid[0] ? 0 : ENOENT);
        return;
    }
    if (strcmp(op, "kSIMCopyIMSI") == 0) {
        if (g_ct.imsi[0] != '\0') {
            xpc_dictionary_set_string(reply, "kCTSIMSupportMobileSubscriberIdentity", g_ct.imsi);
            xpc_dictionary_set_string(reply, "kCTMobileEquipmentInfoIMSI", g_ct.imsi);
        }
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, g_ct.imsi[0] ? 0 : ENOENT);
        return;
    }
    if (strcmp(op, "kSIMUnlockPIN") == 0) {
        /* Never log PIN; scrub local copy immediately after forwarding. */
        const char *pin_in = (args && xpc_get_type(args) == XPC_TYPE_DICTIONARY)
                                 ? xpc_dictionary_get_string(args, "pin")
                                 : NULL;
        if (!pin_in || strlen(pin_in) < 4 || strlen(pin_in) > 16) {
            xpc_dictionary_set_int64(reply, CT_KEY_ERROR, EINVAL);
            return;
        }
        char pin_buf[20];
        memset(pin_buf, 0, sizeof(pin_buf));
        snprintf(pin_buf, sizeof(pin_buf), "%s", pin_in);
        uint32_t st = 1;
        char rsp_json[1024];
        int rc = bbd_rpc(OP_SIM_VERIFY_PIN, pin_buf, (uint32_t)strlen(pin_buf),
                         &st, rsp_json, sizeof(rsp_json));
        cellular2_secure_zero(pin_buf, sizeof(pin_buf));
        if (rc == 0 && st == 0) {
            uint32_t mask = cellular2_ct_ingest_bbd_json(&g_ct, rsp_json, &g_pdp_hooks, NULL);
            emit_notifications_locked(mask);
            xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        } else {
            xpc_dictionary_set_int64(reply, "kCTSIMSupportSIMPINEntryAttemptsRemainingCount",
                                     (int64_t)g_ct.pin1_retries);
            xpc_dictionary_set_int64(reply, CT_KEY_ERROR, EACCES);
        }
        return;
    }

    /* 4. Registration, Operator, Signal Strength, Data Indicator */
    if (strcmp(op, "kRegistrationGetStatus") == 0 ||
        strcmp(op, "kRegistrationGetProperty") == 0 ||
        strcmp(op, "kRegistrationCopyInfo") == 0) {
        xpc_dictionary_set_string(reply, "kCTRegistrationStatus",
                                  cellular2_ct_reg_status_str(g_ct.reg_status));
        xpc_dictionary_set_string(reply, "kCTRegistrationOperatorName", g_ct.operator_name);
        xpc_dictionary_set_string(reply, "kCTRegistrationDataIndicator",
                                  cellular2_ct_data_indicator_str(g_ct.data_indicator));
        xpc_dictionary_set_string(reply, "kCTRegistrationDataStatus",
                                  cellular2_ct_data_status_str(&g_ct));
        xpc_dictionary_set_int64(reply, "kRegistrationSignalStrengthGraded", (int64_t)g_ct.signal_bars);
        xpc_dictionary_set_int64(reply, "kRegistrationSignalStrengthPercent", (int64_t)g_ct.signal_percent);
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }
    if (strcmp(op, "kRegistrationCopyOperatorName") == 0) {
        xpc_dictionary_set_string(reply, "kCTRegistrationOperatorName", g_ct.operator_name);
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }
    if (strcmp(op, "kRegistrationGetSignalStrength") == 0) {
        xpc_dictionary_set_int64(reply, "kCTIndicatorsSignalStrength", (int64_t)g_ct.signal_bars);
        xpc_dictionary_set_int64(reply, "kCTIndicatorsGradedSignalStrength", (int64_t)g_ct.signal_bars);
        xpc_dictionary_set_int64(reply, "kCTIndicatorsRawSignalStrength", (int64_t)g_ct.raw_rssi_dbm);
        xpc_dictionary_set_int64(reply, "kRegistrationSignalStrengthPercent", (int64_t)g_ct.signal_percent);
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }
    if (strcmp(op, "kRegistrationGetDataIndicator") == 0 ||
        strcmp(op, "kGetDataStatus") == 0) {
        xpc_dictionary_set_string(reply, "kCTRegistrationDataIndicator",
                                  cellular2_ct_data_indicator_str(g_ct.data_indicator));
        xpc_dictionary_set_string(reply, "kCTRegistrationDataStatus",
                                  cellular2_ct_data_status_str(&g_ct));
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }

    /* 5. Airplane Mode / Radio Module Power Toggle */
    if (strcmp(op, "kRadioModuleSetProperty") == 0) {
        if (args && xpc_get_type(args) == XPC_TYPE_DICTIONARY) {
            bool enable = xpc_dictionary_get_bool(args, "kRadioModuleEnable");
            uint32_t mask = cellular2_ct_set_airplane_mode(&g_ct, !enable, &g_pdp_hooks, NULL);
            emit_notifications_locked(mask);
        }
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }

    /* 6. Data Connection Start / Stop (routed through PDP state machine) */
    if (strcmp(op, "kDataConnectionStart") == 0) {
        const char *apn = (args && xpc_get_type(args) == XPC_TYPE_DICTIONARY)
                              ? xpc_dictionary_get_string(args, "apn")
                              : NULL;
        if (!apn || apn[0] == '\0') apn = "internet";
        cellular2_pdp_precond_t pre;
        cellular2_ct_get_pdp_precond(&g_ct, &pre);
        int rc = cellular2_pdp_activate(&g_ct.pdp, &g_pdp_hooks, NULL, &pre,
                                        apn, CELLULAR2_IP_FAMILY_IPV4);
        emit_notifications_locked(CT_NOTIFY_DATA_STATUS);
        xpc_dictionary_set_string(reply, "kCTRegistrationDataStatus",
                                  cellular2_ct_data_status_str(&g_ct));
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, rc == 0 ? 0 : EIO);
        return;
    }
    if (strcmp(op, "kDataConnectionStop") == 0) {
        int rc = cellular2_pdp_deactivate(&g_ct.pdp, &g_pdp_hooks, NULL);
        emit_notifications_locked(CT_NOTIFY_DATA_STATUS);
        xpc_dictionary_set_string(reply, "kCTRegistrationDataStatus",
                                  cellular2_ct_data_status_str(&g_ct));
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, rc == 0 ? 0 : EIO);
        return;
    }

    /* 7. Safe empty-success replies for iOS 6-only keys (call history, legacy RAT) */
    if (strncmp(op, "kCallHistory", 12) == 0 ||
        strncmp(op, "kCTCallHistory", 14) == 0 ||
        strncmp(op, "kCTRegistrationRATSelection", 27) == 0 ||
        strncmp(op, "kSettingsModel", 14) == 0) {
        xpc_dictionary_set_int64(reply, CT_KEY_ERROR, 0);
        return;
    }

    /* Unknown request: return ENOTSUP honestly without hanging caller */
    xpc_dictionary_set_int64(reply, CT_KEY_ERROR, ENOTSUP);
}

/* =========================================================================
 * Background Poll Thread (syncs with cellular_bbd2 every 5s)
 * ========================================================================= */

static void sync_from_bbd_once(void) {
    pthread_mutex_lock(&g_lock);
    if (off_switch_active()) {
        uint32_t mask = cellular2_ct_apply_off_switch(&g_ct, &g_pdp_hooks, NULL);
        emit_notifications_locked(mask);
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_force_honest_only) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    pthread_mutex_unlock(&g_lock);

    uint32_t st = 1;
    char json[2048];
    int rc = bbd_rpc(OP_GET_STATUS, NULL, 0, &st, json, sizeof(json));

    pthread_mutex_lock(&g_lock);
    uint32_t mask = CT_NOTIFY_NONE;
    if (rc == 0 && st == 0) {
        mask = cellular2_ct_ingest_bbd_json(&g_ct, json, &g_pdp_hooks, NULL);
    } else {
        mask = cellular2_ct_apply_modem_absent(&g_ct, &g_pdp_hooks, NULL);
    }
    emit_notifications_locked(mask);
    pthread_mutex_unlock(&g_lock);
}

static void *poll_thread(void *arg) {
    (void)arg;
    while (!g_stop) {
        sync_from_bbd_once();
        for (unsigned i = 0; i < POLL_INTERVAL_SEC && !g_stop; i++) {
            sleep(1);
        }
    }
    return NULL;
}

/* =========================================================================
 * Main Entry Point
 * ========================================================================= */

static void print_status_json(void) {
    char out[2048];
    pthread_mutex_lock(&g_lock);
    int n = cellular2_ct_to_json(&g_ct, out, sizeof(out));
    pthread_mutex_unlock(&g_lock);
    if (n > 0) {
        puts(out);
    }
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    cellular2_ct_init(&g_ct);

    bool oneshot_status = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--status") == 0) {
            oneshot_status = true;
        } else if (strcmp(argv[i], "--honest-state=absent") == 0) {
            g_force_honest_only = true;
            (void)cellular2_ct_apply_modem_absent(&g_ct, NULL, NULL);
        } else if (strcmp(argv[i], "--honest-state=nosim") == 0) {
            g_force_honest_only = true;
            (void)cellular2_ct_apply_no_sim(&g_ct, NULL, NULL);
        } else if (strcmp(argv[i], "--honest-state=searching") == 0) {
            g_force_honest_only = true;
            g_ct.modem_status = CT_MODEM_READY;
            g_ct.sim_status = CT_SIM_READY;
            (void)cellular2_ct_apply_searching(&g_ct);
        } else if (strcmp(argv[i], "--honest-state=airplane") == 0) {
            g_force_honest_only = true;
            (void)cellular2_ct_set_airplane_mode(&g_ct, true, NULL, NULL);
        }
    }

    if (oneshot_status) {
        sync_from_bbd_once();
        print_status_json();
        return 0;
    }

    if (off_switch_active()) {
        LOG("off-switch present (%s or %s); serving honest off-switch state",
            CELLULAR2_BBD_OFF_SWITCH, CELLULAR2_CC_OFF_SWITCH);
        (void)cellular2_ct_apply_off_switch(&g_ct, NULL, NULL);
    }

    dispatch_queue_t q = dispatch_queue_create("com.skeuse.cellular2.ccbridge", NULL);
    xpc_connection_t listener = xpc_connection_create_mach_service(
        CT_MACH_SVC_XPC, q, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener) {
        LOG("xpc_connection_create_mach_service(%s) failed", CT_MACH_SVC_XPC);
        return 1;
    }

    xpc_connection_set_event_handler(listener, ^(xpc_object_t event) {
        xpc_type_t t = xpc_get_type(event);
        if (t == XPC_TYPE_CONNECTION) {
            xpc_connection_t peer = (xpc_connection_t)event;
            pthread_mutex_lock(&g_lock);
            peer_add_locked(peer);
            pthread_mutex_unlock(&g_lock);

            xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
                xpc_type_t mt = xpc_get_type(msg);
                if (mt == XPC_TYPE_DICTIONARY) {
                    xpc_object_t reply = xpc_dictionary_create_reply(msg);
                    if (reply) {
                        pthread_mutex_lock(&g_lock);
                        handle_xpc_request_locked(msg, reply);
                        pthread_mutex_unlock(&g_lock);
                        xpc_connection_send_message(peer, reply);
                        xpc_release(reply);
                    }
                } else if (mt == XPC_TYPE_ERROR) {
                    pthread_mutex_lock(&g_lock);
                    peer_remove_locked(peer);
                    pthread_mutex_unlock(&g_lock);
                }
            });
            xpc_connection_resume(peer);
        }
    });
    xpc_connection_resume(listener);

    pthread_t th;
    if (pthread_create(&th, NULL, poll_thread, NULL) == 0) {
        pthread_detach(th);
    }

    LOG("listening on %s (honest_only=%d)", CT_MACH_SVC_XPC, g_force_honest_only ? 1 : 0);
    dispatch_main();
    return 0;
}
