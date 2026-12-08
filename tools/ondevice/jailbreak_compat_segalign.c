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

/* jailbreak_compat_segalign.c — On-Device 16KB Mach-O Segalign Auditor & Patcher
 * Project SkeuSE (iOS 6.1.4 armv7s userland on iPhone SE A9 / iOS 10.2.1 arm64 16KB kernel) */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAGE_16K            0x4000u
#define PAGE_16K_MASK       0x3fffu
#define PAGE_16K_ALIGN_LOG2 14u
#define MAX_FILE_SIZE       (64u * 1024u * 1024u)
#define MAX_FAT_ARCHS       16u
#define MAX_SEGMENTS        64u
#define MAX_PATH_BUF        1024u
#define OFFSWITCH_PATH      "/private/var/tmp/skeuse_no_jb_segalign"

/* Mach-O & Fat magic constants */
#define FAT_MAGIC           0xcafebabeu
#define FAT_CIGAM           0xbebafecau
#define MH_MAGIC            0xfeedfaceu
#define MH_MAGIC_64         0xfeedfacfu

#define CPU_TYPE_ARM        0x0000000cu
#define CPU_TYPE_ARM64      0x0100000cu
#define CPU_SUBTYPE_ARM_V6  6u
#define CPU_SUBTYPE_ARM_V7  9u
#define CPU_SUBTYPE_ARM_V7S 11u

#define LC_SEGMENT                  0x00000001u
#define LC_SYMTAB                   0x00000002u
#define LC_DYSYMTAB                 0x0000000bu
#define LC_SEGMENT_64               0x00000019u
#define LC_CODE_SIGNATURE           0x0000001du
#define LC_SEGMENT_SPLIT_INFO       0x0000001eu
#define LC_DYLD_INFO                0x00000022u
#define LC_DYLD_INFO_ONLY           0x80000022u
#define LC_FUNCTION_STARTS          0x00000026u
#define LC_DATA_IN_CODE             0x00000029u
#define LC_DYLIB_CODE_SIGN_DRS      0x0000002bu
#define LC_LINKER_OPTIMIZATION_HINT 0x0000002eu

typedef struct {
    bool check_only;
    bool recursive_dir;
    bool patch_substrate;
    bool thin32;
    bool backup;
    bool quiet;
    bool verbose;
    bool ignore_offswitch;
} Options;

typedef struct {
    unsigned files_scanned;
    unsigned machos_found;
    unsigned already_clean;
    unsigned patched;
    unsigned needs_patch;
    unsigned data4k_warn;
    unsigned substrate_patched;
    unsigned errors;
} Stats;

typedef struct {
    uint32_t cputype;
    uint32_t cpusubtype;
    uint32_t offset;
    uint32_t size;
    uint32_t align;
} FatArch;

typedef struct {
    uint8_t *data;
    size_t size;
} Buffer;

static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xffu);
    p[1] = (uint8_t)((v >> 16) & 0xffu);
    p[2] = (uint8_t)((v >> 8)  & 0xffu);
    p[3] = (uint8_t)(v & 0xffu);
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8)  & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint64_t rd_le64(const uint8_t *p) {
    return (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
}

static void wr_le64(uint8_t *p, uint64_t v) {
    wr_le32(p, (uint32_t)(v & 0xffffffffu));
    wr_le32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t align_up32(uint32_t v, uint32_t a) {
    uint32_t rem = v & (a - 1u);
    if (rem == 0u) return v;
    if (v > UINT32_MAX - (a - rem)) return 0u;
    return v + (a - rem);
}

static uint64_t align_up64(uint64_t v, uint64_t a) {
    uint64_t rem = v & (a - 1u);
    if (rem == 0u) return v;
    if (v > UINT64_MAX - (a - rem)) return 0u;
    return v + (a - rem);
}

static bool segname_eq(const uint8_t *raw16, const char *name) {
    size_t n = strlen(name);
    if (n > 16u) return false;
    if (memcmp(raw16, name, n) != 0) return false;
    if (n < 16u && raw16[n] != 0) return false;
    return true;
}

static int read_entire_file(const char *path, Buffer *out, struct stat *st_out) {
    memset(out, 0, sizeof(*out));
    if (lstat(path, st_out) != 0) return -1;
    if (!S_ISREG(st_out->st_mode)) {
        errno = EINVAL;
        return -1;
    }
    if (st_out->st_size < 0 || (uint64_t)st_out->st_size > MAX_FILE_SIZE) {
        errno = EFBIG;
        return -1;
    }
    size_t sz = (size_t)st_out->st_size;
    if (sz < 28u) return 0; /* too small to be Mach-O */

    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) {
        close(fd);
        errno = ENOMEM;
        return -1;
    }
    size_t got = 0;
    while (got < sz) {
        ssize_t r = read(fd, buf + got, sz - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            return -1;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != sz) {
        free(buf);
        errno = EIO;
        return -1;
    }
    out->data = buf;
    out->size = sz;
    return 0;
}

static int write_file_atomic(const char *path, const uint8_t *data, size_t size,
                             const struct stat *orig_st, bool make_backup) {
    char tmp_path[MAX_PATH_BUF];
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.segalign.tmp", path) >= (int)sizeof(tmp_path)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    if (make_backup) {
        char bak_path[MAX_PATH_BUF];
        if (snprintf(bak_path, sizeof(bak_path), "%s.pre16k.bak", path) < (int)sizeof(bak_path)) {
            if (access(bak_path, F_OK) != 0) {
                Buffer orig;
                struct stat dummy;
                if (read_entire_file(path, &orig, &dummy) == 0 && orig.data) {
                    int bfd = open(bak_path, O_WRONLY | O_CREAT | O_EXCL, orig_st->st_mode & 0777);
                    if (bfd >= 0) {
                        size_t w = 0;
                        while (w < orig.size) {
                            ssize_t n = write(bfd, orig.data + w, orig.size - w);
                            if (n <= 0) break;
                            w += (size_t)n;
                        }
                        close(bfd);
                    }
                    free(orig.data);
                }
            }
        }
    }

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, orig_st->st_mode & 0777);
    if (fd < 0) return -1;

    size_t off = 0;
    while (off < size) {
        ssize_t w = write(fd, data + off, size - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            unlink(tmp_path);
            return -1;
        }
        off += (size_t)w;
    }
    if (fchmod(fd, orig_st->st_mode & 07777) != 0) {
        /* non-fatal on non-root hosts, continue */
    }
    if (close(fd) != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

/*
 * Pattern-scan and patch SubstrateLoader.dylib's segalign check inside a single Mach-O slice.
 * Returns: 1 if patched, 0 if not applicable or already patched.
 */
static int patch_substrate_loader_slice(uint8_t *buf, size_t len, bool check_only,
                                        bool *already_patched_out, bool *needs_patch_out) {
    *already_patched_out = false;
    *needs_patch_out = false;
    if (len < 32u) return 0;
    uint32_t magic = rd_le32(buf);

    if (magic == MH_MAGIC) {
        /* 32-bit Thumb pattern from SubstrateLoader.dylib (0.9.6301):
         * 02 9a       ldr r2, [sp, #8] */
        static const uint8_t pat_unpatched[8] = { 0x02, 0x9a, 0x00, 0x28, 0x04, 0xd1, 0x64, 0x19 };
        static const uint8_t pat_patched[8]   = { 0x02, 0x9a, 0x00, 0x28, 0xc0, 0x46, 0x64, 0x19 };
        for (size_t i = 28u; i + sizeof(pat_unpatched) <= len; i += 2u) {
            if (memcmp(buf + i, pat_unpatched, sizeof(pat_unpatched)) == 0) {
                if (check_only) {
                    *needs_patch_out = true;
                    return 0;
                }
                buf[i + 4] = 0xc0;
                buf[i + 5] = 0x46;
                return 1;
            }
            if (memcmp(buf + i, pat_patched, sizeof(pat_patched)) == 0) {
                *already_patched_out = true;
                return 0;
            }
        }
    } else if (magic == MH_MAGIC_64) {
        /* 64-bit arm64 pattern from SubstrateLoader.dylib (0.9.6301 @ 0x265c):
         *   9ac8096c    udiv x12, x11, x8
         *   9b08ad8b    msub x11, x12, x8, x11
         *   b50000ab    cbnz x11, +0x14  ---> patch to: d503201f (nop)
         */
        for (size_t i = 32u; i + 12u <= len; i += 4u) {
            uint32_t w0 = rd_le32(buf + i);
            uint32_t w1 = rd_le32(buf + i + 4u);
            uint32_t w2 = rd_le32(buf + i + 8u);
            if (w0 == 0x9ac8096cu && w1 == 0x9b08ad8bu) {
                if (w2 == 0xb50000abu) {
                    if (check_only) {
                        *needs_patch_out = true;
                        return 0;
                    }
                    wr_le32(buf + i + 8u, 0xd503201fu); /* nop */
                    return 1;
                }
                if (w2 == 0xd503201fu) {
                    *already_patched_out = true;
                    return 0;
                }
            }
        }
    }
    return 0;
}

typedef struct {
    bool is_macho;
    bool is_64;
    bool modified;
    bool needs_fix;
    bool has_data4k;
    bool substrate_patched;
    bool substrate_needs_patch;
    bool substrate_already;
    char detail[256];
} SliceResult;

static void shift_u32_if_ge(uint8_t *p, uint32_t threshold, uint32_t delta) {
    uint32_t v = rd_le32(p);
    if (v != 0u && v >= threshold && v <= UINT32_MAX - delta) {
        wr_le32(p, v + delta);
    }
}

/*
 * Audit and (if !check_only) repair a single thin Mach-O slice in-place or via reallocated buffer.
 * On return, *slice_buf and *slice_len hold the (possibly resized) slice.
 */
static int process_macho_slice(uint8_t **slice_buf, size_t *slice_len,
                               const Options *opt, bool try_substrate,
                               SliceResult *res) {
    memset(res, 0, sizeof(*res));
    uint8_t *buf = *slice_buf;
    size_t len = *slice_len;

    if (len < 32u) return 0;
    uint32_t magic = rd_le32(buf);
    if (magic != MH_MAGIC && magic != MH_MAGIC_64) return 0;

    res->is_macho = true;
    res->is_64 = (magic == MH_MAGIC_64);
    size_t hdr_sz = res->is_64 ? 32u : 28u;
    uint32_t ncmds = rd_le32(buf + 16u);
    uint32_t sizeofcmds = rd_le32(buf + 20u);

    if ((uint64_t)hdr_sz + (uint64_t)sizeofcmds > (uint64_t)len || ncmds > 4096u) {
        snprintf(res->detail, sizeof(res->detail), "corrupt load commands");
        return -1;
    }

    if (try_substrate) {
        bool already = false, needs = false;
        int sp = patch_substrate_loader_slice(buf, len, opt->check_only, &already, &needs);
        if (sp > 0) {
            res->substrate_patched = true;
            res->modified = true;
        }
        res->substrate_needs_patch = needs;
        res->substrate_already = already;
        if (needs) res->needs_fix = true;
    }

    /* Walk segments */
    size_t off = hdr_sz;
    bool has_linkedit = false;
    size_t le_cmd_off = 0;
    uint64_t le_va = 0, le_vs = 0, le_fo = 0, le_fs = 0;
    uint64_t max_non_le_va_end = 0;
    uint64_t max_non_le_fo_end = 0;
    unsigned non_le_4k_count = 0;
    size_t seg_count = 0;

    for (uint32_t i = 0; i < ncmds; i++) {
        if (off + 8u > hdr_sz + sizeofcmds) {
            snprintf(res->detail, sizeof(res->detail), "truncated load command");
            return -1;
        }
        uint32_t cmd = rd_le32(buf + off);
        uint32_t cmdsize = rd_le32(buf + off + 4u);
        if (cmdsize < 8u || (cmdsize & 3u) != 0u || off + cmdsize > hdr_sz + sizeofcmds) {
            snprintf(res->detail, sizeof(res->detail), "invalid cmdsize");
            return -1;
        }

        if (cmd == LC_SEGMENT && !res->is_64) {
            if (cmdsize < 56u || seg_count >= MAX_SEGMENTS) {
                snprintf(res->detail, sizeof(res->detail), "invalid LC_SEGMENT");
                return -1;
            }
            seg_count++;
            const uint8_t *segname = buf + off + 8u;
            uint32_t va = rd_le32(buf + off + 24u);
            uint32_t vs = rd_le32(buf + off + 28u);
            uint32_t fo = rd_le32(buf + off + 32u);
            uint32_t fs = rd_le32(buf + off + 36u);
            if ((uint64_t)fo + (uint64_t)fs > (uint64_t)len) {
                snprintf(res->detail, sizeof(res->detail), "segment out of file bounds");
                return -1;
            }
            if (segname_eq(segname, "__PAGEZERO")) {
                /* ignore __PAGEZERO for dylib/exec alignment unless __TEXT is misaligned */
            } else if (segname_eq(segname, "__LINKEDIT")) {
                has_linkedit = true;
                le_cmd_off = off;
                le_va = va; le_vs = vs; le_fo = fo; le_fs = fs;
            } else {
                if ((va & PAGE_16K_MASK) != 0u || (fo & PAGE_16K_MASK) != 0u) {
                    non_le_4k_count++;
                }
                if ((uint64_t)va + vs > max_non_le_va_end) max_non_le_va_end = (uint64_t)va + vs;
                if ((uint64_t)fo + fs > max_non_le_fo_end) max_non_le_fo_end = (uint64_t)fo + fs;
            }
        } else if (cmd == LC_SEGMENT_64 && res->is_64) {
            if (cmdsize < 72u || seg_count >= MAX_SEGMENTS) {
                snprintf(res->detail, sizeof(res->detail), "invalid LC_SEGMENT_64");
                return -1;
            }
            seg_count++;
            const uint8_t *segname = buf + off + 8u;
            uint64_t va = rd_le64(buf + off + 24u);
            uint64_t vs = rd_le64(buf + off + 32u);
            uint64_t fo = rd_le64(buf + off + 40u);
            uint64_t fs = rd_le64(buf + off + 48u);
            if (fo > len || fs > len - fo) {
                snprintf(res->detail, sizeof(res->detail), "segment64 out of file bounds");
                return -1;
            }
            if (segname_eq(segname, "__PAGEZERO")) {
                /* ok */
            } else if (segname_eq(segname, "__LINKEDIT")) {
                has_linkedit = true;
                le_cmd_off = off;
                le_va = va; le_vs = vs; le_fo = fo; le_fs = fs;
            } else {
                if ((va & PAGE_16K_MASK) != 0u || (fo & PAGE_16K_MASK) != 0u) {
                    non_le_4k_count++;
                }
                if (vs <= UINT64_MAX - va && va + vs > max_non_le_va_end) max_non_le_va_end = va + vs;
                if (fs <= UINT64_MAX - fo && fo + fs > max_non_le_fo_end) max_non_le_fo_end = fo + fs;
            }
        }
        off += cmdsize;
    }

    if (non_le_4k_count > 0u) {
        res->has_data4k = true;
    }

    /* Check if __LINKEDIT needs lossless 16KB realignment */
    bool le_fo_bad = has_linkedit && ((le_fo & PAGE_16K_MASK) != 0u);
    bool le_va_bad = has_linkedit && ((le_va & PAGE_16K_MASK) != 0u);
    bool le_vs_bad = has_linkedit && (le_vs != 0u) && ((le_vs & PAGE_16K_MASK) != 0u);

    if (has_linkedit && (le_fo_bad || le_va_bad || le_vs_bad)) {
        /* Ensure __LINKEDIT is strictly after Mach-O headers and all other segments in the file */
        if (le_fo >= hdr_sz + sizeofcmds && le_fo >= max_non_le_fo_end && le_fo <= len) {
            uint64_t new_le_fo = align_up64(le_fo, PAGE_16K);
            uint64_t base_va = le_va > max_non_le_va_end ? le_va : max_non_le_va_end;
            uint64_t new_le_va = align_up64(base_va, PAGE_16K);
            uint64_t base_vs = le_fs > le_vs ? le_fs : le_vs;
            uint64_t new_le_vs = align_up64(base_vs, PAGE_16K);
            if (new_le_vs == 0u && base_vs == 0u) new_le_vs = PAGE_16K;
            bool ok_align = (new_le_fo >= le_fo) &&
                            (base_va == 0u || new_le_va >= base_va) &&
                            (new_le_vs > 0u);
            uint64_t delta_fo = ok_align ? (new_le_fo - le_fo) : (PAGE_16K + 1u);

            if (ok_align && delta_fo <= PAGE_16K && len + delta_fo <= MAX_FILE_SIZE &&
                (!res->is_64 ? (new_le_fo <= UINT32_MAX && new_le_va <= UINT32_MAX && new_le_vs <= UINT32_MAX) : true)) {
                res->needs_fix = true;
                if (!opt->check_only) {
                    if (delta_fo > 0u) {
                        size_t new_len = len + (size_t)delta_fo;
                        uint8_t *nbuf = (uint8_t *)malloc(new_len);
                        if (!nbuf) {
                            errno = ENOMEM;
                            return -1;
                        }
                        memcpy(nbuf, buf, (size_t)le_fo);
                        memset(nbuf + le_fo, 0, (size_t)delta_fo);
                        memcpy(nbuf + new_le_fo, buf + le_fo, len - (size_t)le_fo);
                        free(buf);
                        buf = nbuf;
                        len = new_len;
                        *slice_buf = buf;
                        *slice_len = len;
                    }

                    /* Update __LINKEDIT segment command */
                    if (!res->is_64) {
                        wr_le32(buf + le_cmd_off + 24u, (uint32_t)new_le_va);
                        wr_le32(buf + le_cmd_off + 28u, (uint32_t)new_le_vs);
                        wr_le32(buf + le_cmd_off + 32u, (uint32_t)new_le_fo);
                    } else {
                        wr_le64(buf + le_cmd_off + 24u, new_le_va);
                        wr_le64(buf + le_cmd_off + 32u, new_le_vs);
                        wr_le64(buf + le_cmd_off + 40u, new_le_fo);
                    }

                    /* Update all linkedit file offsets in load commands */
                    if (delta_fo > 0u) {
                        uint32_t d32 = (uint32_t)delta_fo;
                        uint32_t thresh = (uint32_t)le_fo;
                        size_t co = hdr_sz;
                        for (uint32_t i = 0; i < ncmds; i++) {
                            uint32_t cmd = rd_le32(buf + co);
                            uint32_t cmdsize = rd_le32(buf + co + 4u);
                            switch (cmd) {
                            case LC_SYMTAB:
                                if (cmdsize >= 24u) {
                                    shift_u32_if_ge(buf + co + 8u,  thresh, d32); /* symoff */
                                    shift_u32_if_ge(buf + co + 16u, thresh, d32); /* stroff */
                                }
                                break;
                            case LC_DYSYMTAB:
                                if (cmdsize >= 80u) {
                                    shift_u32_if_ge(buf + co + 32u, thresh, d32); /* tocoff */
                                    shift_u32_if_ge(buf + co + 40u, thresh, d32); /* modtaboff */
                                    shift_u32_if_ge(buf + co + 48u, thresh, d32); /* extrefsymoff */
                                    shift_u32_if_ge(buf + co + 56u, thresh, d32); /* indirectsymoff */
                                    shift_u32_if_ge(buf + co + 64u, thresh, d32); /* extreloff */
                                    shift_u32_if_ge(buf + co + 72u, thresh, d32); /* locreloff */
                                }
                                break;
                            case LC_DYLD_INFO:
                            case LC_DYLD_INFO_ONLY:
                                if (cmdsize >= 48u) {
                                    shift_u32_if_ge(buf + co + 8u,  thresh, d32); /* rebase_off */
                                    shift_u32_if_ge(buf + co + 16u, thresh, d32); /* bind_off */
                                    shift_u32_if_ge(buf + co + 24u, thresh, d32); /* weak_bind_off */
                                    shift_u32_if_ge(buf + co + 32u, thresh, d32); /* lazy_bind_off */
                                    shift_u32_if_ge(buf + co + 40u, thresh, d32); /* export_off */
                                }
                                break;
                            case LC_CODE_SIGNATURE:
                            case LC_SEGMENT_SPLIT_INFO:
                            case LC_FUNCTION_STARTS:
                            case LC_DATA_IN_CODE:
                            case LC_DYLIB_CODE_SIGN_DRS:
                            case LC_LINKER_OPTIMIZATION_HINT:
                                if (cmdsize >= 16u) {
                                    shift_u32_if_ge(buf + co + 8u, thresh, d32); /* dataoff */
                                }
                                break;
                            default:
                                break;
                            }
                            co += cmdsize;
                        }
                    }

                    res->modified = true;
                    snprintf(res->detail, sizeof(res->detail),
                             "__LINKEDIT aligned fo 0x%llx->0x%llx va 0x%llx->0x%llx",
                             (unsigned long long)le_fo, (unsigned long long)new_le_fo,
                             (unsigned long long)le_va, (unsigned long long)new_le_va);
                } else {
                    snprintf(res->detail, sizeof(res->detail),
                             "__LINKEDIT needs 16K align (fo=0x%llx va=0x%llx vs=0x%llx)",
                             (unsigned long long)le_fo, (unsigned long long)le_va,
                             (unsigned long long)le_vs);
                }
            }
        }
    }

    return 0;
}

static int score_arm32_subtype(uint32_t sub) {
    uint32_t s = sub & 0x00ffffffu;
    if (s == CPU_SUBTYPE_ARM_V7S) return 4;
    if (s == CPU_SUBTYPE_ARM_V7)  return 3;
    if (s == CPU_SUBTYPE_ARM_V6)  return 2;
    return 1;
}

static bool path_is_substrate_loader(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    return strcmp(base, "SubstrateLoader.dylib") == 0;
}

static int process_file(const char *path, const Options *opt, Stats *st) {
    st->files_scanned++;
    Buffer fb;
    struct stat orig_st;
    if (read_entire_file(path, &fb, &orig_st) != 0) {
        if (errno != EINVAL) { /* skip non-regular silently */
            if (!opt->quiet) fprintf(stderr, "[ERR] %s: %s\n", path, strerror(errno));
            st->errors++;
            return -1;
        }
        return 0;
    }
    if (!fb.data || fb.size < 28u) {
        free(fb.data);
        return 0;
    }

    bool try_sub = opt->patch_substrate && path_is_substrate_loader(path);
    uint32_t magic_be = rd_be32(fb.data);
    uint32_t magic_le = rd_le32(fb.data);

    if (magic_be == FAT_MAGIC) {
        uint32_t nfat = rd_be32(fb.data + 4u);
        if (nfat == 0u || nfat > MAX_FAT_ARCHS || 8u + (size_t)nfat * 20u > fb.size) {
            free(fb.data);
            return 0; /* not a valid Mach-O fat binary (e.g. Java class file) */
        }

        FatArch archs[MAX_FAT_ARCHS];
        bool has_arm32 = false, has_arm64 = false;
        bool fat_needs_align = false;
        int best_arm32_idx = -1;
        int best_arm32_score = -1;

        for (uint32_t i = 0; i < nfat; i++) {
            const uint8_t *p = fb.data + 8u + (size_t)i * 20u;
            archs[i].cputype    = rd_be32(p + 0u);
            archs[i].cpusubtype = rd_be32(p + 4u);
            archs[i].offset     = rd_be32(p + 8u);
            archs[i].size       = rd_be32(p + 12u);
            archs[i].align      = rd_be32(p + 16u);
            if ((uint64_t)archs[i].offset + (uint64_t)archs[i].size > (uint64_t)fb.size ||
                archs[i].size < 28u) {
                free(fb.data);
                return 0;
            }
            if ((archs[i].offset & PAGE_16K_MASK) != 0u || archs[i].align < PAGE_16K_ALIGN_LOG2) {
                fat_needs_align = true;
            }
            if (archs[i].cputype == CPU_TYPE_ARM) {
                has_arm32 = true;
                int sc = score_arm32_subtype(archs[i].cpusubtype);
                if (sc > best_arm32_score) {
                    best_arm32_score = sc;
                    best_arm32_idx = (int)i;
                }
            } else if (archs[i].cputype == CPU_TYPE_ARM64) {
                has_arm64 = true;
            }
        }

        st->machos_found++;

        /* Extract and process each slice */
        uint8_t *slices[MAX_FAT_ARCHS];
        size_t slice_lens[MAX_FAT_ARCHS];
        SliceResult sres[MAX_FAT_ARCHS];
        memset(slices, 0, sizeof(slices));
        memset(slice_lens, 0, sizeof(slice_lens));

        bool any_mod = false, any_needs = fat_needs_align, any_data4k = false;
        bool any_sub_patched = false, any_sub_needs = false;
        int rc = 0;

        for (uint32_t i = 0; i < nfat; i++) {
            slices[i] = (uint8_t *)malloc(archs[i].size);
            if (!slices[i]) { rc = -1; break; }
            memcpy(slices[i], fb.data + archs[i].offset, archs[i].size);
            slice_lens[i] = archs[i].size;
            if (process_macho_slice(&slices[i], &slice_lens[i], opt, try_sub, &sres[i]) != 0) {
                rc = -1;
                break;
            }
            if (sres[i].modified) any_mod = true;
            if (sres[i].needs_fix) any_needs = true;
            if (sres[i].has_data4k) any_data4k = true;
            if (sres[i].substrate_patched) any_sub_patched = true;
            if (sres[i].substrate_needs_patch) any_sub_needs = true;
        }

        if (rc == 0) {
            bool do_thin = opt->thin32 && has_arm32 && has_arm64 && best_arm32_idx >= 0;
            if (do_thin) any_needs = true;

            if (opt->check_only) {
                if (any_needs || any_data4k) {
                    st->needs_patch++;
                    if (any_data4k) st->data4k_warn++;
                    if (!opt->quiet) {
                        printf("[NEEDS] %s (FAT n=%u%s%s%s%s)\n", path, nfat,
                               fat_needs_align ? " fat-4k" : "",
                               any_data4k ? " data-4k(fourk)" : "",
                               any_sub_needs ? " substrate-unpatched" : "",
                               do_thin ? " has-arm64" : "");
                    }
                } else {
                    st->already_clean++;
                    if (opt->verbose) printf("[OK]    %s (FAT 16K-aligned)\n", path);
                }
            } else if (any_mod || fat_needs_align || do_thin) {
                uint8_t *out_buf = NULL;
                size_t out_sz = 0;

                if (do_thin) {
                    out_sz = slice_lens[best_arm32_idx];
                    out_buf = (uint8_t *)malloc(out_sz);
                    if (out_buf) memcpy(out_buf, slices[best_arm32_idx], out_sz);
                } else {
                    /* Rebuild fat container with 16KB-aligned slice offsets */
                    uint32_t cur = PAGE_16K;
                    FatArch new_archs[MAX_FAT_ARCHS];
                    bool overflow = false;
                    for (uint32_t i = 0; i < nfat; i++) {
                        new_archs[i] = archs[i];
                        new_archs[i].offset = cur;
                        if (slice_lens[i] > UINT32_MAX) { overflow = true; break; }
                        new_archs[i].size = (uint32_t)slice_lens[i];
                        new_archs[i].align = PAGE_16K_ALIGN_LOG2;
                        uint32_t next_end = cur + new_archs[i].size;
                        if (next_end < cur || next_end > MAX_FILE_SIZE) { overflow = true; break; }
                        cur = (i + 1u < nfat) ? align_up32(next_end, PAGE_16K) : next_end;
                        if (cur == 0u || cur > MAX_FILE_SIZE) { overflow = true; break; }
                    }
                    if (!overflow) {
                        out_sz = cur;
                        out_buf = (uint8_t *)calloc(1u, out_sz);
                        if (out_buf) {
                            wr_be32(out_buf + 0u, FAT_MAGIC);
                            wr_be32(out_buf + 4u, nfat);
                            for (uint32_t i = 0; i < nfat; i++) {
                                uint8_t *p = out_buf + 8u + (size_t)i * 20u;
                                wr_be32(p + 0u,  new_archs[i].cputype);
                                wr_be32(p + 4u,  new_archs[i].cpusubtype);
                                wr_be32(p + 8u,  new_archs[i].offset);
                                wr_be32(p + 12u, new_archs[i].size);
                                wr_be32(p + 16u, new_archs[i].align);
                                memcpy(out_buf + new_archs[i].offset, slices[i], slice_lens[i]);
                            }
                        }
                    }
                }

                if (!out_buf) {
                    if (!opt->quiet) fprintf(stderr, "[ERR] %s: rebuild OOM/overflow\n", path);
                    st->errors++;
                    rc = -1;
                } else if (write_file_atomic(path, out_buf, out_sz, &orig_st, opt->backup) != 0) {
                    if (!opt->quiet) fprintf(stderr, "[ERR] %s: write failed: %s\n", path, strerror(errno));
                    st->errors++;
                    rc = -1;
                } else {
                    st->patched++;
                    if (any_sub_patched) st->substrate_patched++;
                    if (any_data4k) st->data4k_warn++;
                    if (!opt->quiet) {
                        printf("[PATCH] %s (FAT%s%s%s%s)\n", path,
                               fat_needs_align ? " fat->16K" : "",
                               do_thin ? " thin32" : "",
                               any_sub_patched ? " substrate-segalign-bypass" : "",
                               any_data4k ? " [warn:4K-DATA->fourk]" : "");
                    }
                }
                free(out_buf);
            } else {
                st->already_clean++;
                if (any_data4k) {
                    st->data4k_warn++;
                    if (!opt->quiet) {
                        printf("[WARN]  %s (FAT: 4K __DATA vmaddr; needs SubstrateLoader bypass + fourk pager)\n", path);
                    }
                } else if (opt->verbose) {
                    printf("[OK]    %s (FAT 16K-aligned)\n", path);
                }
            }
        } else {
            if (!opt->quiet) fprintf(stderr, "[ERR] %s: slice parse error\n", path);
            st->errors++;
        }

        for (uint32_t i = 0; i < nfat; i++) free(slices[i]);
        free(fb.data);
        return rc;
    }

    if (magic_le == MH_MAGIC || magic_le == MH_MAGIC_64) {
        st->machos_found++;
        SliceResult sres;
        if (process_macho_slice(&fb.data, &fb.size, opt, try_sub, &sres) != 0) {
            if (!opt->quiet) fprintf(stderr, "[ERR] %s: %s\n", path, sres.detail);
            st->errors++;
            free(fb.data);
            return -1;
        }
        if (opt->check_only) {
            if (sres.needs_fix || sres.has_data4k) {
                st->needs_patch++;
                if (sres.has_data4k) st->data4k_warn++;
                if (!opt->quiet) {
                    printf("[NEEDS] %s (%s%s%s%s)\n", path,
                           sres.is_64 ? "64" : "32",
                           sres.detail[0] ? " " : "", sres.detail,
                           sres.has_data4k ? " data-4k(fourk)" : "");
                }
            } else {
                st->already_clean++;
                if (opt->verbose) printf("[OK]    %s (%s 16K-aligned)\n", path, sres.is_64 ? "64" : "32");
            }
        } else if (sres.modified) {
            if (write_file_atomic(path, fb.data, fb.size, &orig_st, opt->backup) != 0) {
                if (!opt->quiet) fprintf(stderr, "[ERR] %s: write failed: %s\n", path, strerror(errno));
                st->errors++;
                free(fb.data);
                return -1;
            }
            st->patched++;
            if (sres.substrate_patched) st->substrate_patched++;
            if (sres.has_data4k) st->data4k_warn++;
            if (!opt->quiet) {
                printf("[PATCH] %s (%s %s%s%s)\n", path,
                       sres.is_64 ? "64" : "32",
                       sres.detail[0] ? sres.detail : "updated",
                       sres.substrate_patched ? " substrate-segalign-bypass" : "",
                       sres.has_data4k ? " [warn:4K-DATA->fourk]" : "");
            }
        } else {
            st->already_clean++;
            if (sres.has_data4k) {
                st->data4k_warn++;
                if (!opt->quiet) {
                    printf("[WARN]  %s (32-bit 4K __DATA vmaddr; relies on SubstrateLoader bypass + fourk pager)\n", path);
                }
            } else if (opt->verbose) {
                printf("[OK]    %s (%s 16K-aligned)\n", path, sres.is_64 ? "64" : "32");
            }
        }
        free(fb.data);
        return 0;
    }

    free(fb.data);
    return 0;
}

static void walk_dir(const char *dir_path, const Options *opt, Stats *st, int depth) {
    if (depth > 16) return;
    DIR *d = opendir(dir_path);
    if (!d) {
        if (!opt->quiet) fprintf(stderr, "[ERR] opendir %s: %s\n", dir_path, strerror(errno));
        st->errors++;
        return;
    }
    struct dirent *ent;
    char child[MAX_PATH_BUF];
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (snprintf(child, sizeof(child), "%s/%s", dir_path, ent->d_name) >= (int)sizeof(child)) {
            continue;
        }
        struct stat cst;
        if (lstat(child, &cst) != 0) continue;
        if (S_ISDIR(cst.st_mode)) {
            walk_dir(child, opt, st, depth + 1);
        } else if (S_ISREG(cst.st_mode)) {
            process_file(child, opt, st);
        }
    }
    closedir(d);
}

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [options] <path> [...]\n"
        "Options:\n"
        "  -c, --check             Audit only (no writes; exit 2 if fixes needed)\n"
        "  -d, --dir               Recursively scan directories\n"
        "  -s, --patch-substrate   Pattern-patch SubstrateLoader.dylib (32+64-bit)\n"
        "      --thin32            Thin fat [32-bit, arm64] binaries to best 32-bit slice\n"
        "      --backup            Save <file>.pre16k.bak before first modification\n"
        "      --ignore-offswitch  Ignore %s (for testing)\n"
        "  -q, --quiet             Suppress per-file output\n"
        "  -v, --verbose           Print [OK] lines too\n",
        prog, OFFSWITCH_PATH);
}

int main(int argc, char **argv) {
    Options opt;
    memset(&opt, 0, sizeof(opt));

    int first_path = 1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--check") == 0) {
            opt.check_only = true;
        } else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--dir") == 0) {
            opt.recursive_dir = true;
        } else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--patch-substrate") == 0) {
            opt.patch_substrate = true;
        } else if (strcmp(argv[i], "--thin32") == 0) {
            opt.thin32 = true;
        } else if (strcmp(argv[i], "--backup") == 0) {
            opt.backup = true;
        } else if (strcmp(argv[i], "--ignore-offswitch") == 0) {
            opt.ignore_offswitch = true;
        } else if (strcmp(argv[i], "-q") == 0 || strcmp(argv[i], "--quiet") == 0) {
            opt.quiet = true;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            opt.verbose = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        } else {
            first_path = i;
            break;
        }
        first_path = i + 1;
    }

    if (first_path >= argc) {
        usage(argv[0]);
        return 1;
    }

    if (!opt.ignore_offswitch && access(OFFSWITCH_PATH, F_OK) == 0) {
        if (!opt.quiet) {
            printf("jailbreak_compat_segalign: disabled by off-switch %s\n", OFFSWITCH_PATH);
        }
        return 0;
    }

    Stats st;
    memset(&st, 0, sizeof(st));

    for (int i = first_path; i < argc; i++) {
        struct stat ps;
        if (lstat(argv[i], &ps) != 0) {
            if (!opt.quiet) fprintf(stderr, "[ERR] %s: %s\n", argv[i], strerror(errno));
            st.errors++;
            continue;
        }
        if (S_ISDIR(ps.st_mode)) {
            if (opt.recursive_dir) {
                walk_dir(argv[i], &opt, &st, 0);
            } else {
                if (!opt.quiet) fprintf(stderr, "[SKIP] %s is a directory (use --dir)\n", argv[i]);
            }
        } else if (S_ISREG(ps.st_mode)) {
            process_file(argv[i], &opt, &st);
        }
    }

    if (!opt.quiet) {
        printf("Summary: scanned=%u machos=%u clean=%u patched=%u needs=%u data4k_warn=%u sub_patched=%u errors=%u\n",
               st.files_scanned, st.machos_found, st.already_clean, st.patched,
               st.needs_patch, st.data4k_warn, st.substrate_patched, st.errors);
    }

    if (st.errors > 0u) return 1;
    if (opt.check_only && st.needs_patch > 0u) return 2;
    return 0;
}
