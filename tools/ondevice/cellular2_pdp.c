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
 * cellular2_pdp.c — PDP context state machine implementation (Round 21b cellular2).
 */

#include "cellular2_pdp.h"

#include <stdio.h>
#include <string.h>

const char *cellular2_pdp_state_name(pdp_state_t st) {
    switch (st) {
    case PDP_STATE_IDLE:         return "IDLE";
    case PDP_STATE_ACTIVATING:   return "ACTIVATING";
    case PDP_STATE_ACTIVE:       return "ACTIVE";
    case PDP_STATE_TEARING_DOWN: return "TEARING_DOWN";
    case PDP_STATE_FAILED:       return "FAILED";
    default:                     return "UNKNOWN";
    }
}

const char *cellular2_pdp_error_name(pdp_error_t err) {
    switch (err) {
    case PDP_ERR_NONE:            return "NONE";
    case PDP_ERR_INVALID_STATE:   return "INVALID_STATE";
    case PDP_ERR_INVALID_ARG:     return "INVALID_ARG";
    case PDP_ERR_OFF_SWITCH:      return "OFF_SWITCH";
    case PDP_ERR_AIRPLANE_MODE:   return "AIRPLANE_MODE";
    case PDP_ERR_MODEM_ABSENT:    return "MODEM_ABSENT";
    case PDP_ERR_NO_SIM:          return "NO_SIM";
    case PDP_ERR_NOT_REGISTERED:  return "NOT_REGISTERED";
    case PDP_ERR_NO_HOOKS:        return "NO_HOOKS";
    case PDP_ERR_WDA_FORMAT:      return "WDA_FORMAT";
    case PDP_ERR_WDS_BIND_MUX:    return "WDS_BIND_MUX";
    case PDP_ERR_WDS_START:       return "WDS_START";
    case PDP_ERR_WDS_SETTINGS:    return "WDS_SETTINGS";
    case PDP_ERR_IFACE_CONFIG:    return "IFACE_CONFIG";
    case PDP_ERR_CONFIGD_PUBLISH: return "CONFIGD_PUBLISH";
    case PDP_ERR_WDS_STOP:        return "WDS_STOP";
    case PDP_ERR_LINK_LOST:       return "LINK_LOST";
    default:                      return "UNKNOWN";
    }
}

static void pdp_transition(cellular2_pdp_t *pdp,
                           const cellular2_pdp_hooks_t *hooks, void *hook_ctx,
                           pdp_state_t next, pdp_error_t err) {
    pdp_state_t prev = pdp->state;
    pdp->state = next;
    pdp->last_error = err;
    if (hooks && hooks->on_state_change && prev != next) {
        hooks->on_state_change(hook_ctx, prev, next, err);
    }
}

static bool apn_is_valid(const char *apn) {
    if (!apn || apn[0] == '\0') return false;
    size_t len = 0;
    for (const char *p = apn; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (len >= CELLULAR2_PDP_APN_MAX - 1u) return false;
        /* Allow RFC-style APN characters: alnum, '.', '-', '_' */
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) {
            return false;
        }
        len++;
    }
    return len > 0;
}

void cellular2_pdp_init(cellular2_pdp_t *pdp, const char *ifname) {
    if (!pdp) return;
    memset(pdp, 0, sizeof(*pdp));
    pdp->state = PDP_STATE_IDLE;
    pdp->last_error = PDP_ERR_NONE;
    if (ifname && ifname[0] != '\0') {
        snprintf(pdp->ifname, sizeof(pdp->ifname), "%s", ifname);
    } else {
        snprintf(pdp->ifname, sizeof(pdp->ifname), "%s", CELLULAR2_PDP_DEFAULT_IF);
    }
    pdp->use_qmap = true;
    pdp->mux_ep_type = CELLULAR2_MUX_EP_HSUSB;
    pdp->mux_iface_num = 0;
    pdp->mux_id = CELLULAR2_MUX_DEFAULT_ID;
}

int cellular2_pdp_set_mux(cellular2_pdp_t *pdp, bool use_qmap,
                          uint32_t ep_type, uint32_t iface_num, uint8_t mux_id) {
    if (!pdp) return -1;
    if (pdp->state != PDP_STATE_IDLE) {
        pdp->last_error = PDP_ERR_INVALID_STATE;
        return -1;
    }
    pdp->use_qmap = use_qmap;
    pdp->mux_ep_type = ep_type;
    pdp->mux_iface_num = iface_num;
    pdp->mux_id = mux_id;
    return 0;
}

static void pdp_cleanup_partial(cellular2_pdp_t *pdp,
                                const cellular2_pdp_hooks_t *hooks, void *hook_ctx) {
    if (pdp->configd_published && hooks && hooks->configd_clear) {
        (void)hooks->configd_clear(hook_ctx, pdp->ifname);
    }
    pdp->configd_published = false;

    if (pdp->iface_up && hooks && hooks->iface_bring_down) {
        (void)hooks->iface_bring_down(hook_ctx, pdp->ifname);
    }
    pdp->iface_up = false;

    if (pdp->has_pkt_handle && hooks && hooks->wds_stop_network) {
        (void)hooks->wds_stop_network(hook_ctx, pdp->pkt_handle);
    }
    pdp->has_pkt_handle = false;
    pdp->pkt_handle = 0;
    memset(&pdp->addr, 0, sizeof(pdp->addr));
}

int cellular2_pdp_activate(cellular2_pdp_t *pdp,
                           const cellular2_pdp_hooks_t *hooks, void *hook_ctx,
                           const cellular2_pdp_precond_t *precond,
                           const char *apn, uint8_t ip_family) {
    if (!pdp || !precond) return -1;

    if (pdp->state != PDP_STATE_IDLE) {
        pdp->last_error = PDP_ERR_INVALID_STATE;
        return -1;
    }
    if (!apn_is_valid(apn)) {
        pdp->last_error = PDP_ERR_INVALID_ARG;
        return -1;
    }
    if (ip_family != CELLULAR2_IP_FAMILY_UNSPEC &&
        ip_family != CELLULAR2_IP_FAMILY_IPV4 &&
        ip_family != CELLULAR2_IP_FAMILY_IPV6) {
        pdp->last_error = PDP_ERR_INVALID_ARG;
        return -1;
    }
    if (hooks && hooks->off_switch_active && hooks->off_switch_active(hook_ctx)) {
        pdp->last_error = PDP_ERR_OFF_SWITCH;
        return -1;
    }
    if (precond->airplane_mode) {
        pdp->last_error = PDP_ERR_AIRPLANE_MODE;
        return -1;
    }
    if (!precond->modem_ready) {
        pdp->last_error = PDP_ERR_MODEM_ABSENT;
        return -1;
    }
    if (!precond->sim_ready) {
        pdp->last_error = PDP_ERR_NO_SIM;
        return -1;
    }
    if (!precond->registered) {
        pdp->last_error = PDP_ERR_NOT_REGISTERED;
        return -1;
    }
    if (!hooks || !hooks->wds_start_network || !hooks->wds_get_current_settings ||
        !hooks->wds_stop_network) {
        pdp->last_error = PDP_ERR_NO_HOOKS;
        return -1;
    }

    pdp->activate_attempts++;
    pdp->last_call_end_reason = 0;
    snprintf(pdp->apn, sizeof(pdp->apn), "%s", apn);
    pdp->requested_ip_family = ip_family;
    memset(&pdp->addr, 0, sizeof(pdp->addr));

    /* IDLE -> ACTIVATING */
    pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_ACTIVATING, PDP_ERR_NONE);

    /* Step 1: Optional QMI WDA data format (QMAP + raw-IP) */
    if (pdp->use_qmap && hooks->wda_set_data_format) {
        if (hooks->wda_set_data_format(hook_ctx, true, true) != 0) {
            pdp->activate_failures++;
            pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_WDA_FORMAT);
            return -1;
        }
    }

    /* Step 2: Optional QMI WDS bind mux data port */
    if (pdp->use_qmap && hooks->wds_bind_mux_port) {
        if (hooks->wds_bind_mux_port(hook_ctx, pdp->mux_ep_type,
                                     pdp->mux_iface_num, pdp->mux_id) != 0) {
            pdp->activate_failures++;
            pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_WDS_BIND_MUX);
            return -1;
        }
    }

    /* Step 3: QMI WDS_START_NETWORK_INTERFACE */
    uint32_t handle = 0;
    uint16_t cer = 0;
    if (hooks->wds_start_network(hook_ctx, pdp->apn, ip_family, &handle, &cer) != 0 ||
        handle == 0) {
        pdp->last_call_end_reason = cer;
        pdp->activate_failures++;
        pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_WDS_START);
        return -1;
    }
    pdp->pkt_handle = handle;
    pdp->has_pkt_handle = true;

    /* Step 4: QMI WDS_GET_CURRENT_SETTINGS */
    cellular2_pdp_addr_t addr;
    memset(&addr, 0, sizeof(addr));
    if (hooks->wds_get_current_settings(hook_ctx, handle, &addr) != 0 ||
        (!addr.has_ipv4 && !addr.has_ipv6)) {
        pdp_cleanup_partial(pdp, hooks, hook_ctx);
        pdp->activate_failures++;
        pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_WDS_SETTINGS);
        return -1;
    }
    if (addr.mtu == 0) {
        addr.mtu = CELLULAR2_PDP_DEFAULT_MTU;
    }
    pdp->addr = addr;

    /* Step 5: Optional XNU BSD interface bring-up (pdp_ip0) */
    if (hooks->iface_bring_up) {
        if (hooks->iface_bring_up(hook_ctx, pdp->ifname, &pdp->addr) != 0) {
            pdp_cleanup_partial(pdp, hooks, hook_ctx);
            pdp->activate_failures++;
            pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_IFACE_CONFIG);
            return -1;
        }
        pdp->iface_up = true;
    }

    /* Step 6: Optional iOS 6 configd SCDynamicStore publication */
    if (hooks->configd_publish) {
        if (hooks->configd_publish(hook_ctx, pdp->ifname, &pdp->addr) != 0) {
            pdp_cleanup_partial(pdp, hooks, hook_ctx);
            pdp->activate_failures++;
            pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_CONFIGD_PUBLISH);
            return -1;
        }
        pdp->configd_published = true;
    }

    /* ACTIVATING -> ACTIVE */
    pdp->activate_successes++;
    pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_ACTIVE, PDP_ERR_NONE);
    return 0;
}

int cellular2_pdp_deactivate(cellular2_pdp_t *pdp,
                             const cellular2_pdp_hooks_t *hooks, void *hook_ctx) {
    if (!pdp) return -1;
    if (pdp->state == PDP_STATE_IDLE) {
        pdp->last_error = PDP_ERR_NONE;
        return 0;
    }
    if (pdp->state != PDP_STATE_ACTIVE) {
        pdp->last_error = PDP_ERR_INVALID_STATE;
        return -1;
    }

    /* ACTIVE -> TEARING_DOWN */
    pdp->teardowns++;
    pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_TEARING_DOWN, PDP_ERR_NONE);

    if (pdp->configd_published && hooks && hooks->configd_clear) {
        (void)hooks->configd_clear(hook_ctx, pdp->ifname);
    }
    pdp->configd_published = false;

    if (pdp->iface_up && hooks && hooks->iface_bring_down) {
        (void)hooks->iface_bring_down(hook_ctx, pdp->ifname);
    }
    pdp->iface_up = false;

    int stop_rc = 0;
    if (pdp->has_pkt_handle && hooks && hooks->wds_stop_network) {
        stop_rc = hooks->wds_stop_network(hook_ctx, pdp->pkt_handle);
    }
    pdp->has_pkt_handle = false;
    pdp->pkt_handle = 0;
    memset(&pdp->addr, 0, sizeof(pdp->addr));

    if (stop_rc != 0) {
        pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, PDP_ERR_WDS_STOP);
        return -1;
    }

    /* TEARING_DOWN -> IDLE */
    pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_IDLE, PDP_ERR_NONE);
    return 0;
}

void cellular2_pdp_handle_link_loss(cellular2_pdp_t *pdp,
                                    const cellular2_pdp_hooks_t *hooks, void *hook_ctx,
                                    pdp_error_t reason) {
    if (!pdp) return;
    if (pdp->state == PDP_STATE_IDLE) {
        return;
    }
    if (pdp->state == PDP_STATE_FAILED) {
        pdp->last_error = reason;
        return;
    }

    /* ACTIVE / ACTIVATING -> TEARING_DOWN */
    pdp->teardowns++;
    pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_TEARING_DOWN, reason);

    if (pdp->configd_published && hooks && hooks->configd_clear) {
        (void)hooks->configd_clear(hook_ctx, pdp->ifname);
    }
    pdp->configd_published = false;

    if (pdp->iface_up && hooks && hooks->iface_bring_down) {
        (void)hooks->iface_bring_down(hook_ctx, pdp->ifname);
    }
    pdp->iface_up = false;

    /* Only issue WDS stop if the modem is still reachable (not modem-absent / off-switch). */
    if (pdp->has_pkt_handle && hooks && hooks->wds_stop_network &&
        reason != PDP_ERR_MODEM_ABSENT && reason != PDP_ERR_OFF_SWITCH) {
        (void)hooks->wds_stop_network(hook_ctx, pdp->pkt_handle);
    }
    pdp->has_pkt_handle = false;
    pdp->pkt_handle = 0;
    memset(&pdp->addr, 0, sizeof(pdp->addr));

    if (reason == PDP_ERR_LINK_LOST) {
        pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_FAILED, reason);
    } else {
        pdp_transition(pdp, hooks, hook_ctx, PDP_STATE_IDLE, reason);
    }
}

int cellular2_pdp_reset_from_failed(cellular2_pdp_t *pdp) {
    if (!pdp) return -1;
    if (pdp->state != PDP_STATE_FAILED) {
        pdp->last_error = PDP_ERR_INVALID_STATE;
        return -1;
    }
    pdp->state = PDP_STATE_IDLE;
    pdp->last_error = PDP_ERR_NONE;
    pdp->last_call_end_reason = 0;
    return 0;
}

void cellular2_format_ipv4(uint32_t host_ip, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (host_ip == 0) {
        buf[0] = '\0';
        return;
    }
    snprintf(buf, cap, "%u.%u.%u.%u",
             (unsigned)((host_ip >> 24) & 0xFFu),
             (unsigned)((host_ip >> 16) & 0xFFu),
             (unsigned)((host_ip >> 8) & 0xFFu),
             (unsigned)(host_ip & 0xFFu));
}

int cellular2_pdp_to_json(const cellular2_pdp_t *pdp, char *out, size_t cap) {
    if (!pdp || !out || cap == 0) return -1;
    char ip[24], mask[24], gw[24], dns1[24], dns2[24];
    cellular2_format_ipv4(pdp->addr.ipv4_addr, ip, sizeof(ip));
    cellular2_format_ipv4(pdp->addr.ipv4_mask, mask, sizeof(mask));
    cellular2_format_ipv4(pdp->addr.ipv4_gw, gw, sizeof(gw));
    cellular2_format_ipv4(pdp->addr.ipv4_dns1, dns1, sizeof(dns1));
    cellular2_format_ipv4(pdp->addr.ipv4_dns2, dns2, sizeof(dns2));

    int n = snprintf(
        out, cap,
        "{\"state\":\"%s\",\"error\":\"%s\",\"call_end_reason\":%u,"
        "\"ifname\":\"%s\",\"apn\":\"%s\",\"qmap\":%s,\"mux_id\":%u,"
        "\"pkt_handle\":%u,\"iface_up\":%s,\"configd_published\":%s,"
        "\"ipv4\":\"%s\",\"mask\":\"%s\",\"gw\":\"%s\",\"dns1\":\"%s\",\"dns2\":\"%s\","
        "\"has_ipv6\":%s,\"ipv6_prefix\":%u,\"mtu\":%u,"
        "\"attempts\":%u,\"successes\":%u,\"failures\":%u,\"teardowns\":%u}",
        cellular2_pdp_state_name(pdp->state),
        cellular2_pdp_error_name(pdp->last_error),
        (unsigned)pdp->last_call_end_reason,
        pdp->ifname,
        pdp->apn,
        pdp->use_qmap ? "true" : "false",
        (unsigned)pdp->mux_id,
        (unsigned)pdp->pkt_handle,
        pdp->iface_up ? "true" : "false",
        pdp->configd_published ? "true" : "false",
        ip, mask, gw, dns1, dns2,
        pdp->addr.has_ipv6 ? "true" : "false",
        (unsigned)pdp->addr.ipv6_prefix_len,
        (unsigned)pdp->addr.mtu,
        (unsigned)pdp->activate_attempts,
        (unsigned)pdp->activate_successes,
        (unsigned)pdp->activate_failures,
        (unsigned)pdp->teardowns
    );
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}
