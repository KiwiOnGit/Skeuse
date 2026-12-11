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

/* skeuse_bbd: Stage 1 arm64 cellular baseband daemon & CLI probe for iPhone SE (N69AP / MDM9625M / Mav10).
 * Modeled on tools/ondevice/skeuse_mtlcd.c: */

#include <errno.h>
#include <dlfcn.h>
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

#define SOCK_PATH          "/var/run/skeuse_bbd.sock" /* r21: root-owned dir; 0666 + getpeereid UID 0/501 check */
#define IOKIT_PATH         "/System/Library/Frameworks/IOKit.framework/IOKit"
#define CF_PATH            "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation"

#define MAGIC_REQ          0x51444242u /* 'BBDQ' */
#define MAGIC_RSP          0x52444242u /* 'BBDR' */
#define MAX_REQ_PAYLOAD    4096u

#define OP_PING            1u
#define OP_GET_IDENTITY    2u
#define OP_REPROBE         3u

/* AppleBasebandUserClient selectors (p29_r10_aop_a64_aes_f2qhf.raw @ 0xfffffff006fb5108) */
#define BB_SEL_RESET_MODEM      0u
#define BB_SEL_RADIO_ON         1u
#define BB_SEL_GET_RESET        4u
#define BB_SEL_OPEN             5u
#define BB_SEL_CLOSE            6u
#define BB_SEL_GET_PMU_EXT_ON  16u
#define BB_SEL_SET_CLIENT_NAME 20u

/* AppleUSBHostInterfaceUserClient selectors (IOUSBLib arm64 @ 0x521c..0x5b60) */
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

/* QMI Service & Message IDs */
#define QMI_SVC_CTL             0x00u
#define QMI_SVC_DMS             0x02u
#define QMI_CTL_GET_CLIENT_ID   0x0022u
#define QMI_CTL_REL_CLIENT_ID   0x0023u
#define QMI_DMS_GET_REV_ID      0x0023u
#define QMI_DMS_GET_SERIAL_NUMS 0x0025u

/* Minimal opaque Mach/IOKit/CoreFoundation types (no SDK framework headers required) */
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

#define LOG(...) do { fprintf(stderr, "skeuse_bbd: " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* Dynamically resolved IOKit & CoreFoundation function pointers */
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
    int powered_on;
    int hsic_enabled;
    int hsic_enumerated;
    int qmi_ready;
    int usb_pid;
    int qmi_if_num;
    char imei[32];
    char meid[32];
    char imei_svn[16];
    char rev_id[128];
} bb_state_t;

static bb_state_t g_state;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static io_connect_t g_bb_conn = 0;

/* --- Dynamic library loader --- */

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

/* --- Stage 1a: Power on MDM9625M via AppleBasebandUserClient & enable HSIC --- */

static int bb_power_on(void) {
    mach_port_t master = *p_kIOMasterPortDefault;
    io_service_t svc = p_IOServiceGetMatchingService(master, p_IOServiceMatching("AppleBaseband"));
    if (!svc) {
        svc = p_IOServiceGetMatchingService(master, p_IOServiceMatching("AppleBasebandN61"));
    }
    if (!svc) {
        LOG("AppleBaseband / AppleBasebandN61 service not found");
        return -1;
    }

    if (!g_bb_conn) {
        kern_return_t kr = p_IOServiceOpen(svc, p_mach_task_self(), 0, &g_bb_conn);
        p_IOObjectRelease(svc);
        if (kr != KERN_SUCCESS || !g_bb_conn) {
            LOG("IOServiceOpen(AppleBasebandUserClient) failed: 0x%x", kr);
            return -1;
        }
        /* Acquire exclusive open (sel 5); tolerate if already open by us */
        kr = p_IOConnectCallScalarMethod(g_bb_conn, BB_SEL_OPEN, NULL, 0, NULL, NULL);
        if (kr != KERN_SUCCESS) {
            LOG("AppleBasebandUserClient sel 5 (open) returned 0x%x (continuing)", kr);
        }
        /* Self-identify client name (sel 20, exact 64-byte struct) */
        char client_name[64];
        memset(client_name, 0, sizeof client_name);
        strncpy(client_name, "skeuse_bbd", sizeof client_name - 1);
        kr = p_IOConnectCallMethod(g_bb_conn, BB_SEL_SET_CLIENT_NAME,
                                   NULL, 0, client_name, sizeof client_name,
                                   NULL, NULL, NULL, NULL);
        if (kr != KERN_SUCCESS) {
            LOG("AppleBasebandUserClient sel 20 (setClientName) returned 0x%x", kr);
        }
    } else {
        p_IOObjectRelease(svc);
    }

    /* Power on radio / release reset (sel 1: radioOn(1)) */
    uint64_t on = 1;
    kern_return_t kr = p_IOConnectCallScalarMethod(g_bb_conn, BB_SEL_RADIO_ON, &on, 1, NULL, NULL);
    if (kr != KERN_SUCCESS) {
        LOG("AppleBasebandUserClient sel 1 (radioOn=1) failed: 0x%x", kr);
        return -1;
    }

    uint64_t rst = 0, pmu = 0;
    uint32_t cnt = 1;
    (void)p_IOConnectCallScalarMethod(g_bb_conn, BB_SEL_GET_RESET, NULL, 0, &rst, &cnt);
    cnt = 1;
    (void)p_IOConnectCallScalarMethod(g_bb_conn, BB_SEL_GET_PMU_EXT_ON, NULL, 0, &pmu, &cnt);
    LOG("radioOn(1) succeeded (getReset=%llu, getPMUExtOn=%llu)",
        (unsigned long long)rst, (unsigned long long)pmu);
    g_state.powered_on = 1;
    return 0;
}

static int bb_enable_hsic(void) {
    mach_port_t master = *p_kIOMasterPortDefault;
    io_iterator_t iter = 0;
    kern_return_t kr = p_IOServiceGetMatchingServices(master, p_IOServiceMatching("AppleUSBHSICDevice"), &iter);
    if (kr != KERN_SUCCESS || !iter) {
        LOG("IOServiceGetMatchingServices(AppleUSBHSICDevice) failed: 0x%x", kr);
        return -1;
    }
    CFStringRef key = p_CFStringCreateWithCString(NULL, "StartDevice", kCFStringEncodingUTF8);
    int enabled = 0;
    io_object_t dev;
    while ((dev = p_IOIteratorNext(iter)) != 0) {
        kr = p_IORegistryEntrySetCFProperty(dev, key, *p_kCFBooleanTrue);
        if (kr == KERN_SUCCESS) {
            enabled = 1;
            LOG("AppleUSBHSICDevice StartDevice=true succeeded");
        } else {
            LOG("AppleUSBHSICDevice StartDevice=true returned 0x%x", kr);
        }
        p_IOObjectRelease(dev);
    }
    p_CFRelease(key);
    p_IOObjectRelease(iter);
    g_state.hsic_enabled = enabled;
    return enabled ? 0 : -1;
}

/* --- Stage 1b: USB CDC Control Transport over AppleUSBHostInterfaceUserClient --- */

static int usb_ctrl_send_encap(io_connect_t conn, uint16_t if_num, const uint8_t *buf, uint16_t len) {
    uint64_t in[9] = {
        0,                  /* pipeRef = EP0 */
        CDC_REQ_TYPE_OUT,   /* bmRequestType = 0x21 */
        CDC_REQ_SEND_ENCAP, /* bRequest = 0x00 */
        0,                  /* wValue = 0 */
        if_num,             /* wIndex = bInterfaceNumber */
        len,                /* wLength */
        (uint64_t)(uintptr_t)buf,
        2000,               /* noDataTimeout (ms) */
        5000                /* completionTimeout (ms) */
    };
    kern_return_t kr = p_IOConnectCallMethod(conn, USB_IF_SEL_CTRL_OUT,
                                             in, 9, buf, len,
                                             NULL, NULL, NULL, NULL);
    return (kr == KERN_SUCCESS) ? 0 : -1;
}

static int usb_ctrl_get_encap(io_connect_t conn, uint16_t if_num, uint8_t *buf, size_t cap, size_t *out_len) {
    uint64_t in[9] = {
        0,                  /* pipeRef = EP0 */
        CDC_REQ_TYPE_IN,    /* bmRequestType = 0xa1 */
        CDC_REQ_GET_ENCAP,  /* bRequest = 0x01 */
        0,                  /* wValue = 0 */
        if_num,             /* wIndex = bInterfaceNumber */
        (uint64_t)cap,      /* wLength */
        (uint64_t)(uintptr_t)buf,
        2000,               /* noDataTimeout (ms) */
        5000                /* completionTimeout (ms) */
    };
    uint64_t out_s = 0;
    uint32_t out_sc = 1;
    size_t sz = cap;
    kern_return_t kr = p_IOConnectCallMethod(conn, USB_IF_SEL_CTRL_IN,
                                             in, 9, NULL, 0,
                                             &out_s, &out_sc, buf, &sz);
    if (kr != KERN_SUCCESS) return -1;
    *out_len = sz;
    return 0;
}

/* --- Stage 1c: Minimal QMI QMUX / CTL / DMS wire codec --- */

static uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void wr_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

/*
 * Send one QMUX frame over CDC SEND_ENCAPSULATED_COMMAND and poll CDC GET_ENCAPSULATED_RESPONSE
 * for a matching service + msg_id response (skips asynchronous indications).
 */
static int qmi_transact(io_connect_t conn, uint16_t if_num,
                        uint8_t svc, uint8_t cid, uint16_t tx_id, uint16_t msg_id,
                        const uint8_t *req_tlv, uint16_t req_tlv_len,
                        uint8_t *rsp_tlv, size_t rsp_tlv_cap, size_t *rsp_tlv_len) {
    uint8_t tx[256];
    size_t hdr_len = (svc == QMI_SVC_CTL) ? 12u : 13u; /* 6B QMUX + (6B CTL or 7B SVC) */
    if (hdr_len + req_tlv_len > sizeof tx) return -1;

    tx[0] = 0x01; /* QMUX I/F type */
    wr_le16(tx + 1, (uint16_t)(hdr_len + req_tlv_len - 1u));
    tx[3] = 0x00; /* control point */
    tx[4] = svc;
    tx[5] = cid;
    if (svc == QMI_SVC_CTL) {
        tx[6] = 0x00; /* request */
        tx[7] = (uint8_t)(tx_id & 0xffu);
        wr_le16(tx + 8, msg_id);
        wr_le16(tx + 10, req_tlv_len);
    } else {
        tx[6] = 0x00; /* request */
        wr_le16(tx + 7, tx_id);
        wr_le16(tx + 9, msg_id);
        wr_le16(tx + 11, req_tlv_len);
    }
    if (req_tlv_len && req_tlv) {
        memcpy(tx + hdr_len, req_tlv, req_tlv_len);
    }

    if (usb_ctrl_send_encap(conn, if_num, tx, (uint16_t)(hdr_len + req_tlv_len)) != 0) {
        return -1;
    }

    uint8_t rx[1024];
    for (int tries = 0; tries < 25; tries++) {
        size_t rx_len = 0;
        if (usb_ctrl_get_encap(conn, if_num, rx, sizeof rx, &rx_len) != 0 || rx_len < hdr_len) {
            usleep(40000);
            continue;
        }
        if (rx[0] != 0x01 || rx[4] != svc) {
            usleep(20000);
            continue;
        }
        uint16_t r_msg = (svc == QMI_SVC_CTL) ? rd_le16(rx + 8) : rd_le16(rx + 9);
        uint16_t r_tlen = (svc == QMI_SVC_CTL) ? rd_le16(rx + 10) : rd_le16(rx + 11);
        uint8_t r_flags = rx[6];
        /* Require response bit (CTL=0x01, SVC=0x02) and matching msg_id */
        if ((svc == QMI_SVC_CTL && !(r_flags & 0x01u)) ||
            (svc != QMI_SVC_CTL && !(r_flags & 0x02u)) ||
            r_msg != msg_id) {
            continue;
        }
        if (hdr_len + r_tlen > rx_len || r_tlen > rsp_tlv_cap) return -1;
        memcpy(rsp_tlv, rx + hdr_len, r_tlen);
        *rsp_tlv_len = r_tlen;
        return 0;
    }
    return -1;
}

static const uint8_t *qmi_find_tlv(const uint8_t *buf, size_t len, uint8_t tag, uint16_t *out_len) {
    size_t off = 0;
    while (off + 3u <= len) {
        uint8_t t = buf[off];
        uint16_t l = rd_le16(buf + off + 1);
        off += 3u;
        if (off + l > len) break;
        if (t == tag) {
            *out_len = l;
            return buf + off;
        }
        off += l;
    }
    return NULL;
}

static int qmi_check_result_tlv(const uint8_t *buf, size_t len) {
    uint16_t rlen = 0;
    const uint8_t *r = qmi_find_tlv(buf, len, 0x02, &rlen);
    if (!r || rlen < 4u) return -1;
    uint16_t res = rd_le16(r);
    uint16_t err = rd_le16(r + 2);
    if (res != 0) {
        LOG("QMI error result=%u code=0x%04x", res, err);
        return -1;
    }
    return 0;
}

static void copy_ascii_tlv(char *dst, size_t dst_cap, const uint8_t *src, uint16_t len) {
    size_t n = (len < dst_cap - 1u) ? (size_t)len : (dst_cap - 1u);
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = src[i];
        if (c >= 0x20 && c < 0x7f) dst[j++] = (char)c;
    }
    dst[j] = '\0';
}

static int probe_qmi_on_interface(io_service_t iface, int pid, int if_num) {
    io_connect_t conn = 0;
    kern_return_t kr = p_IOServiceOpen(iface, p_mach_task_self(), 0, &conn);
    if (kr != KERN_SUCCESS || !conn) return -1;

    uint64_t seize = 0;
    kr = p_IOConnectCallScalarMethod(conn, USB_IF_SEL_OPEN, &seize, 1, NULL, NULL);
    if (kr != KERN_SUCCESS) {
        p_IOServiceClose(conn);
        return -1;
    }

    int rc = -1;
    uint8_t cid_req[4] = { 0x01, 0x01, 0x00, QMI_SVC_DMS }; /* TLV 0x01: service = DMS */
    uint8_t rsp[512];
    size_t rlen = 0;

    if (qmi_transact(conn, (uint16_t)if_num, QMI_SVC_CTL, 0, 1, QMI_CTL_GET_CLIENT_ID,
                     cid_req, sizeof cid_req, rsp, sizeof rsp, &rlen) == 0 &&
        qmi_check_result_tlv(rsp, rlen) == 0) {
        uint16_t alen = 0;
        const uint8_t *alloc = qmi_find_tlv(rsp, rlen, 0x01, &alen);
        if (alloc && alen >= 2u && alloc[0] == QMI_SVC_DMS) {
            uint8_t dms_cid = alloc[1];
            LOG("QMI DMS client_id=%u on VID=0x%04x PID=0x%04x if=%d", dms_cid, QUALCOMM_VID, pid, if_num);

            /* QMI_DMS_GET_DEVICE_SERIAL_NUMBERS (0x0025): TLV 0x11=IMEI, 0x12=MEID, 0x13=IMEI SVN */
            if (qmi_transact(conn, (uint16_t)if_num, QMI_SVC_DMS, dms_cid, 1, QMI_DMS_GET_SERIAL_NUMS,
                             NULL, 0, rsp, sizeof rsp, &rlen) == 0 &&
                qmi_check_result_tlv(rsp, rlen) == 0) {
                uint16_t tlen = 0;
                const uint8_t *v = qmi_find_tlv(rsp, rlen, 0x11, &tlen);
                if (v) copy_ascii_tlv(g_state.imei, sizeof g_state.imei, v, tlen);
                v = qmi_find_tlv(rsp, rlen, 0x12, &tlen);
                if (v) copy_ascii_tlv(g_state.meid, sizeof g_state.meid, v, tlen);
                v = qmi_find_tlv(rsp, rlen, 0x13, &tlen);
                if (v) copy_ascii_tlv(g_state.imei_svn, sizeof g_state.imei_svn, v, tlen);
            }

            /* QMI_DMS_GET_DEVICE_REV_ID (0x0023): TLV 0x01=Firmware Revision ASCII */
            if (qmi_transact(conn, (uint16_t)if_num, QMI_SVC_DMS, dms_cid, 2, QMI_DMS_GET_REV_ID,
                             NULL, 0, rsp, sizeof rsp, &rlen) == 0 &&
                qmi_check_result_tlv(rsp, rlen) == 0) {
                uint16_t tlen = 0;
                const uint8_t *v = qmi_find_tlv(rsp, rlen, 0x01, &tlen);
                if (v) copy_ascii_tlv(g_state.rev_id, sizeof g_state.rev_id, v, tlen);
            }

            /* Release DMS CID cleanly */
            uint8_t rel_req[5] = { 0x01, 0x02, 0x00, QMI_SVC_DMS, dms_cid };
            (void)qmi_transact(conn, (uint16_t)if_num, QMI_SVC_CTL, 0, 2, QMI_CTL_REL_CLIENT_ID,
                               rel_req, sizeof rel_req, rsp, sizeof rsp, &rlen);

            if (g_state.imei[0] || g_state.rev_id[0]) {
                g_state.qmi_ready = 1;
                g_state.usb_pid = pid;
                g_state.qmi_if_num = if_num;
                rc = 0;
            }
        }
    }

    (void)p_IOConnectCallScalarMethod(conn, USB_IF_SEL_CLOSE, NULL, 0, NULL, NULL);
    p_IOServiceClose(conn);
    return rc;
}

static int wait_and_probe_hsic_qmi(int timeout_sec) {
    mach_port_t master = *p_kIOMasterPortDefault;
    for (int sec = 0; sec < timeout_sec; sec++) {
        io_iterator_t iter = 0;
        kern_return_t kr = p_IOServiceGetMatchingServices(master, p_IOServiceMatching("IOUSBHostInterface"), &iter);
        if (kr == KERN_SUCCESS && iter) {
            io_object_t iface;
            while ((iface = p_IOIteratorNext(iter)) != 0) {
                int32_t vid = 0, pid = 0, if_num = -1, if_cls = 0;
                if (reg_get_int32(iface, "idVendor", &vid) == 0 && vid == QUALCOMM_VID) {
                    (void)reg_get_int32(iface, "idProduct", &pid);
                    (void)reg_get_int32(iface, "bInterfaceNumber", &if_num);
                    (void)reg_get_int32(iface, "bInterfaceClass", &if_cls);
                    g_state.hsic_enumerated = 1;
                    if (if_num >= 0 && (if_cls == 0xff || if_cls == 0x02)) {
                        if (probe_qmi_on_interface(iface, pid, if_num) == 0) {
                            p_IOObjectRelease(iface);
                            p_IOObjectRelease(iter);
                            return 0;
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

/* Firmware already loaded by skeuse_sahara (PID 0x9011): touching power/HSIC again resets it to Sahara (0x9008). */
static int modem_operational(void) {
    io_iterator_t iter = 0;
    int up = 0;
    if (p_IOServiceGetMatchingServices(*p_kIOMasterPortDefault, p_IOServiceMatching("IOUSBHostInterface"), &iter) || !iter)
        return 0;
    io_object_t o;
    while ((o = p_IOIteratorNext(iter)) != 0) {
        int32_t vid = 0, pid = 0;
        if (reg_get_int32(o, "idVendor", &vid) == 0 && vid == QUALCOMM_VID &&
            reg_get_int32(o, "idProduct", &pid) == 0 && pid == 0x9011) up = 1;
        p_IOObjectRelease(o);
    }
    p_IOObjectRelease(iter);
    return up;
}

static int run_stage1_probe(int timeout_sec) {
    if (modem_operational()) {
        g_state.powered_on = 1;
    } else {
        if (bb_power_on() != 0) return -1;
        (void)bb_enable_hsic();
    }
    if (wait_and_probe_hsic_qmi(timeout_sec) != 0) {
        LOG("HSIC QMI DMS probe timed out after %ds (hsic_enumerated=%d)",
            timeout_sec, g_state.hsic_enumerated);
        return -1;
    }
    return 0;
}

/* --- Daemon UNIX socket server (modeled on skeuse_mtlcd.c) --- */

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
    if (h[2] > 0) {
        char discard[256];
        size_t rem = h[2];
        while (rem) {
            size_t chunk = (rem < sizeof discard) ? rem : sizeof discard;
            if (read_full(fd, discard, chunk) != 0) return -1;
            rem -= chunk;
        }
    }

    char out[512];
    if (h[1] == OP_PING) {
        return send_reply(fd, 0, "{\"ok\":true,\"service\":\"skeuse_bbd\"}");
    } else if (h[1] == OP_GET_IDENTITY || h[1] == OP_REPROBE) {
        pthread_mutex_lock(&g_lock);
        if (h[1] == OP_REPROBE || !g_state.qmi_ready) {
            (void)run_stage1_probe(10);
        }
        snprintf(out, sizeof out,
                 "{\"powered_on\":%d,\"hsic_enabled\":%d,\"hsic_enumerated\":%d,"
                 "\"qmi_ready\":%d,\"usb_pid\":%d,\"qmi_if\":%d,"
                 "\"imei\":\"%s\",\"meid\":\"%s\",\"imei_svn\":\"%s\",\"rev_id\":\"%s\"}",
                 g_state.powered_on, g_state.hsic_enabled, g_state.hsic_enumerated,
                 g_state.qmi_ready, g_state.usb_pid, g_state.qmi_if_num,
                 g_state.imei, g_state.meid, g_state.imei_svn, g_state.rev_id);
        pthread_mutex_unlock(&g_lock);
        return send_reply(fd, g_state.qmi_ready ? 0u : 1u, out);
    }
    return send_reply(fd, 2u, "{\"error\":\"unknown_op\"}");
}

static void *conn_main(void *arg) {
    int fd = (int)(intptr_t)arg;
    while (serve_one(fd) == 0) {}
    close(fd);
    return NULL;
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IOLBF, 0);

    if (load_frameworks() != 0) return 1;

    if (argc > 1 && strcmp(argv[1], "--hsic") == 0) return bb_enable_hsic() == 0 ? 0 : 1;  /* link only, no AppleBaseband client */

    if (argc > 1 && strcmp(argv[1], "--probe") == 0) {
        int rc = run_stage1_probe(15);
        printf("powered_on=%d\nhsic_enabled=%d\nhsic_enumerated=%d\nqmi_ready=%d\n"
               "usb_pid=0x%04x\nqmi_if=%d\nimei=%s\nmeid=%s\nimei_svn=%s\nrev_id=%s\n",
               g_state.powered_on, g_state.hsic_enabled, g_state.hsic_enumerated,
               g_state.qmi_ready, g_state.usb_pid, g_state.qmi_if_num,
               g_state.imei, g_state.meid, g_state.imei_svn, g_state.rev_id);
        if (g_bb_conn) p_IOServiceClose(g_bb_conn);
        return (rc == 0) ? 0 : 1;
    }

    /* Daemon mode: perform initial Stage 1 bring-up, then serve UNIX socket */
    (void)run_stage1_probe(15);

    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) { LOG("socket: %s", strerror(errno)); return 1; }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, SOCK_PATH, sizeof sa.sun_path - 1);
    unlink(SOCK_PATH);

    mode_t old_mask = umask(0111); /* r21: 0666 so uid 501 clients can connect; access enforced by getpeereid() below */
    int bind_rc = bind(s, (struct sockaddr *)&sa, sizeof sa);
    umask(old_mask);
    if (bind_rc != 0 || listen(s, 8) != 0) {
        LOG("bind/listen %s: %s", SOCK_PATH, strerror(errno));
        close(s);
        return 1;
    }

    LOG("ready on %s (qmi_ready=%d imei=%s)", SOCK_PATH, g_state.qmi_ready, g_state.imei);
    for (;;) {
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
}
