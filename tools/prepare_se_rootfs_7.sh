#!/bin/bash
# Skeuse - iOS 7.1.2 (iPhone5,1 11D257) userland on the iPhone SE (A9) via the patched 10.2.1 kernel.
# GPL-2.0-or-later, see LICENSE. First-boot minimum: only what is verified by static analysis so far.
# Steps: 0 extract (tools/fetch_ios7_rootfs.sh), then this script on the extracted rootfs.
set -euo pipefail
[ $# -ge 1 ] || { echo "Usage: $0 <rootfs_dir> [root_dev=/dev/disk0s1s1] [data_dev=/dev/disk0s1s2]" >&2; exit 1; }
ROOTFS="$1"; ROOT_DEV="${2:-/dev/disk0s1s1}"; DATA_DEV="${3:-/dev/disk0s1s2}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
PY="${PYTHON:-python3}"
DSC="$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"

echo "[1/5] dyld shared cache: 16K layout + compat patches"
$PY "$REPO/tools/patch_dyld_cache7_16k.py" "$DSC"
$PY "$REPO/tools/patch_dyld_cache7.py" "$DSC"

echo "[2/5] /usr/lib/dyld: keep PROT_WRITE on 4K segments sharing 16K pages"
$PY "$REPO/tools/patch_dyld7_4k.py" "$ROOTFS/usr/lib/dyld"

echo "[2b] locationd: CLPlatformInfo::getSystemHardware -> kHardwareN41 (same hash table as CoreLocation)"
$PY - "$ROOTFS/usr/libexec/locationd" <<'EOPY'
import sys
p = sys.argv[1]; d = bytearray(open(p, "rb").read()); o = 0x128128
if d[o:o+4] == bytes.fromhex("f0b503af"): d[o:o+4] = bytes.fromhex("14207047"); open(p, "wb").write(d); print("applied")
elif d[o:o+4] == bytes.fromhex("14207047"): print("already")
else: raise SystemExit("locationd: unexpected bytes at 0x128128")
EOPY

echo "[3/5] cc_fips_test (corecrypto POST already runs in the 10.2.1 kernel)"
if [ -f "$ROOTFS/usr/libexec/cc_fips_test" ] && [ ! -f "$ROOTFS/usr/libexec/cc_fips_test.orig" ]; then
    mv "$ROOTFS/usr/libexec/cc_fips_test" "$ROOTFS/usr/libexec/cc_fips_test.orig"
fi
rm -f "$ROOTFS/usr/libexec/cc_fips_test"

echo "[4/5] iOS 7 SEP loader + AppleKeyStore fail-fast shim (tools/ondevice/ios7, separate from the iOS 6 loader)"
O7="$REPO/tools/ondevice/ios7/out"
[ -f "$O7/skeuse_seploader7" ] || "$REPO/tools/ondevice/ios7/build.sh"
install -m 0755 "$O7/skeuse_seploader7" "$ROOTFS/usr/libexec/skeuse_seploader"
install -m 0755 "$O7/skeuse_akoff.dylib" "$ROOTFS/usr/lib/skeuse_akoff.dylib"
[ -f "$REPO/tools/ondevice/out/skeuse_usbprobe" ] && install -m 0755 "$REPO/tools/ondevice/out/skeuse_usbprobe" "$ROOTFS/usr/libexec/skeuse_usbprobe"
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.usbprobe</string>
<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_usbprobe</string><string>fix</string><string>standardMuxOnly</string></array>
<key>RunAtLoad</key><true/><key>UserName</key><string>root</string>
</dict></plist>
PLIST
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.seploader.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.seploader</string>
<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_seploader</string></array>
<key>RunAtLoad</key><true/>
<key>StandardOutPath</key><string>/var/log/skeuse_seploader.log</string>
<key>StandardErrorPath</key><string>/var/log/skeuse_seploader.log</string>
</dict></plist>
PLIST
chmod 0644 "$ROOTFS"/System/Library/LaunchDaemons/com.skeuse.{seploader,usbprobe}.plist
KB="$ROOTFS/System/Library/LaunchDaemons/com.apple.mobile.keybagd.plist"
install -d "$ROOTFS/System/Library/SkeuSELaunchDaemons"
[ -f "$KB" ] && mv "$KB" "$ROOTFS/System/Library/SkeuSELaunchDaemons/"
# The iOS 7 restore leaves no sep-firmware.img4; SEP_IMG4 = Manager data/turdus/turdus_merula/image4/*-signed-SEP.img4
if [ -n "${SEP_IMG4:-}" ]; then
    install -d "$ROOTFS/usr/standalone/firmware"; install -m 0644 "$SEP_IMG4" "$ROOTFS/usr/standalone/firmware/sep-firmware.img4"
fi

echo "[4a] touch: N69.mtprops (iOS 7 MultitouchSupport only ships iPhone5,1's N41)"
install -m 644 "$REPO/deploy/se_hardware/usr/share/firmware/multitouch/N69.mtprops" "$ROOTFS/usr/share/firmware/multitouch/N69.mtprops"
echo "[4b] VirtualAudio HAL plugin: 16K __LINKEDIT + N41 ProductID + AppleCS42L71Audio unsupported-property guards"
VA="$ROOTFS/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin"
if [ ! -d "$VA" ] && [ -d "$ROOTFS/.skeuse_backup/disabled_plugins/VirtualAudio.plugin" ]; then
    mv "$ROOTFS/.skeuse_backup/disabled_plugins/VirtualAudio.plugin" "$VA"
fi
if [ -f "$VA/VirtualAudio" ]; then
    $PY "$REPO/tools/patch_linkedit16k.py" "$VA/VirtualAudio"
    $PY - "$VA/VirtualAudio" <<'EOPY'
import sys
p = sys.argv[1]; d = bytearray(open(p, "rb").read())
sites = [
    (0x157e0, "80b548f2", "13207047", "GetProductID -> 19 (iPhone5,1 / N41)"),
    (0x1844e, "d6ed000b", "f0e700bf", "SetPropertyData unsupported -> return"),
    (0x19c62, "daed000b", "e2e700bf", "GetPropertyData unsupported -> return"),
]
changed = False
for off, old, new, desc in sites:
    o, n = bytes.fromhex(old), bytes.fromhex(new)
    cur = bytes(d[off:off+len(o)])
    if cur == o: d[off:off+len(o)] = n; changed = True; print("  applied", desc)
    elif cur == n: print("  already", desc)
    else: raise SystemExit(f"VirtualAudio: unexpected bytes at 0x{off:x}: {cur.hex()}")
if changed: open(p, "wb").write(d)
EOPY
    codesign -f -s - --identifier com.apple.audio.VirtualAudio "$VA/VirtualAudio" 2>/dev/null || true
fi
if [ -d "$ROOTFS/Library/Audio/Tunings/N41" ]; then
    ln -sfn N41 "$ROOTFS/Library/Audio/Tunings/N69"
    ln -sfn N41 "$ROOTFS/Library/Audio/Tunings/N69u"
fi

echo "[4b2] camera & video: ISP capture plugin + H264H2 video encoder & decoder + camfix"
install -d "$ROOTFS/System/Library/MediaCapture"; install -m 755 "$REPO/tools/ondevice/ios7/out/H6ISP.mediacapture" "$ROOTFS/System/Library/MediaCapture/H6ISP.mediacapture"
install -d "$ROOTFS/System/Library/VideoEncoders" "$ROOTFS/System/Library/VideoDecoders"
[ -f "$REPO/tools/ondevice/out/H264H2.videoencoder" ] && install -m 755 "$REPO/tools/ondevice/out/H264H2.videoencoder" "$ROOTFS/System/Library/VideoEncoders/H264H2.videoencoder"
[ -f "$REPO/deploy/se_hardware/System/Library/VideoDecoders/H264H2.videodecoder" ] && install -m 755 "$REPO/deploy/se_hardware/System/Library/VideoDecoders/H264H2.videodecoder" "$ROOTFS/System/Library/VideoDecoders/H264H2.videodecoder"
install -m 755 "$O7/skeuse_camfix.dylib" "$ROOTFS/usr/lib/skeuse_camfix.dylib"
# ISP firmware + sensor setfiles come from the iOS 10 rootfs, exactly as the iOS 6 script extracts them
H6_DIR="$ROOTFS/System/Library/MediaCapture/H6ISP"; mkdir -p "$H6_DIR"
IOS10_ISP_FW="$REPO/work/mnt_ios10/System/Library/PrivateFrameworks/H6ISPServices.framework/adc-poseidon.bin.gz"
IOS10_H6ISP="$REPO/work/mnt_ios10/System/Library/MediaCapture/H6ISP.mediacapture"
$PY - "$IOS10_ISP_FW" "$IOS10_H6ISP" "$H6_DIR" <<'EOPY'
import gzip, os, sys
fw, lib, dst = sys.argv[1:4]
open(dst + "/adc-poseidon.bin", "wb").write(gzip.open(fw).read())
data = open(lib, "rb").read()
for name, off, sz, magic in [("IMX247_setfile_9613_03XX.bin", 0x0b3000, 0x3fa8, b"\x96\x13"), ("IMX247_setfile_9611_03XX.bin", 0x0ae000, 0x4050, b"\x96\x11"),
    ("IMX247_setfile_9612_01XX.bin", 0x0c1000, 0x9e24, b"\x96\x12"), ("IMX247_setfile_9613_01XX.bin", 0x0cb000, 0x9db4, b"\x96\x13"),
    ("IMX247_setfile_9611_01XX.bin", 0x0b7000, 0x9f3c, b"\x96\x11"), ("OV9762_setfile_7152_01XX.bin", 0x0fa000, 0xa7f4, b"\x71\x52"),
    ("OV9762_setfile_7153_01XX.bin", 0x105000, 0xa7f4, b"\x71\x53"), ("OV9762_setfile_7151_01XX.bin", 0x0ef000, 0xa7f4, b"\x71\x51")]:
    c = data[off:off + sz]; assert len(c) == sz and c[:2] == magic, name
    open(os.path.join(dst, name), "wb").write(c)
EOPY

echo "[4b3] MediaToolbox: N69 config dir = N41's (speaker volume caps / system-sound ratios; 'Default' differs), N69u -> N69"
MT_FW="$ROOTFS/System/Library/Frameworks/MediaToolbox.framework"
if [ -d "$MT_FW/N41" ]; then rm -rf "$MT_FW/N69" "$MT_FW/N69u"; cp -R "$MT_FW/N41" "$MT_FW/N69"; ln -sfn N69 "$MT_FW/N69u"; fi

echo "[4c] backboardd: software compositing (no iOS 7 GPU stack for the A9; same as the iOS 6 bring-up)"
BBD="$ROOTFS/System/Library/LaunchDaemons/com.apple.backboardd.plist"
$PY - "$BBD" <<'EOPY'
import plistlib, sys
d = plistlib.load(open(sys.argv[1], "rb"))
d.setdefault("EnvironmentVariables", {}).update({"CA_NO_ACCEL": "1", "CA_DISABLE_DETACHED": "1"})
plistlib.dump(d, open(sys.argv[1], "wb"), fmt=plistlib.FMT_XML)
EOPY

echo "[4d] SpringBoard: CoreImage software renderer (the A9 has no iOS 7 GL context; CI dereferences the missing one)"
$PY - "$ROOTFS/System/Library/LaunchDaemons/com.apple.SpringBoard.plist" <<'EOPY'
import plistlib, sys
f = sys.argv[1]; d = plistlib.load(open(f, "rb"))
d.setdefault("EnvironmentVariables", {})["CI_NO_ACCEL"] = "1"
plistlib.dump(d, open(f, "wb"), fmt=plistlib.FMT_XML)
EOPY

echo "[4e] every launch daemon: akoff + per-daemon shims (netd7, camfix, services7, jb7, appsync7, ca_flush7, cvmfix)"
$PY - "$ROOTFS/System/Library/LaunchDaemons" <<'EOPY'
import glob, os, plistlib, sys
for f in glob.glob(sys.argv[1] + "/*.plist"):
    bn = os.path.basename(f)
    if bn.startswith(("com.skeuse.sepdiag", "com.skeuse.mon", "com.skeuse.rsh", "com.skeuse.webd2", "com.skeuse.mtlcd")): continue
    d = plistlib.load(open(f, "rb"))
    ins = "/usr/lib/skeuse_akoff.dylib"
    if bn == "com.apple.mediaserverd.plist": ins += ":/usr/lib/skeuse_camfix.dylib:/usr/lib/skeuse_jb7.dylib"
    elif bn == "com.apple.networkd.plist": ins += ":/usr/lib/skeuse_netd7.dylib"
    elif bn == "com.apple.mobile.installd.plist": ins += ":/usr/lib/skeuse_jb7.dylib:/usr/lib/skeuse_appsync7.dylib"
    elif bn == "com.apple.sharingd.plist": ins += ":/usr/lib/skeuse_jb7.dylib"
    elif bn == "com.apple.backboardd.plist": ins += ":/usr/lib/skeuse_ca_flush7.dylib"
    elif bn == "com.apple.cvmsCompAgent_armv7.plist": ins += ":/usr/lib/skeuse_cvmfix.dylib"
    elif bn in ("com.apple.geod.plist", "com.apple.SpringBoard.plist"): ins += ":/usr/lib/skeuse_services7.dylib:/usr/lib/skeuse_jb7.dylib"
    env = d.setdefault("EnvironmentVariables", {})
    env["DYLD_INSERT_LIBRARIES"] = ins
    if bn == "com.apple.backboardd.plist":
        env.update({"CA_NO_ACCEL": "0", "CA_ENABLE_OGL": "1", "CA_ENABLE_TILING": "0", "CA_DISABLE_DETACHED": "1"})
        env.pop("CI_NO_ACCEL", None)
    elif bn == "com.apple.SpringBoard.plist":
        env.pop("CA_NO_ACCEL", None); env.pop("CI_NO_ACCEL", None)
    else:
        env.update({"CA_NO_ACCEL": "1", "CI_NO_ACCEL": "1"})
    plistlib.dump(d, open(f, "wb"), fmt=plistlib.FMT_XML)
EOPY

echo "[4e2] GPU acceleration stack (OpenGLES-on-Metal + arm64 compiler bridge + dyld_shared_cache_arm64)"
HW="$REPO/deploy/se_hardware"; I10="$REPO/work/mnt_ios10"; OD="$REPO/tools/ondevice/out"
if [ -f "$HW/System/Library/Frameworks/OpenGLES.framework/OpenGLES" ] && [ -d "$I10/System/Library/PrivateFrameworks/AGXCompilerCore.framework" ]; then
    install -d "$ROOTFS/private/var/skeuse64" \
        "$ROOTFS/System/Library/Frameworks/OpenGLES.framework" \
        "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle" \
        "$ROOTFS/System/Library/Frameworks/Metal.framework" \
        "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle" \
        "$ROOTFS/System/Library/Extensions/AGXMetalA9.bundle" \
        "$ROOTFS/System/Library/PrivateFrameworks/IOAccelerat10.framework" \
        "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework"
    lipo "$I10/usr/lib/dyld" -thin arm64 -output "$ROOTFS/usr/lib/dyld64" && chmod 0755 "$ROOTFS/usr/lib/dyld64"
    [ -f "$OD/skeuse_mtlcd" ] && install -m 0755 "$OD/skeuse_mtlcd" "$ROOTFS/usr/libexec/skeuse_mtlcd"
    cp -R "$I10/System/Library/PrivateFrameworks/AGXCompilerCore.framework" "$ROOTFS/System/Library/PrivateFrameworks/"
    install -m 0755 "$HW/usr/lib/libSkeuSECompat.dylib" "$ROOTFS/usr/lib/libSkeuSECompat.dylib"
    install -m 0755 "$HW/System/Library/Frameworks/Metal.framework/Metal" "$ROOTFS/System/Library/Frameworks/Metal.framework/Metal"
    install -m 0755 "$HW/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9" "$ROOTFS/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9"
    install -m 0755 "$HW/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10" "$ROOTFS/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10"
    install -m 0755 "$HW/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib" "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib"
    install -m 0755 "$HW/System/Library/Frameworks/OpenGLES.framework/OpenGLES" "$ROOTFS/System/Library/Frameworks/OpenGLES.framework/OpenGLES"
    install -m 0755 "$HW/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1"
    install -m 0644 "$HW/System/Library/Frameworks/OpenGLE1.framework/Info.plist" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/Info.plist"
    install -m 0755 "$HW/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1"
    install -m 0755 "$HW/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib"
    install -m 0755 "$HW/System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib"
    install -m 0755 "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer"
    install -m 0644 "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib"
    [ -f "$I10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" ] && install -m 0644 "$I10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist"
    cp "$I10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64" "$ROOTFS/private/var/skeuse64/dyld_shared_cache_arm64"
    ln -sf /private/var/skeuse64/dyld_shared_cache_arm64 "$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
    # Flip DSC OpenGLES LC_ID -> OpenGL6S so dyld loads on-disk Metal-backed OpenGLES
    $PY - "$DSC" <<'EOPY'
import sys
f = open(sys.argv[1], "r+b")
for o in (58070809, 58070828):
    f.seek(o); f.write(b"6")
f.close()
EOPY
    cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtlcd.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.mtlcd</string>
<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_mtlcd</string></array>
<key>UserName</key><string>mobile</string>
<key>RunAtLoad</key><true/><key>KeepAlive</key><true/><key>ThrottleInterval</key><integer>30</integer>
<key>StandardErrorPath</key><string>/private/var/mobile/Library/Logs/skeuse_mtlcd.log</string>
</dict></plist>
PLIST
    chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtlcd.plist"
fi

echo "[4f] apps get akoff + services7 + jb7; launchd env is inherited by every app it starts"
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.setenv.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.setenv</string>
<key>ProgramArguments</key><array><string>/bin/launchctl</string><string>setenv</string><string>DYLD_INSERT_LIBRARIES</string><string>/usr/lib/skeuse_akoff.dylib:/usr/lib/skeuse_services7.dylib:/usr/lib/skeuse_jb7.dylib</string></array>
<key>RunAtLoad</key><true/>
</dict></plist>
PLIST
chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.setenv.plist"
echo "[4g] Wi-Fi: BCM43452 firmware + the V3 loader (iOS 7's wifiFirmwareLoader exits 1 against the iOS 10 AppleBCMWLAN kext)"
cp -R "$REPO/deploy/se_hardware/usr/share/firmware/wifi/C-43452__s-A2" "$REPO/deploy/se_hardware/usr/share/firmware/wifi/C-43452__s-A3" "$ROOTFS/usr/share/firmware/wifi/"
install -m 755 "$REPO/tools/ondevice/out/skeuse_wifiloader" "$ROOTFS/usr/libexec/skeuse_wifiloader"
/usr/libexec/PlistBuddy -c "Set :ProgramArguments:0 /usr/libexec/skeuse_wifiloader" "$ROOTFS/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist" 2>/dev/null || \
  $PY - "$ROOTFS/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist" <<'EOPY'
import plistlib, sys
f = sys.argv[1]; d = plistlib.load(open(f, "rb")); d["ProgramArguments"][0] = "/usr/libexec/skeuse_wifiloader"
plistlib.dump(d, open(f, "wb"), fmt=plistlib.FMT_XML)
EOPY
echo "[4h] Bluetooth: BCM43452A2 firmware + BlueTool boot scripts (iOS 7's BlueTool uses the same /etc/bluetool/<hash>.<stage>.script scheme as iOS 6)"
install -d "$ROOTFS/etc/bluetool"
cp -P "$REPO/work/se_staging_rootfs/etc/bluetool/"* "$ROOTFS/etc/bluetool/"
echo "[4i] AOP / M9 motion sensors: aopfw.bundle + skeuse_aoploader + LaunchDaemon"
IPSW10="$REPO/ipsw/iPhoneSE_10.2.1_14D27_Restore.ipsw"
if [ -f "$IPSW10" ]; then
    install -d "$ROOTFS/usr/standalone/firmware"
    unzip -p "$IPSW10" Firmware/aopfw.im4p | tail -c +26 > "$ROOTFS/usr/standalone/firmware/aopfw.bundle"
    chmod 0644 "$ROOTFS/usr/standalone/firmware/aopfw.bundle"
fi
[ -f "$REPO/tools/ondevice/out/skeuse_aoploader" ] && install -m 0755 "$REPO/tools/ondevice/out/skeuse_aoploader" "$ROOTFS/usr/sbin/skeuse_aoploader"
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.aoploader.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.aoploader</string>
<key>ProgramArguments</key><array><string>/usr/sbin/skeuse_aoploader</string></array>
<key>RunAtLoad</key><true/>
<key>StandardOutPath</key><string>/var/log/skeuse_aoploader.log</string>
<key>StandardErrorPath</key><string>/var/log/skeuse_aoploader.log</string>
<key>UserName</key><string>root</string>
</dict></plist>
PLIST
chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.aoploader.plist"
echo "[4j] Modern HTTPS (skeuse_tlsd + TrustStore), legacy services (Weather, Stocks, Maps), JB & CyberKit 616.1.12"
install -d "$ROOTFS/usr/share/skeuse" "$ROOTFS/private/var/Keychains"
[ -f "$REPO/deploy/skeuse_tlsd/cacert.pem" ] && install -m 0644 "$REPO/deploy/skeuse_tlsd/cacert.pem" "$ROOTFS/usr/share/skeuse/cacert.pem"
[ -f "$REPO/tools/ondevice/out/skeuse_tlsd" ] && install -m 0755 "$REPO/tools/ondevice/out/skeuse_tlsd" "$ROOTFS/usr/libexec/skeuse_tlsd"
[ -f "$REPO/deploy/rootcas/TrustStore.sqlite3" ] && install -m 0644 "$REPO/deploy/rootcas/TrustStore.sqlite3" "$ROOTFS/private/var/Keychains/TrustStore.sqlite3"
for lib in skeuse_services7.dylib skeuse_jb7.dylib skeuse_safari7.dylib skeuse_akoff64.dylib skeuse_ca_flush7.dylib skeuse_netd7.dylib skeuse_appsync7.dylib skeuse_cvmfix.dylib; do
    [ -f "$O7/$lib" ] && install -m 0755 "$O7/$lib" "$ROOTFS/usr/lib/$lib"
done

echo "[4k] Strip container-required on system apps (iOS 10 sandbox hook..execve SIGKILL) + park corecaptured/librariand/sandboxd + no_stash"
touch "$ROOTFS/.cydia_no_stash"
for park in com.apple.corecaptured.plist com.apple.librariand.plist com.apple.sandboxd.plist; do
    P="$ROOTFS/System/Library/LaunchDaemons/$park"
    [ -f "$P" ] && mv "$P" "$ROOTFS/System/Library/SkeuSELaunchDaemons/"
done
for app in Calculator DDActionsService MobileMail MobileSafari StoreKitUIService Weather Web WebContentAnalysisUI WebViewService; do
    bin="$ROOTFS/Applications/$app.app/$app"
    if [ -f "$bin" ]; then
        ent="/tmp/skeuse_ent_${app}.plist"
        if codesign -d --entitlements :- "$bin" > "$ent" 2>/dev/null && grep -q "container-required" "$ent"; then
            $PY - "$ent" <<'EOPY'
import plistlib, sys
d = plistlib.load(open(sys.argv[1], "rb"))
d.pop("com.apple.private.security.container-required", None)
d["com.apple.private.security.no-container"] = True
plistlib.dump(d, open(sys.argv[1], "wb"), fmt=plistlib.FMT_XML)
EOPY
            codesign -f -s - --entitlements "$ent" "$bin" 2>/dev/null || true
        fi
        rm -f "$ent"
    fi
done
[ -f "$REPO/work/cyberkit/stage/skeuse_cyberkitd" ] && install -m 0755 "$REPO/work/cyberkit/stage/skeuse_cyberkitd" "$ROOTFS/usr/libexec/skeuse_cyberkitd"
grep -q "apple-mobile.query.yahooapis.com" "$ROOTFS/private/etc/hosts" 2>/dev/null || \
    printf '127.0.0.1\tapple-mobile.query.yahooapis.com\n' >> "$ROOTFS/private/etc/hosts"
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.tlsd.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.tlsd</string>
<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_tlsd</string></array>
<key>RunAtLoad</key><true/><key>KeepAlive</key><true/><key>UserName</key><string>mobile</string>
<key>StandardOutPath</key><string>/private/var/mobile/Library/Logs/skeuse_tlsd.log</string>
<key>StandardErrorPath</key><string>/private/var/mobile/Library/Logs/skeuse_tlsd.log</string>
</dict></plist>
PLIST
cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.webd2.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>com.skeuse.webd2</string>
<key>EnvironmentVariables</key><dict>
<key>DYLD_INSERT_LIBRARIES</key><string>/usr/lib/skeuse_akoff64.dylib</string>
</dict>
<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_cyberkitd</string></array>
<key>RunAtLoad</key><true/><key>KeepAlive</key><true/><key>UserName</key><string>root</string>
<key>StandardOutPath</key><string>/private/var/mobile/Library/Logs/skeuse_webd2.log</string>
<key>StandardErrorPath</key><string>/private/var/mobile/Library/Logs/skeuse_webd2.log</string>
</dict></plist>
PLIST
chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.tlsd.plist" "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.webd2.plist"
echo "[5/5] /etc/fstab"
cat > "$ROOTFS/etc/fstab" <<EOT
$ROOT_DEV / hfs rw 0 1
$DATA_DEV /private/var hfs rw,nosuid,nodev 0 2
EOT
if [ "$(id -u)" -eq 0 ]; then
    chown -R 0:0 "$ROOTFS"
    [ -d "$ROOTFS/private/var/mobile" ] && chown -R 501:501 "$ROOTFS/private/var/mobile"
else
    echo "[!] not root: ownership not fixed (build_flash_image.py --stock-owners handles it for the IPSW path)" >&2
fi
echo "done. Open items: docs/ios7_port.md"
