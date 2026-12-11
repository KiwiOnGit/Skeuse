#!/usr/bin/env python3
"""Unicorn harness for the FairPlay-obfuscated PSC blob inside iOS 10.2.1 mobileactivationd.

Runs the wrapper that builds the tunnel1 handshake request (0x100029614) with every external
symbol turned into a logged thunk, so we can see which runtime inputs the blob consults and
where it returns -42902 (0xffff586a).  Research tool only; nothing here is shipped on-device.
"""
import re, struct, subprocess, sys
from unicorn import *
from unicorn.arm64_const import *

BIN = sys.argv[1] if len(sys.argv) > 1 else "work/mnt_ios10/usr/libexec/mobileactivationd"
ENTRY = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x100029614
data = open(BIN, "rb").read()

# ---- Mach-O segments
ncmds = struct.unpack_from("<I", data, 16)[0]
off, segs = 32, []
for _ in range(ncmds):
    cmd, sz = struct.unpack_from("<II", data, off)
    if cmd == 0x19:
        name = data[off + 8:off + 24].split(b"\0")[0].decode()
        vm, vs, fo, fs = struct.unpack_from("<QQQQ", data, off + 24)
        segs.append((name, vm, vs, fo, fs))
    off += sz

mu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
for name, vm, vs, fo, fs in segs:
    if name in ("__PAGEZERO",):
        continue
    mu.mem_map(vm, (vs + 0xFFF) & ~0xFFF)
    if fs:
        mu.mem_write(vm, data[fo:fo + fs])
DATA_LO, DATA_HI = 0x100198000, 0x1001a8000

STACK = 0x200000000; mu.mem_map(STACK, 0x400000)
HEAP = 0x300000000; mu.mem_map(HEAP, 0x1000000)
THUNK = 0x7f0000000; mu.mem_map(THUNK, 0x100000)
CELLS = 0x7e0000000; mu.mem_map(CELLS, 0x100000)
SENT = 0x7d0000000; mu.mem_map(SENT, 0x1000)
mu.mem_write(SENT, b"\x1f\x20\x03\xd5" * 4)

# ---- fixups -> thunks / data cells
fx = subprocess.run(["xcrun", "dyld_info", "-fixups", BIN], capture_output=True, text=True).stdout
DATA_SYMS = re.compile(r"^_(__stack_chk_guard|__progname|bootstrap_port|mach_task_self_|NDR_record|kIOMasterPortDefault|kCF|kSec|kCT|OBJC_|_NSConcrete|XPC_|vm_page_mask|environ|_NSConstant)")
sym_thunk, sym_cell, thunk_names = {}, {}, {}
nthunk = ncell = 0
def thunk_for(sym):
    global nthunk
    if sym not in sym_thunk:
        a = THUNK + nthunk * 16; nthunk += 1
        sym_thunk[sym] = a; thunk_names[a] = sym
        mu.mem_write(a, b"\x1f\x20\x03\xd5" * 4)
    return sym_thunk[sym]
def cell_for(sym):
    global ncell
    if sym not in sym_cell:
        sym_cell[sym] = CELLS + ncell * 0x100; ncell += 1
    return sym_cell[sym]
slot_sym = {}
for line in fx.splitlines():
    m = re.match(r"\s+__DATA\S*\s+(\S+)\s+(0x[0-9A-Fa-f]+)\s+(bind|lazy-bind)\s+(\S+?)/(\S+?)(?:\s*\+\s*(0x[0-9A-Fa-f]+))?(?:\s.*)?$", line)
    if not m:
        continue
    sect, addr, kind, lib, sym, add = m.groups()
    addr = int(addr, 16); add = int(add, 16) if add else 0
    if sym.startswith("_OBJC_CLASS") or DATA_SYMS.match(sym):
        val = cell_for(sym) + add
    else:
        val = thunk_for(sym) + add
    mu.mem_write(addr, struct.pack("<Q", val))
    slot_sym[addr] = (sym, add)

# __stubs: adrp/ldr/br -> resolve ptr -> symbol thunk
STUBS = 0x1001513fc; STUBSZ = 0x96c
for i in range(STUBSZ // 12):
    a = STUBS + i * 12
    w0, w1 = struct.unpack("<II", mu.mem_read(a, 8))
    immlo, immhi = (w0 >> 29) & 3, (w0 >> 5) & 0x7FFFF
    imm = ((immhi << 2) | immlo) << 12
    if imm & (1 << 32): imm -= 1 << 33
    page = (a & ~0xFFF) + imm
    off12 = ((w1 >> 10) & 0xFFF) << 3
    ptr = page + off12
    if ptr in slot_sym:
        sym, _ = slot_sym[ptr]
        mu.mem_write(a, b"\x1f\x20\x03\xd5\x1f\x20\x03\xd5\x1f\x20\x03\xd5")
        t = thunk_for(sym)
        # stub body: ldr x16,#8 ; br x16 ; .quad thunk
        mu.mem_write(a, struct.pack("<II", 0x58000050, 0xd61f0200))
        # need 8 bytes literal but stub is 12: use adr-less trick -> mov/movk sequence instead
        # encode: movz x16,#lo ; movk x16,#hi,lsl16 ; (3 insns) then br via hook; simpler: hook stub addresses
        mu.mem_write(a, b"\x1f\x20\x03\xd5" * 3)
        thunk_names[a] = sym

calls = []
PROG = sys.argv[3] if len(sys.argv) > 3 else "mobileactivationd"
_pn = CELLS + 0x80000
mu.mem_write(_pn, PROG.encode() + b"\0")
if "___progname" in sym_cell:
    mu.mem_write(sym_cell["___progname"], struct.pack("<Q", _pn))
heap_ptr = [HEAP + 0x1000]
def alloc(n):
    p = heap_ptr[0]; heap_ptr[0] += (n + 15) & ~15; return p
def rs(addr, n=64):
    try:
        b = bytes(mu.mem_read(addr, n)); return b.split(b"\0")[0].decode("latin1")
    except Exception:
        return "?"
def handle(sym):
    x = [mu.reg_read(UC_ARM64_REG_X0 + i) for i in range(4)]
    ret = 0
    if sym in ("_malloc", "_calloc"): ret = alloc(x[0] if sym == "_malloc" else x[0] * x[1])
    elif sym == "_vm_allocate": ret = 0
    elif sym == "_CFStringGetSystemEncoding": ret = 0x600
    elif sym == "_CFStringCreateWithCString": ret = alloc(32)
    elif sym == "_MGCopyAnswer": ret = 0
    elif sym == "_strcmp":
        a, b = rs(x[0], 256), rs(x[1], 256); ret = 0 if a == b else (1 if a > b else 0xffffffffffffffff)
        print("   strcmp(%r, %r)" % (a, b))
    elif sym == "_strlen": ret = len(rs(x[0], 4096))
    elif sym in ("_memcpy", "_memmove"):
        try: mu.mem_write(x[0], bytes(mu.mem_read(x[1], x[2])))
        except Exception: pass
        ret = x[0]
    elif sym == "_memset":
        try: mu.mem_write(x[0], bytes([x[1] & 0xff]) * x[2])
        except Exception: pass
        ret = x[0]
    desc = " ".join("%#x" % v for v in x)
    extra = ""
    if sym in ("_CFStringCreateWithCString", "_open", "_stat", "_lstat", "_strlen"):
        extra = " s0=%r s1=%r" % (rs(x[0]), rs(x[1]))
    print("[ext] %s(%s)%s -> %#x" % (sym, desc, extra, ret))
    calls.append(sym)
    mu.reg_write(UC_ARM64_REG_X0, ret)

def hook_code(uc, address, size, user):
    if address in thunk_names:
        handle(thunk_names[address])
        uc.reg_write(UC_ARM64_REG_PC, uc.reg_read(UC_ARM64_REG_LR))
    elif address == SENT:
        print("RETURNED to sentinel, w0 = %#x (%d)" % (uc.reg_read(UC_ARM64_REG_X0) & 0xffffffff,
              struct.unpack("<i", struct.pack("<I", uc.reg_read(UC_ARM64_REG_X0) & 0xffffffff))[0]))
        uc.emu_stop()
reads = {}
def hook_mem(uc, access, address, size, value, user):
    if DATA_LO <= address < DATA_HI or CELLS <= address < CELLS + 0x100000:
        key = (access == UC_MEM_WRITE, address)
        if key not in reads:
            reads[key] = 1
            v = bytes(uc.mem_read(address, size)).hex() if access != UC_MEM_WRITE else "%x" % value
            sn = ""
            for sa, (s, a) in slot_sym.items():
                if sa <= address < sa + 8: sn = s
            print("[%s] %#x size=%d val=%s %s pc=%#x" % ("W" if access == UC_MEM_WRITE else "R", address, size, v, sn, uc.reg_read(UC_ARM64_REG_PC)))
def hook_bad(uc, access, address, size, value, user):
    print("!! bad mem access %d at %#x pc=%#x" % (access, address, uc.reg_read(UC_ARM64_REG_PC)))
    return False

mu.hook_add(UC_HOOK_CODE, hook_code)
mu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, hook_mem)
mu.hook_add(UC_HOOK_MEM_UNMAPPED, hook_bad)
sp = STACK + 0x300000
mu.reg_write(UC_ARM64_REG_SP, sp)
mu.reg_write(UC_ARM64_REG_X0, alloc(0x200)); mu.reg_write(UC_ARM64_REG_X1, alloc(0x40)); mu.reg_write(UC_ARM64_REG_X2, alloc(0x40))
mu.reg_write(UC_ARM64_REG_LR, SENT)
# stack protector value
try: mu.mem_write(cell_for("___stack_chk_guard"), struct.pack("<Q", 0x1122334455667788))
except Exception: pass
try:
    mu.emu_start(ENTRY, SENT, count=5_000_000)
except UcError as e:
    print("UcError:", e, "pc=%#x" % mu.reg_read(UC_ARM64_REG_PC))
print("ext calls:", len(calls))
w0 = mu.reg_read(UC_ARM64_REG_X0) & 0xffffffff
print("FINAL w0 = %#x (%d) pc=%#x" % (w0, struct.unpack("<i", struct.pack("<I", w0))[0], mu.reg_read(UC_ARM64_REG_PC)))
print("string @0x10017a890:", rs(0x10017a890, 64))
