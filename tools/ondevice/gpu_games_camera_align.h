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

/* gpu_games_camera_align.h — Pure-C alignment and GL row-bytes helpers for SkeuSE GPU / 3D games.
 * Covers: */
#ifndef SKEUSE_GPU_GAMES_CAMERA_ALIGN_H
#define SKEUSE_GPU_GAMES_CAMERA_ALIGN_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define SKEUSE_A9_IOSURFACE_ALIGN 64u

typedef enum {
    SKEUSE_FMT_BGRA8  = 0x42475241u, /* 'BGRA', 4 Bpp */
    SKEUSE_FMT_RGB565 = 0x52353635u  /* 'R565', 2 Bpp */
} skeuse_drawable_fmt_t;

static inline size_t skeuse_fmt_bpp(skeuse_drawable_fmt_t fmt) {
    return (fmt == SKEUSE_FMT_RGB565) ? 2u : 4u;
}

static inline size_t skeuse_align_up(size_t val, size_t align) {
    if (align == 0u || (align & (align - 1u)) != 0u) return val;
    return (val + align - 1u) & ~(align - 1u);
}

/* Returns 1 if tightly packed width*bpp is already 64-byte aligned for A9 Metal textures. */
static inline int skeuse_is_a9_aligned_row(uint32_t width, skeuse_drawable_fmt_t fmt,
                                           size_t *packed_bpr_out, size_t *aligned_bpr_out) {
    size_t bpp = skeuse_fmt_bpp(fmt);
    size_t packed = (size_t)width * bpp;
    size_t aligned = skeuse_align_up(packed, SKEUSE_A9_IOSURFACE_ALIGN);
    if (packed_bpr_out) *packed_bpr_out = packed;
    if (aligned_bpr_out) *aligned_bpr_out = aligned;
    return (packed > 0u && packed == aligned) ? 1 : 0;
}

/*
 * Repack rows from a caller buffer with stride `src_row_bytes` (GL_UNPACK_ROW_BYTES_APPLE)
 * into a tightly aligned destination buffer (alignment 1/2/4/8).
 * Returns 0 on success, -1 on invalid args / insufficient dst_cap.
 */
static inline int skeuse_repack_unpack_rows(const uint8_t *src, size_t src_row_bytes,
                                            uint8_t *dst, size_t dst_cap,
                                            uint32_t width, uint32_t height,
                                            uint32_t bpp, uint32_t align,
                                            size_t *dst_row_bytes_out) {
    if (!src || !dst || width == 0u || height == 0u || bpp == 0u) return -1;
    if (align != 1u && align != 2u && align != 4u && align != 8u) return -1;
    if (width > (UINT32_MAX / bpp)) return -1;
    size_t packed = (size_t)width * (size_t)bpp;
    if (src_row_bytes < packed) return -1;
    size_t dst_rb = skeuse_align_up(packed, align);
    if (dst_rb > dst_cap / (size_t)height) return -1;

    for (uint32_t y = 0; y < height; y++) {
        memcpy(dst + (size_t)y * dst_rb, src + (size_t)y * src_row_bytes, packed);
        if (dst_rb > packed) {
            memset(dst + (size_t)y * dst_rb + packed, 0, dst_rb - packed);
        }
    }
    if (dst_row_bytes_out) *dst_row_bytes_out = dst_rb;
    return 0;
}

/*
 * Scatter tightly aligned rows (from glReadPixels) into a caller buffer with stride
 * `dst_row_bytes` (GL_PACK_ROW_BYTES_APPLE, 0x8A15).
 * Returns 0 on success, -1 on invalid args / insufficient dst_cap.
 */
static inline int skeuse_scatter_pack_rows(const uint8_t *src, uint32_t align,
                                           uint8_t *dst, size_t dst_row_bytes, size_t dst_cap,
                                           uint32_t width, uint32_t height, uint32_t bpp) {
    if (!src || !dst || width == 0u || height == 0u || bpp == 0u) return -1;
    if (align != 1u && align != 2u && align != 4u && align != 8u) return -1;
    if (width > (UINT32_MAX / bpp)) return -1;
    size_t packed = (size_t)width * (size_t)bpp;
    if (dst_row_bytes < packed) return -1;
    if (dst_row_bytes > dst_cap / (size_t)height) return -1;
    size_t src_rb = skeuse_align_up(packed, align);

    for (uint32_t y = 0; y < height; y++) {
        memcpy(dst + (size_t)y * dst_row_bytes, src + (size_t)y * src_rb, packed);
    }
    return 0;
}

#endif /* SKEUSE_GPU_GAMES_CAMERA_ALIGN_H */
