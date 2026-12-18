#!/bin/bash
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

# Prepare an extracted iOS 6.1.4 (iPhone5,1 10B350) rootfs for native execution
# on a first-generation iPhone SE (2016, Apple A9 S8000 N69uAP / S8003 N69AP)
set -euo pipefail

CELLULAR=0
if [ "${1:-}" = --stage-cellular ]; then
    CELLULAR=1
    shift
fi
if [ $# -lt 1 ] || [[ "$1" == --* ]]; then
    echo "Usage: $0 [--stage-cellular] <rootfs_dir> [root_dev=/dev/disk0s2] [data_dev=/dev/disk0s3]" >&2
    exit 1
fi

ROOTFS="$1"
ROOT_DEV="${2:-/dev/disk0s2}"
DATA_DEV="${3:-/dev/disk0s3}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"

CC10="$REPO/deploy/commcenter10"
if [ "$CELLULAR" = 1 ]; then
    for input in usr/libexec/skeuse_commcenter10 commcenter10.entitlements.plist; do
        [ -f "$CC10/$input" ] && [ -x "$CC10/usr/libexec/skeuse_commcenter10" ] || { echo "Run tools/ondevice/cc10_build.sh first" >&2; exit 1; }
    done
    "$REPO/tools/ondevice/commcenter/build.sh"
fi

echo "=== Preparing Project Skeuse iOS 6.1.4 rootfs at: $ROOTFS ==="

# 1. Patch dyld_shared_cache_armv7s (16KB mappings, GCD QoS, IOKit OOL, SecTask,
#    libsystem_sandbox, 10 shifted IOSurface selectors, IOMFB VSync type=5)
echo "[1/6] Patching dyld_shared_cache_armv7s..."
python3 "$REPO/tools/patch_dyld_cache_16k.py" \
    "$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s"

# 1b. Location: map N69AP/N69uAP to kHardwareN41 in locationd, CoreLocation and CoreMotion (r10/r14,
#     live on the phone). Idempotent; re-signs locationd ad hoc when it changes.
echo "[1b/6] Patching locationd / CoreLocation / CoreMotion board IDs for N69..."
python3 "$REPO/tools/patch_locationd_n69.py" "$ROOTFS"

# 2. Patch /usr/lib/dyld for 4KB-on-16KB plugin segment mapping
echo "[2/6] Patching /usr/lib/dyld..."
python3 "$REPO/tools/patch_dyld_4k.py" "$ROOTFS/usr/lib/dyld"

# 3. Overlay native 32-bit armv7s Apple A9 GPU drivers & SE hardware firmware
#    (AGXMetalA9, AppleMetalGLRenderer, Metal, IOAccelerator, libmetal_timestamp,
#     GLEngine, N69.mtprops multitouch, C-43452 Wi-Fi firmware)
echo "[3/6] Installing native Apple A9 GPU & SE hardware drivers from deploy/se_hardware/..."
rsync -a "$REPO/deploy/se_hardware/" "$ROOTFS/"

# Ensure N69.mtprops publishes DisablePowerForUILock=true for iOS 6 MultitouchSupport sleep/wake LDO power-cycling.
MTPROPS="$ROOTFS/usr/share/firmware/multitouch/N69.mtprops"
if [ -f "$MTPROPS" ]; then
    python3 - "$MTPROPS" <<'PY'
import plistlib, sys
p = sys.argv[1]
with open(p, "rb") as f:
    d = plistlib.load(f)
for v in d.values():
    if isinstance(v, dict):
        v["DisablePowerForUILock"] = True
with open(p, "wb") as f:
    plistlib.dump(d, f, fmt=plistlib.FMT_XML)
PY
fi

# 3b. Hardware compositing (GPU M4, live on the phone since Dec 7): backboardd's QuartzCore renders through
# OpenGLE1 (iOS 10 GLEngine) -> AppleMetalGLRenderer -> Metal -> AGXMetalA9. libSkeuSECompat fixes the
echo "[3b/6] Enabling hardware compositing in backboardd..."
BBD="$ROOTFS/System/Library/LaunchDaemons/com.apple.backboardd.plist"
/usr/libexec/PlistBuddy -c "Delete :EnvironmentVariables" "$BBD" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Add :EnvironmentVariables dict" \
                        -c "Add :EnvironmentVariables:CA_NO_ACCEL string 0" \
                        -c "Add :EnvironmentVariables:CA_ENABLE_OGL string 1" \
                        -c "Add :EnvironmentVariables:CA_ENABLE_TILING string 0" \
                        -c "Add :EnvironmentVariables:CA_DISABLE_DETACHED string 1" \
                        -c "Add :EnvironmentVariables:CFLOG_FORCE_STDERR string 1" "$BBD"
# backboardd (touch/HID plugin) stderr for diagnosing touch loss
/usr/libexec/PlistBuddy -c "Delete :StandardErrorPath" -c "Delete :StandardOutPath" "$BBD" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Add :StandardErrorPath string /private/var/mobile/Library/Logs/backboardd.log" \
                        -c "Add :StandardOutPath string /private/var/mobile/Library/Logs/backboardd.log" "$BBD"
# r22: without CA_DISABLE_DETACHED, QuartzCore hands live CAEAGLLayer surfaces (Maps) to a
# display overlay that scans non-contiguous memory under the iomfb_pa patch => striped garbage.
# earlier builds of this script parked the overlay here; put it back if a re-run finds it parked
PARK="$ROOTFS/.skeuse_backup/gpu_overlay"
for rel in Extensions/AGXMetalA9.bundle Extensions/AppleMetalGLRenderer.bundle \
           Frameworks/Metal.framework PrivateFrameworks/GPUCompiler.framework; do
    if [ -e "$PARK/$rel" ] && [ ! -e "$ROOTFS/System/Library/$rel" ]; then
        mv "$PARK/$rel" "$ROOTFS/System/Library/$rel"
    fi
done

# 3b2. FairPlay (App Store purchases, iServices): com.apple.fairplayd.N41 is limited to iPhone5,1, so no
#      fairplayd runs on the SE. Allow it on iPhone8,4 (live since r14). Original kept in .skeuse_backup.
echo "[3b2/6] Allowing fairplayd.N41 to load on iPhone8,4..."
FPD="$ROOTFS/System/Library/LaunchDaemons/com.apple.fairplayd.N41.plist"
if ! /usr/libexec/PlistBuddy -c "Print :LimitLoadToHardware:machine" "$FPD" | grep -q 'iPhone8,4'; then
    mkdir -p "$ROOTFS/.skeuse_backup/r16"
    cp -p "$FPD" "$ROOTFS/.skeuse_backup/r16/"
    /usr/libexec/PlistBuddy -c "Add :LimitLoadToHardware:machine: string iPhone8,4" "$FPD"
    plutil -convert binary1 "$FPD"
fi
# FairPlay state dirs: lockdownd create_cesm_context and itunesstored kbsync need
# /var/mobile/Media/iTunes_Control/iTunes, fairplayd needs /var/mobile/Library/FairPlay (both mobile, 0755;
# the final ownership pass chowns /var/mobile to 501:501).
mkdir -p "$ROOTFS/private/var/mobile/Library/FairPlay" "$ROOTFS/private/var/mobile/Media/iTunes_Control/iTunes"
# Safari engine (skeuse_webd2) keeps its socket and cache here; launchd job runs as mobile.
mkdir -p "$ROOTFS/private/var/mobile/Library/Caches/skeuse_webd2"
chmod 0755 "$ROOTFS/private/var/mobile/Library/FairPlay" "$ROOTFS/private/var/mobile/Media/iTunes_Control" \
    "$ROOTFS/private/var/mobile/Media/iTunes_Control/iTunes"

# 3b3. Root CAs newer than iOS 6.1.4's trust store (iServices TLS): Apple Root CA G2/G3, DigiCert Global
# Root G2/G3, ISRG Root X1. deploy/rootcas/TrustStore.sqlite3 holds exactly these 5 rows, copied from
echo "[3b3/6] Adding the 5 newer root CAs to /var/Keychains/TrustStore.sqlite3..."
KC="$ROOTFS/private/var/Keychains"
mkdir -p "$KC"
if [ ! -f "$KC/TrustStore.sqlite3" ]; then
    install -m 600 "$REPO/deploy/rootcas/TrustStore.sqlite3" "$KC/TrustStore.sqlite3"
    [ "$(id -u)" = 0 ] && chown 64:0 "$KC/TrustStore.sqlite3"   # stock /var/Keychains is 64:0
fi

# 3b4. Maps (geod): Maps.app loads libSkeuSECompat via OpenGLES/QuartzCore, but geod links only
#      Foundation/GeoServices/Security, so inject it into geod's launchd plist (skeuse_maps.c redirects the
#      manifest to gspe21-ssl and signs tile requests). Original backed up; idempotent.
echo "[3b4/6] Enabling libSkeuSECompat in com.apple.geod.plist for Maps..."
GEOD_PLIST="$ROOTFS/System/Library/LaunchDaemons/com.apple.geod.plist"
if [ -f "$GEOD_PLIST" ]; then
    mkdir -p "$ROOTFS/.skeuse_backup/r20"
    [ -f "$ROOTFS/.skeuse_backup/r20/com.apple.geod.plist" ] || cp -p "$GEOD_PLIST" "$ROOTFS/.skeuse_backup/r20/"
    python3 - "$GEOD_PLIST" <<'PY'
import os, plistlib, sys
p = sys.argv[1]
mode = os.stat(p).st_mode & 0o777
with open(p, "rb") as f:
    d = plistlib.load(f)
env = d.setdefault("EnvironmentVariables", {})
if env.get("DYLD_INSERT_LIBRARIES") != "/usr/lib/libSkeuSECompat.dylib":
    env["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libSkeuSECompat.dylib"
    with open(p, "wb") as f:
        plistlib.dump(d, f, fmt=plistlib.FMT_BINARY)
    os.chmod(p, mode)
PY
fi

# 3b5. r20 drafts, built in r21, UNVERIFIED on a device. libSkeuSECompat now also carries skeuse_facetime
# (mediaserverd, imagent), libSkeuSE2FA (Preferences, Setup, itunesstored, imagent), libSkeuSESafari
echo "[3b5/6] Injecting libSkeuSECompat into mediaserverd/imagent/itunesstored and MobileSafari/Preferences/Setup..."
mkdir -p "$ROOTFS/.skeuse_backup/r21"
python3 - "$ROOTFS" <<'PY'
import os, plistlib, shutil, sys
root = sys.argv[1]; LIB = "/usr/lib/libSkeuSECompat.dylib"; bk = root + "/.skeuse_backup/r21"
def patch(path, key):
    if not os.path.exists(path):
        print("  skip (missing):", path); return
    b = os.path.join(bk, os.path.basename(os.path.dirname(path)) + "_" + os.path.basename(path))
    if not os.path.exists(b): shutil.copy2(path, b)
    mode = os.stat(path).st_mode & 0o777
    d = plistlib.load(open(path, "rb"))
    env = d.setdefault(key, {})
    if env.get("DYLD_INSERT_LIBRARIES") != LIB:
        env["DYLD_INSERT_LIBRARIES"] = LIB
        plistlib.dump(d, open(path, "wb"), fmt=plistlib.FMT_BINARY); os.chmod(path, mode)
    print("  injected:", path)
for n in ("mediaserverd", "imagent", "itunesstored"):
    patch(f"{root}/System/Library/LaunchDaemons/com.apple.{n}.plist", "EnvironmentVariables")
# installd starts before the global setenv, so it gets the library from its own job.
patch(f"{root}/System/Library/LaunchDaemons/com.apple.mobile.installd.plist", "EnvironmentVariables")
for a in ("MobileSafari", "Preferences", "Setup"):
    patch(f"{root}/Applications/{a}.app/Info.plist", "LSEnvironment")
PY
# 3b6. Activation: inject libSkeuSELockdownShim into lockdownd so it forces MobileGestalt
#      ShouldHactivate=true and self-activates via its own short-circuit (no forged record, no
#      binary patch; iPhone8,4 has no iOS 6 Apple activation record). lockdownd starts before the
#      global setenv, so it gets the library from its own job. See docs/commcenter10.md.
echo "[3b6/6] Injecting libSkeuSELockdownShim into com.apple.mobile.lockdown.plist for activation..."
python3 - "$ROOTFS" <<'PY'
import os, plistlib, shutil, sys
root = sys.argv[1]; LIB = "/usr/lib/libSkeuSELockdownShim.dylib"
p = f"{root}/System/Library/LaunchDaemons/com.apple.mobile.lockdown.plist"
if not os.path.exists(p):
    print("  skip (missing):", p)
else:
    bk = root + "/.skeuse_backup/r27"; os.makedirs(bk, exist_ok=True)
    b = os.path.join(bk, "com.apple.mobile.lockdown.plist")
    if not os.path.exists(b): shutil.copy2(p, b)
    mode = os.stat(p).st_mode & 0o777
    d = plistlib.load(open(p, "rb"))
    env = d.setdefault("EnvironmentVariables", {})
    if env.get("DYLD_INSERT_LIBRARIES") != LIB:
        env["DYLD_INSERT_LIBRARIES"] = LIB
        plistlib.dump(d, open(p, "wb"), fmt=plistlib.FMT_BINARY); os.chmod(p, mode)
    print("  injected:", p)
PY

# Weather.app: re-sign without container-required (see work/team/r25_weather.md).
if [ -f "$ROOTFS/Applications/Weather.app/Weather" ] && command -v codesign >/dev/null 2>&1; then
    codesign -f -s - --identifier com.apple.weather --entitlements "$REPO/deploy/weather_nocontainer.ent.plist" \
        "$ROOTFS/Applications/Weather.app/Weather" 2>&1 | grep -v "replacing existing signature" || true
    echo "  Weather.app re-signed without container-required"
fi
# arm64 daemons (iOS 10 userland under /usr/lib/dyld64): skeuse_bbd (cellular probe), skeuse_webd (Safari helper),
# skeuse_gsad (Apple ID helper; needs adid/akd that are NOT staged yet, so it is Disabled=true until they are).
OD="$REPO/tools/ondevice/out"
# r22: TLS helper roots (Mozilla-derived) + local name for the dead Yahoo YQL host so Weather's reachability check passes
# (the Weather/Stocks translators answer those requests on-device; nothing is sent to 127.0.0.1:443).
install -d "$ROOTFS/usr/share/skeuse"
install -m 644 "$REPO/deploy/skeuse_tlsd/cacert.pem" "$ROOTFS/usr/share/skeuse/cacert.pem"
grep -q "apple-mobile.query.yahooapis.com" "$ROOTFS/private/etc/hosts" 2>/dev/null || \
    printf '127.0.0.1\tapple-mobile.query.yahooapis.com\n' >> "$ROOTFS/private/etc/hosts"
for d in skeuse_bbd skeuse_webd skeuse_webd2 skeuse_gsad skeuse_tlsd; do
    [ -f "$OD/$d" ] && install -m 755 "$OD/$d" "$ROOTFS/usr/libexec/$d"
done
# r23: skeuse_webd2 runtime assets (ICU 57 data for WTF::TextBreakIterator + iOS 10 SFUI fonts for -apple-system)
if [ -f "$REPO/work/mnt_ios10/usr/share/icu/icudt57l.dat" ]; then
    install -m 644 "$REPO/work/mnt_ios10/usr/share/icu/icudt57l.dat" "$ROOTFS/usr/share/skeuse/icudt57l.dat"
fi
install -d "$ROOTFS/usr/share/skeuse/fonts"
for f in SFUIText.ttf SFUITextItalic.ttf SFUIDisplay.ttf; do
    [ -f "$REPO/work/mnt_ios10/System/Library/Fonts/CoreUI/$f" ] && \
        install -m 644 "$REPO/work/mnt_ios10/System/Library/Fonts/CoreUI/$f" "$ROOTFS/usr/share/skeuse/fonts/$f"
done
python3 - "$ROOTFS" <<'PY'
import plistlib, sys
root = sys.argv[1]
def w(label, prog, user, disabled=False, log=None):
    d = {"Label": label, "ProgramArguments": [prog], "RunAtLoad": True, "KeepAlive": True, "ThrottleInterval": 15}
    if user: d["UserName"] = user
    if disabled: d["Disabled"] = True
    if log: d["StandardErrorPath"] = log
    p = f"{root}/System/Library/LaunchDaemons/{label}.plist"
    plistlib.dump(d, open(p, "wb"), fmt=plistlib.FMT_XML)
w("com.skeuse.bbd", "/usr/libexec/skeuse_bbd", None, log="/private/var/tmp/skeuse_bbd.log")
w("com.skeuse.webd", "/usr/libexec/skeuse_webd", "mobile", disabled=True, log="/private/var/mobile/Library/Logs/skeuse_webd.log")
w("com.skeuse.webd2", "/usr/libexec/skeuse_webd2", "mobile", log="/private/var/mobile/Library/Logs/skeuse_webd2.log")
w("com.skeuse.tlsd", "/usr/libexec/skeuse_tlsd", "mobile", log="/private/var/mobile/Library/Logs/skeuse_tlsd.log")
w("com.skeuse.gsad", "/usr/libexec/skeuse_gsad", "mobile", disabled=True, log="/private/var/mobile/Library/Logs/skeuse_gsad.log")
PY

# r25: Weather.app is the only stock /Applications app with com.apple.private.security.container-required,
# which triggers EPERM under iOS 10.2.1 Sandbox.kext + iOS 6 userland (0x8badf00d / blank UI).
# Back up original and ad-hoc re-sign preserving all 5 other entitlements (same privilege as Safari/Maps/Stocks).
if [ -f "$ROOTFS/Applications/Weather.app/Weather" ]; then
    mkdir -p "$ROOTFS/.skeuse_backup/r25"
    [ -f "$ROOTFS/.skeuse_backup/r25/Weather" ] || \
        cp -p "$ROOTFS/Applications/Weather.app/Weather" "$ROOTFS/.skeuse_backup/r25/Weather"
    WEATHER_ENT="$(mktemp /tmp/skeuse_weather_ent.XXXXXX.plist)"
    cat > "$WEATHER_ENT" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>DataProtectionClass</key>
	<string>NSFileProtectionComplete</string>
	<key>com.apple.developer.ubiquity-kvstore-identifier</key>
	<string>com.apple.weather</string>
	<key>com.apple.locationd.effective_bundle</key>
	<true/>
	<key>com.apple.private.signing-identifier</key>
	<string>com.apple.weather</string>
	<key>com.apple.springboard.opensensitiveurl</key>
	<true/>
</dict>
</plist>
PLIST
    codesign -f -s - --identifier com.apple.weather --entitlements "$WEATHER_ENT" \
        "$ROOTFS/Applications/Weather.app/Weather" >/dev/null
    rm -f "$WEATHER_ENT"
fi

# r27: iOS 10.2.1 arm64 iMessage / Activation helpers (adid10 + mobileactivationd10, Disabled=true until SEP/BB ready)
if [ -d "$REPO/deploy/imessage" ]; then
    install -d -m 755 "$ROOTFS/private/var/mobile/Library/Caches/com.apple.adid" \
                      "$ROOTFS/private/var/mobile/Library/Caches/com.apple.mobileactivationd/Library" \
                      "$ROOTFS/private/var/mobile/Library/Caches/com.apple.mobileactivationd/systemgroup.com.apple.regulatory_images/Library"
    [ -f "$REPO/deploy/imessage/usr/lib/libSkeuSEAdidShim.dylib" ] && \
        install -m 755 "$REPO/deploy/imessage/usr/lib/libSkeuSEAdidShim.dylib" "$ROOTFS/usr/lib/"
    [ -f "$REPO/deploy/imessage/usr/lib/libSkeuSEMobileActivation10Shim.dylib" ] && \
        install -m 755 "$REPO/deploy/imessage/usr/lib/libSkeuSEMobileActivation10Shim.dylib" "$ROOTFS/usr/lib/"
    [ -f "$REPO/deploy/imessage/usr/libexec/skeuse_adid10" ] && \
        install -m 755 "$REPO/deploy/imessage/usr/libexec/skeuse_adid10" "$ROOTFS/usr/libexec/"
    [ -f "$REPO/deploy/imessage/usr/libexec/skeuse_mobileactivationd10" ] && \
        install -m 755 "$REPO/deploy/imessage/usr/libexec/skeuse_mobileactivationd10" "$ROOTFS/usr/libexec/"
    for lp in com.skeuse.adid10.plist com.skeuse.mobileactivationd10.plist; do
        [ -f "$REPO/deploy/imessage/System/Library/LaunchDaemons/$lp" ] && \
            install -m 644 "$REPO/deploy/imessage/System/Library/LaunchDaemons/$lp" "$ROOTFS/System/Library/LaunchDaemons/"
    done
fi

# 3c. TEMPORARILY DISABLED: ubd (iCloud documents / Ubiquity daemon). With no network route its
# CFURLConnectionSendSynchronousRequest never completes and iOS 6 CFNetwork's wait loop spins
echo "[3c/6] Parking com.apple.ubd (iCloud daemon) until networking/iCloud is brought up..."
DPARK="$ROOTFS/.skeuse_backup/disabled_daemons"
if [ -f "$ROOTFS/System/Library/LaunchDaemons/com.apple.ubd.plist" ]; then
    mkdir -p "$DPARK"
    mv -f "$ROOTFS/System/Library/LaunchDaemons/com.apple.ubd.plist" "$DPARK/"
fi

# 3d. CommCenter: every com.apple.CommCenter*.plist has a LimitLoadToHardware machine list and none
# names iPhone8,4, so launchd starts no CommCenter at all. CoreTelephony clients then get
echo "[3d/6] Allowing CommCenterLite (modem-less CommCenter) to load on iPhone8,4..."
CCL="$ROOTFS/System/Library/LaunchDaemons/com.apple.CommCenterLite.plist"
if ! /usr/libexec/PlistBuddy -c "Print :LimitLoadToHardware:machine" "$CCL" | grep -q 'iPhone8,4'; then
    mkdir -p "$ROOTFS/.skeuse_backup/round3"
    cp -p "$CCL" "$ROOTFS/.skeuse_backup/round3/"
    /usr/libexec/PlistBuddy -c "Add :LimitLoadToHardware:machine: string iPhone8,4" "$CCL"
    plutil -convert binary1 "$CCL"
fi

# 3e. USB: the n69 device tree's usb-device node asks for configuration-string "stdMuxPTPEthValIDA",
# which iOS 6's USBDeviceConfiguration.plist doesn't have. configd's USBDeviceConfiguration
echo "[3e/6] Adding stdMuxPTPEthValIDA USB configuration..."
USBC="$ROOTFS/System/Library/AppleUSBDevice/USBDeviceConfiguration.plist"
if ! /usr/libexec/PlistBuddy -c "Print :configurations:stdMuxPTPEthValIDA" "$USBC" 2>/dev/null | grep -q AppleUSBMux \
   || /usr/libexec/PlistBuddy -c "Print :configurations:stdMuxPTPEthValIDA" "$USBC" | grep -q PTP; then
    mkdir -p "$ROOTFS/.skeuse_backup/round4"
    [ -f "$ROOTFS/.skeuse_backup/round4/USBDeviceConfiguration.plist" ] || cp -p "$USBC" "$ROOTFS/.skeuse_backup/round4/"
    /usr/libexec/PlistBuddy -c "Delete :configurations:stdMuxPTPEthValIDA" "$USBC" 2>/dev/null || true
    /usr/libexec/PlistBuddy -c "Copy :configurations:standardMuxOnly :configurations:stdMuxPTPEthValIDA" "$USBC"
fi

# 3f. Park com.apple.itdbprep.server. After a language change SpringBoard relaunches and, only in
#     that case, blocks its main thread on a synchronous itdbprep request before it removes the
#     persistent snapshot (level +3000), so the screen stays black. With the job gone the lookup
#     fails at once. Media library post-processing isn't needed. Plist kept in disabled_daemons.
echo "[3f/6] Parking com.apple.itdbprep.server..."
if [ -f "$ROOTFS/System/Library/LaunchDaemons/com.apple.itdbprep.server.plist" ]; then
    mkdir -p "$ROOTFS/.skeuse_backup/disabled_daemons"
    mv -f "$ROOTFS/System/Library/LaunchDaemons/com.apple.itdbprep.server.plist" "$ROOTFS/.skeuse_backup/disabled_daemons/"
fi

# 3g. Bluetooth bring-up (Round 9): extract BCM43452A2 ("Hans") HCD firmware from iOS 10 BlueTool
#     into /etc/bluetool/ with n69ap/n69uap boot/init/deepsleep scripts, and keep BT daemons enabled.
echo "[3g/6] Installing BCM43452A2 Bluetooth firmware & scripts..."
BT_DIR="$ROOTFS/etc/bluetool"
mkdir -p "$BT_DIR"
IOS10_BT="$REPO/work/mnt_ios10/usr/sbin/BlueTool"
if [ -f "$IOS10_BT" ]; then
    python3 - "$IOS10_BT" "$BT_DIR" <<'PY'
import os, sys
src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
blobs = [
    ("BCM43452A2_14.3.103.304_Hans_OS_MUR_20161020.hcd", 0x26ec06, 61951),
    ("BCM43452A2_14.3.103.305_Hans_OS_TDK_20161020.hcd", 0x27de06, 62005),
    ("BCM43452A2_14.3.103.306_Hans_OS_USI_20161020.hcd", 0x28d03c, 62005),
]
for name, off, sz in blobs:
    chunk = data[off:off + sz]
    assert chunk[-7:] == b"\x4e\xfc\x04\xff\xff\xff\xff", f"{name} missing LAUNCH_RAM tail"
    out = os.path.join(dst, name)
    open(out, "wb").write(chunk)
    os.chmod(out, 0o644)
PY
    cat > "$BT_DIR/62374b79ab4ea32a2153b8702c4d05e76efe643e.boot.script" <<'EOF'
device -D
wake on
power off
msleep 100
power on
msleep 100
hci reset
bcm -B
msleep 200
bcm -w /etc/bluetool/BCM43452A2_14.3.103.304_Hans_OS_MUR_20161020.hcd
msleep 200
device -s 115200
msleep 200
bcm -B
msleep 200
hci reset
bcm -A
bcm -N
bcm -s 0x01,0x00,0x00,0x01,0x01,0x00,0x01,0x00,0x00,0x00,0x00,0x01
msleep 200
quit
EOF
    printf 'quit\n' > "$BT_DIR/62374b79ab4ea32a2153b8702c4d05e76efe643e.init.script"
    cat > "$BT_DIR/62374b79ab4ea32a2153b8702c4d05e76efe643e.deepsleep.script" <<'EOF'
device -D -S
wake on
hci reset
bcm -s 0x01,0x00,0x00,0x01,0x01,0x00,0x01,0x00,0x00,0x00,0x00,0x01
wake off
quit
EOF
    chmod 0644 "$BT_DIR"/*.script
    for st in boot init deepsleep; do
        ln -sf "62374b79ab4ea32a2153b8702c4d05e76efe643e.${st}.script" "$BT_DIR/bd44635a8f05ab73f759d0531caff9e88fbcbff4.${st}.script"
    done
    # Ensure the 4 Bluetooth LaunchDaemons are unparked if previously moved
    for p in com.apple.BTServer.plist com.apple.BTServer.avrcp.plist com.apple.BTServer.map.plist com.apple.BlueTool.plist; do
        if [ -f "$ROOTFS/.skeuse_backup/disabled_daemons/$p" ] && [ ! -f "$ROOTFS/System/Library/LaunchDaemons/$p" ]; then
            mv -f "$ROOTFS/.skeuse_backup/disabled_daemons/$p" "$ROOTFS/System/Library/LaunchDaemons/$p"
        fi
    done
fi

# 3g2. AirPods: libSkeuSEBTFix (A2DP timestamp clock + hands-free AT line end) goes into BTServer only.
#      Without it AirPods go silent after a pause or song change and drop the hands-free channel.
BT_PLIST="$ROOTFS/System/Library/LaunchDaemons/com.apple.BTServer.plist"
if [ -f "$BT_PLIST" ] && [ -f "$REPO/deploy/se_hardware/usr/lib/libSkeuSEBTFix.dylib" ]; then
    python3 - "$BT_PLIST" <<'PY'
import os, plistlib, sys
p = sys.argv[1]; mode = os.stat(p).st_mode & 0o777
d = plistlib.load(open(p, "rb"))
env = d.setdefault("EnvironmentVariables", {})
if env.get("DYLD_INSERT_LIBRARIES") != "/usr/lib/libSkeuSEBTFix.dylib":
    env["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libSkeuSEBTFix.dylib"
    plistlib.dump(d, open(p, "wb"), fmt=plistlib.FMT_BINARY); os.chmod(p, mode)
PY
fi

# 3h. Disable CaptiveNetworkSupport configd plugin (Round 9): otherwise it pins
#     State:/Network/Interface/en0/__SERVICE__ PrimaryRank=Never and blocks Global IPv4/DNS.
echo "[3h/6] Disabling CaptiveNetworkSupport configd plugin..."
CN_PLIST="$ROOTFS/System/Library/SystemConfiguration/CaptiveNetworkSupport.bundle/Info.plist"
if [ -f "$CN_PLIST" ]; then
    plutil -replace Enabled -bool false "$CN_PLIST"
fi

# 3i. Audio & Mic (Round 7 + Round 10): install VirtualAudio.r10 (speaker/headphone volume + mic
#     recording on AppleCS42L71Audio, skipping missing N41 Audience DSP 'mdds'/'ap2d').
echo "[3i/6] Installing VirtualAudio.r10 (speaker volume + mic)..."
VA_SRC="$REPO/work/flash_audio_r10/VirtualAudio.r10"
VA_DST="$ROOTFS/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio"
if [ -f "$VA_SRC" ] && [ -d "$(dirname "$VA_DST")" ]; then
    cp -f "$VA_SRC" "$VA_DST"
    chmod 0755 "$VA_DST"
fi

# 3j. AOP / M9 Motion Sensors (Round 10 — VERIFIED LIVE!): extract aopfw.bundle and install
#     skeuse_aoploader + com.skeuse.aoploader.plist so Accelerometer (rotation), Gyroscope, and Compass boot.
echo "[3j/6] Installing AOP/M9 firmware & skeuse_aoploader..."
IPSW="$REPO/ipsw/iPhoneSE_10.2.1_14D27_Restore.ipsw"
if [ -f "$IPSW" ]; then
    mkdir -p "$ROOTFS/usr/standalone/firmware"
    unzip -p "$IPSW" Firmware/aopfw.im4p | tail -c +26 > "$ROOTFS/usr/standalone/firmware/aopfw.bundle"
    chmod 0644 "$ROOTFS/usr/standalone/firmware/aopfw.bundle"
fi
AOPL="$REPO/tools/ondevice/out/skeuse_aoploader"    # built by tools/ondevice/build.sh; staging copy as fallback
[ -f "$AOPL" ] || AOPL="$REPO/work/se_staging_rootfs/usr/sbin/skeuse_aoploader"
if [ -f "$AOPL" ] && ! [ "$AOPL" -ef "$ROOTFS/usr/sbin/skeuse_aoploader" ]; then
    cp -f "$AOPL" "$ROOTFS/usr/sbin/skeuse_aoploader"
    chmod 0755 "$ROOTFS/usr/sbin/skeuse_aoploader"
fi
if [ -f "$REPO/work/se_staging_rootfs/System/Library/LaunchDaemons/com.skeuse.aoploader.plist" ] && \
   ! [ "$REPO/work/se_staging_rootfs/System/Library/LaunchDaemons/com.skeuse.aoploader.plist" -ef "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.aoploader.plist" ]; then
    cp -f "$REPO/work/se_staging_rootfs/System/Library/LaunchDaemons/com.skeuse.aoploader.plist" "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.aoploader.plist"
    chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.aoploader.plist"
fi

# 3j1. Touch after a backboardd restart: the multitouch controller is already powered when the new backboardd
#      starts, so MultitouchHID never sees "device bootloaded" and touch can stay half-initialised until the next
#      lock (same after a SpringBoard-only restart). skeuse_mtwatch power-cycles the controller once, ~3 s after
#      backboardd's or SpringBoard's pid changes.
MTW="$REPO/tools/ondevice/out/skeuse_mtwatch"
if [ -f "$MTW" ]; then
    install -m 0755 "$MTW" "$ROOTFS/usr/libexec/skeuse_mtwatch"
    cat << 'PLIST' > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtwatch.plist"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>com.skeuse.mtwatch</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/skeuse_mtwatch</string>
	</array>
	<key>EnvironmentVariables</key>
	<dict>
		<key>DYLD_INSERT_LIBRARIES</key>
		<string></string>
	</dict>
	<key>RunAtLoad</key>
	<true/>
	<key>KeepAlive</key>
	<true/>
	<key>ThrottleInterval</key>
	<integer>30</integer>
	<key>StandardOutPath</key>
	<string>/var/log/skeuse_mtwatch.log</string>
	<key>StandardErrorPath</key>
	<string>/var/log/skeuse_mtwatch.log</string>
</dict>
</plist>
PLIST
    chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtwatch.plist"
fi

# 3j2. Live 10.2.1 SEP loader (loads /usr/standalone/firmware/sep-firmware.img4 into AppleSEPManager
#      and initializes /private/var/keybags/systembag.kb in AppleKeyStore). Without it every AppleKeyStore
#      call (securityd, keybagd) blocks, lockdownd waits on securityd, backboardd on lockdownd: no UI.
SEPL="$REPO/tools/ondevice/out/skeuse_seploader"
if [ -f "$SEPL" ]; then
    echo "[3j2/6] Installing skeuse_seploader & com.skeuse.seploader.plist..."
    install -m 0755 "$SEPL" "$ROOTFS/usr/libexec/skeuse_seploader"
    cat << 'PLIST' > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.seploader.plist"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>com.skeuse.seploader</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/skeuse_seploader</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/var/log/skeuse_seploader.log</string>
	<key>StandardErrorPath</key>
	<string>/var/log/skeuse_seploader.log</string>
</dict>
</plist>
PLIST
    chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.seploader.plist"
    # keybagd reboots the phone if systembag.kb is missing or unreadable, so skeuse_seploader starts it
    # (launchctl load) after the SEP is up and MKBKeyBagCreateSystem has made the bag.
    KB="$ROOTFS/System/Library/LaunchDaemons/com.apple.mobile.keybagd.plist"
    install -d "$ROOTFS/System/Library/SkeuSELaunchDaemons"
    [ -f "$KB" ] && mv "$KB" "$ROOTFS/System/Library/SkeuSELaunchDaemons/"
fi

# 3j3. Mav10 Qualcomm MDM9625M Sahara baseband loader + QMI DMS/UIM info exporter.
SAHARA_BIN="$REPO/tools/ondevice/out/skeuse_sahara"
if [ -f "$SAHARA_BIN" ]; then
    echo "[3j3/6] Installing skeuse_sahara & com.skeuse.sahara.plist..."
    install -m 0755 "$SAHARA_BIN" "$ROOTFS/usr/libexec/skeuse_sahara"
    cat << 'PLIST' > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.sahara.plist"
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>com.skeuse.sahara</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/skeuse_sahara</string>
		<string>--boot</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/var/log/skeuse_sahara.log</string>
	<key>StandardErrorPath</key>
	<string>/var/log/skeuse_sahara.log</string>
</dict>
</plist>
PLIST
    chmod 0644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.sahara.plist"
fi
if [ -f "$REPO/deploy/imessage/etc/ssl/apple_root_ca.der" ]; then
    mkdir -p "$ROOTFS/etc/ssl"
    install -m 0644 "$REPO/deploy/imessage/etc/ssl/apple_root_ca.der" "$ROOTFS/etc/ssl/apple_root_ca.der"
fi
if [ -f "$REPO/deploy/imessage/usr/libexec/skeuse_akd10" ] && [ -f "$REPO/deploy/imessage/usr/lib/libSkeuSEAkd10Shim.dylib" ]; then
    install -m 0755 "$REPO/deploy/imessage/usr/libexec/skeuse_akd10" "$ROOTFS/usr/libexec/skeuse_akd10"
    install -m 0755 "$REPO/deploy/imessage/usr/lib/libSkeuSEAkd10Shim.dylib" "$ROOTFS/usr/lib/libSkeuSEAkd10Shim.dylib"
fi

# 3k. Camera Milestone 2 (Round 10): extract Poseidon H8 ISP firmware (adc-poseidon.bin) and all
#     8 N69 sensor setfiles (5x IMX247 rear + 3x OV9762 front) from iOS 10 rootfs into
#     /System/Library/MediaCapture/H6ISP/ so H6ISP.mediacapture works on every n69ap/n69uap.
echo "[3k/6] Extracting H6ISP Poseidon firmware & N69 camera setfiles..."
H6_DIR="$ROOTFS/System/Library/MediaCapture/H6ISP"
mkdir -p "$H6_DIR"
IOS10_ISP_FW="$REPO/work/mnt_ios10/System/Library/PrivateFrameworks/H6ISPServices.framework/adc-poseidon.bin.gz"
IOS10_H6ISP="$REPO/work/mnt_ios10/System/Library/MediaCapture/H6ISP.mediacapture"
if [ -f "$IOS10_ISP_FW" ]; then
    gunzip -c "$IOS10_ISP_FW" > "$H6_DIR/adc-poseidon.bin"
    chmod 0644 "$H6_DIR/adc-poseidon.bin"
fi
if [ -f "$IOS10_H6ISP" ]; then
    python3 - "$IOS10_H6ISP" "$H6_DIR" <<'PY'
import os, sys
src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
setfiles = [
    ("IMX247_setfile_9613_03XX.bin", 0x0b3000, 0x3fa8, b"\x96\x13"),
    ("IMX247_setfile_9611_03XX.bin", 0x0ae000, 0x4050, b"\x96\x11"),
    ("IMX247_setfile_9612_01XX.bin", 0x0c1000, 0x9e24, b"\x96\x12"),
    ("IMX247_setfile_9613_01XX.bin", 0x0cb000, 0x9db4, b"\x96\x13"),
    ("IMX247_setfile_9611_01XX.bin", 0x0b7000, 0x9f3c, b"\x96\x11"),
    ("OV9762_setfile_7152_01XX.bin", 0x0fa000, 0xa7f4, b"\x71\x52"),
    ("OV9762_setfile_7153_01XX.bin", 0x105000, 0xa7f4, b"\x71\x53"),
    ("OV9762_setfile_7151_01XX.bin", 0x0ef000, 0xa7f4, b"\x71\x51"),
]
for name, off, sz, magic in setfiles:
    chunk = data[off:off + sz]
    assert len(chunk) == sz and chunk[:2] == magic, f"{name} header/size mismatch"
    out = os.path.join(dst, name)
    open(out, "wb").write(chunk)
    os.chmod(out, 0o644)
PY
fi

# 4. Install iPhone SE MobileGestalt & MediaToolbox capabilities (640x1136 from N41AP)
#    plus the same aliases for the iPhone 6s (N71AP / N71mAP / iPhone8,1, experimental: its hardware files come
#    from tools/port_rootfs_6s.py, run with the 6s's own iOS 10.2.1)
echo "[4/6] Installing iPhone SE (N69uAP / N69AP / iPhone8,4) and iPhone 6s (N71AP / N71mAP / iPhone8,1) capabilities..."
SB_APP="$ROOTFS/System/Library/CoreServices/SpringBoard.app"
for name in N69uAP.plist N69AP.plist N69uDEV.plist N69DEV.plist iPhone8,4.plist iPhone.plist \
            N71AP.plist N71mAP.plist N71DEV.plist N71mDEV.plist iPhone8,1.plist; do
    cp -f "$SB_APP/N41AP.plist" "$SB_APP/$name"
    chmod 0644 "$SB_APP/$name"
done
MT_FW="$ROOTFS/System/Library/Frameworks/MediaToolbox.framework"
if [ -d "$MT_FW/N41" ]; then
    rm -rf "$MT_FW/N69"
    mkdir -p "$MT_FW/N69"
    cp -R "$MT_FW/N41/"* "$MT_FW/N69/"
    for name in N69u N66 N71 N71m; do
        ln -sfn N69 "$MT_FW/$name"
    done
    # Disable HDR.videoprocessor and H4ISP Gyro/EIS video stabilization in N69 AVCaptureSession.plist
    # (SupportedStabilizationMethod=2 causes AVCaptureMovieFileOutput on 960x540/720p/1080p to fail
    # with OSStatus -12780 before StreamStart -> Video mode iris stuck closed).
    python3 - "$MT_FW/N69/AVCaptureSession.plist" <<'PY'
import os, plistlib, sys
p = sys.argv[1]
if os.path.isfile(p):
    d = plistlib.load(open(p, "rb"))
    def strip_hdr_and_eis(obj):
        if isinstance(obj, dict):
            for k in list(obj.keys()):
                if k in ("HDR", "hdrSupported", "stabilizationSupported"):
                    obj[k] = False
                elif k == "SupportedStabilizationMethod":
                    del obj[k]
                else:
                    strip_hdr_and_eis(obj[k])
        elif isinstance(obj, list):
            for item in obj:
                strip_hdr_and_eis(item)
    strip_hdr_and_eis(d)
    with open(p, "wb") as f:
        plistlib.dump(d, f, fmt=plistlib.FMT_BINARY)
PY
fi
AUDIO_TUNINGS="$ROOTFS/Library/Audio/Tunings"
if [ -d "$AUDIO_TUNINGS/N41" ]; then
    rm -rf "$AUDIO_TUNINGS/N69"
    mkdir -p "$AUDIO_TUNINGS/N69"
    cp -R "$AUDIO_TUNINGS/N41/"* "$AUDIO_TUNINGS/N69/"
    ln -sfn N69 "$AUDIO_TUNINGS/N69u"
    ln -sfn N69 "$AUDIO_TUNINGS/N71"
    ln -sfn N69 "$AUDIO_TUNINGS/N71m"
    # Boost AUNBandEQ GlobalGain (+9.0 dB pre-limiter) in N69 mic austrips so lower-sensitivity
    # iPhone SE MEMS mics reach iOS 10's -18 dBFS speech target alongside VirtualAudio +32 dB PGA.
    python3 - "$AUDIO_TUNINGS/N69/VAD" <<'PY'
import os, plistlib, struct, sys
vad_dir = sys.argv[1]
for name in ("N41_bottom_mic_general.austrip", "N41_front_mic_general.austrip",
             "N41_back_mic_general.austrip", "N41_bottom_mic_measurement.austrip"):
    p = os.path.join(vad_dir, name)
    if not os.path.isfile(p):
        continue
    d = plistlib.load(open(p, "rb"))
    for s in d.get("strips", []):
        for e in s.get("effects", []):
            if e.get("unit", {}).get("subtype") == 1851942257:  # 'nbeq' (AUNBandEQ)
                ap = e.get("aupreset", {})
                raw = bytearray(ap["data"])
                _, _, nparams = struct.unpack_from(">III", raw, 0)
                for k in range(nparams):
                    off = 12 + k * 8
                    pid, _ = struct.unpack_from(">If", raw, off)
                    if pid == 0:
                        struct.pack_into(">f", raw, off + 4, 9.0)
                        ap["data"] = bytes(raw)
                        break
    with open(p, "wb") as f:
        plistlib.dump(d, f, fmt=plistlib.FMT_XML)
PY
fi

# 5. Disable /usr/libexec/cc_fips_test (corecrypto FIPS POST already runs in the iOS 10.2.1 kernel).
#    iOS 6 launchctl stat()s this path and skips the FIPS step if it is missing. Do NOT replace it
#    with a shell script: iOS 6 has no /bin/sh, the exec fails, and launchctl calls reboot(RB_HALT).
echo "[5/6] Disabling /usr/libexec/cc_fips_test and parking broken P3 daemons (nfsconf, lskdrl)..."
if [ -f "$ROOTFS/usr/libexec/cc_fips_test" ] && [ ! -f "$ROOTFS/usr/libexec/cc_fips_test.orig" ]; then
    mv "$ROOTFS/usr/libexec/cc_fips_test" "$ROOTFS/usr/libexec/cc_fips_test.orig"
fi
rm -f "$ROOTFS/usr/libexec/cc_fips_test"
for p in com.apple.nfsconf.plist com.apple.lskdrl.plist; do
    if [ -f "$ROOTFS/System/Library/LaunchDaemons/$p" ]; then
        mkdir -p "$ROOTFS/.skeuse_backup/disabled_daemons"
        mv -f "$ROOTFS/System/Library/LaunchDaemons/$p" "$ROOTFS/.skeuse_backup/disabled_daemons/"
    fi
done

# 5b. SpringBoard & SetupAssistant (purplebuddy) defaults + clean Preferences overlay.
#     Power/Home lock & wake and Mail sandbox are fixed, so drop stale auto-lock/no-lock/Mail overrides.
echo "[5b] Configuring SpringBoard, SetupAssistant (purplebuddy), and Preferences..."
SBP="$ROOTFS/private/var/mobile/Library/Preferences/com.apple.springboard.plist"
mkdir -p "$(dirname "$SBP")"
for key in SBAutoLockTime SBAutoDimTime SBDontLockEver SBDisableAutoDim SBDontDimOrLockOnAC SBDisableIdleSleep SBDontLockAfterCrash SBDisableMailAutoLaunch; do
    /usr/libexec/PlistBuddy -c "Delete :$key" "$SBP" 2>/dev/null || true
done
PBP="$ROOTFS/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist"
/usr/libexec/PlistBuddy -c "Delete :SetupVersion" "$PBP" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Add :SetupVersion integer 3" "$PBP"
# Setup.app must run and attempt activation itself, so the setup-done flags stay false.
for key in SetupDone SetupFinishedAllSteps AssistantPresented; do
    /usr/libexec/PlistBuddy -c "Set :$key false" "$PBP" 2>/dev/null \
        || /usr/libexec/PlistBuddy -c "Add :$key bool false" "$PBP"
done
chmod 0644 "$PBP"
ADDLANG="$ROOTFS/System/Library/PrivateFrameworks/Preferences.framework/AdditionalLanguages.plist"
if [ -d "$(dirname "$ADDLANG")" ] && [ ! -f "$ADDLANG" ]; then
    cat > "$ADDLANG" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>AdditionalLanguages</key>
	<array/>
</dict>
</plist>
EOF
    chmod 0644 "$ADDLANG"
fi

# 5b1. Compass background: the bundle ships only Background-568h@2x.png (640x1136, the 4" asset).
#      UIKit appends -568h only on 568pt screens, so the 6s (667pt, N71) finds no match and the
#      background renders white. Add a plain Background@2x.png (a copy of the 568h asset); the SE
#      (568h) still prefers its -568h variant, so this is a no-op there and a fix on the 6s.
COMPASS="$ROOTFS/Applications/Compass.app"
if [ -f "$COMPASS/Background-568h@2x.png" ] && [ ! -f "$COMPASS/Background@2x.png" ]; then
    echo "[5b1] Adding Compass Background@2x.png (6s white-background fix)..."
    cp -p "$COMPASS/Background-568h@2x.png" "$COMPASS/Background@2x.png"
    chmod 0644 "$COMPASS/Background@2x.png"
fi

# 5b2. lockdownd: keep stock should_hactivate (0x1aeae = 02 46). The old 01 22 hacktivation bypass
#      made Setup.app report "Activated" without activating; Setup.app now attempts activation itself.
LD="$ROOTFS/usr/libexec/lockdownd"
if [ "$(xxd -p -s 0x1aeae -l 2 "$LD")" = "0122" ]; then
    printf '\x02\x46' | dd of="$LD" bs=1 seek=$((0x1aeae)) conv=notrunc 2>/dev/null
fi
[ "$(xxd -p -s 0x1aeae -l 2 "$LD")" = "0246" ] || { echo "lockdownd 0x1aeae is not stock"; exit 1; }
# 5b3. iOS 10 CommCenter (commcenter10.md) only answers clients holding its fine-grained entitlements;
#      iOS 6 lockdownd has none. Same set iOS 10.2.1 lockdownd carries.
ldid -S"$REPO/tools/ondevice/lockdownd.ent.plist" "$LD"

# 5b4. Stage iOS 10 CommCenter for opt-in activation after Setup. Its ABM boots the
#      Mav10 itself, so skeuse_bbd/skeuse_sahara are parked. Same-named carrier bundles are replaced whole.
if [ -x "$CC10/usr/libexec/skeuse_commcenter10" ]; then
    echo "[5b4] Installing iOS 10 CommCenter..."
    CB="System/Library/Carrier Bundles/iPhone"
    (cd "$CC10/$CB" && ls -d *.bundle) | while read -r b; do rm -rf "$ROOTFS/$CB/$b"; done
    (cd "$CC10" && COPYFILE_DISABLE=1 tar --no-xattrs -cf - usr System) | (cd "$ROOTFS" && tar -xf -)
    install -d "$ROOTFS/usr/share/skeuse"
    install -m 644 "$REPO/work/mnt_ios10/System/Library/CoreServices/SystemVersion.plist" "$ROOTFS/usr/share/skeuse/SystemVersion10.plist"
    mkdir -p "$DPARK"
    if [ "$CELLULAR" = 1 ]; then
        # Keep Lite through Setup. Only native securityd should open the iOS 6 keychain.
        park=com.skeuse.securityd10
        # CommCenter10 rejects the iOS 6 clients without their required grants.
        python3 -I "$REPO/tools/ondevice/commcenter/authorize_clients.py" "$ROOTFS"
        mv "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.commcenter10.plist" "$DPARK/"
    else
        park=com.apple.CommCenterLite
    fi
    for d in "$park" com.skeuse.bbd com.skeuse.sahara; do
        [ -f "$ROOTFS/System/Library/LaunchDaemons/$d.plist" ] && mv -f "$ROOTFS/System/Library/LaunchDaemons/$d.plist" "$DPARK/"
    done
fi

# 5b9. SkeuseAVWriterFix (tools/avwriterfix, build with `make -C tools/avwriterfix THEOS=...`): retries
#      AVAssetWriterInput setup without the compression properties our H.264 encoder rejects. Skipped if not built.
AVW="$REPO/tools/avwriterfix/.theos/obj/debug/SkeuseAVWriterFix.dylib"
if [ -f "$AVW" ]; then
    echo "[5b9] SkeuseAVWriterFix..."
    install -d "$ROOTFS/Library/MobileSubstrate/DynamicLibraries"
    install -m 755 "$AVW" "$ROOTFS/Library/MobileSubstrate/DynamicLibraries/SkeuseAVWriterFix.dylib"
    install -m 644 "$REPO/tools/avwriterfix/SkeuseAVWriterFix.plist" "$ROOTFS/Library/MobileSubstrate/DynamicLibraries/SkeuseAVWriterFix.plist"
fi

# 5c. Round 6 (Dec 6 overnight): standalone binary patches + on-device USB fixer.
# - VirtualAudio patch: DISABLED (made mediaserverd hang -> SpringBoard respring loop on the phone;
echo "[5c] Round 6: skeuse_usbprobe + skeuse_wifiloader..."
python3 "$REPO/tools/patch_standalone_r6.py" "$ROOTFS"
CELLULAR="$CELLULAR" "$REPO/tools/ondevice/build.sh" >/dev/null
if [ -x "$CC10/usr/libexec/skeuse_commcenter10" ]; then
    install -m 755 "$REPO/tools/ondevice/out/skeuse_xpc6launch" "$ROOTFS/usr/libexec/skeuse_xpc6launch"
fi
if [ "$CELLULAR" = 1 ]; then
    # Only the explicit activation step places the startup job in LaunchDaemons.
    install -m 644 "$REPO/tools/ondevice/commcenter/service.plist" "$ROOTFS/usr/libexec/skeuse_cc_service.plist"
    install -m 755 "$REPO/tools/ondevice/out/skeuse_xpc6launch" "$ROOTFS/usr/libexec/skeuse_cc_launch"
    install -m 755 "$REPO/tools/ondevice/out/skeuse_ccwait" "$ROOTFS/usr/libexec/skeuse_ccwait"
    install -m 755 "$REPO/tools/ondevice/out/commcenter/skeuse_data" "$ROOTFS/usr/libexec/skeuse_data"
    install -m 644 "$REPO/tools/ondevice/commcenter/com.skeuse.data.plist" "$ROOTFS/usr/libexec/com.skeuse.data.plist"
    install -m 755 "$REPO/tools/ondevice/commcenter/skeuse-cellular" "$ROOTFS/usr/libexec/skeuse-cellular"
    extensions="$ROOTFS/usr/share/skeuse/cellular"
    install -d "$extensions"
    for ext in SkeuseCTShared SkeuseCTSignal SkeuseCTSMS; do
        install -m 755 "$REPO/tools/ondevice/out/commcenter/$ext.dylib" "$extensions/"
        install -m 644 "$REPO/tools/ondevice/out/commcenter/$ext.plist" "$extensions/"
    done
    install -m 755 "$REPO/tools/ondevice/skeuse_ccstart.sh" "$ROOTFS/usr/libexec/skeuse_ccstart.sh"
    install -m 644 "$REPO/tools/ondevice/skeuse_ccstart.plist" "$ROOTFS/usr/libexec/skeuse_ccstart.plist"
fi
# 5c2. Touch ID (iOS 10.2.1 biometrickitd on the live SEP + iOS 6 Lock screen / Settings integration and the
#      Skeuse software passcode). Built by tools/touchid/build_touchid.sh; skipped when it hasn't been run.
TID="$REPO/tools/touchid/out"
if [ -f "$TID/skeuse_biometrickitd10" ] && [ -f "$TID/skeuse_touchidd" ]; then
    echo "[5c2] Touch ID: biometrickitd10 + skeuse_touchidd + iOS 6 tweaks..."
    install -m 755 "$REPO/tools/ondevice/out/skeuse_xpc6launch" "$ROOTFS/usr/libexec/skeuse_xpc6launch"
    install -m 755 "$TID/skeuse_biometrickitd10" "$ROOTFS/usr/libexec/skeuse_biometrickitd10"
    install -m 755 "$TID/skeuse_touchidd" "$ROOTFS/usr/libexec/skeuse_touchidd"
    install -m 755 "$TID/tidctl" "$ROOTFS/usr/bin/tidctl"
    K="$ROOTFS/System/Library/Extensions/AppleBiometricSensor.kext/PlugIns"
    install -d "$K" "$ROOTFS/private/var/skeuse/biometrickitd10"
    rm -rf "$K/AppleMesaLib.plugin"; cp -R "$TID/AppleMesaLib.plugin" "$K/"
    install -m 644 "$REPO/tools/touchid/daemon/com.skeuse.biometrickitd10.plist" "$ROOTFS/System/Library/LaunchDaemons/"
    install -m 644 "$REPO/tools/touchid/daemon/com.skeuse.touchidd.plist" "$ROOTFS/System/Library/LaunchDaemons/"
    install -d "$ROOTFS/usr/share/skeuse"
    [ -f "$TID/touchid_ridges.txt" ] && install -m 644 "$TID/touchid_ridges.txt" "$ROOTFS/usr/share/skeuse/touchid_ridges.txt"
    if [ -f "$TID/SkeuseTouchIDSB.dylib" ]; then
        SUB="$ROOTFS/Library/MobileSubstrate/DynamicLibraries"; install -d "$SUB"
        for t in SkeuseTouchIDSB SkeuseTouchIDPasscode; do
            install -m 755 "$TID/$t.dylib" "$SUB/$t.dylib"; install -m 644 "$TID/$t.plist" "$SUB/$t.plist"
        done
    fi
fi
install -m 755 "$REPO/tools/ondevice/out/skeuse_usbprobe" "$ROOTFS/usr/libexec/skeuse_usbprobe"
install -m 644 "$REPO/tools/ondevice/com.skeuse.usbprobe.plist" "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.usbprobe.plist"
#   - skeuse_wifiloader: V3 AppleBCMWLANUserClient firmware loader (iOS 6's wifiFirmwareLoader speaks
#     the old ABI and exits 1). The iOS 6 binary stays; only the LaunchDaemon's program changes.
install -m 755 "$REPO/tools/ondevice/out/skeuse_wifiloader" "$ROOTFS/usr/libexec/skeuse_wifiloader"
WFL="$ROOTFS/System/Library/LaunchDaemons/com.apple.wifiFirmwareLoader.plist"
/usr/libexec/PlistBuddy -c "Set :ProgramArguments:0 /usr/libexec/skeuse_wifiloader" "$WFL"
#   - H6ISP.mediacapture: 32-bit armv7s MediaCapture plugin bridging Celestial -> AppleH6CamIn
mkdir -p "$ROOTFS/System/Library/MediaCapture"
install -m 755 "$REPO/tools/ondevice/out/H6ISP.mediacapture" "$ROOTFS/System/Library/MediaCapture/H6ISP.mediacapture"
#   - H264H2.videoencoder: 32-bit armv7s VideoToolbox H.264 Baseline encoder plugin for video recording
mkdir -p "$ROOTFS/System/Library/VideoEncoders"
install -m 755 "$REPO/tools/ondevice/out/H264H2.videoencoder" "$ROOTFS/System/Library/VideoEncoders/H264H2.videoencoder"

#   - GPU stack (staged when built; step 3b turns hardware compositing on). Historical note: it used to stay parked & CA_NO_ACCEL=1
#     remains enabled until Stage B hardware Metal passes on an arm64ul-patched kernel):
HW="$REPO/deploy/se_hardware"
OD="$REPO/tools/ondevice/out"
I10="$REPO/work/mnt_ios10"
if [ -f "$HW/usr/lib/libSkeuSECompat.dylib" ] && [ -f "$HW/System/Library/Frameworks/Metal.framework/Metal" ]; then
    echo "    Staging GPU Milestone 2 binaries (Metal/AGXMetalA9/IOAccelerat10/skeuse_mtlcd)..."
    install -m 755 "$HW/usr/lib/libSkeuSECompat.dylib" "$ROOTFS/usr/lib/libSkeuSECompat.dylib"
    mkdir -p "$ROOTFS/System/Library/Frameworks/Metal.framework" \
             "$ROOTFS/System/Library/Extensions/AGXMetalA9.bundle" \
             "$ROOTFS/System/Library/PrivateFrameworks/IOAccelerat10.framework" \
             "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework"
    install -m 755 "$HW/System/Library/Frameworks/Metal.framework/Metal" "$ROOTFS/System/Library/Frameworks/Metal.framework/Metal"
    [ -f "$HW/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9" ] && \
        install -m 755 "$HW/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9" "$ROOTFS/System/Library/Extensions/AGXMetalA9.bundle/AGXMetalA9"
    [ -f "$HW/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10" ] && \
        install -m 755 "$HW/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10" "$ROOTFS/System/Library/PrivateFrameworks/IOAccelerat10.framework/IOAccelerat10"
    [ -f "$HW/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib" ] && \
        install -m 755 "$HW/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib" "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework/libmetal_timestamp.dylib"
    if [ -d "$I10/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions" ]; then
        rm -rf "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions"
        cp -a "$I10/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions" "$ROOTFS/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions"
    fi
    # GPU Milestone 3 (VA-compacted OpenGL ES 2.0 -> AppleMetalGLRenderer -> Metal -> AGXMetalA9 stack):
    if [ -f "$HW/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1" ]; then
        mkdir -p "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle" \
                 "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle"
        install -m 755 "$HW/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/OpenGLE1"
        if [ -f "$HW/System/Library/Frameworks/OpenGLES.framework/OpenGLES" ]; then
            install -m 755 "$HW/System/Library/Frameworks/OpenGLES.framework/OpenGLES" "$ROOTFS/System/Library/Frameworks/OpenGLES.framework/OpenGLES"
        fi
        [ -f "$HW/System/Library/Frameworks/OpenGLE1.framework/Info.plist" ] && \
            install -m 644 "$HW/System/Library/Frameworks/OpenGLE1.framework/Info.plist" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/Info.plist"
        install -m 755 "$HW/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle/GLEngin1"
        install -m 755 "$HW/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/libGFXShar10.dylib"
        install -m 755 "$HW/System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib" "$ROOTFS/System/Library/Frameworks/OpenGLE1.framework/libGLProgrammabilit1.dylib"
        ln -sfn /System/Library/Frameworks/OpenGLE1.framework/GLEngin1.bundle "$ROOTFS/System/Library/Frameworks/OpenGLES.framework/GLEngin1.bundle"
        if [ -f "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer" ]; then
            install -m 755 "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/AppleMetalGLRenderer"
            [ -f "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib" ] && \
                install -m 644 "$HW/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/default.metallib"
            [ -f "$I10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" ] && \
                install -m 644 "$I10/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist" "$ROOTFS/System/Library/Extensions/AppleMetalGLRenderer.bundle/Info.plist"
        fi
    fi
    if [ -f "$OD/skeuse_mtlcd" ]; then
        install -m 755 "$OD/skeuse_mtlcd" "$ROOTFS/usr/libexec/skeuse_mtlcd"
    fi
    if [ -f "$I10/usr/lib/dyld" ]; then
        lipo "$I10/usr/lib/dyld" -thin arm64 -output "$ROOTFS/usr/lib/dyld64"
        chmod 755 "$ROOTFS/usr/lib/dyld64"
    fi
    if [ -d "$I10/System/Library/PrivateFrameworks/AGXCompilerCore.framework" ]; then
        rm -rf "$ROOTFS/System/Library/PrivateFrameworks/AGXCompilerCore.framework"
        cp -a "$I10/System/Library/PrivateFrameworks/AGXCompilerCore.framework" "$ROOTFS/System/Library/PrivateFrameworks/AGXCompilerCore.framework"
    fi
    if [ -f "$I10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64" ]; then
        # Must live on rootfs (/), NOT /private/var — xnu shared_region_map_and_slide_np returns EPERM off-rootfs
        cp -p "$I10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64" "$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
        chmod 644 "$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64"
        # libxpc: accept launchd-v2 replies from skeuse_xpc6launch (not PID 1)
        python3 -I "$REPO/tools/patch_dsc64_xpc6.py" "$ROOTFS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64" --apply
    fi
    cat > "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtlcd.plist" << 'MTLCDEOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key><string>com.skeuse.mtlcd</string>
	<key>ProgramArguments</key><array><string>/usr/libexec/skeuse_mtlcd</string></array>
	<key>UserName</key><string>mobile</string>
	<key>RunAtLoad</key><true/>
	<key>KeepAlive</key><true/>
	<key>ThrottleInterval</key><integer>1</integer>
	<key>StandardErrorPath</key><string>/private/var/mobile/Library/Logs/skeuse_mtlcd.log</string>
</dict>
</plist>
MTLCDEOF
    chmod 644 "$ROOTFS/System/Library/LaunchDaemons/com.skeuse.mtlcd.plist"
fi

# 6. Write /etc/fstab for target partitions
echo "[6/6] Writing /etc/fstab ($ROOT_DEV -> /, $DATA_DEV -> /private/var)..."
cat > "$ROOTFS/etc/fstab" <<EOF
$ROOT_DEV / hfs rw 0 1
$DATA_DEV /private/var hfs rw,nosuid,nodev 0 2
EOF

# Ownership: iOS 6 launchctl skips LaunchDaemon plists not owned by root ("Dubious ownership"),
# and /private/var must be root-owned except mobile (501), wireless (_wireless, 25) and
# Keychains (_securityd, 64).
if [ "$(id -u)" -eq 0 ]; then
    echo "[+] Fixing ownership (root:wheel; private/var/mobile 501:501; private/var/wireless 25:25)..."
    chown -R 0:0 "$ROOTFS"
    [ -d "$ROOTFS/private/var/mobile" ] && chown -R 501:501 "$ROOTFS/private/var/mobile"
    [ -d "$ROOTFS/private/var/wireless" ] && chown -R 25:25 "$ROOTFS/private/var/wireless"
    # securityd runs as _securityd (64) and must be able to create its keychain DB (round 6).
    [ -d "$ROOTFS/private/var/Keychains" ] && chown -R 64:0 "$ROOTFS/private/var/Keychains"   # after chown -R 0:0 above (TrustStore included)
else
    echo "[!] Not root: ownership NOT fixed. Re-run with sudo, or chown on the device before booting." >&2
fi

echo "=== Done! Rootfs at $ROOTFS is ready for iPhone SE (2016) with deploy/kernelcache.skeuse.*.raw ==="
