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

/*
 * cellular2_ct_state.c — CoreTelephony server-side state & honest status reporting
 *                        (Round 21b cellular2).
 */

#include "cellular2_ct_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cellular2_secure_zero(void *ptr, size_t len) {
    if (!ptr || len == 0) return;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (len--) {
        *p++ = 0;
    }
}

const char *cellular2_ct_modem_status_name(ct_modem_status_t st) {
    switch (st) {
    case CT_MODEM_ABSENT:        return "Modem Absent";
    case CT_MODEM_OFF_SWITCH:    return "Off-Switch Active";
    case CT_MODEM_AIRPLANE_MODE: return "Airplane Mode";
    case CT_MODEM_BOOTING:       return "Modem Booting";
    case CT_MODEM_READY:         return "Modem Ready";
    case CT_MODEM_ERROR:         return "Modem Error";
    default:                     return "Unknown";
    }
}

const char *cellular2_ct_sim_status_str(ct_sim_status_t st) {
    switch (st) {
    case CT_SIM_NOT_INSERTED: return CT_SIM_STR_NOT_INSERTED;
    case CT_SIM_PIN_LOCKED:   return CT_SIM_STR_PIN_LOCKED;
    case CT_SIM_PUK_LOCKED:   return CT_SIM_STR_PUK_LOCKED;
    case CT_SIM_READY:        return CT_SIM_STR_READY;
    case CT_SIM_ERROR:        return CT_SIM_STR_MEMORY_FAILURE;
    case CT_SIM_NOT_READY:
    default:                  return CT_SIM_STR_NOT_READY;
    }
}

const char *cellular2_ct_sim_tray_str(ct_sim_tray_t st) {
    switch (st) {
    case CT_TRAY_ABSENT:            return CT_TRAY_STR_ABSENT;
    case CT_TRAY_INSERTED_NO_SIM:   return CT_TRAY_STR_INSERTED_NO_SIM;
    case CT_TRAY_INSERTED_WITH_SIM: return CT_TRAY_STR_INSERTED_WITH_SIM;
    case CT_TRAY_UNKNOWN:
    default:                        return CT_TRAY_STR_UNKNOWN;
    }
}

const char *cellular2_ct_reg_status_str(ct_reg_status_t st) {
    switch (st) {
    case CT_REG_NOT_REGISTERED:     return CT_REG_STR_NOT_REGISTERED;
    case CT_REG_SEARCHING:          return CT_REG_STR_SEARCHING;
    case CT_REG_REGISTERED_HOME:    return CT_REG_STR_REGISTERED_HOME;
    case CT_REG_REGISTERED_ROAMING: return CT_REG_STR_REGISTERED_ROAMING;
    case CT_REG_DENIED:             return CT_REG_STR_DENIED;
    case CT_REG_EMERGENCY_ONLY:     return CT_REG_STR_EMERGENCY_ONLY;
    case CT_REG_UNKNOWN:
    default:                        return CT_REG_STR_UNKNOWN;
    }
}

const char *cellular2_ct_data_indicator_str(ct_data_indicator_t ind) {
    switch (ind) {
    case CT_DATA_IND_2G:     return CT_DATA_IND_STR_2G;
    case CT_DATA_IND_2_5G:   return CT_DATA_IND_STR_2_5G;
    case CT_DATA_IND_3G:     return CT_DATA_IND_STR_3G;
    case CT_DATA_IND_H_PLUS: return CT_DATA_IND_STR_H_PLUS;
    case CT_DATA_IND_4G:     return CT_DATA_IND_STR_4G;
    case CT_DATA_IND_NONE:
    default:                 return CT_DATA_IND_STR_NONE;
    }
}

const char *cellular2_ct_data_status_str(const cellular2_ct_state_t *ct) {
    if (!ct) return CT_DATA_STAT_STR_UNATTACHED;
    if (ct->airplane_mode || ct->modem_status != CT_MODEM_READY) {
        return CT_DATA_STAT_STR_UNATTACHED;
    }
    if (ct->pdp.state == PDP_STATE_ACTIVE) {
        return CT_DATA_STAT_STR_ACTIVE;
    }
    if (ct->ps_attached &&
        (ct->reg_status == CT_REG_REGISTERED_HOME ||
         ct->reg_status == CT_REG_REGISTERED_ROAMING)) {
        return CT_DATA_STAT_STR_ATTACHED;
    }
    return CT_DATA_STAT_STR_UNATTACHED;
}

const char *cellular2_ct_postponement_str(ct_postponement_t st) {
    switch (st) {
    case CT_POSTPONEMENT_READY:               return CT_POSTP_STR_READY;
    case CT_POSTPONEMENT_ACTIVATED:           return CT_POSTP_STR_ACTIVATED;
    case CT_POSTPONEMENT_ERR_SIM_NOT_PRESENT: return CT_POSTP_STR_ERR_NO_SIM;
    case CT_POSTPONEMENT_NOT_READY:
    default:                                  return CT_POSTP_STR_NOT_READY;
    }
}

void cellular2_ct_init(cellular2_ct_state_t *ct) {
    if (!ct) return;
    memset(ct, 0, sizeof(*ct));
    ct->modem_status = CT_MODEM_ABSENT;
    ct->cellular_data_enabled = true;
    ct->sim_status = CT_SIM_NOT_READY;
    ct->sim_tray = CT_TRAY_UNKNOWN;
    ct->reg_status = CT_REG_NOT_REGISTERED;
    ct->data_indicator = CT_DATA_IND_NONE;
    ct->postponement = CT_POSTPONEMENT_NOT_READY;
    cellular2_pdp_init(&ct->pdp, CELLULAR2_PDP_DEFAULT_IF);
}

static uint32_t diff_state(const cellular2_ct_state_t *before, const cellular2_ct_state_t *after) {
    uint32_t mask = CT_NOTIFY_NONE;
    if (before->sim_status != after->sim_status ||
        strcmp(before->iccid, after->iccid) != 0 ||
        strcmp(before->imsi, after->imsi) != 0) {
        mask |= CT_NOTIFY_SIM_STATUS;
    }
    if (before->sim_tray != after->sim_tray) {
        mask |= CT_NOTIFY_SIM_TRAY;
    }
    if (before->reg_status != after->reg_status ||
        before->modem_status != after->modem_status ||
        before->airplane_mode != after->airplane_mode) {
        mask |= CT_NOTIFY_REG_STATUS;
    }
    if (strcmp(before->operator_name, after->operator_name) != 0 ||
        before->mcc != after->mcc || before->mnc != after->mnc) {
        mask |= CT_NOTIFY_OPERATOR;
    }
    if (before->signal_bars != after->signal_bars ||
        before->raw_rssi_dbm != after->raw_rssi_dbm ||
        before->raw_rsrp_dbm != after->raw_rsrp_dbm) {
        mask |= CT_NOTIFY_SIGNAL;
    }
    if (before->data_indicator != after->data_indicator ||
        before->ps_attached != after->ps_attached ||
        before->pdp.state != after->pdp.state) {
        mask |= CT_NOTIFY_DATA_STATUS;
    }
    if (before->postponement != after->postponement) {
        mask |= CT_NOTIFY_POSTPONEMENT;
    }
    return mask;
}

static void clear_radio_signal_and_reg(cellular2_ct_state_t *ct) {
    ct->reg_status = CT_REG_NOT_REGISTERED;
    ct->cs_attached = false;
    ct->ps_attached = false;
    ct->data_indicator = CT_DATA_IND_NONE;
    ct->operator_name[0] = '\0';
    ct->mcc = 0;
    ct->mnc = 0;
    ct->raw_rssi_dbm = 0;
    ct->raw_rsrp_dbm = 0;
    ct->signal_bars = 0;
    ct->signal_percent = 0;
}

static void clear_sim_ids(cellular2_ct_state_t *ct) {
    ct->iccid[0] = '\0';
    ct->imsi[0] = '\0';
    ct->pin1_retries = 0;
    ct->puk1_retries = 0;
}

static void clear_hw_ids(cellular2_ct_state_t *ct) {
    ct->imei[0] = '\0';
    ct->meid[0] = '\0';
    ct->baseband_version[0] = '\0';
}

uint32_t cellular2_ct_apply_modem_absent(cellular2_ct_state_t *ct,
                                         const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct) return CT_NOTIFY_NONE;
    cellular2_ct_state_t before = *ct;

    ct->modem_status = CT_MODEM_ABSENT;
    ct->off_switch_active = false;
    clear_hw_ids(ct);
    clear_sim_ids(ct);
    clear_radio_signal_and_reg(ct);
    ct->sim_status = CT_SIM_NOT_READY;
    ct->sim_tray = CT_TRAY_UNKNOWN;
    ct->postponement = CT_POSTPONEMENT_NOT_READY;
    cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_MODEM_ABSENT);

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

uint32_t cellular2_ct_apply_off_switch(cellular2_ct_state_t *ct,
                                       const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct) return CT_NOTIFY_NONE;
    cellular2_ct_state_t before = *ct;

    ct->modem_status = CT_MODEM_OFF_SWITCH;
    ct->off_switch_active = true;
    clear_hw_ids(ct);
    clear_sim_ids(ct);
    clear_radio_signal_and_reg(ct);
    ct->sim_status = CT_SIM_NOT_READY;
    ct->sim_tray = CT_TRAY_UNKNOWN;
    ct->postponement = CT_POSTPONEMENT_NOT_READY;
    cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_OFF_SWITCH);

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

uint32_t cellular2_ct_set_airplane_mode(cellular2_ct_state_t *ct, bool enabled,
                                        const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct) return CT_NOTIFY_NONE;
    cellular2_ct_state_t before = *ct;

    ct->airplane_mode = enabled;
    if (enabled) {
        if (!ct->off_switch_active && ct->modem_status != CT_MODEM_ABSENT) {
            ct->modem_status = CT_MODEM_AIRPLANE_MODE;
        }
        clear_radio_signal_and_reg(ct);
        cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_AIRPLANE_MODE);
    } else {
        if (ct->modem_status == CT_MODEM_AIRPLANE_MODE) {
            ct->modem_status = CT_MODEM_READY;
            if (ct->sim_status == CT_SIM_READY) {
                ct->reg_status = CT_REG_SEARCHING;
            }
        }
    }

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

uint32_t cellular2_ct_apply_no_sim(cellular2_ct_state_t *ct,
                                   const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct) return CT_NOTIFY_NONE;
    cellular2_ct_state_t before = *ct;

    clear_sim_ids(ct);
    clear_radio_signal_and_reg(ct);
    ct->sim_status = CT_SIM_NOT_INSERTED;
    ct->sim_tray = CT_TRAY_INSERTED_NO_SIM;
    ct->postponement = CT_POSTPONEMENT_ERR_SIM_NOT_PRESENT;
    cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_NO_SIM);

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

uint32_t cellular2_ct_apply_searching(cellular2_ct_state_t *ct) {
    if (!ct) return CT_NOTIFY_NONE;
    if (ct->airplane_mode || ct->off_switch_active || ct->modem_status == CT_MODEM_ABSENT) {
        return CT_NOTIFY_NONE;
    }
    cellular2_ct_state_t before = *ct;

    clear_radio_signal_and_reg(ct);
    ct->reg_status = CT_REG_SEARCHING;

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

uint32_t cellular2_ct_set_cellular_data_enabled(cellular2_ct_state_t *ct, bool enabled,
                                                const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct) return CT_NOTIFY_NONE;
    cellular2_ct_state_t before = *ct;

    ct->cellular_data_enabled = enabled;
    if (!enabled && ct->pdp.state == PDP_STATE_ACTIVE) {
        (void)cellular2_pdp_deactivate(&ct->pdp, pdp_hooks, hook_ctx);
    }

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

/* =========================================================================
 * Minimal Bounds-Checked JSON Field Extractors (for cellular_bbd2 replies)
 * ========================================================================= */

static const char *json_find_key_in_range(const char *start, const char *end, const char *key) {
    if (!start || !end || !key) return NULL;
    char pat[64];
    int plen = snprintf(pat, sizeof(pat), "\"%s\":", key);
    if (plen <= 0 || (size_t)plen >= sizeof(pat)) return NULL;

    const char *p = start;
    while (p < end) {
        const char *hit = strstr(p, pat);
        if (!hit || hit >= end) return NULL;
        const char *val = hit + plen;
        while (val < end && (*val == ' ' || *val == '\t')) val++;
        return val;
    }
    return NULL;
}

static bool json_find_section(const char *json, const char *sec, const char **out_s, const char **out_e) {
    const char *end = json + strlen(json);
    const char *v = json_find_key_in_range(json, end, sec);
    if (!v || *v != '{') return false;
    int depth = 0;
    bool in_str = false;
    const char *p = v;
    while (p < end) {
        char c = *p++;
        if (c == '"' && (p - 2 < v || *(p - 2) != '\\')) {
            in_str = !in_str;
        } else if (!in_str) {
            if (c == '{') depth++;
            else if (c == '}') {
                depth--;
                if (depth == 0) {
                    *out_s = v;
                    *out_e = p;
                    return true;
                }
            }
        }
    }
    return false;
}

static bool json_get_str(const char *s, const char *e, const char *key, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    const char *v = json_find_key_in_range(s, e, key);
    if (!v || v >= e || *v != '"') return false;
    v++;
    size_t i = 0;
    while (v < e && *v != '"') {
        if (*v == '\\' && v + 1 < e) v++;
        if (i + 1 < cap) out[i++] = *v;
        v++;
    }
    out[i] = '\0';
    return true;
}

static bool json_get_int(const char *s, const char *e, const char *key, long *out) {
    if (!out) return false;
    const char *v = json_find_key_in_range(s, e, key);
    if (!v || v >= e) return false;
    char *endp = NULL;
    long val = strtol(v, &endp, 10);
    if (endp == v) return false;
    *out = val;
    return true;
}

static bool json_get_bool(const char *s, const char *e, const char *key, bool *out) {
    if (!out) return false;
    const char *v = json_find_key_in_range(s, e, key);
    if (!v || v >= e) return false;
    if ((size_t)(e - v) >= 4 && strncmp(v, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if ((size_t)(e - v) >= 5 && strncmp(v, "false", 5) == 0) {
        *out = false;
        return true;
    }
    return false;
}

static ct_data_indicator_t map_rat_to_indicator(const char *rat) {
    if (!rat || rat[0] == '\0') return CT_DATA_IND_NONE;
    if (strcmp(rat, "LTE") == 0) return CT_DATA_IND_4G;
    if (strcmp(rat, "UMTS") == 0 || strcmp(rat, "WCDMA") == 0) return CT_DATA_IND_3G;
    if (strcmp(rat, "HSPA+") == 0) return CT_DATA_IND_H_PLUS;
    if (strcmp(rat, "GSM") == 0 || strcmp(rat, "GPRS") == 0) return CT_DATA_IND_2G;
    if (strcmp(rat, "EDGE") == 0) return CT_DATA_IND_2_5G;
    return CT_DATA_IND_NONE;
}

uint32_t cellular2_ct_ingest_bbd_json(cellular2_ct_state_t *ct, const char *json,
                                      const cellular2_pdp_hooks_t *pdp_hooks, void *hook_ctx) {
    if (!ct || !json || json[0] != '{') return CT_NOTIFY_NONE;
    const char *end = json + strlen(json);

    /* Check off-switch first */
    bool off_sw = false;
    if (json_get_bool(json, end, "off_switch", &off_sw) && off_sw) {
        return cellular2_ct_apply_off_switch(ct, pdp_hooks, hook_ctx);
    }

    char bb_state[32] = "";
    if (!json_get_str(json, end, "state", bb_state, sizeof(bb_state))) {
        return CT_NOTIFY_NONE;
    }

    if (strcmp(bb_state, "OFF") == 0) {
        return cellular2_ct_apply_modem_absent(ct, pdp_hooks, hook_ctx);
    }

    cellular2_ct_state_t before = *ct;
    ct->off_switch_active = false;

    if (strcmp(bb_state, "ERROR") == 0) {
        ct->modem_status = CT_MODEM_ERROR;
    } else if (strcmp(bb_state, "POWERING") == 0 ||
               strcmp(bb_state, "HSIC_WAIT") == 0 ||
               strcmp(bb_state, "QMI_CTL") == 0) {
        ct->modem_status = CT_MODEM_BOOTING;
    } else {
        ct->modem_status = ct->airplane_mode ? CT_MODEM_AIRPLANE_MODE : CT_MODEM_READY;
    }

    /* Parse DMS section (live hardware IDs only — never forged) */
    const char *s = NULL, *e = NULL;
    if (json_find_section(json, "dms", &s, &e)) {
        (void)json_get_str(s, e, "imei", ct->imei, sizeof(ct->imei));
        (void)json_get_str(s, e, "meid", ct->meid, sizeof(ct->meid));
        (void)json_get_str(s, e, "rev_id", ct->baseband_version, sizeof(ct->baseband_version));
    }

    /* Parse UIM section */
    if (json_find_section(json, "uim", &s, &e)) {
        char uim_stat[32] = "";
        bool sim_present = false, sim_ready = false;
        long pin_ret = 0;
        (void)json_get_str(s, e, "status", uim_stat, sizeof(uim_stat));
        (void)json_get_bool(s, e, "present", &sim_present);
        (void)json_get_bool(s, e, "ready", &sim_ready);
        (void)json_get_int(s, e, "pin1_retries", &pin_ret);
        ct->pin1_retries = (pin_ret >= 0 && pin_ret <= 255) ? (uint8_t)pin_ret : 0;

        if (!sim_present || strcmp(uim_stat, "NotInserted") == 0) {
            ct->sim_status = CT_SIM_NOT_INSERTED;
            ct->sim_tray = CT_TRAY_INSERTED_NO_SIM;
            clear_sim_ids(ct);
        } else if (strcmp(uim_stat, "PINLocked") == 0) {
            ct->sim_status = CT_SIM_PIN_LOCKED;
            ct->sim_tray = CT_TRAY_INSERTED_WITH_SIM;
            ct->iccid[0] = '\0';
            ct->imsi[0] = '\0';
        } else if (strcmp(uim_stat, "PUKLocked") == 0) {
            ct->sim_status = CT_SIM_PUK_LOCKED;
            ct->sim_tray = CT_TRAY_INSERTED_WITH_SIM;
            ct->iccid[0] = '\0';
            ct->imsi[0] = '\0';
        } else if (sim_ready || strcmp(uim_stat, "Ready") == 0) {
            ct->sim_status = CT_SIM_READY;
            ct->sim_tray = CT_TRAY_INSERTED_WITH_SIM;
            (void)json_get_str(s, e, "iccid", ct->iccid, sizeof(ct->iccid));
            (void)json_get_str(s, e, "imsi", ct->imsi, sizeof(ct->imsi));
        } else {
            ct->sim_status = CT_SIM_NOT_READY;
            ct->sim_tray = CT_TRAY_UNKNOWN;
        }
    }

    /* Postponement status: only Activated if genuine IMEI is non-empty and SIM is not absent */
    if (ct->sim_status == CT_SIM_NOT_INSERTED) {
        ct->postponement = CT_POSTPONEMENT_ERR_SIM_NOT_PRESENT;
    } else if (ct->imei[0] != '\0' && ct->sim_status == CT_SIM_READY) {
        ct->postponement = CT_POSTPONEMENT_ACTIVATED;
    } else if (ct->imei[0] != '\0') {
        ct->postponement = CT_POSTPONEMENT_READY;
    } else {
        ct->postponement = CT_POSTPONEMENT_NOT_READY;
    }

    /* Parse NAS section (respecting Airplane Mode & SIM readiness) */
    if (ct->airplane_mode || ct->modem_status != CT_MODEM_READY || ct->sim_status != CT_SIM_READY) {
        clear_radio_signal_and_reg(ct);
        if (ct->sim_status == CT_SIM_NOT_INSERTED) {
            cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_NO_SIM);
        } else if (ct->airplane_mode) {
            cellular2_pdp_handle_link_loss(&ct->pdp, pdp_hooks, hook_ctx, PDP_ERR_AIRPLANE_MODE);
        }
    } else if (json_find_section(json, "nas", &s, &e)) {
        char reg[32] = "", rat[24] = "";
        long cs_att = 0, ps_att = 0, mcc = 0, mnc = 0, rssi = 0, rsrp = 0, bars = 0;
        (void)json_get_str(s, e, "reg", reg, sizeof(reg));
        (void)json_get_str(s, e, "rat", rat, sizeof(rat));
        (void)json_get_int(s, e, "cs_attach", &cs_att);
        (void)json_get_int(s, e, "ps_attach", &ps_att);
        (void)json_get_int(s, e, "mcc", &mcc);
        (void)json_get_int(s, e, "mnc", &mnc);
        (void)json_get_int(s, e, "rssi", &rssi);
        (void)json_get_int(s, e, "rsrp", &rsrp);
        (void)json_get_int(s, e, "bars", &bars);
        (void)json_get_str(s, e, "operator", ct->operator_name, sizeof(ct->operator_name));

        ct->cs_attached = (cs_att == 1);
        ct->ps_attached = (ps_att == 1);
        ct->mcc = (mcc > 0 && mcc <= 999) ? (uint16_t)mcc : 0;
        ct->mnc = (mnc >= 0 && mnc <= 999) ? (uint16_t)mnc : 0;
        ct->raw_rssi_dbm = (int16_t)rssi;
        ct->raw_rsrp_dbm = (int16_t)rsrp;
        ct->signal_bars = (bars >= 0 && bars <= 5) ? (uint8_t)bars : 0;
        ct->signal_percent = (uint8_t)(ct->signal_bars * 20u);
        ct->data_indicator = map_rat_to_indicator(rat);

        /*
         * 2026 LTE-only carrier rule (DATA_AND_CC_DESIGN.md §2.2, r19_c.md §4 Stage 2):
         * Even if cs_attach == 0, ps_attach == 1 on LTE counts as RegisteredHome so iOS 6
         * SpringBoard displays signal bars + LTE instead of "No Service".
         */
        if (strcmp(reg, "Registered") == 0 || ct->ps_attached) {
            ct->reg_status = CT_REG_REGISTERED_HOME;
        } else if (strcmp(reg, "Searching") == 0) {
            ct->reg_status = CT_REG_SEARCHING;
            ct->data_indicator = CT_DATA_IND_NONE;
        } else if (strcmp(reg, "Denied") == 0) {
            ct->reg_status = CT_REG_DENIED;
            ct->data_indicator = CT_DATA_IND_NONE;
        } else {
            ct->reg_status = CT_REG_NOT_REGISTERED;
            ct->data_indicator = CT_DATA_IND_NONE;
        }
    }

    uint32_t mask = diff_state(&before, ct);
    if (mask != CT_NOTIFY_NONE) ct->revision++;
    return mask;
}

void cellular2_ct_get_pdp_precond(const cellular2_ct_state_t *ct, cellular2_pdp_precond_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!ct) return;
    out->modem_ready = (ct->modem_status == CT_MODEM_READY);
    out->sim_ready = (ct->sim_status == CT_SIM_READY);
    out->registered = (ct->reg_status == CT_REG_REGISTERED_HOME ||
                       ct->reg_status == CT_REG_REGISTERED_ROAMING);
    out->airplane_mode = ct->airplane_mode;
}

int cellular2_ct_to_json(const cellular2_ct_state_t *ct, char *out, size_t cap) {
    if (!ct || !out || cap == 0) return -1;

    char pdp_json[512];
    if (cellular2_pdp_to_json(&ct->pdp, pdp_json, sizeof(pdp_json)) < 0) {
        return -1;
    }

    int n = snprintf(
        out, cap,
        "{\"revision\":%llu,\"modem\":\"%s\",\"airplane_mode\":%s,"
        "\"off_switch\":%s,\"cellular_data_enabled\":%s,"
        "\"equipment\":{\"imei\":\"%s\",\"meid\":\"%s\",\"baseband_version\":\"%s\"},"
        "\"sim\":{\"status\":\"%s\",\"tray\":\"%s\",\"pin1_retries\":%u,"
        "\"iccid\":\"%s\",\"imsi\":\"%s\"},"
        "\"registration\":{\"status\":\"%s\",\"cs_attached\":%s,\"ps_attached\":%s,"
        "\"operator\":\"%s\",\"mcc\":%u,\"mnc\":%u,"
        "\"data_indicator\":\"%s\",\"data_status\":\"%s\","
        "\"bars\":%u,\"percent\":%u,\"rssi\":%d,\"rsrp\":%d},"
        "\"postponement\":\"%s\",\"pdp\":%s}",
        (unsigned long long)ct->revision,
        cellular2_ct_modem_status_name(ct->modem_status),
        ct->airplane_mode ? "true" : "false",
        ct->off_switch_active ? "true" : "false",
        ct->cellular_data_enabled ? "true" : "false",
        ct->imei, ct->meid, ct->baseband_version,
        cellular2_ct_sim_status_str(ct->sim_status),
        cellular2_ct_sim_tray_str(ct->sim_tray),
        (unsigned)ct->pin1_retries,
        ct->iccid, ct->imsi,
        cellular2_ct_reg_status_str(ct->reg_status),
        ct->cs_attached ? "true" : "false",
        ct->ps_attached ? "true" : "false",
        ct->operator_name,
        (unsigned)ct->mcc,
        (unsigned)ct->mnc,
        cellular2_ct_data_indicator_str(ct->data_indicator),
        cellular2_ct_data_status_str(ct),
        (unsigned)ct->signal_bars,
        (unsigned)ct->signal_percent,
        (int)ct->raw_rssi_dbm,
        (int)ct->raw_rsrp_dbm,
        cellular2_ct_postponement_str(ct->postponement),
        pdp_json
    );
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}
