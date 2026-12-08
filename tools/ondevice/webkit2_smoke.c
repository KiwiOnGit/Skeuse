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

/* webkit2_smoke.c — On-device arm64 end-to-end smoke-test CLI for webkit2_webd
 * Connects to webkit2_webd over AF_UNIX and exercises: */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <CoreFoundation/CoreFoundation.h>

#include "webkit2_ipc.h"

#define IOSURFACE_LIB "/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface"

static int send_cmd(int fd, uint32_t type, uint32_t tab_id,
                    const void *payload, uint32_t len) {
    struct skeuse_web_hdr hdr;
    hdr.magic = SKEUSE_WEB_MAGIC_CMD;
    hdr.version = SKEUSE_WEB_PROTO_VER;
    hdr.type = type;
    hdr.tab_id = tab_id;
    hdr.payload_len = len;
    if (skeuse_web_write_full(fd, &hdr, sizeof(hdr)) < 0) return -1;
    if (len > 0 && skeuse_web_write_full(fd, payload, len) < 0) return -1;
    return 0;
}

static int recv_evt(int fd, struct skeuse_web_hdr *hdr, uint8_t *buf) {
    if (skeuse_web_read_full(fd, hdr, sizeof(*hdr)) < 0) return -1;
    if (skeuse_web_validate_hdr(hdr, SKEUSE_WEB_MAGIC_RSP) < 0) return -1;
    if (hdr->payload_len > 0 && skeuse_web_read_full(fd, buf, hdr->payload_len) < 0) return -1;
    buf[hdr->payload_len] = '\0';
    return 0;
}

static int wait_for_evt(int fd, uint32_t want_type, struct skeuse_web_hdr *hdr,
                        uint8_t *buf, int max_skip) {
    for (int i = 0; i <= max_skip; i++) {
        if (recv_evt(fd, hdr, buf) < 0) return -1;
        if (hdr->type == want_type) return 0;
    }
    return -1;
}

int main(int argc, char **argv) {
    const char *sock_path = SKEUSE_WEB_SOCK_PATH;
    const char *url1 = "https://example.com/";
    const char *url2 = "https://example.org/";
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "--socket=", 9) == 0) sock_path = argv[i] + 9;
        else if (strncmp(argv[i], "--url=", 6) == 0) url1 = argv[i] + 6;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        fprintf(stderr, "FAIL: socket(): %s\n", strerror(errno));
        return 1;
    }
    skeuse_web_set_nosigpipe(fd);

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, sock_path, sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        fprintf(stderr, "FAIL: connect(%s): %s\n", sock_path, strerror(errno));
        close(fd);
        return 1;
    }

    struct skeuse_web_hdr hdr;
    uint8_t buf[SKEUSE_WEB_MAX_PAYLOAD + 1];

    /* 1. PING / PONG */
    struct skeuse_web_ping ping = { 42u };
    if (send_cmd(fd, WEB_CMD_PING, 0, &ping, sizeof(ping)) < 0 ||
        wait_for_evt(fd, WEB_EVT_PONG, &hdr, buf, 4) < 0) {
        fprintf(stderr, "FAIL: PING/PONG\n");
        close(fd);
        return 1;
    }
    struct skeuse_web_pong pong;
    memcpy(&pong, buf, sizeof(pong));
    if (pong.seq != 42u) {
        fprintf(stderr, "FAIL: PONG seq mismatch (%u)\n", pong.seq);
        close(fd);
        return 1;
    }
    printf("PASS: PING/PONG (seq=%u, active_tabs=%u)\n", pong.seq, pong.active_tabs);

    /* 2. CREATE_TAB */
    struct skeuse_web_create_tab ct = { 640u, 920u, 200u };
    if (send_cmd(fd, WEB_CMD_CREATE_TAB, 0, &ct, sizeof(ct)) < 0 ||
        wait_for_evt(fd, WEB_EVT_TAB_CREATED, &hdr, buf, 4) < 0) {
        fprintf(stderr, "FAIL: CREATE_TAB\n");
        close(fd);
        return 1;
    }
    struct skeuse_web_tab_created tc;
    memcpy(&tc, buf, sizeof(tc));
    if (tc.status != 0 || tc.tab_id == 0) {
        fprintf(stderr, "FAIL: TAB_CREATED status=%d tab_id=%u\n", tc.status, tc.tab_id);
        close(fd);
        return 1;
    }
    uint32_t tab_id = tc.tab_id;
    if (wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 4) < 0) {
        fprintf(stderr, "FAIL: initial FRAME_READY\n");
        close(fd);
        return 1;
    }
    struct skeuse_web_frame_ready fr;
    memcpy(&fr, buf, sizeof(fr));
    printf("PASS: CREATE_TAB id=%u surface_id=%u (%ux%u gen=%u)\n",
           tab_id, fr.iosurface_id, fr.width, fr.height, fr.generation);

    /* Verify IOSurfaceLookup on device */
    void *h_ios = dlopen(IOSURFACE_LIB, RTLD_NOW);
    if (h_ios) {
        void *(*lookup)(uint32_t) = NULL;
        *(void **)&lookup = dlsym(h_ios, "IOSurfaceLookup");
        if (lookup && fr.iosurface_id != 0) {
            void *s = lookup(fr.iosurface_id);
            if (!s) {
                fprintf(stderr, "FAIL: IOSurfaceLookup(%u) returned NULL\n", fr.iosurface_id);
                close(fd);
                return 1;
            }
            CFRelease((CFTypeRef)s);
            printf("PASS: IOSurfaceLookup(%u) OK\n", fr.iosurface_id);
        }
    }

    /* 3. LOAD_URL (x2) + SCROLL + TOUCH + BACK + FORWARD */
    if (send_cmd(fd, WEB_CMD_LOAD_URL, tab_id, url1, (uint32_t)strlen(url1)) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: LOAD_URL 1\n");
        close(fd);
        return 1;
    }
    if (send_cmd(fd, WEB_CMD_LOAD_URL, tab_id, url2, (uint32_t)strlen(url2)) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: LOAD_URL 2\n");
        close(fd);
        return 1;
    }
    printf("PASS: LOAD_URL x2\n");

    struct skeuse_web_scroll sc = { 0, 120, 1000u };
    if (send_cmd(fd, WEB_CMD_SCROLL, tab_id, &sc, sizeof(sc)) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: SCROLL\n");
        close(fd);
        return 1;
    }
    printf("PASS: SCROLL\n");

    struct skeuse_web_touch t_down = { WEB_TOUCH_BEGAN, 1u, 160, 200 };
    struct skeuse_web_touch t_up   = { WEB_TOUCH_ENDED, 1u, 160, 200 };
    if (send_cmd(fd, WEB_CMD_TOUCH, tab_id, &t_down, sizeof(t_down)) < 0 ||
        send_cmd(fd, WEB_CMD_TOUCH, tab_id, &t_up, sizeof(t_up)) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: TOUCH\n");
        close(fd);
        return 1;
    }
    printf("PASS: TOUCH\n");

    if (send_cmd(fd, WEB_CMD_GO_BACK, tab_id, NULL, 0) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0 ||
        send_cmd(fd, WEB_CMD_GO_FORWARD, tab_id, NULL, 0) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: GO_BACK / GO_FORWARD\n");
        close(fd);
        return 1;
    }
    printf("PASS: GO_BACK / GO_FORWARD\n");

    /* 4. RESIZE cap + MEM_PRESSURE + GET_STATS */
    struct skeuse_web_resize rs = { 4096u, 4096u, 200u };
    if (send_cmd(fd, WEB_CMD_RESIZE, tab_id, &rs, sizeof(rs)) < 0 ||
        wait_for_evt(fd, WEB_EVT_FRAME_READY, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: RESIZE\n");
        close(fd);
        return 1;
    }
    memcpy(&fr, buf, sizeof(fr));
    if (fr.width > SKEUSE_WEB_MAX_WIDTH || fr.height > SKEUSE_WEB_MAX_HEIGHT) {
        fprintf(stderr, "FAIL: RESIZE not clamped (%ux%u)\n", fr.width, fr.height);
        close(fd);
        return 1;
    }
    printf("PASS: RESIZE clamped to %ux%u\n", fr.width, fr.height);

    struct skeuse_web_mem_pressure mp = { WEB_MEM_WARN };
    (void)send_cmd(fd, WEB_CMD_MEM_PRESSURE, 0, &mp, sizeof(mp));
    if (send_cmd(fd, WEB_CMD_GET_STATS, 0, NULL, 0) < 0 ||
        wait_for_evt(fd, WEB_EVT_STATS, &hdr, buf, 8) < 0) {
        fprintf(stderr, "FAIL: GET_STATS\n");
        close(fd);
        return 1;
    }
    struct skeuse_web_stats st;
    memcpy(&st, buf, sizeof(st));
    printf("PASS: STATS tabs=%u surfs=%u surf_bytes=%u rss_kb=%u trims=%u\n",
           st.active_tabs, st.surface_count, st.total_surface_bytes, st.rss_kb, st.trim_count);

    (void)send_cmd(fd, WEB_CMD_DESTROY_TAB, tab_id, NULL, 0);
    close(fd);
    printf("ALL SMOKE CHECKS PASSED\n");
    return 0;
}
