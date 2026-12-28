#!/bin/bash
set -euo pipefail

WORK="${WORK:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
ROOTFS="$WORK/rootfs"
KBUILD="$WORK/linux-wiiu/build-omarchy"
FW_IMG="${FW_IMG:-$WORK/linux-loader/fw.img}"
[ -f "$FW_IMG" ] || FW_IMG="$WORK/linux-loader/fw-upstream.img"
PAYLOAD_ELF="$WORK/linux-loader/fw_img_payload/wiiu/payload.elf"
OUT_IMG="${1:-$WORK/images/omarchy-wiiu-sd.img}"
PART1_MB=256
PART2_MB="${2:-5120}"
TOTAL_MB=$((PART1_MB + PART2_MB + 8))

mkdir -p "$(dirname "$OUT_IMG")"

echo "=== Installing kernel modules into $ROOTFS ==="
MODSTAGE="$WORK/.modstage"
rm -rf "$MODSTAGE"
mkdir -p "$MODSTAGE"
podman run --rm \
    -v "$WORK/linux-wiiu:/src" \
    -v "$MODSTAGE:/modstage" \
    localhost/omarchy-wiiu-builder:latest bash -c '
    set -euo pipefail
    make -C /src ARCH=powerpc CROSS_COMPILE=powerpc-linux-gnu- O=build-omarchy INSTALL_MOD_PATH=/modstage modules_install
'
sudo mkdir -p "$ROOTFS/usr/lib/modules"
sudo rm -rf "$ROOTFS/usr/lib/modules/"*
sudo cp -a "$MODSTAGE/lib/modules/"* "$ROOTFS/usr/lib/modules/"
rm -rf "$MODSTAGE"

# Refresh module dependencies inside rootfs (host depmod works cross-arch!)
KVER="$(cat "$KBUILD/include/config/kernel.release")"
echo "=== Kernel release: $KVER ==="
sudo depmod -b "$ROOTFS" "$KVER"

# Create FAT32 partition 1 image
P1_IMG="$WORK/images/.part1.fat32"
P2_IMG="$WORK/images/.part2.ext4"
rm -f "$P1_IMG" "$P2_IMG"

truncate -s "${PART1_MB}M" "$P1_IMG"
mkfs.vfat -F 32 -n "OMARCHYWIIU" "$P1_IMG" > /dev/null
MNT1="$WORK/images/.mnt1"
mkdir -p "$MNT1"
sudo mount -o loop "$P1_IMG" "$MNT1"
sudo mkdir -p "$MNT1/linux" "$MNT1/wiiu"
sudo cp "$FW_IMG" "$MNT1/fw.img"
if [ -f "$PAYLOAD_ELF" ]; then
    sudo cp "$PAYLOAD_ELF" "$MNT1/wiiu/payload.elf"
fi
sudo cp "$KBUILD/arch/powerpc/boot/dtbImage.wiiu" "$MNT1/linux/dtbImage.wiiu"
sudo tee "$MNT1/linux/boot.cfg" > /dev/null << 'EOF'
[loader]
default=omarchy

[profile:omarchy]
name=Omarchy Linux (Wii U 3-Core SMP)
kernel=sdmc:/linux/dtbImage.wiiu
cmdline=root=/dev/mmcblk0p2 rootwait rw quiet loglevel=0 rd.udev.log_level=0 logo.nologo vt.global_cursor_default=0 fbcon=map:9 systemd.show_status=false console=tty3

[profile:omarchy-1core]
name=Omarchy Linux (Wii U 1-Core Fallback)
kernel=sdmc:/linux/dtbImage.wiiu
cmdline=root=/dev/mmcblk0p2 rootwait rw nosmp console=tty0 keep_bootcon loglevel=7 systemd.show_status=true
EOF
sudo umount "$MNT1"
rmdir "$MNT1"

# Create ext4 partition 2 image directly from rootfs
echo "=== Building ${PART2_MB} MiB ext4 rootfs image ==="
truncate -s "${PART2_MB}M" "$P2_IMG"
sudo mkfs.ext4 -q -F -L "omarchy-root" -d "$ROOTFS" "$P2_IMG"

# Assemble MBR disk image:
#   Partition 1: starts at 4 MiB (sector 8192), size PART1_MB MiB, type 0x0c (FAT32 LBA)
#   Partition 2: starts at (4 + PART1_MB) MiB, size PART2_MB MiB, type 0x83 (Linux ext4)
echo "=== Assembling MBR SD card image: $OUT_IMG (${TOTAL_MB} MiB) ==="
rm -f "$OUT_IMG"
truncate -s "${TOTAL_MB}M" "$OUT_IMG"

P1_START_MB=4
P1_END_MB=$((P1_START_MB + PART1_MB))
P2_START_MB=$P1_END_MB
P2_END_MB=$((P2_START_MB + PART2_MB))

parted -s "$OUT_IMG" \
    mklabel msdos \
    mkpart primary fat32 "${P1_START_MB}MiB" "${P1_END_MB}MiB" \
    mkpart primary ext4 "${P2_START_MB}MiB" "${P2_END_MB}MiB" \
    set 1 boot on

dd if="$P1_IMG" of="$OUT_IMG" bs=1M seek="$P1_START_MB" conv=notrunc status=none
dd if="$P2_IMG" of="$OUT_IMG" bs=1M seek="$P2_START_MB" conv=notrunc status=none
rm -f "$P1_IMG" "$P2_IMG"

ls -lh "$OUT_IMG"
fdisk -l "$OUT_IMG"
echo "=== SD card image READY: $OUT_IMG ==="
