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
 * libSkeuSEAdidShim.dylib — arm64 container + launchd CheckIn shim for iOS 10.2.1 adid on SkeuSE.
 * - Maps container_system_path_for_identifier -> /private/var/mobile/Library/Caches/<id>
 * - Bridges launch_msg(CheckIn) -> iOS 6 bootstrap_check_in("com.apple.adid")
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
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
extern uint32_t bootstrap_port;
extern int bootstrap_check_in(uint32_t bp, const char *service_name, uint32_t *sp);

typedef void *launch_data_t;
#define LAUNCH_DATA_DICTIONARY 1
#define LAUNCH_DATA_MACHPORT   10
extern launch_data_t launch_msg(const launch_data_t request);
extern launch_data_t launch_data_dict_lookup(const launch_data_t dict, const char *key);
extern int launch_data_get_type(const launch_data_t d);
extern uint32_t launch_data_get_machport(const launch_data_t d);
extern void launch_data_free(launch_data_t d);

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
    char path[256];
    if (identifier && identifier[0] && strchr(identifier, '/') == NULL && strstr(identifier, "..") == NULL) {
        snprintf(path, sizeof(path), "/private/var/mobile/Library/Caches/%s", identifier);
    } else {
        snprintf(path, sizeof(path), "%s", ADID_CONTAINER_PATH);
    }
    if (ensure_dir(path) != 0) {
        if (error_out) *error_out = 0;
        return NULL;
    }
    char sub[300];
    if (snprintf(sub, sizeof(sub), "%s/Library", path) > 0) (void)ensure_dir(sub);
    if (snprintf(sub, sizeof(sub), "%s/Library/Caches", path) > 0) (void)ensure_dir(sub);
    char *res = strdup(path);
    if (error_out) *error_out = res ? CONTAINER_ERROR_NONE : 0;
    return res;
}
DYLD_INTERPOSE(shim_container_system_path_for_identifier, container_system_path_for_identifier);

static int g_fake_checkin_dict = 0;
static int g_fake_mach_dict = 0;
static uint32_t g_adid_mach_port = 0;

static launch_data_t shim_launch_msg(const launch_data_t request) {
    if (access(OFF_SWITCH_PATH, F_OK) == 0) return launch_msg(request);
    launch_data_t real = launch_msg(request);
    int rtype = real ? launch_data_get_type(real) : -1;
    if (real && rtype == LAUNCH_DATA_DICTIONARY) {
        launch_data_t ms = launch_data_dict_lookup(real, "MachServices");
        launch_data_t mp = ms ? launch_data_dict_lookup(ms, "com.apple.adid") : NULL;
        if (mp && launch_data_get_machport(mp) != 0) return real;
    }
    if (real) launch_data_free(real);
    if (g_adid_mach_port == 0) {
        int kr = bootstrap_check_in(bootstrap_port, "com.apple.adid", &g_adid_mach_port);
        fprintf(stderr, "[SkeuSEAdidShim] bootstrap_check_in(com.apple.adid) -> kr=%d port=0x%x\n", kr, g_adid_mach_port);
        if (kr != 0 || g_adid_mach_port == 0) return NULL;
    }
    return (launch_data_t)&g_fake_checkin_dict;
}
DYLD_INTERPOSE(shim_launch_msg, launch_msg);

static launch_data_t shim_launch_data_dict_lookup(const launch_data_t dict, const char *key) {
    if (dict == (launch_data_t)&g_fake_checkin_dict && key && strcmp(key, "MachServices") == 0) {
        return (launch_data_t)&g_fake_mach_dict;
    }
    if (dict == (launch_data_t)&g_fake_mach_dict && key && strcmp(key, "com.apple.adid") == 0) {
        return (launch_data_t)&g_adid_mach_port;
    }
    return launch_data_dict_lookup(dict, key);
}
DYLD_INTERPOSE(shim_launch_data_dict_lookup, launch_data_dict_lookup);

static int shim_launch_data_get_type(const launch_data_t d) {
    if (d == (launch_data_t)&g_fake_checkin_dict || d == (launch_data_t)&g_fake_mach_dict) {
        return LAUNCH_DATA_DICTIONARY;
    }
    if (d == (launch_data_t)&g_adid_mach_port) {
        return LAUNCH_DATA_MACHPORT;
    }
    return launch_data_get_type(d);
}
DYLD_INTERPOSE(shim_launch_data_get_type, launch_data_get_type);

static uint32_t shim_launch_data_get_machport(const launch_data_t d) {
    if (d == (launch_data_t)&g_adid_mach_port) {
        return g_adid_mach_port;
    }
    return launch_data_get_machport(d);
}
DYLD_INTERPOSE(shim_launch_data_get_machport, launch_data_get_machport);

static void shim_launch_data_free(launch_data_t d) {
    if (d == (launch_data_t)&g_fake_checkin_dict || d == (launch_data_t)&g_fake_mach_dict ||
        d == (launch_data_t)&g_adid_mach_port) {
        return;
    }
    launch_data_free(d);
}
DYLD_INTERPOSE(shim_launch_data_free, launch_data_free);

struct rebind_entry { const char *name; void *replacement; };
static const struct rebind_entry g_rebinds[] = {
    { "_container_system_path_for_identifier", (void *)shim_container_system_path_for_identifier },
    { "_launch_msg",                           (void *)shim_launch_msg },
    { "_launch_data_dict_lookup",              (void *)shim_launch_data_dict_lookup },
    { "_launch_data_get_type",                 (void *)shim_launch_data_get_type },
    { "_launch_data_get_machport",             (void *)shim_launch_data_get_machport },
    { "_launch_data_free",                     (void *)shim_launch_data_free },
};

static void rebind_main_image(void) {
    uint32_t icnt = _dyld_image_count();
    const struct mach_header_64 *mh = NULL;
    intptr_t slide = 0;
    for (uint32_t idx = 0; idx < icnt; idx++) {
        const struct mach_header_64 *h = (const struct mach_header_64 *)_dyld_get_image_header(idx);
        if (h && h->magic == MH_MAGIC_64 && h->filetype == MH_EXECUTE) {
            mh = h;
            slide = _dyld_get_image_vmaddr_slide(idx);
            break;
        }
    }
    if (!mh) return;

    const struct segment_command_64 *linkedit = NULL;
    const struct symtab_command *symtab = NULL;
    const struct dysymtab_command *dysymtab = NULL;
    const uint8_t *cmd = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *lc = (const struct load_command *)cmd;
        if (lc->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *seg = (const struct segment_command_64 *)cmd;
            if (strcmp(seg->segname, SEG_LINKEDIT) == 0) linkedit = seg;
        } else if (lc->cmd == LC_SYMTAB) {
            symtab = (const struct symtab_command *)cmd;
        } else if (lc->cmd == LC_DYSYMTAB) {
            dysymtab = (const struct dysymtab_command *)cmd;
        }
        cmd += lc->cmdsize;
    }
    if (!linkedit || !symtab || !dysymtab) return;

    uintptr_t linkedit_base = (uintptr_t)slide + (uintptr_t)linkedit->vmaddr - (uintptr_t)linkedit->fileoff;
    const struct nlist_64 *syms = (const struct nlist_64 *)(linkedit_base + symtab->symoff);
    const char *strtab = (const char *)(linkedit_base + symtab->stroff);
    const uint32_t *indirect = (const uint32_t *)(linkedit_base + dysymtab->indirectsymoff);

    int hooked = 0;
    cmd = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *lc = (const struct load_command *)cmd;
        if (lc->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *seg = (const struct segment_command_64 *)cmd;
            if (strcmp(seg->segname, SEG_DATA) == 0) {
                const struct section_64 *sec = (const struct section_64 *)(seg + 1);
                for (uint32_t j = 0; j < seg->nsects; j++) {
                    uint32_t stype = sec[j].flags & SECTION_TYPE;
                    if (stype != S_LAZY_SYMBOL_POINTERS && stype != S_NON_LAZY_SYMBOL_POINTERS) continue;
                    void **ptrs = (void **)((uintptr_t)slide + (uintptr_t)sec[j].addr);
                    uint32_t count = (uint32_t)(sec[j].size / sizeof(void *));
                    uint32_t idx0 = sec[j].reserved1;
                    for (uint32_t k = 0; k < count; k++) {
                        uint32_t sym_idx = indirect[idx0 + k];
                        if (sym_idx == INDIRECT_SYMBOL_ABS || sym_idx == INDIRECT_SYMBOL_LOCAL ||
                            sym_idx == (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                        const char *sname = strtab + syms[sym_idx].n_un.n_strx;
                        for (size_t r = 0; r < sizeof(g_rebinds) / sizeof(g_rebinds[0]); r++) {
                            if (strcmp(sname, g_rebinds[r].name) == 0) {
                                ptrs[k] = g_rebinds[r].replacement;
                                hooked++;
                                break;
                            }
                        }
                    }
                }
            }
        }
        cmd += lc->cmdsize;
    }
    fprintf(stderr, "[SkeuSEAdidShim] rebound %d main-image symbols\n", hooked);
}

__attribute__((constructor))
static void adid_shim_init(void) {
    if (access(OFF_SWITCH_PATH, F_OK) == 0) return;
    (void)ensure_dir(ADID_CONTAINER_PATH);
    (void)ensure_dir(ADID_CONTAINER_PATH "/Library");
    (void)ensure_dir(ADID_CONTAINER_PATH "/Library/Caches");
    rebind_main_image();
    fprintf(stderr, "[SkeuSEAdidShim] active (container=%s)\n", ADID_CONTAINER_PATH);
}
