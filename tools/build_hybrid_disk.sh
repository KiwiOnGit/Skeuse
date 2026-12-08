#!/usr/bin/env bash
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

# Build SkeuSE hybrid GPT disk image (iOS 6.1.4 ARM32 userspace + compatibility layer)
set -euo pipefail

OUT_IMG="/Users/elywright/SkeuSE/work/emu_disk/skeuse_hybrid.img"
IOS6_MNT="/Users/elywright/SkeuSE/work/mnt_ios6"
IOS10_MNT="/Users/elywright/SkeuSE/work/mnt_ios10"
HYBRID_ROOT_MNT="/Users/elywright/SkeuSE/work/mnt_hybrid_root"
HYBRID_DATA_MNT="/Users/elywright/SkeuSE/work/mnt_hybrid_data"

mkdir -p "$(dirname "$OUT_IMG")" "$HYBRID_ROOT_MNT" "$HYBRID_DATA_MNT"

# Ensure iOS 6.1.4 rootfs is mounted
if [ ! -d "$IOS6_MNT/System" ]; then
    hdiutil attach -readonly -nobrowse -mountpoint "$IOS6_MNT" /Users/elywright/SkeuSE/work/extracted/ios6_rootfs_rw.dmg
fi

# Detach if previously mounted
hdiutil detach "$HYBRID_ROOT_MNT" 2>/dev/null || true
hdiutil detach "$HYBRID_DATA_MNT" 2>/dev/null || true

rm -f "$OUT_IMG"
# Create 2.3 GiB raw sparse file
truncate -s 2400M "$OUT_IMG"

DEV=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage "$OUT_IMG" | awk '{print $1; exit}')
echo "Attached raw image as $DEV"

# Partition as GPT with Case-sensitive HFS+ (HFSX) RootFS (1.8G) + Data (remaining)
diskutil partitionDisk "$DEV" GPT \
    "Case-sensitive HFS+" "SkeuSE_Root" 1800M \
    "Case-sensitive HFS+" "Data" R

# Find partition device nodes
ROOT_DEV="${DEV}s2"
DATA_DEV="${DEV}s3"

# Unmount automounted paths and mount at our controlled mountpoints
diskutil unmount "$ROOT_DEV" 2>/dev/null || true
diskutil unmount "$DATA_DEV" 2>/dev/null || true
diskutil mount -mountPoint "$HYBRID_ROOT_MNT" "$ROOT_DEV"
diskutil mount -mountPoint "$HYBRID_DATA_MNT" "$DATA_DEV"

echo "Copying iOS 6.1.4 userspace to $HYBRID_ROOT_MNT..."
rsync -a --exclude='.Trashes' --exclude='.file' --exclude='.fseventsd' "$IOS6_MNT/" "$HYBRID_ROOT_MNT/"

echo "Updating /etc/fstab for GPT layout (disk0s2=root, disk0s3=/private/var)..."
cat > "$HYBRID_ROOT_MNT/private/etc/fstab" << 'EOF'
/dev/disk0s2 / hfs rw 0 1
/dev/disk0s3 /private/var hfs rw,nosuid,nodev 0 2
EOF

echo "Initializing /private/var skeleton on $HYBRID_DATA_MNT..."
mkdir -p "$HYBRID_DATA_MNT"/{tmp,run,log,db,root,mobile,preferences,Keychains,containers,staged_system_apps,wireless,logs,stash}
chmod 1777 "$HYBRID_DATA_MNT/tmp"
chmod 755 "$HYBRID_DATA_MNT/run" "$HYBRID_DATA_MNT/log"

echo "Syncing and detaching..."
sync
diskutil unmount "$HYBRID_ROOT_MNT"
diskutil unmount "$HYBRID_DATA_MNT"
hdiutil detach "$DEV"
echo "Built hybrid image: $OUT_IMG"
ls -lh "$OUT_IMG"
