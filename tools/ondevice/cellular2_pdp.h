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

/* cellular2_pdp.h — PDP context state machine for Project SkeuSE (Round 21b cellular2).
 * Implements the data-session lifecycle: */

#ifndef SKEUSE_CELLULAR2_PDP_H
#define SKEUSE_CELLULAR2_PDP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CELLULAR2_PDP_IFNAME_MAX   16u
#define CELLULAR2_PDP_APN_MAX      64u
#define CELLULAR2_PDP_DEFAULT_IF   "pdp_ip0"
#define CELLULAR2_PDP_DEFAULT_MTU  1420u

/* QMI WDS IP family constants (matches cellular_qmi.h) */
#define CELLULAR2_IP_FAMILY_UNSPEC 0x00u
#define CELLULAR2_IP_FAMILY_IPV4   0x04u
#define CELLULAR2_IP_FAMILY_IPV6   0x06u

/* QMI WDS HSIC mux defaults (AppleUSBHSICQMAP; live value UNVERIFIED on hardware) */
#define CELLULAR2_MUX_EP_HSUSB     2u
#define CELLULAR2_MUX_DEFAULT_ID   1u

typedef enum {
    PDP_STATE_IDLE = 0,
    PDP_STATE_ACTIVATING,
    PDP_STATE_ACTIVE,
    PDP_STATE_TEARING_DOWN,
    PDP_STATE_FAILED
} pdp_state_t;

typedef enum {
    PDP_ERR_NONE = 0,
    PDP_ERR_INVALID_STATE,
    PDP_ERR_INVALID_ARG,
    PDP_ERR_OFF_SWITCH,
    PDP_ERR_AIRPLANE_MODE,
    PDP_ERR_MODEM_ABSENT,
    PDP_ERR_NO_SIM,
    PDP_ERR_NOT_REGISTERED,
    PDP_ERR_NO_HOOKS,
    PDP_ERR_WDA_FORMAT,
    PDP_ERR_WDS_BIND_MUX,
    PDP_ERR_WDS_START,
    PDP_ERR_WDS_SETTINGS,
    PDP_ERR_IFACE_CONFIG,
    PDP_ERR_CONFIGD_PUBLISH,
    PDP_ERR_WDS_STOP,
    PDP_ERR_LINK_LOST
} pdp_error_t;

typedef struct {
    bool     has_ipv4;
    uint32_t ipv4_addr;     /* host byte order */
    uint32_t ipv4_mask;     /* host byte order */
    uint32_t ipv4_gw;       /* host byte order */
    uint32_t ipv4_dns1;     /* host byte order */
    uint32_t ipv4_dns2;     /* host byte order */

    bool     has_ipv6;
    uint8_t  ipv6_addr[16];
    uint8_t  ipv6_prefix_len;

    uint32_t mtu;
    uint8_t  ip_family;
} cellular2_pdp_addr_t;

typedef struct {
    bool modem_ready;
    bool sim_ready;
    bool registered;
    bool airplane_mode;
} cellular2_pdp_precond_t;

typedef struct {
    /* Optional off-switch check (returns true if cellular is disabled). */
    bool (*off_switch_active)(void *ctx);

    /* Optional QMI WDA data format setup (QMAP UL/DL + raw-IP). Return 0 on OK. */
    int (*wda_set_data_format)(void *ctx, bool qmap_enabled, bool raw_ip);

    /* Optional QMI WDS mux port binding (ep_type=HSUSB, iface_num, mux_id). Return 0 on OK. */
    int (*wds_bind_mux_port)(void *ctx, uint32_t ep_type, uint32_t iface_num, uint8_t mux_id);

    /* Required: QMI WDS_START_NETWORK_INTERFACE. Sets *out_pkt_handle on success. */
    int (*wds_start_network)(void *ctx, const char *apn, uint8_t ip_family,
                             uint32_t *out_pkt_handle, uint16_t *out_call_end_reason);

    /* Required: QMI WDS_GET_CURRENT_SETTINGS. Populates *out_addr on success. */
    int (*wds_get_current_settings)(void *ctx, uint32_t pkt_handle,
                                    cellular2_pdp_addr_t *out_addr);

    /* Required: QMI WDS_STOP_NETWORK_INTERFACE. Return 0 on OK. */
    int (*wds_stop_network)(void *ctx, uint32_t pkt_handle);

    /* Optional: XNU BSD interface config (SIOCAIFADDR/MTU/IFF_UP) & teardown. */
    int (*iface_bring_up)(void *ctx, const char *ifname, const cellular2_pdp_addr_t *addr);
    int (*iface_bring_down)(void *ctx, const char *ifname);

    /* Optional: iOS 6 configd SCDynamicStore IPv4/DNS/Link publish & clear. */
    int (*configd_publish)(void *ctx, const char *ifname, const cellular2_pdp_addr_t *addr);
    int (*configd_clear)(void *ctx, const char *ifname);

    /* Optional: state transition observer (used to emit CT notifications). */
    void (*on_state_change)(void *ctx, pdp_state_t old_state, pdp_state_t new_state,
                            pdp_error_t err);
} cellular2_pdp_hooks_t;

typedef struct {
    pdp_state_t          state;
    pdp_error_t          last_error;
    uint16_t             last_call_end_reason;

    char                 ifname[CELLULAR2_PDP_IFNAME_MAX];
    char                 apn[CELLULAR2_PDP_APN_MAX];
    uint8_t              requested_ip_family;

    /* QMAP / mux parameters */
    bool                 use_qmap;
    uint32_t             mux_ep_type;
    uint32_t             mux_iface_num;
    uint8_t              mux_id;

    /* Active session state */
    bool                 has_pkt_handle;
    uint32_t             pkt_handle;
    bool                 iface_up;
    bool                 configd_published;
    cellular2_pdp_addr_t addr;

    /* Diagnostics / counters */
    uint32_t             activate_attempts;
    uint32_t             activate_successes;
    uint32_t             activate_failures;
    uint32_t             teardowns;
} cellular2_pdp_t;

const char *cellular2_pdp_state_name(pdp_state_t st);
const char *cellular2_pdp_error_name(pdp_error_t err);

/* Initialize PDP context to PDP_STATE_IDLE. `ifname` defaults to "pdp_ip0" if NULL/empty. */
void cellular2_pdp_init(cellular2_pdp_t *pdp, const char *ifname);

/* Configure optional QMAP mux binding parameters (must be called while IDLE). */
int cellular2_pdp_set_mux(cellular2_pdp_t *pdp, bool use_qmap,
                          uint32_t ep_type, uint32_t iface_num, uint8_t mux_id);

/*
 * Activate PDP context: IDLE -> ACTIVATING -> ACTIVE (or FAILED).
 * Returns 0 on ACTIVE, -1 on failure (with pdp->last_error set).
 */
int cellular2_pdp_activate(cellular2_pdp_t *pdp,
                           const cellular2_pdp_hooks_t *hooks, void *hook_ctx,
                           const cellular2_pdp_precond_t *precond,
                           const char *apn, uint8_t ip_family);

/*
 * Deactivate PDP context: ACTIVE -> TEARING_DOWN -> IDLE (or FAILED if WDS stop fails).
 * Safe no-op (returns 0) if already IDLE.
 */
int cellular2_pdp_deactivate(cellular2_pdp_t *pdp,
                             const cellular2_pdp_hooks_t *hooks, void *hook_ctx);

/*
 * Handle asynchronous link loss (modem reset, Airplane Mode, SIM removed, WDS disconnect).
 * Transitions ACTIVE/ACTIVATING -> TEARING_DOWN -> IDLE (or FAILED on PDP_ERR_LINK_LOST).
 */
void cellular2_pdp_handle_link_loss(cellular2_pdp_t *pdp,
                                    const cellular2_pdp_hooks_t *hooks, void *hook_ctx,
                                    pdp_error_t reason);

/* Reset from PDP_STATE_FAILED -> PDP_STATE_IDLE so a new activation can be attempted. */
int cellular2_pdp_reset_from_failed(cellular2_pdp_t *pdp);

/* Format host-order IPv4 address as dotted-quad string. */
void cellular2_format_ipv4(uint32_t host_ip, char *buf, size_t cap);

/* Serialize PDP context state as JSON. Returns bytes written (excluding NUL) or -1. */
int cellular2_pdp_to_json(const cellular2_pdp_t *pdp, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* SKEUSE_CELLULAR2_PDP_H */
