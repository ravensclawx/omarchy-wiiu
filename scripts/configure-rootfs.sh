#!/bin/bash
set -euo pipefail
WORK="${WORK:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"

ROOTFS="${WORK}/rootfs"

echo "=== Configuring Omarchy Wii U base rootfs ==="

# Hostname & hosts
echo "omarchy-wiiu" | sudo tee "$ROOTFS/etc/hostname" > /dev/null
sudo tee "$ROOTFS/etc/hosts" > /dev/null << 'EOF'
127.0.0.1   localhost
::1         localhost
127.0.1.1   omarchy-wiiu.localdomain omarchy-wiiu
EOF

# Locale
echo "LANG=en_US.UTF-8" | sudo tee "$ROOTFS/etc/locale.conf" > /dev/null
echo "en_US.UTF-8 UTF-8" | sudo tee "$ROOTFS/etc/locale.gen" > /dev/null

# fstab
sudo tee "$ROOTFS/etc/fstab" > /dev/null << 'EOF'
/dev/mmcblk0p2  /      ext4  defaults,noatime,commit=60,errors=remount-ro  0 1
/dev/mmcblk0p1  /boot  vfat  defaults,noatime,umask=0022                   0 2
EOF

# zram-generator (zstd compressed swap for 2 GiB RAM Wii U)
sudo tee "$ROOTFS/etc/systemd/zram-generator.conf" > /dev/null << 'EOF'
[zram0]
zram-size = ram / 2
compression-algorithm = zstd
EOF

# NetworkManager + iwd backend (stock Omarchy networking stack)
sudo mkdir -p "$ROOTFS/etc/NetworkManager/conf.d"
sudo tee "$ROOTFS/etc/NetworkManager/conf.d/wifi_backend.conf" > /dev/null << 'EOF'
[device]
wifi.backend=iwd
EOF

# BCM43362 Wii U SDIO NVRAM (used by brcmfmac on SD1 0x0D080000)
zstdcat "$ROOTFS/usr/lib/firmware/brcm/brcmfmac43362-sdio.cubietech,cubietruck.txt.zst" \
    | sed 's/^macaddr=.*/macaddr=40:f4:07:12:34:02/' \
    | sudo tee "$ROOTFS/usr/lib/firmware/brcm/brcmfmac43362-sdio.nintendo,wiiu.txt" \
               "$ROOTFS/usr/lib/firmware/brcm/brcmfmac43362-sdio.txt" > /dev/null

# Ensure kernel modules load automatically at boot
sudo mkdir -p "$ROOTFS/etc/modules-load.d"
sudo tee "$ROOTFS/etc/modules-load.d/wiiu-hardware.conf" > /dev/null << 'EOF'
radeon
snd-gcn
brcmfmac
btusb
EOF

# Sudoers for wheel
sudo mkdir -p "$ROOTFS/etc/sudoers.d"
echo "%wheel ALL=(ALL:ALL) NOPASSWD: ALL" | sudo tee "$ROOTFS/etc/sudoers.d/10-wheel" > /dev/null
sudo chmod 0440 "$ROOTFS/etc/sudoers.d/10-wheel"

# Silent autologin on tty1 (preserves seamless Omarchy boot splash on /dev/fb0)
sudo mkdir -p "$ROOTFS/etc/systemd/system/getty@tty1.service.d"
sudo tee "$ROOTFS/etc/systemd/system/getty@tty1.service.d/autologin.conf" > /dev/null << 'EOF'
[Service]
ExecStart=
ExecStart=-/sbin/agetty -o '-p -f -- \\u' --noclear --skip-login --noissue --autologin omarchy %I $TERM
EOF

# Run chroot user/service setup via qemu-ppc-static binfmt
sudo chroot "$ROOTFS" /bin/bash -euo pipefail -c '
locale-gen || true
if ! id omarchy >/dev/null 2>&1; then
    useradd -m -G wheel,video,audio,input,seat,render,lp -s /bin/bash omarchy
fi
echo "root:omarchy" | chpasswd
echo "omarchy:omarchy" | chpasswd

systemctl enable NetworkManager.service
systemctl enable iwd.service
systemctl enable bluetooth.service
systemctl enable seatd.service
systemctl enable systemd-resolved.service || true
'

# Install a clean hardware diagnostics helper
sudo tee "$ROOTFS/usr/local/bin/wiiu-hw-check" > /dev/null << 'EOF'
#!/bin/bash
echo "================ OMARCHY WII U HARDWARE CHECK ================"
uname -a
lscpu | head -n 12 || cat /proc/cpuinfo | grep -E "processor|cpu|clock"
free -h
echo "--- DRM / GPU ---"
ls -la /dev/dri/ 2>&1 || true
cat /sys/class/drm/card*/status 2>&1 || true
dmesg | grep -iE "radeon|drm|r600|rv770" | tail -n 25
echo "--- AUDIO ---"
aplay -l 2>&1 || true
dmesg | grep -iE "gcn-ai|latte-ai|alsa|sound" | tail -n 15
echo "--- WI-FI ---"
ip link 2>&1 || true
iw dev 2>&1 || true
dmesg | grep -iE "brcm|mmc1|sdio|wlan" | tail -n 20
echo "--- BLUETOOTH ---"
hciconfig -a 2>&1 || bluetoothctl list 2>&1 || true
dmesg | grep -iE "bluetooth|btusb|hci0|057e" | tail -n 15
echo "=============================================================="
EOF
sudo chmod +x "$ROOTFS/usr/local/bin/wiiu-hw-check"

echo "=== Base rootfs configuration COMPLETE ==="
