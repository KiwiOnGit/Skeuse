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

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>

typedef int (*fn_min_size_t)(const char *disk, uint64_t *min_size);
typedef int (*fn_resize_t)(const char *disk, uint64_t new_size);

int main(int argc, char **argv) {
    void *h = dlopen("/System/Library/PrivateFrameworks/APFS.framework/APFS", RTLD_NOW);
    if (!h) {
        fprintf(stderr, "dlopen failed: %s\n", dlerror());
        return 1;
    }
    fn_min_size_t get_min = (fn_min_size_t)dlsym(h, "APFSContainerGetMinimalSize");
    fn_resize_t do_resize = (fn_resize_t)dlsym(h, "APFSContainerResize");
    if (!get_min || !do_resize) {
        fprintf(stderr, "dlsym failed\n");
        return 1;
    }

    const char *disk = (argc >= 2) ? argv[1] : "disk0s1";
    uint64_t min_sz = 0;
    int r = get_min(disk, &min_sz);
    printf("APFSContainerGetMinimalSize(%s) = %d, min_size = %llu bytes (%.3f GB, %llu 4K blocks)\n",
           disk, r, (unsigned long long)min_sz, (double)min_sz / 1e9, (unsigned long long)(min_sz / 4096));

    if (argc >= 3 && strcmp(argv[2], "--resize") == 0 && argc >= 4) {
        uint64_t target = strtoull(argv[3], NULL, 0);
        printf("Calling APFSContainerResize(%s, %llu bytes = %.3f GB)...\n",
               disk, (unsigned long long)target, (double)target / 1e9);
        fflush(stdout);
        r = do_resize(disk, target);
        printf("APFSContainerResize returned %d\n", r);
        return r;
    }
    return r;
}
