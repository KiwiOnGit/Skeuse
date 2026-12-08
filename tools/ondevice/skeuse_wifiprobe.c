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

// skeuse_wifiprobe: live diagnostic probe for en0 / Apple80211 on SkeuSE (iOS 6.1.4 / iOS 10.2.1 kernel).
// Queries SIOCGIFFLAGS, POWER, COUNTRY_CODE, STATE, OP_MODE, SSID, SUPPORTED_CHANNELS,
// then runs FAST_SCAN (scan_type=3) and ACTIVE broadcast scan (scan_type=1) via SET IOC 10
// and drains GET IOC 11 (SCAN_RESULT, 0x8c B). Pass --up to set IFF_UP via SIOCSIFFLAGS if down.
#include <stdint.h>
#include <stddef.h>
#include "skeuse_log.h"

extern int socket(int, int, int);
extern int ioctl(int, unsigned long, ...);
extern int close(int);
extern unsigned int sleep(unsigned int);
extern int *__error(void);
extern int strcmp(const char *, const char *);
extern void *memcpy(void *, const void *, unsigned long);

#define AF_INET        2
#define SOCK_DGRAM     2
#define SIOCGIFFLAGS   0xc0206911UL
#define SIOCSIFFLAGS   0x80206910UL
#define SIOCSA80211    0x802069c8UL
#define SIOCGA80211    0xc02069c9UL
#define IFF_UP         0x0001
#define IFF_RUNNING    0x0040

struct ifreq32 {
    char ifr_name[16];
    union {
        int16_t ifru_flags;
        uint8_t pad[16];
    } ifr_ifru;
};
_Static_assert(sizeof(struct ifreq32) == 32, "ifreq32");

struct apple80211req32 {
    char req_if_name[16];
    uint32_t req_type;
    int32_t req_val;
    uint32_t req_len;
    void *req_data;
};
_Static_assert(sizeof(struct apple80211req32) == 32, "apple80211req32");

struct apple80211_power {
    uint32_t version;
    uint32_t num_radios;
    uint32_t powers[4];
};
_Static_assert(sizeof(struct apple80211_power) == 0x18, "power");

struct apple80211_channel {
    uint32_t version;
    uint32_t channel;
    uint32_t flags;
};

struct apple80211_sup_channels {
    uint32_t version;
    uint32_t count;
    struct apple80211_channel channels[128];
};
_Static_assert(sizeof(struct apple80211_sup_channels) == 0x608, "sup_channels");

struct apple80211_scan_data6 {
    uint32_t version;          // +0x00
    uint32_t bss_type;         // +0x04
    uint8_t  bssid[6];         // +0x08
    uint8_t  pad0[2];          // +0x0e
    uint32_t ssid_len;         // +0x10
    uint8_t  ssid[32];         // +0x14
    uint32_t scan_type;        // +0x34
    uint32_t phy_mode;         // +0x38
    uint16_t dwell_time;       // +0x3c
    uint16_t pad1;             // +0x3e
    uint32_t rest_time;        // +0x40
    uint32_t num_channels;     // +0x44
    struct apple80211_channel channels[128]; // +0x48..+0x647
    uint32_t flags;            // +0x648
    int32_t  rssi_threshold;   // +0x64c
    uint32_t num_ssids;        // +0x650
    uint8_t  ssids[16 * 0x34]; // +0x654..+0x993
};
_Static_assert(sizeof(struct apple80211_scan_data6) == 0x994, "scan_data6");

struct apple80211_scan_result6 {
    uint32_t version;          // +0x00
    struct apple80211_channel channel; // +0x04..+0x0f
    int16_t  noise;            // +0x10
    int16_t  rssi;             // +0x12
    uint16_t beacon_int;       // +0x14
    uint16_t cap;              // +0x16
    uint8_t  bssid[6];         // +0x18
    uint8_t  nrates;           // +0x1e
    uint8_t  pad0;             // +0x1f
    uint32_t rates[15];        // +0x20..+0x5b
    uint8_t  ssid_len;         // +0x5c
    uint8_t  ssid[32];         // +0x5d..+0x7c
    uint8_t  pad1[3];          // +0x7d..+0x7f
    uint32_t age;              // +0x80
    uint8_t  unk_u8;           // +0x84
    uint8_t  pad2;             // +0x85
    uint16_t ie_len;           // +0x86
    void    *ie_data;          // +0x88
};
_Static_assert(sizeof(struct apple80211_scan_result6) == 0x8c, "scan_result6");

static void zmem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; i++) b[i] = 0;
}

static void init_req(struct apple80211req32 *r, uint32_t type, uint32_t len, void *data) {
    zmem(r, sizeof *r);
    r->req_if_name[0] = 'e';
    r->req_if_name[1] = 'n';
    r->req_if_name[2] = '0';
    r->req_type = type;
    r->req_len = len;
    r->req_data = data;
}

static void run_scan(int fd, uint32_t scan_type, const char *label) {
    static struct apple80211_scan_data6 sd;
    static struct apple80211_scan_result6 sr;
    static uint8_t ie_buf[1024];
    struct apple80211req32 req;

    zmem(&sd, sizeof sd);
    sd.version = 1;
    sd.bss_type = 3; // ANY
    sd.scan_type = scan_type;
    sd.phy_mode = 1; // AUTO
    sd.rssi_threshold = (int32_t)0x80000000;

    init_req(&req, 10, sizeof sd, &sd);
    *__error() = 0;
    int rc = ioctl(fd, SIOCSA80211, &req);
    int err = *__error();
    printf("[%s] SET IOC 10 (scan_type=%u) rc=%d errno=%d (0x%x)\n", label, scan_type, rc, err, (unsigned)err);
    if (rc != 0) return;

    if (scan_type != 3) {
        printf("[%s] waiting 4s for hardware scan...\n", label);
        sleep(4);
    }

    int count = 0;
    for (int i = 0; i < 128; i++) {
        zmem(&sr, sizeof sr);
        zmem(ie_buf, sizeof ie_buf);
        sr.version = 1;
        sr.ie_len = sizeof ie_buf;
        sr.ie_data = ie_buf;
        init_req(&req, 11, sizeof sr, &sr);
        *__error() = 0;
        rc = ioctl(fd, SIOCGA80211, &req);
        err = *__error();
        if (rc != 0) {
            printf("[%s] GET IOC 11 #%d -> rc=%d errno=%d (0x%x) total=%d\n", label, i, rc, err, (unsigned)err, count);
            break;
        }
        count++;
        char ssid_str[33];
        uint8_t slen = sr.ssid_len > 32 ? 32 : sr.ssid_len;
        for (uint8_t j = 0; j < slen; j++) {
            uint8_t c = sr.ssid[j];
            ssid_str[j] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
        }
        ssid_str[slen] = 0;
        printf("  #%d bssid=%02x:%02x:%02x:%02x:%02x:%02x ch=%u(0x%x) rssi=%d noise=%d cap=0x%x age=%u ie=%u ssid='%s'(%u)\n",
               i, sr.bssid[0], sr.bssid[1], sr.bssid[2], sr.bssid[3], sr.bssid[4], sr.bssid[5],
               sr.channel.channel, sr.channel.flags, (int)sr.rssi, (int)sr.noise,
               (unsigned)sr.cap, sr.age, (unsigned)sr.ie_len, ssid_str, (unsigned)sr.ssid_len);
    }
}

int main(int argc, char **argv) {
    int do_up = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--up") == 0) do_up = 1;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        printf("socket() failed errno=%d\n", *__error());
        return 1;
    }

    struct ifreq32 ifr;
    zmem(&ifr, sizeof ifr);
    ifr.ifr_name[0] = 'e'; ifr.ifr_name[1] = 'n'; ifr.ifr_name[2] = '0';
    *__error() = 0;
    int rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
    uint16_t flags = (uint16_t)ifr.ifr_ifru.ifru_flags;
    printf("SIOCGIFFLAGS(en0) rc=%d errno=%d flags=0x%04x (IFF_UP=%d IFF_RUNNING=%d)\n",
           rc, *__error(), (unsigned)flags, (flags & IFF_UP) ? 1 : 0, (flags & IFF_RUNNING) ? 1 : 0);

    struct apple80211req32 req;

    // IOC 19: POWER
    struct apple80211_power pwr;
    zmem(&pwr, sizeof pwr);
    pwr.version = 1;
    init_req(&req, 19, sizeof pwr, &pwr);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 19 POWER rc=%d errno=%d radios=%u pwr=[%u,%u,%u,%u]\n",
           rc, *__error(), pwr.num_radios, pwr.powers[0], pwr.powers[1], pwr.powers[2], pwr.powers[3]);

    // IOC 51: COUNTRY_CODE
    char cc[8];
    zmem(cc, sizeof cc);
    init_req(&req, 51, 3, cc);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 51 COUNTRY_CODE rc=%d errno=%d len=%u cc='%c%c%c' (%02x %02x %02x)\n",
           rc, *__error(), req.req_len,
           (cc[0] >= 0x20 && cc[0] < 0x7f) ? cc[0] : '.',
           (cc[1] >= 0x20 && cc[1] < 0x7f) ? cc[1] : '.',
           (cc[2] >= 0x20 && cc[2] < 0x7f) ? cc[2] : '.',
           (uint8_t)cc[0], (uint8_t)cc[1], (uint8_t)cc[2]);

    // IOC 13: STATE
    init_req(&req, 13, 0, 0);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 13 STATE rc=%d errno=%d val=%d\n", rc, *__error(), req.req_val);

    // IOC 15: OP_MODE
    init_req(&req, 15, 0, 0);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 15 OP_MODE rc=%d errno=%d val=%d\n", rc, *__error(), req.req_val);

    // IOC 1: SSID
    char ssid[33];
    zmem(ssid, sizeof ssid);
    init_req(&req, 1, 32, ssid);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 1 SSID rc=%d errno=%d len=%u ssid='%s'\n", rc, *__error(), req.req_len, ssid);

    // IOC 27: SUPPORTED_CHANNELS
    static struct apple80211_sup_channels sc;
    zmem(&sc, sizeof sc);
    sc.version = 1;
    init_req(&req, 27, sizeof sc, &sc);
    *__error() = 0;
    rc = ioctl(fd, SIOCGA80211, &req);
    printf("GET IOC 27 SUPPORTED_CHANNELS rc=%d errno=%d count=%u\n", rc, *__error(), sc.count);

    // FAST_SCAN (cache)
    run_scan(fd, 3, "FAST_SCAN");

    // ACTIVE scan
    run_scan(fd, 1, "ACTIVE_SCAN");

    if (do_up && !(flags & IFF_UP)) {
        ifr.ifr_ifru.ifru_flags = (int16_t)(flags | IFF_UP);
        *__error() = 0;
        rc = ioctl(fd, SIOCSIFFLAGS, &ifr);
        printf("SIOCSIFFLAGS(en0, |IFF_UP) rc=%d errno=%d\n", rc, *__error());
        zmem(&ifr, sizeof ifr);
        ifr.ifr_name[0] = 'e'; ifr.ifr_name[1] = 'n'; ifr.ifr_name[2] = '0';
        ioctl(fd, SIOCGIFFLAGS, &ifr);
        flags = (uint16_t)ifr.ifr_ifru.ifru_flags;
        printf("SIOCGIFFLAGS(en0) after --up: flags=0x%04x (IFF_UP=%d IFF_RUNNING=%d)\n",
               (unsigned)flags, (flags & IFF_UP) ? 1 : 0, (flags & IFF_RUNNING) ? 1 : 0);
        sleep(1);
        run_scan(fd, 1, "ACTIVE_AFTER_UP");
    }

    close(fd);
    return 0;
}
