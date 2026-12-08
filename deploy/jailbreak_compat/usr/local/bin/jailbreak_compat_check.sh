#!/bin/sh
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

# jailbreak_compat_check.sh — On-Device Jailbreak & Substrate Compatibility Checker
# Project SkeuSE (iOS 6.1.4 armv7s on iPhone SE A9 / iOS 10.2.1 arm64 16KB kernel)

PASS=0
WARN=0
FAIL=0

ok()   { PASS=$((PASS + 1)); printf "[PASS] %s\n" "$1"; }
warn() { WARN=$((WARN + 1)); printf "[WARN] %s\n" "$1"; }
fail() { FAIL=$((FAIL + 1)); printf "[FAIL] %s\n" "$1"; }
info() { printf "[INFO] %s\n" "$1"; }

printf "=== Project SkeuSE: jailbreak_compat on-device audit ===\n"

# 1. Kernel & page size
if [ -x /bin/uname ]; then
    info "uname: $(/bin/uname -a 2>/dev/null)"
else
    warn "/bin/uname not found"
fi

if [ -x /usr/sbin/sysctl ]; then
    MACH="$(/usr/sbin/sysctl -n hw.machine 2>/dev/null)"
    PGSZ="$(/usr/sbin/sysctl -n hw.pagesize 2>/dev/null)"
    info "hw.machine=${MACH:-unknown} hw.pagesize=${PGSZ:-unknown}"
    case "$PGSZ" in
        16384) ok "16KB hardware page kernel detected (A9 arm64)" ;;
        4096)  info "4KB page size reported" ;;
        *)     warn "Unexpected hw.pagesize: ${PGSZ:-empty}" ;;
    esac
else
    warn "/usr/sbin/sysctl not found"
fi

# 2. Rootfs read-write status (pure /bin/sh loop over /sbin/mount)
if [ -x /sbin/mount ]; then
    ROOT_RW=0
    ROOT_LINE=""
    while IFS= read -r line; do
        case "$line" in
            *" on / ("*)
                ROOT_LINE="$line"
                case "$line" in
                    *"read-only"*) ROOT_RW=0 ;;
                    *)             ROOT_RW=1 ;;
                esac
                ;;
        esac
    done <<EOF
$(/sbin/mount 2>/dev/null)
EOF
    if [ "$ROOT_RW" -eq 1 ]; then
        ok "Rootfs mounted read-write: $ROOT_LINE"
    elif [ -n "$ROOT_LINE" ]; then
        fail "Rootfs is read-only: $ROOT_LINE"
    else
        warn "Could not determine rootfs mount options"
    fi
else
    warn "/sbin/mount not found"
fi

# 3. Core Substrate & SafeMode files
for f in \
    /Library/MobileSubstrate/MobileSubstrate.dylib \
    /Library/Frameworks/CydiaSubstrate.framework/CydiaSubstrate \
    /Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateBootstrap.dylib \
    /Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLauncher.dylib \
    /Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLoader.dylib \
    /Library/MobileSubstrate/DynamicLibraries/MobileSafety.dylib
do
    if [ -e "$f" ]; then
        ok "Present: $f"
    else
        warn "Missing: $f"
    fi
done

# 4. SubstrateLoader.dylib 16KB segalign patch check (32-bit armv6 & 64-bit arm64)
SL="/Library/Frameworks/CydiaSubstrate.framework/Libraries/SubstrateLoader.dylib"
if [ -f "$SL" ] && [ -x /bin/dd ] && [ -x /usr/bin/od ] && [ -x /usr/bin/tr ]; then
    MAGIC="$(/bin/dd if="$SL" bs=1 count=4 2>/dev/null | /usr/bin/od -An -tx1 | /usr/bin/tr -d ' \n\r\t')"
    if [ "$MAGIC" = "cafebabe" ]; then
        OFF32=27004
        info "SubstrateLoader.dylib is FAT (0xcafebabe); checking armv6 @ $OFF32 and arm64 @ 75364"
    else
        OFF32=10620
        info "SubstrateLoader.dylib is THIN ($MAGIC); checking armv6 @ $OFF32"
    fi
    CTX32="$(/bin/dd if="$SL" bs=1 skip=$((OFF32 - 4)) count=6 2>/dev/null | /usr/bin/od -An -tx1 | /usr/bin/tr -d ' \n\r\t')"
    case "$CTX32" in
        029a0028c046) ok "SubstrateLoader armv6 segalign check is NOP-patched ($CTX32)" ;;
        029a002804d1) fail "SubstrateLoader armv6 segalign check is UNPATCHED ($CTX32) — 4K tweaks will fail!" ;;
        *)            warn "SubstrateLoader armv6 bytes at $((OFF32 - 4)) unexpected ($CTX32); use jailbreak_compat_segalign -s" ;;
    esac
    if [ "$MAGIC" = "cafebabe" ]; then
        # arm64 slice at 0x10000 (65536) + 0x2664 (9828) = 75364
        CTX64="$(/bin/dd if="$SL" bs=1 skip=75364 count=4 2>/dev/null | /usr/bin/od -An -tx1 | /usr/bin/tr -d ' \n\r\t')"
        case "$CTX64" in
            1f2003d5) ok "SubstrateLoader arm64 segalign check is NOP-patched ($CTX64)" ;;
            ab0000b5) warn "SubstrateLoader arm64 segalign check is UNPATCHED ($CTX64) (run jailbreak_compat_segalign -s)" ;;
            *)        info "SubstrateLoader arm64 bytes @ 75364: $CTX64 (different layout or thinned)" ;;
        esac
    fi
else
    warn "Skipping raw SubstrateLoader byte check (missing file or dd/od/tr)"
fi

# 5. Global DYLD_INSERT_LIBRARIES & /private/etc/launchd.conf
if [ -x /bin/launchctl ]; then
    ENV_VAL="$(/bin/launchctl getenv DYLD_INSERT_LIBRARIES 2>/dev/null)"
    case "$ENV_VAL" in
        *MobileSubstrate.dylib*) ok "launchd DYLD_INSERT_LIBRARIES=$ENV_VAL" ;;
        "")                      fail "launchd DYLD_INSERT_LIBRARIES is UNSET (tweaks will not inject)" ;;
        *)                       warn "launchd DYLD_INSERT_LIBRARIES lacks MobileSubstrate: $ENV_VAL" ;;
    esac
else
    warn "/bin/launchctl not found"
fi

LC="/private/etc/launchd.conf"
if [ -f "$LC" ]; then
    HAS_BSEXEC=0
    HAS_SETENV=0
    while IFS= read -r line; do
        case "$line" in
            *"/usr/libexec/substrate"*) HAS_BSEXEC=1 ;;
            *"setenv DYLD_INSERT_LIBRARIES"*"MobileSubstrate"*) HAS_SETENV=1 ;;
        esac
    done < "$LC"
    if [ "$HAS_BSEXEC" -eq 1 ]; then
        fail "/etc/launchd.conf contains /usr/libexec/substrate (bsexec/task_for_pid(1) incompatible on arm64)"
    fi
    if [ "$HAS_SETENV" -eq 1 ]; then
        ok "/etc/launchd.conf has synchronous setenv DYLD_INSERT_LIBRARIES"
    else
        warn "/etc/launchd.conf lacks synchronous setenv (boot race with installd/SpringBoard)"
    fi
else
    warn "/etc/launchd.conf absent (relying on async com.skeuse.substrate.plist RunAtLoad)"
fi

# 6. /Library/LaunchDaemons check
if [ -d /Library/LaunchDaemons ]; then
    CNT=0
    for p in /Library/LaunchDaemons/*.plist; do
        [ -e "$p" ] || continue
        CNT=$((CNT + 1))
        info "3rd-party LaunchDaemon: $p"
    done
    info "Total /Library/LaunchDaemons plists: $CNT"
fi

# 7. Per-process DYLD_INSERT_LIBRARIES clobber warning (Preferences.app / MobileSafari / mediaserverd)
info "Note: Processes with per-process DYLD_INSERT_LIBRARIES=/usr/lib/libSkeuSECompat.dylib"
info "      (Preferences.app, MobileSafari, Setup, mediaserverd, imagent, itunesstored)"
info "      override global MobileSubstrate unless colon-joined with :MobileSubstrate.dylib."

# 8. Incompatible iOS 6 untether / iOS 7+ package check via /var/lib/dpkg/status (pure /bin/sh)
STATUS="/var/lib/dpkg/status"
if [ -f "$STATUS" ]; then
    CUR_PKG=""
    BAD_PKGS=""
    while IFS= read -r line; do
        case "$line" in
            "Package: "*)
                CUR_PKG="${line#Package: }"
                ;;
            "Status: "*"install ok installed"*)
                case "$CUR_PKG" in
                    *evasi0n*|*p0sixspwn*|*anemone*)
                        BAD_PKGS="$BAD_PKGS $CUR_PKG"
                        ;;
                esac
                ;;
            "")
                CUR_PKG=""
                ;;
        esac
    done < "$STATUS"
    if [ -n "$BAD_PKGS" ]; then
        fail "Incompatible packages installed:$BAD_PKGS"
    else
        ok "No incompatible 32-bit untethers or Anemone found in dpkg status"
    fi
else
    warn "/var/lib/dpkg/status not found"
fi

# 9. Off-switch & APT hook status
if [ -f /private/var/tmp/skeuse_no_jb_segalign ]; then
    warn "Off-switch /private/var/tmp/skeuse_no_jb_segalign is ACTIVE (auto-patching disabled)"
else
    ok "Auto-patcher off-switch not set"
fi

for h in /private/etc/apt/apt.conf.d/99skeuse-substrate /private/etc/apt/apt.conf.d/99skeuse-jb-segalign; do
    if [ -f "$h" ]; then
        ok "APT hook present: $h"
    else
        info "APT hook not installed: $h"
    fi
done

# 10. Run jailbreak_compat_segalign --check if installed
SEG_TOOL=""
if [ -x /usr/local/bin/jailbreak_compat_segalign32 ]; then
    SEG_TOOL="/usr/local/bin/jailbreak_compat_segalign32"
elif [ -x /usr/local/bin/jailbreak_compat_segalign ]; then
    SEG_TOOL="/usr/local/bin/jailbreak_compat_segalign"
fi

if [ -n "$SEG_TOOL" ]; then
    info "Running 16KB Mach-O segalign audit via $SEG_TOOL..."
    for d in \
        /Library/Frameworks/CydiaSubstrate.framework/Libraries \
        /Library/MobileSubstrate/DynamicLibraries \
        /Library/PreferenceBundles \
        /Library/Switches
    do
        [ -d "$d" ] || continue
        "$SEG_TOOL" --ignore-offswitch --check --patch-substrate --dir "$d"
        RC=$?
        if [ "$RC" -eq 0 ]; then
            ok "16KB audit clean: $d"
        elif [ "$RC" -eq 2 ]; then
            warn "16KB audit found 4K/unpatched Mach-Os in: $d"
        else
            fail "16KB audit error (rc=$RC) in: $d"
        fi
    done
else
    info "jailbreak_compat_segalign binary not yet deployed in /usr/local/bin"
fi

printf "=== Summary: PASS=%d WARN=%d FAIL=%d ===\n" "$PASS" "$WARN" "$FAIL"
if [ "$FAIL" -gt 0 ]; then
    exit 1
fi
exit 0
