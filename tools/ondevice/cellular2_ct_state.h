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

/* cellular2_ct_state.h — CoreTelephony (CT) server-side state machine & honest status
 * reporting for Project SkeuSE (Round 21b cellular2). */

#ifndef SKEUSE_CELLULAR2_CT_STATE_H
#define SKEUSE_CELLULAR2_CT_STATE_H

#include "cellular2_pdp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Verified iOS 6.1.4 CoreTelephony.framework Constants
 * (dyld_shared_cache_armv7s VA 0x3178a000, __cstring 0x317ce4ec)
 * ========================================================================= */

/* Mach / XPC services */
#define CT_MACH_SVC_XPC                 "com.apple.commcenter.xpc"
#define CT_MACH_SVC_LEGACY              "com.apple.commcenter"

/* XPC envelope keys */
#define CT_KEY_REQUEST                  "kRequest"
#define CT_KEY_ARGS                     "kArgs"
#define CT_KEY_ERROR                    "kError"
#define CT_KEY_EVENT                    "kEvent"
#define CT_KEY_NAME                     "kName"
#define CT_KEY_NOTIF_EVENT              "kNotificationEvent"
#define CT_KEY_NOTIF_DICT               "kNotificationDict"

/* Darwin notification names (notify_post) */
#define CT_DARWIN_NOTIFY_VOICEMAIL      "com.apple.voicemail.changed"
#define CT_DARWIN_NOTIFY_STATUS         "com.apple.coretelephony.status"
#define CT_DARWIN_NOTIFY_COMMCENTER     "com.apple.commcenter.status"

/* CoreTelephony XPC / CFNotification event names */
#define CT_NOTIF_SIM_STATUS             "kCTSIMSupportSIMStatusChangeNotification"
#define CT_NOTIF_SIM_TRAY               "kCTSIMSupportSIMTrayStatusNotification"
#define CT_NOTIF_REG_STATUS             "kCTRegistrationStatusChangedNotification"
#define CT_NOTIF_OPERATOR_NAME          "kCTRegistrationOperatorNameChangedNotification"
#define CT_NOTIF_SIGNAL_STRENGTH        "kCTIndicatorsSignalStrengthNotification"
#define CT_NOTIF_DATA_STATUS            "kCTRegistrationDataStatusChangedNotification"
#define CT_NOTIF_POSTPONEMENT           "kCTPostponementStatusChangeNotification"

/* SIM status strings */
#define CT_SIM_STR_NOT_INSERTED         "kCTSIMSupportSIMStatusNotInserted"
#define CT_SIM_STR_NOT_READY            "kCTSIMSupportSIMStatusNotReady"
#define CT_SIM_STR_READY                "kCTSIMSupportSIMStatusReady"
#define CT_SIM_STR_PIN_LOCKED           "kCTSIMSupportSIMStatusPINLocked"
#define CT_SIM_STR_PUK_LOCKED           "kCTSIMSupportSIMStatusPUKLocked"
#define CT_SIM_STR_MEMORY_FAILURE       "kCTSIMSupportSIMStatusMemoryFailure"

/* SIM tray status strings */
#define CT_TRAY_STR_UNKNOWN             "kCTSIMSupportSIMTrayStatusUnknown"
#define CT_TRAY_STR_ABSENT              "kCTSIMSupportSIMTrayAbsent"
#define CT_TRAY_STR_INSERTED_NO_SIM     "kCTSIMSupportSIMTrayInsertedNoSIM"
#define CT_TRAY_STR_INSERTED_WITH_SIM   "kCTSIMSupportSIMTrayInsertedWithSIM"

/* Registration status strings */
#define CT_REG_STR_NOT_REGISTERED       "kCTRegistrationStatusNotRegistered"
#define CT_REG_STR_SEARCHING            "kCTRegistrationStatusSearching"
#define CT_REG_STR_REGISTERED_HOME      "kCTRegistrationStatusRegisteredHome"
#define CT_REG_STR_REGISTERED_ROAMING   "kCTRegistrationStatusRegisteredRoaming"
#define CT_REG_STR_DENIED               "kCTRegistrationStatusDenied"
#define CT_REG_STR_EMERGENCY_ONLY       "kCTRegistrationStatusEmergencyOnly"
#define CT_REG_STR_UNKNOWN              "kCTRegistrationStatusUnknown"

/* Data indicator strings */
#define CT_DATA_IND_STR_NONE            "kCTRegistrationDataIndicatorNone"
#define CT_DATA_IND_STR_2G              "kCTRegistrationDataIndicator2G"
#define CT_DATA_IND_STR_2_5G            "kCTRegistrationDataIndicator2_5G"
#define CT_DATA_IND_STR_3G              "kCTRegistrationDataIndicator3G"
#define CT_DATA_IND_STR_H_PLUS          "kCTRegistrationDataIndicatorH_Plus"
#define CT_DATA_IND_STR_4G              "kCTRegistrationDataIndicator4G"

/* Data status strings */
#define CT_DATA_STAT_STR_UNATTACHED     "kCTRegistrationDataStatusUnattached"
#define CT_DATA_STAT_STR_ATTACHED       "kCTRegistrationDataStatusAttached"
#define CT_DATA_STAT_STR_ACTIVE         "kCTRegistrationDataStatusAttachedAndActive"

/* Postponement status strings */
#define CT_POSTP_STR_NOT_READY          "kCTPostponementStatusNotReady"
#define CT_POSTP_STR_READY              "kCTPostponementStatusReady"
#define CT_POSTP_STR_ACTIVATED          "kCTPostponementStatusActivated"
#define CT_POSTP_STR_ERR_NO_SIM         "kCTPostponementStatusErrorSIMNotPresent"

/* Off-switch paths (security / safety opt-out) */
#define CELLULAR2_BBD_OFF_SWITCH        "/private/var/tmp/skeuse_no_bbd"
#define CELLULAR2_CC_OFF_SWITCH         "/private/var/tmp/skeuse_no_ccbridge"
#define CELLULAR2_BBD_SOCK_PATH         "/var/run/skeuse_bbd.sock"

/* =========================================================================
 * Server-Side State Enums & Structures
 * ========================================================================= */

typedef enum {
    CT_MODEM_ABSENT = 0,
    CT_MODEM_OFF_SWITCH,
    CT_MODEM_AIRPLANE_MODE,
    CT_MODEM_BOOTING,
    CT_MODEM_READY,
    CT_MODEM_ERROR
} ct_modem_status_t;

typedef enum {
    CT_SIM_NOT_READY = 0,
    CT_SIM_NOT_INSERTED,
    CT_SIM_PIN_LOCKED,
    CT_SIM_PUK_LOCKED,
    CT_SIM_READY,
    CT_SIM_ERROR
} ct_sim_status_t;

typedef enum {
    CT_TRAY_UNKNOWN = 0,
    CT_TRAY_ABSENT,
    CT_TRAY_INSERTED_NO_SIM,
    CT_TRAY_INSERTED_WITH_SIM
} ct_sim_tray_t;

typedef enum {
    CT_REG_NOT_REGISTERED = 0,
    CT_REG_SEARCHING,
    CT_REG_REGISTERED_HOME,
    CT_REG_REGISTERED_ROAMING,
    CT_REG_DENIED,
    CT_REG_EMERGENCY_ONLY,
    CT_REG_UNKNOWN
} ct_reg_status_t;

typedef enum {
    CT_DATA_IND_NONE = 0,
    CT_DATA_IND_2G,
    CT_DATA_IND_2_5G,
    CT_DATA_IND_3G,
    CT_DATA_IND_H_PLUS,
    CT_DATA_IND_4G
} ct_data_indicator_t;

typedef enum {
    CT_POSTPONEMENT_NOT_READY = 0,
    CT_POSTPONEMENT_READY,
    CT_POSTPONEMENT_ACTIVATED,
    CT_POSTPONEMENT_ERR_SIM_NOT_PRESENT
} ct_postponement_t;

/* Bitmask of notifications triggered by a state transition */
typedef enum {
    CT_NOTIFY_NONE          = 0u,
    CT_NOTIFY_SIM_STATUS    = (1u << 0),
    CT_NOTIFY_SIM_TRAY      = (1u << 1),
    CT_NOTIFY_REG_STATUS    = (1u << 2),
    CT_NOTIFY_OPERATOR      = (1u << 3),
    CT_NOTIFY_SIGNAL        = (1u << 4),
    CT_NOTIFY_DATA_STATUS   = (1u << 5),
    CT_NOTIFY_POSTPONEMENT  = (1u << 6)
} ct_notify_mask_t;

typedef struct {
    ct_modem_status_t   modem_status;
    bool                airplane_mode;
    bool                cellular_data_enabled;
    bool                off_switch_active;

    /* Hardware identity — NEVER forged; empty unless reported by live modem */
    char                imei[32];
    char                meid[32];
    char                baseband_version[128];

    /* SIM state — NEVER forged; empty unless reported by live SIM */
    ct_sim_status_t     sim_status;
    ct_sim_tray_t       sim_tray;
    uint8_t             pin1_retries;
    uint8_t             puk1_retries;
    char                iccid[32];
    char                imsi[24];

    /* Registration & signal state */
    ct_reg_status_t     reg_status;
    bool                cs_attached;
    bool                ps_attached;
    ct_data_indicator_t data_indicator;
    char                operator_name[64];
    uint16_t            mcc;
    uint16_t            mnc;
    int16_t             raw_rssi_dbm;
    int16_t             raw_rsrp_dbm;
    uint8_t             signal_bars;       /* 0..5 */
    uint8_t             signal_percent;    /* 0..100 */

    /* Postponement / activation status */
    ct_postponement_t   postponement;

    /* PDP context state machine */
    cellular2_pdp_t     pdp;

    /* Revision counter incremented on any state mutation */
    uint64_t            revision;
} cellular2_ct_state_t;

/* =========================================================================
 * API
 * ========================================================================= */

/* Securely zero sensitive buffers (e.g. SIM PINs) without compiler dead-store elimination. */
void cellular2_secure_zero(void *ptr, size_t len);

/* Initialize CT server state to honest default: Modem Absent, No SIM, 0 bars, PDP IDLE. */
void cellular2_ct_init(cellular2_ct_state_t *ct);

/* String mappers (exact iOS 6.1.4 CoreTelephony constants) */
const char *cellular2_ct_modem_status_name(ct_modem_status_t st);
const char *cellular2_ct_sim_status_str(ct_sim_status_t st);
const char *cellular2_ct_sim_tray_str(ct_sim_tray_t st);
const char *cellular2_ct_reg_status_str(ct_reg_status_t st);
const char *cellular2_ct_data_indicator_str(ct_data_indicator_t ind);
const char *cellular2_ct_data_status_str(const cellular2_ct_state_t *ct);
const char *cellular2_ct_postponement_str(ct_postponement_t st);

/* Honest state setters (all return ct_notify_mask_t bitmask of changed domains). */
uint32_t cellular2_ct_apply_modem_absent(cellular2_ct_state_t *ct,
                                         const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);
uint32_t cellular2_ct_apply_off_switch(cellular2_ct_state_t *ct,
                                       const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);
uint32_t cellular2_ct_set_airplane_mode(cellular2_ct_state_t *ct, bool enabled,
                                        const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);
uint32_t cellular2_ct_apply_no_sim(cellular2_ct_state_t *ct,
                                   const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);
uint32_t cellular2_ct_apply_searching(cellular2_ct_state_t *ct);
uint32_t cellular2_ct_set_cellular_data_enabled(cellular2_ct_state_t *ct, bool enabled,
                                                const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);

/* Ingest a JSON status payload from `cellular_bbd2` (OP_GET_STATUS / OP_REFRESH_NET).
 * Updates CT state honestly from live modem fields without forging missing IDs. */
uint32_t cellular2_ct_ingest_bbd_json(cellular2_ct_state_t *ct, const char *json,
                                      const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx);

/* Fill PDP preconditions from current CT state. */
void cellular2_ct_get_pdp_precond(const cellular2_ct_state_t *ct, cellular2_pdp_precond_t *out);

/* Serialize full CT server state (including nested PDP state) as JSON. */
int cellular2_ct_to_json(const cellular2_ct_state_t *ct, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* SKEUSE_CELLULAR2_CT_STATE_H */
