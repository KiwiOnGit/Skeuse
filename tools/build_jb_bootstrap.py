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

"""Build the Cydia + OpenSSH bootstrap for the SkeuSE iOS 6 image from verified Telesphoreo debs.
usage: tools/build_jb_bootstrap.py
  in:  work/jb/debs/*.deb (apt.saurik.com, MD5-checked against the repo index)
       work/se_staging_rootfs (to know which root directories already exist)
  out: work/jb/out/root.tar  -> extract into the root volume (disk0s2)
       work/jb/out/data.tar  -> extract into the Data volume (mounted as /private/var)
Done statically, without dpkg: files from every data.tar, a dpkg status/info database with all 35
packages marked installed, Cydia's sources list, and the wifid debug-logging plist. Cydia's own
startup job (firmware.sh + uicache) and sshd-keygen-wrapper do the rest on first boot."""
import io, os, sys, glob, tarfile, lzma, hashlib, plistlib, time, subprocess, tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEBS = os.path.join(REPO, "work/jb/debs")
ST = os.path.join(REPO, "work/se_staging_rootfs")
OUT = os.path.join(REPO, "work/jb/out")
SCRIPTS = ("preinst", "postinst", "extrainst_", "prerm", "postrm", "md5sums", "conffiles", "triggers")
GID = {"root": 0, "wheel": 0, "daemon": 1, "sys": 3, "staff": 20, "admin": 80, "mobile": 501}
# firmware-sbin ships empty placeholders for these; under dpkg its scripts put Apple's real ones back.
KEEP_APPLE = {"sbin/fsck", "sbin/fsck_hfs", "sbin/fstyp", "sbin/fstyp_hfs", "sbin/mount", "sbin/mount_hfs",
              "sbin/newfs_hfs", "usr/sbin/nvram"}
# Only these /var trees are created by us; existing Apple /var directories are never re-declared.
NEW_VAR = ("lib/apt", "lib/dpkg", "lib/cydia", "lib/misc", "cache/apt", "cache/findutils", "log/apt")

def ar(p):
    b = open(p, "rb").read(); assert b[:8] == b"!<arch>\n", p
    o, m = 8, {}
    while o < len(b):
        h = b[o:o + 60]; n = h[:16].decode().strip().rstrip("/"); sz = int(h[48:58])
        m[n] = b[o + 60:o + 60 + sz]; o += 60 + sz + (sz & 1)
    return m

def tf(name, data):
    if name.endswith(".lzma"): data, mode = lzma.decompress(data, format=lzma.FORMAT_ALONE), "r:"
    elif name.endswith(".xz"): data, mode = lzma.decompress(data), "r:"
    else: mode = "r:*"
    return tarfile.open(fileobj=io.BytesIO(data), mode=mode)

def norm(n):
    n = n[2:] if n.startswith("./") else n.lstrip("/")
    n = n.rstrip("/")
    assert ".." not in n.split("/"), n   # trust boundary: no path escapes
    return n

def numeric(ti):
    ti.uid = 0 if ti.uid not in (0, 501) else ti.uid      # a few entries carry the builder's uid 12270
    ti.gid = GID.get(ti.gname, ti.gid if ti.gid in GID.values() else 0)
    ti.uname = ti.gname = ""
    return ti

def thin32(data):
    """The iOS 10 kernel is 64-bit and picks an arm64 slice if there is one (Cydia 1.1.30 and cydo
    ship armv6+arm64), which then has no 64-bit iOS 6 libraries: keep only the 32-bit slice and
    re-sign it ad-hoc under its original identifier."""
    if data[:4] not in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"): return data
    with tempfile.TemporaryDirectory() as td:
        f = os.path.join(td, "bin"); open(f, "wb").write(data)
        archs = subprocess.run(["lipo", "-archs", f], capture_output=True, text=True).stdout.split()
        if "arm64" not in archs: return data
        keep = next(a for a in ("armv7s", "armv7", "armv6") if a in archs)
        ident = next((l.split("=", 1)[1] for l in subprocess.run(["codesign", "-dv", f], capture_output=True,
                      text=True).stderr.splitlines() if l.startswith("Identifier=")), None)
        subprocess.run(["lipo", "-thin", keep, f, "-output", f + ".t"], check=True)
        subprocess.run(["codesign", "-f", "-s", "-"] + (["--identifier", ident] if ident else []) + [f + ".t"],
                       check=True, capture_output=True)
        out = open(f + ".t", "rb").read()
        print(f"  thinned to {keep} ({ident})")
        return out

def add(t, ti, data=None):
    t.addfile(ti, io.BytesIO(data) if data is not None else None)

def mkdir(t, name, mode=0o755, uid=0, gid=0):
    ti = tarfile.TarInfo(name); ti.type = tarfile.DIRTYPE; ti.mode = mode; ti.uid, ti.gid = uid, gid
    ti.mtime = int(time.time()); add(t, ti)

def mkfile(t, name, data, mode=0o644, uid=0, gid=0):
    ti = tarfile.TarInfo(name); ti.size = len(data); ti.mode = mode; ti.uid, ti.gid = uid, gid
    ti.mtime = int(time.time()); add(t, ti, data)

def merge_user_payload(rt, dt, made):
    """Copy the snapshot of live-installed packages into root.tar (root volume) / data.tar (/private/var)."""
    src = tarfile.open(os.path.join(REPO, "deploy/user_payload/userpayload.tar"), "r:")
    n_ok = 0
    for ti in src.getmembers():
        n = norm(ti.name)
        if not n or ti.issym() and n == "Applications": continue   # the phone's /Applications -> /var/stash link: keep the image's real dir
        if n.startswith("etc/"): n = "private/" + n
        ti = numeric(ti)
        if n.startswith("var/"):
            n = n[4:]; dest = dt
            if ti.isdir() and not n.startswith(NEW_VAR): continue
        else:
            dest = rt
            if ti.isdir() and (os.path.isdir(os.path.join(ST, n)) or n in made): continue
            if not ti.isdir() and os.path.lexists(os.path.join(ST, n)):
                sys.exit(f"user payload would overwrite existing {n}")
        made.add(n) if ti.isdir() else None
        ti.name = n
        add(dest, ti, src.extractfile(ti).read() if ti.isfile() else None)
        n_ok += 1
    print(f"user payload: {n_ok} entries merged")

def main():
    os.makedirs(OUT, exist_ok=True)
    rt = tarfile.open(os.path.join(OUT, "root.tar"), "w", format=tarfile.PAX_FORMAT)
    dt = tarfile.open(os.path.join(OUT, "data.tar"), "w", format=tarfile.PAX_FORMAT)
    status, made, nfiles = [], set(), 0
    for p in sorted(glob.glob(os.path.join(DEBS, "*.deb"))):
        m = ar(p)
        data = tf(next(k for k in m if k.startswith("data.tar")), m[next(k for k in m if k.startswith("data.tar"))])
        ctl = tf(next(k for k in m if k.startswith("control.tar")), m[next(k for k in m if k.startswith("control.tar"))])
        cm = {norm(x.name): x for x in ctl.getmembers()}
        control = ctl.extractfile(cm["control"]).read().decode().strip()
        pkg = next(l.split(":", 1)[1].strip() for l in control.splitlines() if l.startswith("Package:"))
        listing = ["/."]
        for ti in data.getmembers():
            n = norm(ti.name)
            if not n: continue
            listing.append("/" + n)
            if n in KEEP_APPLE: continue
            if n in ("tmp", "var", "etc") : continue          # symlinks on iOS
            ti = numeric(ti)
            if n.startswith("var/"):
                n = n[4:]
                if ti.isdir() and not n.startswith(NEW_VAR): continue
                if n == "run/utmp": continue
                dest = dt
            else:
                if n.startswith("etc/"): n = "private/" + n
                if ti.isdir() and (os.path.isdir(os.path.join(ST, n)) or n in made): continue
                if not ti.isdir() and os.path.lexists(os.path.join(ST, n)):
                    sys.exit(f"{pkg}: would overwrite existing {n}")
                dest = rt
            made.add(n) if ti.isdir() else None
            ti.name = n
            blob = data.extractfile(ti).read() if ti.isfile() else None
            if blob is not None:
                blob = thin32(blob)
                if n == "usr/libexec/cydia/firmware.sh" and b"cpu=$(uname -p)" in blob and b"iPhone*|iPad*|iPod*" not in blob:
                    blob = blob.replace(
                        b"cpu=$(uname -p)\n",
                        b"cpu=$(uname -p)\nif [[ ${cpu} == unknown ]]; then\n    case $(uname -m) in\n        iPhone*|iPad*|iPod*) cpu=arm ;;\n    esac\nfi\n",
                        1,
                    )
                if n == "Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLoader.dylib" and blob[0x297c:0x297e] == b"\x04\xd1":
                    ba = bytearray(blob)
                    ba[0x297c:0x297e] = b"\xc0\x46"  # nop 16K segalign check for 4K iOS 6 tweaks
                    blob = bytes(ba)
                ti.size = len(blob)
            add(dest, ti, blob)
            if n.startswith("Library/LaunchDaemons/") and n.endswith(".plist"):
                # Stock iOS 6 launchd only loads /System/Library/LaunchDaemons at boot.
                cp = tarfile.TarInfo("System/" + n); cp.size, cp.mode, cp.mtime = len(blob), 0o644, ti.mtime
                add(rt, cp, blob); nfiles += 1
            nfiles += 1
        info = f"lib/dpkg/info/{pkg}"
        mkfile(dt, info + ".list", ("\n".join(listing) + "\n").encode())
        for s in SCRIPTS:
            if s in cm:
                sblob = thin32(ctl.extractfile(cm[s]).read())
                mkfile(dt, f"{info}.{s}", sblob, 0o755 if s not in ("md5sums", "conffiles", "triggers") else 0o644)
        status.append(control.replace("\nVersion:", "\nStatus: install ok installed\nVersion:", 1)
                      if "\nStatus:" not in control else control)
    # Packages the user installed on the live phone (AppSync Unified, Veteris + helper, iFile, Barrel, PreferenceLoader,
    # MobileSafety, ...): deploy/user_payload/userpayload.tar is a snapshot of their files (taken from the phone's
    # dpkg .list files, Dec 8 2026), dpkg_status_fragment holds their status stanzas. Re-snapshot with tools/pull_user_payload.sh.
    frag = os.path.join(REPO, "deploy/user_payload/dpkg_status_fragment")
    if os.path.exists(frag):
        status.append(open(frag).read().strip())
        merge_user_payload(rt, dt, made)
    mkfile(dt, "lib/dpkg/status", ("\n\n".join(status) + "\n\n").encode())
    mkfile(dt, "lib/dpkg/available", b"")
    for d in ("lib/dpkg/updates", "lib/dpkg/triggers", "lib/cydia"):
        mkdir(dt, d)
    # Cydia postinst: per-user dirs and the default sources (793.00 = iOS 6.1 CoreFoundation).
    for d in ("mobile/Library/Cydia", "mobile/Library/Caches/com.saurik.Cydia"):
        mkdir(dt, d, 0o755, 501, 501)
    mkfile(rt, "private/etc/apt/sources.list.d/cydia.list",
           b"deb http://apt.saurik.com/ ios/793.00 main\ndeb http://apt.thebigboss.org/repofiles/cydia/ stable main\n")
    # wifid debug logging (keys read by WiFiLoggingLoadDebugSettings), for the Wi-Fi scan bring-up.
    mkfile(dt, "Managed Preferences/mobile/com.apple.MobileWiFi.debug.plist", plistlib.dumps({
        "WiFiManagerLoggingEnabled": "true",   # wifid CFStringCompare()s this without a NULL check
        "LoggingEnabled": True, "LoggingFileEnabled": True, "LoggingFile": "/var/log/wifi.log",
        "DriverLoggingEnabled": True, "DriverLoggingFile": "/var/log/wifi_driver.log"}))
    # Substrate auto-patcher (16K-page segalign fix for 4K-aligned iOS 6 tweaks on A9):
    # handles both fat (0xcafebabe, armv6 slice @0x4000 -> offset 27004) and thin (10620)
    # SubstrateLoader.dylib, and runs both on boot and via APT DPkg::Post-Invoke so Cydia
    # reinstalls/upgrades of mobilesubstrate never break tweaks.
    mkfile(rt, "usr/sbin/skeuse_patch_substrate", (
        "#!/bin/sh\n"
        'SL="/Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLoader.dylib"\n'
        '[ -f "$SL" ] || exit 0\n'
        'MAGIC=$(dd if="$SL" bs=1 count=4 2>/dev/null | od -An -tx1 | tr -d " \\n")\n'
        'if [ "$MAGIC" = "cafebabe" ]; then OFF=27004; else OFF=10620; fi\n'
        'CTX=$(dd if="$SL" bs=1 skip=$((OFF - 4)) count=6 2>/dev/null | od -An -tx1 | tr -d " \\n")\n'
        'if [ "$CTX" = "029a002804d1" ]; then\n'
        '    printf "\\300\\106" | dd of="$SL" bs=1 seek=$OFF count=2 conv=notrunc 2>/dev/null\n'
        'fi\n'
    ).encode(), 0o755)
    mkdir(rt, "private/etc/apt/apt.conf.d")
    mkfile(rt, "private/etc/apt/apt.conf.d/99skeuse-substrate",
           b'DPkg::Post-Invoke { "[ -x /usr/sbin/skeuse_patch_substrate ] && /usr/sbin/skeuse_patch_substrate || true"; };\n')
    # Substrate launchd env injector (no task_for_pid(1) needed): injects MobileSubstrate into
    # SpringBoard, Settings (PreferenceLoader), and all apps whenever Substrate is installed.
    mkfile(rt, "System/Library/LaunchDaemons/com.skeuse.substrate.plist", plistlib.dumps({
        "Label": "com.skeuse.substrate",
        "ProgramArguments": ["/bin/sh", "-c",
            "[ -x /usr/sbin/skeuse_patch_substrate ] && /usr/sbin/skeuse_patch_substrate; "
            # r22: do NOT inject /Library/MobileSubstrate/MobileSubstrate.dylib globally: sandboxed apps (Weather) cannot
            # stat() that path and dyld aborts them ("could not load inserted library ... errno=1"). Every process gets
            "/bin/launchctl setenv DYLD_INSERT_LIBRARIES /usr/lib/libSkeuSECompat.dylib; "
            # Cydia daemons installed after the image (f.lux, WinterBoard, ...) live here; stock iOS 6 launchd
            # never reads it (r19 H gap 1). After setenv so they get Substrate. launchctl itself refuses plists
            # that are not root-owned or are group/world-writable; already-loaded labels (the bootstrap
            # copies in /System) are just skipped.
            "[ -d /Library/LaunchDaemons ] && /bin/launchctl load /Library/LaunchDaemons; true"],
        "RunAtLoad": True,
    }))
    rt.close(); dt.close()
    for f in ("root.tar", "data.tar"):
        p = os.path.join(OUT, f)
        print(f, os.path.getsize(p), hashlib.sha256(open(p, "rb").read()).hexdigest()[:16])
    print(f"{len(status)} packages, {nfiles} entries")

if __name__ == "__main__":
    main()
