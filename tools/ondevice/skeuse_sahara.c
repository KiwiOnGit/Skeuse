/*
 * Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
 * Copyright (C) 2026  KiwiOnGit
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

/* skeuse_sahara.c — Qualcomm Sahara v2 HSIC firmware loader for iPhone SE (Mav10 / MDM9625M). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>

typedef uint32_t mach_port_t, io_service_t, io_object_t, io_iterator_t, io_connect_t;
typedef int kern_return_t;
typedef const void *CFTypeRef, *CFStringRef, *CFDictionaryRef;
typedef void *CFMutableDictionaryRef;

extern mach_port_t mach_task_self_;
extern void *IOServiceMatching(const char *name);
extern io_service_t IOServiceGetMatchingService(mach_port_t m, void *matching);
extern io_object_t IOIteratorNext(io_iterator_t it);
extern kern_return_t IORegistryEntryCreateCFProperties(io_service_t entry, CFMutableDictionaryRef *props, CFTypeRef alloc, uint32_t opts);
extern kern_return_t IOServiceOpen(io_service_t s, mach_port_t task, uint32_t type, io_connect_t *c);
extern kern_return_t IOServiceClose(io_connect_t c);
extern kern_return_t IOObjectRelease(io_object_t o);
extern CFStringRef CFStringCreateWithCString(CFTypeRef a, const char *s, uint32_t enc);
extern const void *CFDictionaryGetValue(CFDictionaryRef d, const void *k);
extern void CFRelease(CFTypeRef cf);

typedef kern_return_t (*fn_GetMatching)(mach_port_t, void *, io_iterator_t *);
typedef kern_return_t (*fn_CallMethod)(io_connect_t, uint32_t, const uint64_t *, uint32_t, const void *, size_t, uint64_t *, uint32_t *, void *, size_t *);
typedef kern_return_t (*fn_SetProp)(io_service_t, CFStringRef, CFTypeRef);
static int (*pCFNum)(CFTypeRef, int, void *);

#define FW_DIR   "/usr/local/standalone/firmware/Baseband/Mav10"
#define BBFS_DIR "/private/var/wireless/baseband_data/bbfs"

static const char *image_path(uint32_t id, int *optional_efs) {
    if (optional_efs) *optional_efs = 0;
    switch (id) {
        case 21: return FW_DIR "/sbl1.mbn";
        case 23: return FW_DIR "/rpm.mbn";
        case 25: return FW_DIR "/tz.mbn";
        case 6:  return FW_DIR "/apps.mbn";
        case 8:  return FW_DIR "/qdsp6sw.mbn";
        case 31: return FW_DIR "/mba.mbn";
        case 28: return FW_DIR "/dsp3.mbn";
        case 29: return FW_DIR "/acdb.mbn";
        case 30: return FW_DIR "/wdt.mbn";
        case 0x43464700u: return FW_DIR "/bbcfg.mbn";       // "CFG\0"
        case 16: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/efs1.bin";
        case 17: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/efs2.bin";
        case 20: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/efs3.bin";
        case 0x50524f56u: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/prov.der";  // "PROV"
        case 0x43414c00u: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/cal.der";   // "CAL\0"
        case 0x50414300u: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/bbpac.der"; // "PAC\0"
        case 0x41435400u: if (optional_efs) *optional_efs = 1; return BBFS_DIR "/act.der";   // "ACT\0"
        default: return NULL;
    }
}

static int get_int(CFDictionaryRef p, const char *name) {
    CFStringRef k = CFStringCreateWithCString(0, name, 0x08000100);
    CFTypeRef v = CFDictionaryGetValue(p, k);
    CFRelease(k);
    int out = -1;
    if (v && pCFNum) pCFNum(v, 3, &out);
    return out;
}

static kern_return_t usb_read(fn_CallMethod callM, io_connect_t c, void *buf, size_t *len) {
    uint64_t in6[5] = { 1, 5000, 5000, 0, 0 };
    return callM(c, 6, in6, 5, 0, 0, 0, 0, buf, len);
}

static kern_return_t usb_write_all(fn_CallMethod callM, io_connect_t c, const uint8_t *buf, size_t len) {
    uint64_t in7[5] = { 2, 5000, 5000, 0, 0 };
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 4096) chunk = 4096;
        kern_return_t kr = callM(c, 7, in7, 5, buf + off, chunk, 0, 0, 0, 0);
        if (kr != 0) return kr;
        off += chunk;
    }
    return 0;
}

static void list_usb(fn_GetMatching pGetMatching) {
    io_iterator_t it = 0;
    pGetMatching(0, IOServiceMatching("IOUSBHostInterface"), &it);
    io_object_t o;
    int n = 0;
    while (it && (o = IOIteratorNext(it))) {
        CFMutableDictionaryRef p = 0;
        if (IORegistryEntryCreateCFProperties(o, &p, 0, 0) == 0 && p) {
            printf("  USB_IF[%d]: vid=0x%04x pid=0x%04x if=%d cls=%d sub=%d proto=%d\n",
                   n++, get_int(p, "idVendor"), get_int(p, "idProduct"),
                   get_int(p, "bInterfaceNumber"), get_int(p, "bInterfaceClass"),
                   get_int(p, "bInterfaceSubClass"), get_int(p, "bInterfaceProtocol"));
            CFRelease(p);
        }
        IOObjectRelease(o);
    }
    if (it) IOObjectRelease(it);
    if (n == 0) printf("  (no IOUSBHostInterface found)\n");
}

static int run_sahara_session(fn_CallMethod callM, io_connect_t c) {
    uint64_t seize = 1;
    if (callM(c, 0, &seize, 1, 0, 0, 0, 0, 0, 0) != 0) { printf("sahara: Open failed\n"); return -1; }

    int cur_fd = -1;
    uint32_t cur_id = 0xffffffffu;
    size_t io_cap = 1024 * 1024;
    uint8_t *io_buf = malloc(io_cap);
    uint32_t pkt[512];
    int rc = 0;

    for (;;) {
        size_t osz = sizeof(pkt);
        memset(pkt, 0, sizeof(pkt));
        kern_return_t kr = usb_read(callM, c, pkt, &osz);
        if (kr != 0 || osz < 8) {
            printf("sahara: read ended kr=0x%x osz=%zu\n", kr, osz);
            rc = -1;
            break;
        }
        uint32_t cmd = pkt[0];
        if (cmd == 1) { // SAHARA_HELLO
            printf("sahara: HELLO ver=%u min=%u maxcmd=%u mode=%u\n", pkt[2], pkt[3], pkt[4], pkt[5]);
            uint32_t rsp[12] = { 2, 48, pkt[2], pkt[3], 0, pkt[5], 0,0,0,0,0,0 };
            if (usb_write_all(callM, c, (const uint8_t *)rsp, 48) != 0) { printf("sahara: HELLO_RSP write failed\n"); rc = -1; break; }
        } else if (cmd == 0xa0) { // MAVERICK_ERASE_QUERY
            printf("sahara: MAVERICK_ERASE_QUERY len=%u erase_ind=%u\n", pkt[1], pkt[2]);
            uint32_t rsp[4] = { 0xa1, 16, 0, 0x48534943u }; // erase=0, HSIC cookie
            if (usb_write_all(callM, c, (const uint8_t *)rsp, 16) != 0) { printf("sahara: ERASE_RSP write failed\n"); rc = -1; break; }
        } else if (cmd == 0xa2) { // MAVERICK_ROOT_MANIFEST_QUERY
            printf("sahara: MAVERICK_ROOT_MANIFEST_QUERY len=%u\n", pkt[1]);
            int tfd = open(FW_DIR "/bbticket.der", O_RDONLY);
            if (tfd < 0) { printf("sahara: failed to open bbticket.der\n"); rc = -2; break; }
            ssize_t tlen = read(tfd, io_buf + 8, io_cap - 8);
            close(tfd);
            if (tlen <= 0) { printf("sahara: empty bbticket.der\n"); rc = -2; break; }
            uint32_t *hdr = (uint32_t *)io_buf;
            hdr[0] = 0xa3;
            hdr[1] = (uint32_t)(tlen + 8);
            printf("sahara: sending MAVERICK_ROOT_MANIFEST_RSP (%zd bytes bbticket.der)\n", tlen);
            if (usb_write_all(callM, c, io_buf, (size_t)tlen + 8) != 0) { printf("sahara: MANIFEST_RSP write failed\n"); rc = -1; break; }
        } else if (cmd == 0xa5) { // MAVERICK_SEND_HASHES_QUERY
            printf("sahara: MAVERICK_SEND_HASHES_QUERY len=%u -> replying success=1\n", pkt[1]);
            uint32_t rsp[3] = { 0xa6, 12, 1 };
            if (usb_write_all(callM, c, (const uint8_t *)rsp, 12) != 0) { printf("sahara: HASH_RSP write failed\n"); rc = -1; break; }
        } else if (cmd == 0xa4) { // MAVERICK_END
            printf("sahara: MAVERICK_END! (len=%u) -> sending SAHARA_DONE\n", pkt[1]);
            uint32_t done[2] = { 5, 8 };
            if (usb_write_all(callM, c, (const uint8_t *)done, 8) != 0) { printf("sahara: DONE write failed\n"); rc = -1; break; }
        } else if (cmd == 3 || cmd == 18) { // SAHARA_READ_DATA / SAHARA_READ_DATA_64
            uint32_t img_id;
            uint64_t off, dlen;
            if (cmd == 3) {
                img_id = pkt[2]; off = pkt[3]; dlen = pkt[4];
            } else {
                uint64_t *p64 = (uint64_t *)(pkt + 2);
                img_id = (uint32_t)p64[0]; off = p64[1]; dlen = p64[2];
            }
            if (img_id != cur_id) {
                if (cur_fd >= 0) { close(cur_fd); cur_fd = -1; }
                int opt_efs = 0;
                const char *p = image_path(img_id, &opt_efs);
                printf("sahara: requesting image_id=%u (0x%08x, cmd=%u, off=%llu, len=%llu) -> %s\n",
                       img_id, img_id, cmd, (unsigned long long)off, (unsigned long long)dlen, p ? p : "UNKNOWN!");
                if (!p) { rc = -2; break; }
                cur_fd = open(p, O_RDONLY);
                if (cur_fd < 0) {
                    if (opt_efs) {
                        printf("sahara: optional EFS %s missing -> zero-filling %llu bytes\n", p, (unsigned long long)dlen);
                    } else {
                        printf("sahara: failed to open %s\n", p);
                        rc = -2;
                        break;
                    }
                }
                cur_id = img_id;
            }
            if (dlen > io_cap) { free(io_buf); io_cap = (size_t)dlen; io_buf = malloc(io_cap); }
            size_t got = 0;
            if (cur_fd >= 0) {
                lseek(cur_fd, (off_t)off, SEEK_SET);
                while (got < dlen) {
                    ssize_t r = read(cur_fd, io_buf + got, (size_t)(dlen - got));
                    if (r <= 0) break;
                    got += (size_t)r;
                }
            }
            if (got < dlen) {
                memset(io_buf + got, 0, (size_t)(dlen - got));
                if (cur_fd < 0 && off == 0 && dlen == 40) {
                    uint32_t *hdr = (uint32_t *)io_buf;
                    hdr[0] = img_id;
                    hdr[1] = 3; // MBN header_vsn_num = 3, image_size = 0 (empty optional EFS)
                }
            }
            kr = usb_write_all(callM, c, io_buf, (size_t)dlen);
            if (kr != 0) { printf("sahara: write data failed kr=0x%x (id=%u off=%llu len=%llu)\n", kr, img_id, (unsigned long long)off, (unsigned long long)dlen); rc = -1; break; }
        } else if (cmd == 4) { // SAHARA_END_IMAGE_TX
            printf("sahara: END_IMAGE_TX image_id=%u status=%u\n", pkt[2], pkt[3]);
            if (pkt[3] != 0) { rc = -3; break; }
            uint32_t done[2] = { 5, 8 };
            usb_write_all(callM, c, (const uint8_t *)done, 8);
        } else if (cmd == 6) { // SAHARA_DONE_RSP
            printf("sahara: DONE_RSP image_tx_status=%u (cur_id=%u)\n", pkt[2], cur_id);
            if (pkt[2] == 1) {
                printf("sahara: ALL IMAGES COMPLETE! Modem booting to operational mode!\n");
                rc = 1;
                break;
            }
            if (cur_id == 21) {
                printf("sahara: SBL1 done, waiting for SBL1 re-enumeration...\n");
                rc = 0;
                break;
            }
            // Otherwise (status == 0), more images/stages follow on this same USB connection!
        } else {
            printf("sahara: unexpected cmd=%u len=%u p2=%u p3=%u\n", cmd, pkt[1], pkt[2], pkt[3]);
            rc = -4;
            break;
        }
    }

    if (cur_fd >= 0) close(cur_fd);
    free(io_buf);
    callM(c, 1, 0, 0, 0, 0, 0, 0, 0, 0);
    IOServiceClose(c);
    return rc;
}

static void copy_field(char *dst, size_t cap, const uint8_t *src, size_t len) {
    if (len >= cap) len = cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void write_kv_fd(int fd, const char *k, const char *v) {
    (void)write(fd, k, strlen(k));
    (void)write(fd, "=", 1);
    (void)write(fd, v, strlen(v));
    (void)write(fd, "\n", 1);
}

static void probe_qmi(fn_GetMatching pGetMatching, fn_CallMethod callM) {
    io_iterator_t it = 0;
    pGetMatching(0, IOServiceMatching("IOUSBHostInterface"), &it);
    io_object_t o;
    while (it && (o = IOIteratorNext(it))) {
        CFMutableDictionaryRef p = 0;
        if (IORegistryEntryCreateCFProperties(o, &p, 0, 0) == 0 && p) {
            int vid = get_int(p, "idVendor"), pid = get_int(p, "idProduct"), ifn = get_int(p, "bInterfaceNumber");
            int cls = get_int(p, "bInterfaceClass"), sub = get_int(p, "bInterfaceSubClass"), proto = get_int(p, "bInterfaceProtocol");
            CFRelease(p);
            if (vid == 0x05c6 && pid == 0x9011) {
                io_connect_t c = 0;
                kern_return_t okr = IOServiceOpen(o, mach_task_self_, 0, &c);
                printf("IF %d (cls=%d sub=%d proto=%d): open=0x%x", ifn, cls, sub, proto, okr);
                if (okr == 0 && c) {
                    uint64_t seize = 1;
                    kern_return_t skr = callM(c, 0, &seize, 1, 0, 0, 0, 0, 0, 0);
                    printf(" seize=0x%x", skr);
                    if (skr == 0) {
                        int in_pipe = -1, out_pipe = -1;
                        for (uint64_t pipe = 1; pipe <= 6; pipe++) {
                            uint64_t out5[5] = {0}; uint32_t oc5 = 5;
                            if (callM(c, 5, &pipe, 1, 0, 0, out5, &oc5, 0, 0) == 0) {
                                // out5[0]=direction (0=OUT, 1=IN), out5[1]=number, out5[2]=transferType (2=BULK, 3=INTR), out5[3]=maxPkt
                                printf(" [p%llu:dir=%llu,t=%llu,mps=%llu]", pipe, out5[0], out5[2], out5[3]);
                                if (out5[2] == 2 && out5[0] == 1 && in_pipe < 0) in_pipe = (int)pipe;
                                if (out5[2] == 2 && out5[0] == 0 && out_pipe < 0) out_pipe = (int)pipe;
                            }
                        }
                        if (ifn == 2 && in_pipe > 0 && out_pipe > 0) {
                            // Try AT command on IF 2
                            const char *at = "ATI\r\nAT+CGSN\r\n";
                            uint64_t in7[5] = { (uint64_t)out_pipe, 1000, 1000, 0, 0 };
                            kern_return_t wkr = callM(c, 7, in7, 5, at, strlen(at), 0, 0, 0, 0);
                            uint8_t rx[256] = {0}; size_t rsz = sizeof(rx) - 1;
                            uint64_t in6[5] = { (uint64_t)in_pipe, 1000, 1000, 0, 0 };
                            kern_return_t rkr = (wkr == 0) ? callM(c, 6, in6, 5, 0, 0, 0, 0, rx, &rsz) : wkr;
                            printf(" AT(w=0x%x,r=0x%x,n=%zu)='%.*s'", wkr, rkr, rsz, (int)rsz, (char *)rx);
                        }
                        if (ifn == 5) {
                            // Full QMI DMS + UIM probe on IF 5
                            uint8_t rx[512]; size_t rsz;
                            uint64_t out_s = 0; uint32_t out_sc = 1;
                            // Helper: send QMI frame and read matching response (skipping indications)
                            #define QMI_TXRX(frame, flen, svc_exp, msg_exp) do { \
                                uint64_t io_o[9] = { 0, 0x21, 0x00, 0, (uint64_t)ifn, (flen), (uint64_t)(uintptr_t)(frame), 2000, 5000 }; \
                                callM(c, 12, io_o, 9, (frame), (flen), 0, 0, 0, 0); \
                                rsz = 0; \
                                for (int _t = 0; _t < 15; _t++) { \
                                    size_t _sz = sizeof(rx); memset(rx, 0, sizeof(rx)); \
                                    uint64_t io_i[9] = { 0, 0xa1, 0x01, 0, (uint64_t)ifn, sizeof(rx), (uint64_t)(uintptr_t)rx, 2000, 5000 }; \
                                    if (callM(c, 13, io_i, 9, 0, 0, &out_s, &out_sc, rx, &_sz) == 0 && _sz >= 12) { \
                                        uint16_t _m = (rx[4] == 0) ? (uint16_t)(rx[8] | (rx[9] << 8)) : (uint16_t)(rx[9] | (rx[10] << 8)); \
                                        if (rx[4] == (svc_exp) && _m == (msg_exp)) { rsz = _sz; break; } \
                                    } \
                                    usleep(30000); \
                                } \
                            } while (0)

                            // 1. Allocate DMS client ID (svc 0x02)
                            uint8_t alloc_dms[16] = { 0x01, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x22, 0x00, 0x04, 0x00, 0x01, 0x01, 0x00, 0x02 };
                            QMI_TXRX(alloc_dms, 16, 0x00, 0x0022);
                            uint8_t dms_cid = 0;
                            if (rsz >= 24) {
                                for (size_t k = 12; k + 5 <= rsz; ) {
                                    uint8_t t = rx[k]; uint16_t l = (uint16_t)(rx[k+1] | (rx[k+2] << 8));
                                    if (t == 0x01 && l >= 2) { dms_cid = rx[k+4]; break; }
                                    k += 3 + l;
                                }
                            }
                            printf("\n  QMI DMS cid=%u (rsz=%zu)\n", dms_cid, rsz);
                            char imei_s[32] = {0}, meid_s[32] = {0}, svn_s[16] = {0}, rev_s[64] = {0};
                            int sim_state = 0;
                            if (dms_cid) {
                                // 2. DMS_GET_DEVICE_SERIAL_NUMBERS (0x0025)
                                uint8_t get_sn[13] = { 0x01, 0x0c, 0x00, 0x00, 0x02, dms_cid, 0x00, 0x01, 0x00, 0x25, 0x00, 0x00, 0x00 };
                                QMI_TXRX(get_sn, 13, 0x02, 0x0025);
                                printf("  DMS_GET_SERIAL_NUMS (rsz=%zu):", rsz);
                                for (size_t k = 13; k + 3 <= rsz; ) {
                                    uint8_t t = rx[k]; uint16_t l = (uint16_t)(rx[k+1] | (rx[k+2] << 8));
                                    if (k + 3 + l > rsz) break;
                                    if (t == 0x11) { copy_field(imei_s, sizeof(imei_s), rx + k + 3, l); printf(" IMEI=%s", imei_s); }
                                    if (t == 0x12) { copy_field(meid_s, sizeof(meid_s), rx + k + 3, l); printf(" MEID=%s", meid_s); }
                                    if (t == 0x13) { copy_field(svn_s, sizeof(svn_s), rx + k + 3, l); printf(" SVN=%s", svn_s); }
                                    k += 3 + l;
                                }
                                printf("\n");
                                // 3. DMS_GET_DEVICE_REV_ID (0x0023)
                                uint8_t get_rev[13] = { 0x01, 0x0c, 0x00, 0x00, 0x02, dms_cid, 0x00, 0x02, 0x00, 0x23, 0x00, 0x00, 0x00 };
                                QMI_TXRX(get_rev, 13, 0x02, 0x0023);
                                printf("  DMS_GET_REV_ID (rsz=%zu):", rsz);
                                for (size_t k = 13; k + 3 <= rsz; ) {
                                    uint8_t t = rx[k]; uint16_t l = (uint16_t)(rx[k+1] | (rx[k+2] << 8));
                                    if (k + 3 + l > rsz) break;
                                    if (t == 0x01) { copy_field(rev_s, sizeof(rev_s), rx + k + 3, l); printf(" REV=%s", rev_s); }
                                    k += 3 + l;
                                }
                                printf("\n");
                                // Release DMS CID
                                uint8_t rel_dms[17] = { 0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x23, 0x00, 0x05, 0x00, 0x01, 0x02, 0x00, 0x02, dms_cid };
                                QMI_TXRX(rel_dms, 17, 0x00, 0x0023);
                            }
                            // 4. Allocate UIM client ID (svc 0x0b) & check SIM card status (0x002f)
                            uint8_t alloc_uim[16] = { 0x01, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x22, 0x00, 0x04, 0x00, 0x01, 0x01, 0x00, 0x0b };
                            QMI_TXRX(alloc_uim, 16, 0x00, 0x0022);
                            uint8_t uim_cid = 0;
                            if (rsz >= 24) {
                                for (size_t k = 12; k + 5 <= rsz; ) {
                                    uint8_t t = rx[k]; uint16_t l = (uint16_t)(rx[k+1] | (rx[k+2] << 8));
                                    if (t == 0x01 && l >= 2) { uim_cid = rx[k+4]; break; }
                                    k += 3 + l;
                                }
                            }
                            if (uim_cid) {
                                uint8_t get_sim[13] = { 0x01, 0x0c, 0x00, 0x00, 0x0b, uim_cid, 0x00, 0x01, 0x00, 0x2f, 0x00, 0x00, 0x00 };
                                QMI_TXRX(get_sim, 13, 0x0b, 0x002f);
                                printf("  UIM_GET_CARD_STATUS (cid=%u rsz=%zu):", uim_cid, rsz);
                                for (size_t k = 13; k + 3 <= rsz; ) {
                                    uint8_t t = rx[k]; uint16_t l = (uint16_t)(rx[k+1] | (rx[k+2] << 8));
                                    if (k + 3 + l > rsz) break;
                                    if (t == 0x10 && l >= 12) {
                                        sim_state = rx[k+3+9];
                                        printf(" num_cards=%u card_state=%u", rx[k+3+8], sim_state);
                                    }
                                    k += 3 + l;
                                }
                                printf("\n");
                                uint8_t rel_uim[17] = { 0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x23, 0x00, 0x05, 0x00, 0x01, 0x02, 0x00, 0x0b, uim_cid };
                                QMI_TXRX(rel_uim, 17, 0x00, 0x0023);
                            }
                            if (imei_s[0]) {
                                int bfd = open("/private/var/tmp/skeuse_bbd_info.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
                                if (bfd >= 0) {
                                    write_kv_fd(bfd, "IMEI", imei_s);
                                    write_kv_fd(bfd, "MEID", meid_s);
                                    write_kv_fd(bfd, "SVN", svn_s);
                                    write_kv_fd(bfd, "REV", rev_s);
                                    write_kv_fd(bfd, "SIM_STATE", sim_state == 1 ? "1" : "0");
                                    close(bfd);
                                }
                            }
                            #undef QMI_TXRX
                        }
                        callM(c, 1, 0, 0, 0, 0, 0, 0, 0, 0);
                    }
                    IOServiceClose(c);
                }
                printf("\n");
            }
        }
        IOObjectRelease(o);
    }
    if (it) IOObjectRelease(it);
}

int main(int argc, char **argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    pCFNum = dlsym(RTLD_DEFAULT, "CFNumberGetValue");
    fn_GetMatching pGetMatching = dlsym(RTLD_DEFAULT, "IOServiceGetMatchingServices");
    fn_CallMethod callM = dlsym(RTLD_DEFAULT, "IOConnectCallMethod");
    fn_SetProp pSetProp = dlsym(RTLD_DEFAULT, "IORegistryEntrySetCFProperty");
    CFTypeRef *pkTrue = dlsym(RTLD_DEFAULT, "kCFBooleanTrue");

    int do_list = 0, no_reset = 0, do_qmi = 0, do_boot = 0;
    const char *mad_cmd = NULL;
    const char *sock_path = "/private/var/tmp/skeuse_mad10.sock";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--list") == 0) do_list = 1;
        if (strcmp(argv[i], "--no-reset") == 0) no_reset = 1;
        if (strcmp(argv[i], "--qmi") == 0) do_qmi = 1;
        if (strcmp(argv[i], "--boot") == 0) do_boot = 1;
        if (strcmp(argv[i], "--mad") == 0 && i + 1 < argc) mad_cmd = argv[++i];
        if (strcmp(argv[i], "--akd") == 0) { sock_path = "/private/var/mobile/Library/Caches/skeuse_akd10.sock"; mad_cmd = "fetch"; }
    }
    if (mad_cmd) {
        int (*pSocket)(int, int, int) = dlsym(RTLD_DEFAULT, "socket");
        int (*pConnect)(int, const void *, uint32_t) = dlsym(RTLD_DEFAULT, "connect");
        int s = pSocket ? pSocket(1 /*AF_UNIX*/, 1 /*SOCK_STREAM*/, 0) : -1;
        if (s < 0) { printf("sock: socket failed\n"); return 1; }
        struct { uint8_t len; uint8_t fam; char path[104]; } sa;
        memset(&sa, 0, sizeof(sa));
        sa.len = sizeof(sa); sa.fam = 1;
        memcpy(sa.path, sock_path, strlen(sock_path) + 1);
        if (pConnect(s, &sa, sizeof(sa)) != 0) { printf("sock: connect %s failed\n", sock_path); close(s); return 1; }
        (void)write(s, mad_cmd, strlen(mad_cmd));
        (void)write(s, "\n", 1);
        char buf[1024];
        ssize_t n;
        while ((n = read(s, buf, sizeof(buf) - 1)) > 0) { buf[n] = '\0'; printf("%s", buf); }
        close(s);
        return 0;
    }
    if (do_qmi) {
        probe_qmi(pGetMatching, callM);
        return 0;
    }
    if (do_list) {
        printf("sahara: current IOUSBHostInterface list:\n");
        list_usb(pGetMatching);
        return 0;
    }

    if (do_boot) {
        // If 0x05c6:0x9011 is already enumerated, skip Sahara and just refresh QMI info
        int already_up = 0;
        io_iterator_t it0 = 0;
        pGetMatching(0, IOServiceMatching("IOUSBHostInterface"), &it0);
        io_object_t o0;
        while (it0 && (o0 = IOIteratorNext(it0))) {
            CFMutableDictionaryRef p0 = 0;
            if (IORegistryEntryCreateCFProperties(o0, &p0, 0, 0) == 0 && p0) {
                if (get_int(p0, "idVendor") == 0x05c6 && get_int(p0, "idProduct") == 0x9011) already_up = 1;
                CFRelease(p0);
            }
            IOObjectRelease(o0);
        }
        if (it0) IOObjectRelease(it0);
        if (already_up) {
            printf("sahara: 0x05c6:0x9011 already operational, refreshing QMI info\n");
            probe_qmi(pGetMatching, callM);
            return 0;
        }
    }

    // skeuse_bbd powers the modem at boot; loading before it's done gets the firmware reset away.
    // Wait until its socket accepts (the file can be stale: /var/run survives reboots).
    if (do_boot) {
        int (*pSocket)(int, int, int) = dlsym(RTLD_DEFAULT, "socket");
        int (*pConnect)(int, const void *, uint32_t) = dlsym(RTLD_DEFAULT, "connect");
        struct { uint8_t len; uint8_t fam; char path[104]; } sa;
        memset(&sa, 0, sizeof(sa));
        sa.len = sizeof(sa); sa.fam = 1;
        memcpy(sa.path, "/private/var/run/skeuse_bbd.sock", sizeof "/private/var/run/skeuse_bbd.sock");
        for (int t = 0; t < 90 && pSocket && pConnect; t++) {
            int fd = pSocket(1, 1, 0);
            int ok = fd >= 0 && pConnect(fd, &sa, sizeof(sa)) == 0;
            if (fd >= 0) close(fd);
            if (ok) { printf("sahara: skeuse_bbd ready after %ds\n", t); break; }
            sleep(1);
        }
    }
    // 1. Pulse BB_SEL_RESET_MODEM (sel 0) for a clean Sahara session
    io_service_t bb = IOServiceGetMatchingService(0, IOServiceMatching("AppleBaseband"));
    io_connect_t bbc = 0;
    if (!no_reset && bb && IOServiceOpen(bb, mach_task_self_, 0, &bbc) == 0) {
        callM(bbc, 5, 0, 0, 0, 0, 0, 0, 0, 0);
        kern_return_t rkr = callM(bbc, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        printf("sahara: resetModem -> 0x%x\n", rkr);
        usleep(1000000);
        uint64_t on = 1;
        callM(bbc, 1, &on, 1, 0, 0, 0, 0, 0, 0);
        usleep(500000);
    }
    io_service_t hsic = IOServiceGetMatchingService(0, IOServiceMatching("AppleUSBHSICDevice"));
    if (hsic && pkTrue && pSetProp) {
        CFStringRef k = CFStringCreateWithCString(0, "StartDevice", 0x08000100);
        pSetProp(hsic, k, *pkTrue);
        CFRelease(k);
        IOObjectRelease(hsic);
    }

    // 2. Wait for 0x05c6:0x9008 interface 0
    for (int stage = 1; stage <= 3; stage++) {
        io_connect_t c = 0;
        for (int t = 0; t < 50 && !c; t++) {
            io_iterator_t it = 0;
            pGetMatching(0, IOServiceMatching("IOUSBHostInterface"), &it);
            io_object_t o;
            while (it && (o = IOIteratorNext(it))) {
                CFMutableDictionaryRef p = 0;
                if (IORegistryEntryCreateCFProperties(o, &p, 0, 0) == 0 && p) {
                    int vid = get_int(p, "idVendor"), pid = get_int(p, "idProduct"), ifn = get_int(p, "bInterfaceNumber");
                    CFRelease(p);
                    if (vid == 0x05c6 && pid == 0x9008 && ifn == 0) {
                        if (IOServiceOpen(o, mach_task_self_, 0, &c) == 0) { IOObjectRelease(o); break; }
                    }
                }
                IOObjectRelease(o);
            }
            if (it) IOObjectRelease(it);
            if (!c) usleep(100000);
        }
        if (!c) {
            printf("sahara: stage %d: 0x05c6:0x9008 not found. Current USB:\n", stage);
            list_usb(pGetMatching);
            break;
        }
        printf("sahara: === STAGE %d ===\n", stage);
        int rc = run_sahara_session(callM, c);
        printf("sahara: stage %d rc=%d; sleeping 1.5s to inspect re-enumeration...\n", stage, rc);
        usleep(1500000);
        list_usb(pGetMatching);
        if (rc == 1) break;
        if (rc < 0) break;
    }

    if (do_boot) {
        usleep(1000000);
        probe_qmi(pGetMatching, callM);
    }

    if (bbc) { callM(bbc, 6, 0, 0, 0, 0, 0, 0, 0, 0); IOServiceClose(bbc); }
    if (bb) IOObjectRelease(bb);
    return 0;
}
