#!/usr/bin/env python3
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

"""
cyberkit_patch.py — Patches CyberKit v0.0.8-nightly (iOS 11, WebKit 616.1.12)
frameworks (CyberScriptCore, CyberCore, CyberKitLegacy) to run cleanly under
iOS 10.2.1 /usr/lib/dyld64 + dyld_shared_cache_arm64 + libSkeuSEWebCompat.dylib.
"""

import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../.."))
SRC_FW = os.path.join(ROOT, "work/cyberkit/ios11_extracted/Applications/MobileMiniBrowser.app/Frameworks")
STAGE = os.path.join(ROOT, "work/cyberkit/stage")
COMPAT_LIB = "/usr/lib/skeuse_webkit/libSkeuSEWebCompat.dylib"
PREFIX = "/usr/lib/skeuse_webkit"

# Mach-O constants
LC_SEGMENT_64       = 0x19
LC_SYMTAB           = 0x02
LC_LOAD_DYLIB       = 0x0c
LC_ID_DYLIB         = 0x0d
LC_LOAD_WEAK_DYLIB  = 0x80000018
LC_REEXPORT_DYLIB   = 0x8000001f
LC_LAZY_LOAD_DYLIB  = 0x20
LC_LOAD_UPWARD_DYLIB= 0x80000023
LC_VERSION_MIN_IPHONEOS = 0x25
LC_DYLD_INFO        = 0x22
LC_DYLD_INFO_ONLY   = 0x80000022
LC_CODE_SIGNATURE   = 0x1d

DYLIB_CMDS = {LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB, LC_LAZY_LOAD_DYLIB, LC_LOAD_UPWARD_DYLIB}

# Bind opcodes
BIND_OPCODE_MASK                          = 0xF0
BIND_IMMEDIATE_MASK                       = 0x0F
BIND_OPCODE_DONE                          = 0x00
BIND_OPCODE_SET_DYLIB_ORDINAL_IMM         = 0x10
BIND_OPCODE_SET_DYLIB_ORDINAL_ULEB        = 0x20
BIND_OPCODE_SET_DYLIB_SPECIAL_IMM         = 0x30
BIND_OPCODE_SET_SYMBOL_TRAILING_FLAGS_IMM = 0x40
BIND_OPCODE_SET_TYPE_IMM                  = 0x50
BIND_OPCODE_SET_ADDEND_SLEB               = 0x60
BIND_OPCODE_SET_SEGMENT_AND_OFFSET_ULEB   = 0x70
BIND_OPCODE_ADD_ADDR_ULEB                 = 0x80
BIND_OPCODE_DO_BIND                       = 0x90
BIND_OPCODE_DO_BIND_ADD_ADDR_ULEB         = 0xA0
BIND_OPCODE_DO_BIND_ADD_ADDR_IMM_SCALED   = 0xB0
BIND_OPCODE_DO_BIND_ULEB_TIMES_SKIPPING_ULEB = 0xC0
BIND_OPCODE_THREADED                      = 0xD0

COMPAT_SYMS = {
    "__CFRunLoopSetPerCalloutAutoreleasepoolEnabled",
    "_CGColorCreateSRGB",
    "_CGColorSpaceCreateExtended",
    "_CGColorSpaceGetName",
    "_CGContextDrawConicGradient",
    "_CGPathAddUnevenCornersRoundedRect",
    "_CGShadingCreateConic",
    "_CTFontDescriptorCreateLastResort",
    "_CTFontDescriptorCreateWithTextStyleAndAttributes",
    "_CTFontDescriptorGetOptions",
    "_CTFontDescriptorGetTextStyleSize",
    "_CTFontGetAccessibilityBoldWeightOfWeight",
    "_CTFontGetSbixImageSizeForGlyphAndContentsScale",
    "_CTFontManagerCreateFontDescriptorsFromData",
    "_kCTFontCSSWidthAttribute",
    "_kCTFontFallbackOptionAttribute",
    "_kCTFontPaletteAttribute",
    "_kCTFontPaletteColorsAttribute",
    "_kCTFontUserInstalledAttribute",
    "_kCTUIFontTextStyleTitle0",
    "_CGImageSourceGetPrimaryImageIndex",
    "_SecTrustEvaluateWithError",
    "_CCCryptorGCMOneshotDecrypt",
    "_CCDeriveKey",
    "_CCKDFParametersCreateHkdf",
    "_CCKDFParametersDestroy",
    "_CCRSAGetCRTComponents",
    "_CCRSAGetCRTComponentsSizes",
    "__os_log_error_impl",
    "__os_log_fault_impl",
    "_cced25519_make_pub",
    "_os_variant_allows_internal_security_policies",
    "_utimensat",
    "__ZnwmSt11align_val_t",
    "__ZdlPvSt11align_val_t",
    "____chkstk_darwin",
}

def read_uleb(buf, pos):
    val, shift = 0, 0
    while True:
        b = buf[pos]; pos += 1
        val |= (b & 0x7f) << shift
        if not (b & 0x80): break
        shift += 7
    return val, pos

def read_sleb(buf, pos):
    val, shift = 0, 0
    while True:
        b = buf[pos]; pos += 1
        val |= (b & 0x7f) << shift
        shift += 7
        if not (b & 0x80):
            if b & 0x40:
                val -= (1 << shift)
            break
    return val, pos

def encode_uleb(val):
    out = bytearray()
    while True:
        b = val & 0x7f
        val >>= 7
        if val:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)

def encode_set_dylib(ordinal):
    if ordinal <= 0:
        return bytes([BIND_OPCODE_SET_DYLIB_SPECIAL_IMM | (ordinal & 0x0f)])
    if ordinal < 16:
        return bytes([BIND_OPCODE_SET_DYLIB_ORDINAL_IMM | ordinal])
    return bytes([BIND_OPCODE_SET_DYLIB_ORDINAL_ULEB]) + encode_uleb(ordinal)

def rewrite_bind_stream(stream, compat_ord, is_lazy=False):
    """Rewrites bind or lazy_bind opcode stream so any symbol in COMPAT_SYMS
    uses compat_ord while all other symbols preserve their original dylib ordinal."""
    out = bytearray()
    pos = 0
    n = len(stream)
    orig_ord = 0
    overridden = False
    cur_sym = ""
    rewritten_count = 0

    while pos < n:
        op_start = pos
        byte = stream[pos]; pos += 1
        op = byte & BIND_OPCODE_MASK
        imm = byte & BIND_IMMEDIATE_MASK

        if op == BIND_OPCODE_DONE:
            if is_lazy:
                # In lazy_bind, DONE separates records and resets state
                overridden = False
                orig_ord = 0
                cur_sym = ""
            out.append(byte)
        elif op == BIND_OPCODE_SET_DYLIB_ORDINAL_IMM:
            orig_ord = imm
            overridden = False
            out.append(byte)
        elif op == BIND_OPCODE_SET_DYLIB_ORDINAL_ULEB:
            orig_ord, pos = read_uleb(stream, pos)
            overridden = False
            out.extend(stream[op_start:pos])
        elif op == BIND_OPCODE_SET_DYLIB_SPECIAL_IMM:
            orig_ord = (imm - 16) if (imm & 0x8) else imm
            overridden = False
            out.append(byte)
        elif op == BIND_OPCODE_SET_SYMBOL_TRAILING_FLAGS_IMM:
            end = stream.index(0, pos)
            cur_sym = stream[pos:end].decode("ascii", "replace")
            pos = end + 1
            if cur_sym in COMPAT_SYMS:
                out.extend(encode_set_dylib(compat_ord))
                overridden = True
                rewritten_count += 1
            elif overridden:
                out.extend(encode_set_dylib(orig_ord))
                overridden = False
            out.extend(stream[op_start:pos])
        elif op in (BIND_OPCODE_SET_TYPE_IMM, BIND_OPCODE_DO_BIND, BIND_OPCODE_DO_BIND_ADD_ADDR_IMM_SCALED):
            out.append(byte)
        elif op == BIND_OPCODE_SET_ADDEND_SLEB:
            _, pos = read_sleb(stream, pos)
            out.extend(stream[op_start:pos])
        elif op in (BIND_OPCODE_SET_SEGMENT_AND_OFFSET_ULEB, BIND_OPCODE_ADD_ADDR_ULEB, BIND_OPCODE_DO_BIND_ADD_ADDR_ULEB):
            _, pos = read_uleb(stream, pos)
            out.extend(stream[op_start:pos])
        elif op == BIND_OPCODE_DO_BIND_ULEB_TIMES_SKIPPING_ULEB:
            _, pos = read_uleb(stream, pos)
            _, pos = read_uleb(stream, pos)
            out.extend(stream[op_start:pos])
        else:
            raise RuntimeError(f"Unsupported bind opcode 0x{byte:02x} at {op_start}")

    return bytes(out), rewritten_count

def patch_macho(path):
    b = bytearray(open(path, "rb").read())
    magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags, reserved = struct.unpack_from("<IIIIIIII", b, 0)
    assert magic == 0xfeedfacf, f"Not 64-bit Mach-O: {path}"

    # 1. Strip LC_CODE_SIGNATURE if present, patch LC_VERSION_MIN_IPHONEOS -> 10.0, find dylib ordinals
    off = 32
    dylib_list = []
    compat_ord = None
    linkedit_cmd_off = None
    dyld_info_off = None
    symtab_off = None
    min_sec_off = 1 << 30
    sig_cmd_off = None
    sig_data_off = None

    for i in range(ncmds):
        cmd, sz = struct.unpack_from("<II", b, off)
        if cmd == LC_VERSION_MIN_IPHONEOS:
            struct.pack_into("<I", b, off + 8, 0x000a0000)  # 10.0.0
        elif cmd == LC_SEGMENT_64:
            segname = b[off+8:off+24].split(b"\0", 1)[0].decode("ascii", "replace")
            if segname == "__LINKEDIT":
                linkedit_cmd_off = off
            nsects = struct.unpack_from("<I", b, off + 64)[0]
            soff = off + 72
            for _ in range(nsects):
                foff = struct.unpack_from("<I", b, soff + 48)[0]
                if foff > 0 and foff < min_sec_off:
                    min_sec_off = foff
                soff += 80
        elif cmd in DYLIB_CMDS:
            str_off = struct.unpack_from("<I", b, off + 8)[0]
            end = b.find(b"\0", off + str_off, off + sz)
            lib = b[off+str_off:end].decode("utf-8", "replace")
            dylib_list.append((len(dylib_list) + 1, cmd, off, sz, lib))
            if lib == COMPAT_LIB and compat_ord is None:
                compat_ord = len(dylib_list)
        elif cmd in (LC_DYLD_INFO, LC_DYLD_INFO_ONLY):
            dyld_info_off = off
        elif cmd == LC_SYMTAB:
            symtab_off = off
        elif cmd == LC_CODE_SIGNATURE:
            sig_cmd_off = off
            sig_data_off = struct.unpack_from("<I", b, off + 8)[0]
        off += sz

    assert linkedit_cmd_off is not None and dyld_info_off is not None

    # Append LC_LOAD_DYLIB for COMPAT_LIB if not already present
    if compat_ord is None:
        name_bytes = COMPAT_LIB.encode("ascii") + b"\0"
        cmdsize = (24 + len(name_bytes) + 7) & ~7
        end_cmds = 32 + sizeofcmds
        assert end_cmds + cmdsize <= min_sec_off, "Not enough headerpad!"
        new_cmd = struct.pack("<IIIIII", LC_LOAD_DYLIB, cmdsize, 24, 2, 0x00010000, 0x00010000)
        new_cmd += name_bytes.ljust(cmdsize - 24, b"\0")
        b[end_cmds:end_cmds+cmdsize] = new_cmd
        ncmds += 1
        sizeofcmds += cmdsize
        struct.pack_into("<II", b, 16, ncmds, sizeofcmds)
        compat_ord = len(dylib_list) + 1

    # 2. Rewrite bind and lazy_bind streams and append ALL 5 LC_DYLD_INFO_ONLY regions
    #    in strict monotonic order (rebase <= bind <= weak_bind <= lazy_bind <= export)
    #    as required by iOS 10.2.1 dyld64.
    rebase_off, rebase_sz, bind_off, bind_sz, wbind_off, wbind_sz, lbind_off, lbind_sz, exp_off, exp_sz = \
        struct.unpack_from("<IIIIIIIIII", b, dyld_info_off + 8)

    orig_rebase = bytes(b[rebase_off:rebase_off+rebase_sz]) if rebase_sz else b""
    new_bind, n_bind = rewrite_bind_stream(bytes(b[bind_off:bind_off+bind_sz]), compat_ord, is_lazy=False)
    orig_wbind  = bytes(b[wbind_off:wbind_off+wbind_sz]) if wbind_sz else b""
    new_lbind, n_lbind = rewrite_bind_stream(bytes(b[lbind_off:lbind_off+lbind_sz]), compat_ord, is_lazy=True)
    orig_exp    = bytes(b[exp_off:exp_off+exp_sz]) if exp_sz else b""

    def append_aligned(blob):
        if not blob:
            return 0, 0
        pad = (8 - (len(b) % 8)) % 8
        if pad:
            b.extend(b"\0" * pad)
        off_out = len(b)
        b.extend(blob)
        return off_out, len(blob)

    nr_off, nr_sz = append_aligned(orig_rebase)
    nb_off, nb_sz = append_aligned(new_bind)
    nw_off, nw_sz = append_aligned(orig_wbind)
    nl_off, nl_sz = append_aligned(new_lbind)
    ne_off, ne_sz = append_aligned(orig_exp)

    # Update LC_DYLD_INFO_ONLY with all 5 monotonically ordered regions
    struct.pack_into("<IIIIIIIIII", b, dyld_info_off + 8,
                     nr_off, nr_sz, nb_off, nb_sz, nw_off, nw_sz, nl_off, nl_sz, ne_off, ne_sz)

    # Update __LINKEDIT filesize and vmsize (16KB page aligned)
    le_vmaddr, le_vmsize, le_fileoff, le_filesize = struct.unpack_from("<QQQQ", b, linkedit_cmd_off + 24)
    new_le_filesize = len(b) - le_fileoff
    new_le_vmsize = (new_le_filesize + 0x3fff) & ~0x3fff
    struct.pack_into("<QQ", b, linkedit_cmd_off + 32, new_le_vmsize, le_fileoff)
    struct.pack_into("<Q", b, linkedit_cmd_off + 48, new_le_filesize)

    # 3. Update LC_SYMTAB n_desc library ordinals for COMPAT_SYMS so nm -m -u matches
    if symtab_off is not None:
        symoff, nsyms, stroff, strsize = struct.unpack_from("<IIII", b, symtab_off + 8)
        for i in range(nsyms):
            eoff = symoff + i * 16
            n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHQ", b, eoff)
            if (n_type & 0x0e) == 0x00 and (n_type & 0x01):  # N_UNDF | N_EXT
                end = b.find(b"\0", stroff + n_strx, stroff + strsize)
                sym = b[stroff+n_strx:end].decode("ascii", "replace")
                if sym in COMPAT_SYMS:
                    n_desc = (n_desc & 0x00ff) | ((compat_ord & 0xff) << 8)
                    struct.pack_into("<H", b, eoff + 6, n_desc)

    open(path, "wb").write(b)
    return compat_ord, n_bind, n_lbind

def main():
    os.makedirs(STAGE, exist_ok=True)
    targets = [
        ("CyberScriptCore.framework", "CyberScriptCore"),
        ("CyberCore.framework",       "CyberCore"),
        ("CyberKitLegacy.framework",  "CyberKitLegacy"),
    ]

    for fw_dir, bin_name in targets:
        src_dir = os.path.join(SRC_FW, fw_dir)
        dst_dir = os.path.join(STAGE, fw_dir)
        if os.path.exists(dst_dir):
            shutil.rmtree(dst_dir)
        shutil.copytree(src_dir, dst_dir, ignore=shutil.ignore_patterns("_CodeSignature", "Helpers"))
        dst_bin = os.path.join(dst_dir, bin_name)

        print(f"\n=== Staging {bin_name} ===")
        subprocess.run(["codesign", "--remove-signature", dst_bin], check=False)
        subprocess.run(["strip", "-x", dst_bin], check=True)

        # Rewrite install_name and dylib paths via install_name_tool
        new_id = f"{PREFIX}/{fw_dir}/{bin_name}"
        int_cmd = [
            "install_name_tool",
            "-id", new_id,
            "-change", "@executable_path/Frameworks/CyberScriptCore.framework/CyberScriptCore",
                       f"{PREFIX}/CyberScriptCore.framework/CyberScriptCore",
            "-change", "@executable_path/Frameworks/CyberCore.framework/CyberCore",
                       f"{PREFIX}/CyberCore.framework/CyberCore",
            "-change", "@executable_path/Frameworks/CyberKitLegacy.framework/CyberKitLegacy",
                       f"{PREFIX}/CyberKitLegacy.framework/CyberKitLegacy",
            "-change", "/System/Library/Frameworks/IOSurface.framework/IOSurface",
                       "/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface",
            "-change", "/System/Library/PrivateFrameworks/URLFormatting.framework/URLFormatting",
                       COMPAT_LIB,
            "-change", "/System/Library/Frameworks/UniformTypeIdentifiers.framework/UniformTypeIdentifiers",
                       COMPAT_LIB,
            dst_bin,
        ]
        subprocess.run(int_cmd, check=True)

        compat_ord, n_bind, n_lbind = patch_macho(dst_bin)
        if bin_name == "CyberCore":
            # Bypass upstream WebKit Debug-build bug in CommonAtomStrings.cpp(41):
            # ASSERT(isUIThread()) fires when SVGImage/iframe creates a Page on WebThread.
            # 0x448d5d0: tbnz w0, #0, +0x50 (0x37000280) -> b +0x50 (0x14000014)
            cb = bytearray(open(dst_bin, "rb").read())
            off_assert = 0x448d5d0
            if struct.unpack_from("<I", cb, off_assert)[0] == 0x37000280:
                struct.pack_into("<I", cb, off_assert, 0x14000014)
                open(dst_bin, "wb").write(cb)
                print("  patched CyberCore CommonAtomStrings.cpp(41) debug ASSERT(isUIThread())")
        print(f"  patched: minos=10.0, compat_ord={compat_ord}, bind_rewrites={n_bind}, lazy_bind_rewrites={n_lbind}")

        subprocess.run(["codesign", "-f", "-s", "-", dst_bin], check=True)
        sz_mb = os.path.getsize(dst_bin) / 1048576.0
        print(f"  signed OK: {sz_mb:.1f} MB")

if __name__ == "__main__":
    main()
