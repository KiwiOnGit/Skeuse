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

/* cellular_bbd2.c — Stage 2 arm64 cellular baseband daemon & CLI for Project SkeuSE
 * (iPhone SE N69AP / Qualcomm MDM9625M / Mav10). */

#include "cellular_qmi.h"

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
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define IOKIT_PATH          "/System/Library/Frameworks/IOKit.framework/IOKit"
#define CF_PATH             "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation"

#define MAGIC_REQ           0x51444242u /* 'BBDQ' */
#define MAGIC_RSP           0x52444242u /* 'BBDR' */
#define MAX_REQ_PAYLOAD     1024u

#define OP_PING             1u
#define OP_GET_STATUS       2u
#define OP_REPROBE          3u
#define OP_REFRESH_NET      4u
#define OP_SIM_VERIFY_PIN   5u
#define OP_DATA_START       6u
#define OP_DATA_STOP        7u
#define OP_SHUTDOWN         8u

/* AppleBasebandUserClient selectors (verified in f2qhf.raw @ 0xfffffff006fb5108) */
#define BB_SEL_RESET_MODEM      0u
#define BB_SEL_RADIO_ON         1u
#define BB_SEL_GET_RESET        4u
#define BB_SEL_OPEN             5u
#define BB_SEL_CLOSE            6u
#define BB_SEL_GET_PMU_EXT_ON  16u
#define BB_SEL_SET_CLIENT_NAME 20u

/* AppleUSBHostInterfaceUserClient selectors (verified in IOUSBLib arm64) */
#define USB_IF_SEL_OPEN         0u
#define USB_IF_SEL_CLOSE        1u
#define USB_IF_SEL_CTRL_OUT    12u
#define USB_IF_SEL_CTRL_IN     13u

/* Qualcomm HSIC VID & CDC Encapsulated Command/Response */
#define QUALCOMM_VID            0x05c6
#define CDC_REQ_TYPE_OUT        0x21u
#define CDC_REQ_SEND_ENCAP      0x00u
#define CDC_REQ_TYPE_IN         0xa1u
#define CDC_REQ_GET_ENCAP       0x01u

/* Minimal opaque Mach/IOKit/CoreFoundation types (no SDK headers required) */
typedef uint32_t mach_port_t;
typedef uint32_t io_object_t;
typedef io_object_t io_service_t;
typedef io_object_t io_iterator_t;
typedef io_object_t io_connect_t;
typedef io_object_t io_registry_entry_t;
typedef int32_t kern_return_t;
typedef const void *CFTypeRef;
typedef const void *CFStringRef;
typedef const void *CFDictionaryRef;
typedef const void *CFMutableDictionaryRef;
typedef const void *CFNumberRef;
typedef const void *CFBooleanRef;
typedef const void *CFAllocatorRef;
typedef uint32_t CFStringEncoding;

#define KERN_SUCCESS            0
#define kCFStringEncodingUTF8   0x08000100u
#define kCFNumberSInt32Type     3

#define LOG(...) do { fprintf(stderr, "cellular_bbd2: " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* Dynamically resolved IOKit & CoreFoundation symbols */
static mach_port_t (*p_mach_task_self)(void);
static mach_port_t *p_kIOMasterPortDefault;
static CFMutableDictionaryRef (*p_IOServiceMatching)(const char *name);
static io_service_t (*p_IOServiceGetMatchingService)(mach_port_t masterPort, CFDictionaryRef matching);
static kern_return_t (*p_IOServiceGetMatchingServices)(mach_port_t masterPort, CFDictionaryRef matching, io_iterator_t *existing);
static io_object_t (*p_IOIteratorNext)(io_iterator_t iterator);
static kern_return_t (*p_IOObjectRelease)(io_object_t object);
static kern_return_t (*p_IOServiceOpen)(io_service_t service, mach_port_t owningTask, uint32_t type, io_connect_t *connect);
static kern_return_t (*p_IOServiceClose)(io_connect_t connect);
static kern_return_t (*p_IOConnectCallMethod)(
    io_connect_t connection, uint32_t selector,
    const uint64_t *input, uint32_t inputCnt,
    const void *inputStruct, size_t inputStructCnt,
    uint64_t *output, uint32_t *outputCnt,
    void *outputStruct, size_t *outputStructCnt);
static kern_return_t (*p_IOConnectCallScalarMethod)(
    io_connect_t connection, uint32_t selector,
    const uint64_t *input, uint32_t inputCnt,
    uint64_t *output, uint32_t *outputCnt);
static kern_return_t (*p_IORegistryEntrySetCFProperty)(io_registry_entry_t entry, CFStringRef propertyName, CFTypeRef property);
static CFTypeRef (*p_IORegistryEntryCreateCFProperty)(io_registry_entry_t entry, CFStringRef key, CFAllocatorRef allocator, uint32_t options);

static CFStringRef (*p_CFStringCreateWithCString)(CFAllocatorRef alloc, const char *cStr, CFStringEncoding encoding);
static void (*p_CFRelease)(CFTypeRef cf);
static int (*p_CFNumberGetValue)(CFNumberRef number, int theType, void *valuePtr);
static CFBooleanRef *p_kCFBooleanTrue;

typedef struct {
    io_connect_t bb_conn;
    io_connect_t usb_conn;
    uint16_t     qmi_if_num;
    int          usb_open;
} hw_ctx_t;

static hw_ctx_t g_hw;
static cellular_modem_t g_modem;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

/* =========================================================================
 * Dynamic Framework Loader
 * ========================================================================= */

static int load_frameworks(void) {
    void *io = dlopen(IOKIT_PATH, RTLD_NOW);
    if (!io) { LOG("dlopen %s: %s", IOKIT_PATH, dlerror()); return -1; }
    void *cf = dlopen(CF_PATH, RTLD_NOW);
    if (!cf) { LOG("dlopen %s: %s", CF_PATH, dlerror()); return -1; }

    p_mach_task_self = (mach_port_t (*)(void))dlsym(RTLD_DEFAULT, "mach_task_self");
    p_kIOMasterPortDefault = (mach_port_t *)dlsym(io, "kIOMasterPortDefault");
    p_IOServiceMatching = (CFMutableDictionaryRef (*)(const char *))dlsym(io, "IOServiceMatching");
    p_IOServiceGetMatchingService = (io_service_t (*)(mach_port_t, CFDictionaryRef))dlsym(io, "IOServiceGetMatchingService");
    p_IOServiceGetMatchingServices = (kern_return_t (*)(mach_port_t, CFDictionaryRef, io_iterator_t *))dlsym(io, "IOServiceGetMatchingServices");
    p_IOIteratorNext = (io_object_t (*)(io_iterator_t))dlsym(io, "IOIteratorNext");
    p_IOObjectRelease = (kern_return_t (*)(io_object_t))dlsym(io, "IOObjectRelease");
    p_IOServiceOpen = (kern_return_t (*)(io_service_t, mach_port_t, uint32_t, io_connect_t *))dlsym(io, "IOServiceOpen");
    p_IOServiceClose = (kern_return_t (*)(io_connect_t))dlsym(io, "IOServiceClose");
    p_IOConnectCallMethod = (kern_return_t (*)(io_connect_t, uint32_t, const uint64_t *, uint32_t,
                                               const void *, size_t, uint64_t *, uint32_t *,
                                               void *, size_t *))dlsym(io, "IOConnectCallMethod");
    p_IOConnectCallScalarMethod = (kern_return_t (*)(io_connect_t, uint32_t, const uint64_t *, uint32_t,
                                                     uint64_t *, uint32_t *))dlsym(io, "IOConnectCallScalarMethod");
    p_IORegistryEntrySetCFProperty = (kern_return_t (*)(io_registry_entry_t, CFStringRef, CFTypeRef))dlsym(io, "IORegistryEntrySetCFProperty");
    p_IORegistryEntryCreateCFProperty = (CFTypeRef (*)(io_registry_entry_t, CFStringRef, CFAllocatorRef, uint32_t))dlsym(io, "IORegistryEntryCreateCFProperty");

    p_CFStringCreateWithCString = (CFStringRef (*)(CFAllocatorRef, const char *, CFStringEncoding))dlsym(cf, "CFStringCreateWithCString");
    p_CFRelease = (void (*)(CFTypeRef))dlsym(cf, "CFRelease");
    p_CFNumberGetValue = (int (*)(CFNumberRef, int, void *))dlsym(cf, "CFNumberGetValue");
    p_kCFBooleanTrue = (CFBooleanRef *)dlsym(cf, "kCFBooleanTrue");

    if (!p_mach_task_self || !p_kIOMasterPortDefault || !p_IOServiceMatching ||
        !p_IOServiceGetMatchingService || !p_IOServiceGetMatchingServices ||
        !p_IOIteratorNext || !p_IOObjectRelease || !p_IOServiceOpen || !p_IOServiceClose ||
        !p_IOConnectCallMethod || !p_IOConnectCallScalarMethod ||
        !p_IORegistryEntrySetCFProperty || !p_IORegistryEntryCreateCFProperty ||
        !p_CFStringCreateWithCString || !p_CFRelease || !p_CFNumberGetValue || !p_kCFBooleanTrue) {
        LOG("missing required IOKit/CoreFoundation symbol");
        return -1;
    }
    return 0;
}

static int reg_get_int32(io_registry_entry_t entry, const char *key, int32_t *out) {
    CFStringRef k = p_CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    if (!k) return -1;
    CFTypeRef v = p_IORegistryEntryCreateCFProperty(entry, k, NULL, 0);
    p_CFRelease(k);
    if (!v) return -1;
    int ok = p_CFNumberGetValue((CFNumberRef)v, kCFNumberSInt32Type, out);
    p_CFRelease(v);
    return ok ? 0 : -1;
}

/* =========================================================================
 * IOKit / HSIC / CDC QMI Transport Callbacks
 * ========================================================================= */

static bool hw_off_switch_active(void *ctx) {
    (void)ctx;
    return access(CELLULAR_OFF_SWITCH_PATH, F_OK) == 0;
}

static void hw_close_usb(hw_ctx_t *hw) {
    if (hw->usb_open && hw->usb_conn) {
        (void)p_IOConnectCallScalarMethod(hw->usb_conn, USB_IF_SEL_CLOSE, NULL, 0, NULL, NULL);
        hw->usb_open = 0;
    }
    if (hw->usb_conn) {
        p_IOServiceClose(hw->usb_conn);
        hw->usb_conn = 0;
    }
}

static int hw_power_on(void *ctx) {
    hw_ctx_t *hw = (hw_ctx_t *)ctx;
    mach_port_t master = *p_kIOMasterPortDefault;

    io_service_t svc = p_IOServiceGetMatchingService(master, p_IOServiceMatching("AppleBaseband"));
    if (!svc) svc = p_IOServiceGetMatchingService(master, p_IOServiceMatching("AppleBasebandN61"));
    if (!svc) {
        LOG("AppleBaseband / AppleBasebandN61 service not found");
        return -1;
    }

    if (!hw->bb_conn) {
        kern_return_t kr = p_IOServiceOpen(svc, p_mach_task_self(), 0, &hw->bb_conn);
        p_IOObjectRelease(svc);
        if (kr != KERN_SUCCESS || !hw->bb_conn) {
            LOG("IOServiceOpen(AppleBasebandUserClient) failed: 0x%x", kr);
            return -1;
        }
        (void)p_IOConnectCallScalarMethod(hw->bb_conn, BB_SEL_OPEN, NULL, 0, NULL, NULL);
        char client_name[64];
        memset(client_name, 0, sizeof client_name);
        strncpy(client_name, "cellular_bbd2", sizeof client_name - 1);
        (void)p_IOConnectCallMethod(hw->bb_conn, BB_SEL_SET_CLIENT_NAME,
                                    NULL, 0, client_name, sizeof client_name,
                                    NULL, NULL, NULL, NULL);
    } else {
        p_IOObjectRelease(svc);
    }

    uint64_t on = 1;
    kern_return_t kr = p_IOConnectCallScalarMethod(hw->bb_conn, BB_SEL_RADIO_ON, &on, 1, NULL, NULL);
    if (kr != KERN_SUCCESS) {
        LOG("AppleBasebandUserClient radioOn(1) failed: 0x%x", kr);
        return -1;
    }

    uint64_t rst = 0, pmu = 0;
    uint32_t cnt = 1;
    (void)p_IOConnectCallScalarMethod(hw->bb_conn, BB_SEL_GET_RESET, NULL, 0, &rst, &cnt);
    cnt = 1;
    (void)p_IOConnectCallScalarMethod(hw->bb_conn, BB_SEL_GET_PMU_EXT_ON, NULL, 0, &pmu, &cnt);
    LOG("radioOn(1) ok (reset=%llu pmu=%llu)", (unsigned long long)rst, (unsigned long long)pmu);
    return 0;
}

static int hw_enable_hsic(void *ctx) {
    (void)ctx;
    mach_port_t master = *p_kIOMasterPortDefault;
    io_iterator_t iter = 0;
    kern_return_t kr = p_IOServiceGetMatchingServices(master, p_IOServiceMatching("AppleUSBHSICDevice"), &iter);
    if (kr != KERN_SUCCESS || !iter) return -1;

    CFStringRef key = p_CFStringCreateWithCString(NULL, "StartDevice", kCFStringEncodingUTF8);
    int enabled = 0;
    io_object_t dev;
    while ((dev = p_IOIteratorNext(iter)) != 0) {
        if (p_IORegistryEntrySetCFProperty(dev, key, *p_kCFBooleanTrue) == KERN_SUCCESS) {
            enabled = 1;
        }
        p_IOObjectRelease(dev);
    }
    p_CFRelease(key);
    p_IOObjectRelease(iter);
    return enabled ? 0 : -1;
}

static int usb_ctrl_send_encap(io_connect_t conn, uint16_t if_num, const uint8_t *buf, uint16_t len) {
    uint64_t in[9] = {
        0, CDC_REQ_TYPE_OUT, CDC_REQ_SEND_ENCAP, 0, if_num, len,
        (uint64_t)(uintptr_t)buf, 2000, 5000
    };
    return (p_IOConnectCallMethod(conn, USB_IF_SEL_CTRL_OUT, in, 9, buf, len,
                                  NULL, NULL, NULL, NULL) == KERN_SUCCESS) ? 0 : -1;
}

static int usb_ctrl_get_encap(io_connect_t conn, uint16_t if_num, uint8_t *buf, size_t cap, size_t *out_len) {
    uint64_t in[9] = {
        0, CDC_REQ_TYPE_IN, CDC_REQ_GET_ENCAP, 0, if_num, (uint64_t)cap,
        (uint64_t)(uintptr_t)buf, 2000, 5000
    };
    uint64_t out_s = 0;
    uint32_t out_sc = 1;
    size_t sz = cap;
    if (p_IOConnectCallMethod(conn, USB_IF_SEL_CTRL_IN, in, 9, NULL, 0,
                              &out_s, &out_sc, buf, &sz) != KERN_SUCCESS) {
        return -1;
    }
    *out_len = sz;
    return 0;
}

static int hw_qmi_exchange(void *ctx,
                           uint8_t svc, uint8_t cid, uint16_t tx_id, uint16_t msg_id,
                           const uint8_t *req_tlv, uint16_t req_tlv_len,
                           uint8_t *rsp_tlv, size_t rsp_tlv_cap, size_t *rsp_tlv_len) {
    hw_ctx_t *hw = (hw_ctx_t *)ctx;
    if (!hw || !hw->usb_open || !hw->usb_conn) return -1;

    uint8_t tx_buf[512];
    uint8_t req_flags = (svc == QMI_SVC_CTL) ? QMI_CTL_FLAG_REQ : QMI_SVC_FLAG_REQ;
    int flen = qmi_frame_encode(tx_buf, sizeof tx_buf, svc, cid, req_flags, tx_id, msg_id, req_tlv, req_tlv_len);
    if (flen < 0) return -1;

    if (usb_ctrl_send_encap(hw->usb_conn, hw->qmi_if_num, tx_buf, (uint16_t)flen) != 0) {
        return -1;
    }

    uint8_t rx_buf[1024];
    for (int tries = 0; tries < 25; tries++) {
        size_t rx_len = 0;
        if (usb_ctrl_get_encap(hw->usb_conn, hw->qmi_if_num, rx_buf, sizeof rx_buf, &rx_len) != 0) {
            usleep(40000);
            continue;
        }
        qmi_frame_t f;
        if (qmi_frame_decode(rx_buf, rx_len, &f) != 0) {
            usleep(20000);
            continue;
        }
        if (f.svc != svc || !qmi_frame_is_response(&f) || f.msg_id != msg_id) {
            continue; /* Skip async indications or unrelated responses */
        }
        if (f.tlv_len > rsp_tlv_cap) return -1;
        if (f.tlv_len > 0 && f.tlv) memcpy(rsp_tlv, f.tlv, f.tlv_len);
        *rsp_tlv_len = f.tlv_len;
        return 0;
    }
    return -1;
}

static int hw_wait_hsic(void *ctx, int timeout_sec, int *out_usb_pid, int *out_qmi_if) {
    hw_ctx_t *hw = (hw_ctx_t *)ctx;
    hw_close_usb(hw);

    mach_port_t master = *p_kIOMasterPortDefault;
    for (int sec = 0; sec < timeout_sec; sec++) {
        if (hw_off_switch_active(ctx)) return -1;
        io_iterator_t iter = 0;
        if (p_IOServiceGetMatchingServices(master, p_IOServiceMatching("IOUSBHostInterface"), &iter) == KERN_SUCCESS && iter) {
            io_object_t iface;
            while ((iface = p_IOIteratorNext(iter)) != 0) {
                int32_t vid = 0, pid = 0, if_num = -1, if_cls = 0;
                if (reg_get_int32(iface, "idVendor", &vid) == 0 && vid == QUALCOMM_VID) {
                    (void)reg_get_int32(iface, "idProduct", &pid);
                    (void)reg_get_int32(iface, "bInterfaceNumber", &if_num);
                    (void)reg_get_int32(iface, "bInterfaceClass", &if_cls);
                    if (if_num >= 0 && (if_cls == 0xff || if_cls == 0x02)) {
                        io_connect_t conn = 0;
                        if (p_IOServiceOpen(iface, p_mach_task_self(), 0, &conn) == KERN_SUCCESS && conn) {
                            uint64_t seize = 0;
                            if (p_IOConnectCallScalarMethod(conn, USB_IF_SEL_OPEN, &seize, 1, NULL, NULL) == KERN_SUCCESS) {
                                hw->usb_conn = conn;
                                hw->qmi_if_num = (uint16_t)if_num;
                                hw->usb_open = 1;
                                /* Quick CTL_SYNC probe to confirm this interface speaks QMI */
                                uint8_t rsp[128];
                                size_t rlen = 0;
                                if (hw_qmi_exchange(hw, QMI_SVC_CTL, 0, 1, QMI_CTL_SYNC,
                                                    NULL, 0, rsp, sizeof rsp, &rlen) == 0 ||
                                    hw_qmi_exchange(hw, QMI_SVC_CTL, 0, 2, QMI_CTL_GET_VERSION_INFO,
                                                    NULL, 0, rsp, sizeof rsp, &rlen) == 0) {
                                    if (out_usb_pid) *out_usb_pid = pid;
                                    if (out_qmi_if)  *out_qmi_if  = if_num;
                                    p_IOObjectRelease(iface);
                                    p_IOObjectRelease(iter);
                                    LOG("QMI interface ready: VID=0x%04x PID=0x%04x if=%d", QUALCOMM_VID, pid, if_num);
                                    return 0;
                                }
                                hw_close_usb(hw);
                            } else {
                                p_IOServiceClose(conn);
                            }
                        }
                    }
                }
                p_IOObjectRelease(iface);
            }
            p_IOObjectRelease(iter);
        }
        sleep(1);
    }
    return -1;
}

static const cellular_transport_ops_t g_hw_ops = {
    .power_on          = hw_power_on,
    .enable_hsic       = hw_enable_hsic,
    .wait_hsic         = hw_wait_hsic,
    .qmi_exchange      = hw_qmi_exchange,
    .off_switch_active = hw_off_switch_active
};

/* =========================================================================
 * UNIX Socket Framing & Client/Server RPC
 * ========================================================================= */

static int read_full(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    while (n) {
        ssize_t r = read(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    while (n) {
        ssize_t r = write(fd, p, n);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int send_reply(int fd, uint32_t status, const char *json) {
    uint32_t len = json ? (uint32_t)strlen(json) : 0u;
    uint32_t hdr[3] = { MAGIC_RSP, status, len };
    if (write_full(fd, hdr, sizeof hdr) != 0) return -1;
    if (len && write_full(fd, json, len) != 0) return -1;
    return 0;
}

static int serve_one(int fd) {
    uint32_t h[3];
    if (read_full(fd, h, sizeof h) != 0) return -1;
    if (h[0] != MAGIC_REQ || h[2] > MAX_REQ_PAYLOAD) return -1;

    char payload[MAX_REQ_PAYLOAD + 1];
    memset(payload, 0, sizeof payload);
    if (h[2] > 0 && read_full(fd, payload, h[2]) != 0) return -1;
    payload[h[2]] = '\0';

    char out[2048];
    if (h[1] == OP_PING) {
        return send_reply(fd, 0u, "{\"ok\":true,\"service\":\"cellular_bbd2\",\"stage\":2}");
    }

    pthread_mutex_lock(&g_lock);
    uint32_t status = 0u;

    if (h[1] == OP_GET_STATUS) {
        if (g_modem.state == BB_STATE_OFF && !hw_off_switch_active(&g_hw)) {
            (void)cellular_modem_bringup(&g_modem, &g_hw_ops, &g_hw, 10);
        }
        cellular_modem_to_json(&g_modem, out, sizeof out);
        status = (g_modem.state >= BB_STATE_QMI_CTL && g_modem.state != BB_STATE_ERROR) ? 0u : 1u;
    } else if (h[1] == OP_REPROBE) {
        cellular_modem_shutdown(&g_modem, &g_hw_ops, &g_hw);
        hw_close_usb(&g_hw);
        cellular_modem_init(&g_modem);
        status = (cellular_modem_bringup(&g_modem, &g_hw_ops, &g_hw, 12) == 0) ? 0u : 1u;
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else if (h[1] == OP_REFRESH_NET) {
        status = (cellular_modem_refresh_network(&g_modem, &g_hw_ops, &g_hw) == 0) ? 0u : 1u;
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else if (h[1] == OP_SIM_VERIFY_PIN) {
        status = (cellular_modem_verify_pin(&g_modem, &g_hw_ops, &g_hw, payload) == 0) ? 0u : 1u;
        /* Wipe PIN from stack buffer immediately */
        volatile char *vp = payload;
        for (size_t i = 0; i < sizeof payload; i++) vp[i] = 0;
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else if (h[1] == OP_DATA_START) {
        status = (cellular_modem_data_start(&g_modem, &g_hw_ops, &g_hw,
                                            payload[0] ? payload : NULL,
                                            QMI_WDS_IP_FAMILY_IPV4) == 0) ? 0u : 1u;
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else if (h[1] == OP_DATA_STOP) {
        status = (cellular_modem_data_stop(&g_modem, &g_hw_ops, &g_hw) == 0) ? 0u : 1u;
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else if (h[1] == OP_SHUTDOWN) {
        cellular_modem_shutdown(&g_modem, &g_hw_ops, &g_hw);
        hw_close_usb(&g_hw);
        cellular_modem_to_json(&g_modem, out, sizeof out);
    } else {
        pthread_mutex_unlock(&g_lock);
        return send_reply(fd, 2u, "{\"error\":\"unknown_op\"}");
    }

    pthread_mutex_unlock(&g_lock);
    return send_reply(fd, status, out);
}

static void *conn_main(void *arg) {
    int fd = (int)(intptr_t)arg;
    while (serve_one(fd) == 0) {}
    close(fd);
    return NULL;
}

static int cli_rpc(uint32_t op, const char *payload) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, CELLULAR_SOCK_PATH, sizeof sa.sun_path - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        fprintf(stderr, "cellular_bbd2: connect %s: %s\n", CELLULAR_SOCK_PATH, strerror(errno));
        close(fd);
        return 1;
    }

    uint32_t plen = payload ? (uint32_t)strlen(payload) : 0u;
    uint32_t req[3] = { MAGIC_REQ, op, plen };
    if (write_full(fd, req, sizeof req) != 0 || (plen && write_full(fd, payload, plen) != 0)) {
        close(fd);
        return 1;
    }

    uint32_t rsp[3];
    if (read_full(fd, rsp, sizeof rsp) != 0 || rsp[0] != MAGIC_RSP || rsp[2] > 65536u) {
        close(fd);
        return 1;
    }
    char *buf = (char *)malloc((size_t)rsp[2] + 1u);
    if (!buf) { close(fd); return 1; }
    if (rsp[2] > 0 && read_full(fd, buf, rsp[2]) != 0) {
        free(buf);
        close(fd);
        return 1;
    }
    buf[rsp[2]] = '\0';
    printf("%s\n", buf);
    free(buf);
    close(fd);
    return (rsp[1] == 0u) ? 0 : 1;
}

static void print_usage(void) {
    printf("Usage: cellular_bbd2 [--probe | --status | --ping | --help]\n"
           "  (no args) : run Stage 2 baseband daemon on %s\n"
           "  --probe   : one-shot MDM9625M bring-up (CTL/DMS/UIM/NAS), print JSON, exit\n"
           "  --status  : query running daemon via %s\n"
           "  --ping    : ping running daemon\n"
           "Off-switch  : touch %s to disable all baseband access\n",
           CELLULAR_SOCK_PATH, CELLULAR_SOCK_PATH, CELLULAR_OFF_SWITCH_PATH);
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);
    setvbuf(stderr, NULL, _IOLBF, 0);

    if (argc > 1) {
        if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (strcmp(argv[1], "--ping") == 0)   return cli_rpc(OP_PING, NULL);
        if (strcmp(argv[1], "--status") == 0) return cli_rpc(OP_GET_STATUS, NULL);
    }

    cellular_modem_init(&g_modem);

    if (hw_off_switch_active(&g_hw)) {
        g_modem.off_switch_tripped = true;
        LOG("off-switch %s present; exiting cleanly without touching baseband", CELLULAR_OFF_SWITCH_PATH);
        if (argc > 1 && strcmp(argv[1], "--probe") == 0) {
            char out[2048];
            cellular_modem_to_json(&g_modem, out, sizeof out);
            printf("%s\n", out);
        }
        return 0;
    }

    if (load_frameworks() != 0) return 1;

    if (argc > 1 && strcmp(argv[1], "--probe") == 0) {
        int rc = cellular_modem_bringup(&g_modem, &g_hw_ops, &g_hw, 15);
        char out[2048];
        cellular_modem_to_json(&g_modem, out, sizeof out);
        printf("%s\n", out);
        cellular_modem_shutdown(&g_modem, &g_hw_ops, &g_hw);
        hw_close_usb(&g_hw);
        if (g_hw.bb_conn) p_IOServiceClose(g_hw.bb_conn);
        return (rc == 0) ? 0 : 1;
    }

    /* Daemon mode: initial Stage 2 bring-up, then serve root-safe UNIX socket */
    (void)cellular_modem_bringup(&g_modem, &g_hw_ops, &g_hw, 15);

    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) { LOG("socket: %s", strerror(errno)); return 1; }

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, CELLULAR_SOCK_PATH, sizeof sa.sun_path - 1);
    unlink(CELLULAR_SOCK_PATH);

    /* Atomic 0666 socket under /var/run (no chmod race); peer UID strictly gated via getpeereid() */
    mode_t old_mask = umask(0111);
    int bind_rc = bind(s, (struct sockaddr *)&sa, sizeof sa);
    umask(old_mask);
    if (bind_rc != 0 || listen(s, 8) != 0) {
        LOG("bind/listen %s: %s", CELLULAR_SOCK_PATH, strerror(errno));
        close(s);
        return 1;
    }

    LOG("listening on %s (state=%s imei=%s sim=%s)",
        CELLULAR_SOCK_PATH, cellular_state_name(g_modem.state),
        g_modem.dms.imei, qmi_uim_sim_status_name(&g_modem.uim));

    while (!g_stop) {
        int c = accept(s, NULL, NULL);
        if (c < 0) {
            if (errno == EINTR) continue;
            LOG("accept: %s", strerror(errno));
            sleep(1);
            continue;
        }
        uid_t pu = 0;
        gid_t pg = 0;
        if (getpeereid(c, &pu, &pg) != 0 || (pu != 0 && pu != 501)) {
            close(c);
            continue;
        }
        pthread_t t;
        if (pthread_create(&t, NULL, conn_main, (void *)(intptr_t)c) != 0) {
            close(c);
            continue;
        }
        pthread_detach(t);
    }

    close(s);
    unlink(CELLULAR_SOCK_PATH);
    pthread_mutex_lock(&g_lock);
    cellular_modem_shutdown(&g_modem, &g_hw_ops, &g_hw);
    hw_close_usb(&g_hw);
    if (g_hw.bb_conn) p_IOServiceClose(g_hw.bb_conn);
    pthread_mutex_unlock(&g_lock);
    return 0;
}
