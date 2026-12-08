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
 * libSkeuSEAdidShim.dylib — arm64 container shim for iOS 10.2.1 adid on SkeuSE.
 * Interposes container_system_path_for_identifier -> /private/var/mobile/Library/Caches/com.apple.adid.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ADID_CONTAINER_PATH "/private/var/mobile/Library/Caches/com.apple.adid"
#define OFF_SWITCH_PATH     "/private/var/tmp/skeuse_no_imsg10"
#define CONTAINER_ERROR_NONE 1ULL

extern char *container_system_path_for_identifier(const char *identifier, uint64_t *error_out);

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static const struct { \
        const void *replacement; \
        const void *replacee; \
    } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(uintptr_t)&_replacement, \
        (const void *)(uintptr_t)&_replacee \
    }

static int ensure_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    return (mkdir(path, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static char *shim_container_system_path_for_identifier(const char *identifier, uint64_t *error_out) {
    if (access(OFF_SWITCH_PATH, F_OK) == 0) {
        return container_system_path_for_identifier(identifier, error_out);
    }
    (void)identifier;
    if (ensure_dir(ADID_CONTAINER_PATH) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char *res = strdup(ADID_CONTAINER_PATH);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_path_for_identifier, container_system_path_for_identifier);

__attribute__((constructor))
static void adid_shim_init(void) {
    if (access(OFF_SWITCH_PATH, F_OK) != 0) {
        (void)ensure_dir(ADID_CONTAINER_PATH);
        fprintf(stderr, "[SkeuSEAdidShim] active (container=%s)\n", ADID_CONTAINER_PATH);
    }
}
