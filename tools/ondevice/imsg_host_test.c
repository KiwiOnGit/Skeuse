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
 * Host ASan/UBSan unit tests for imsg_mobileactivation_shim.c validation logic.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int valid_group_id(const char *s) {
    if (!s || !*s) return 0;
    size_t len = 0;
    for (const char *p = s; *p; p++, len++) {
        if (len >= 96) return 0;
        char c = *p;
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return 0;
        if (c == '.' && p[1] == '.') return 0;
    }
    if (s[0] == '.') return 0;
    return 1;
}

static const char *mg_os_override(const char *key) {
    if (!key) return NULL;
    if (strcmp(key, "ProductVersion") == 0) return "10.2.1";
    if (strcmp(key, "BuildVersion") == 0) return "14D27";
    return NULL;
}

int main(void) {
    /* Valid Apple system group IDs from mobileactivationd entitlements */
    assert(valid_group_id("systemgroup.com.apple.icloud.ifccd") == 1);
    assert(valid_group_id("systemgroup.com.apple.pisco.suinfo") == 1);
    assert(valid_group_id("systemgroup.com.apple.regulatory_images") == 1);

    /* Reject path traversal, slashes, leading dot, empty, overlong, control chars */
    assert(valid_group_id(NULL) == 0);
    assert(valid_group_id("") == 0);
    assert(valid_group_id(".") == 0);
    assert(valid_group_id("..") == 0);
    assert(valid_group_id("a..b") == 0);
    assert(valid_group_id("../etc/passwd") == 0);
    assert(valid_group_id("foo/bar") == 0);
    assert(valid_group_id(".hidden") == 0);
    assert(valid_group_id("bad space") == 0);

    char long_id[100];
    memset(long_id, 'a', sizeof(long_id) - 1);
    long_id[sizeof(long_id) - 1] = '\0';
    assert(valid_group_id(long_id) == 0);

    /* MGCopyAnswer override must ONLY touch ProductVersion & BuildVersion */
    assert(strcmp(mg_os_override("ProductVersion"), "10.2.1") == 0);
    assert(strcmp(mg_os_override("BuildVersion"), "14D27") == 0);
    assert(mg_os_override("UniqueDeviceID") == NULL);
    assert(mg_os_override("SerialNumber") == NULL);
    assert(mg_os_override("UniqueChipID") == NULL);
    assert(mg_os_override("InternationalMobileEquipmentIdentity") == NULL);
    assert(mg_os_override("ProductType") == NULL);

    printf("imsg_host_test: ALL PASS\n");
    return 0;
}
