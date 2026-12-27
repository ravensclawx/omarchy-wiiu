#!/bin/bash
set -euo pipefail
WORK="${WORK:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"

ROOTFS="${WORK}/rootfs"
CACHE="${WORK}/pkgcache"
SCRIPTS="${WORK}/linux-wiiu-scripts/distros/archpower"

sudo mkdir -m 0755 -p "$ROOTFS"/var/{cache/pacman/pkg,lib/pacman,log} "$ROOTFS"/{dev,run,etc/pacman.d,usr/share/pacman}
sudo mkdir -m 1777 -p "$ROOTFS"/tmp
sudo mkdir -m 0555 -p "$ROOTFS"/{sys,proc}
mkdir -p "$CACHE"

sudo cp -a "$SCRIPTS/keyrings" "$ROOTFS/usr/share/pacman/"

sudo tee "$ROOTFS/etc/pacman.conf" > /dev/null << 'EOF'
[options]
HoldPkg     = pacman glibc
Architecture = powerpc
CheckSpace
ParallelDownloads = 6
SigLevel = Optional TrustAll

[base]
Server = https://repo.archlinuxpower.org/base/espresso

[base-any]
Server = https://repo.archlinuxpower.org/base/any
EOF

sudo pacman-key --config "$ROOTFS/etc/pacman.conf" --gpgdir "$ROOTFS/etc/pacman.d/gnupg" --init
sudo pacman-key --config "$ROOTFS/etc/pacman.conf" --gpgdir "$ROOTFS/etc/pacman.d/gnupg" --add "$SCRIPTS/keyrings/archpower.gpg"
for key in $(cut -d ':' -f 1 "$SCRIPTS/keyrings/archpower-trusted"); do
    sudo pacman-key --config "$ROOTFS/etc/pacman.conf" --gpgdir "$ROOTFS/etc/pacman.d/gnupg" --lsign-key "$key" || true
done

# Remove pre-copied keyrings so archpower-keyring installs cleanly
sudo rm -rf "$ROOTFS/usr/share/pacman/keyrings"

# Note: qemu-ppc-static binfmt handles post-install scriptlets automatically!
sudo pacman --noconfirm --arch powerpc --root "$ROOTFS" \
    --config "$ROOTFS/etc/pacman.conf" \
    --gpgdir "$ROOTFS/etc/pacman.d/gnupg" \
    --cachedir "$CACHE" \
    -Sy \
    base systemd systemd-sysvcompat \
    mesa mesa-utils libdrm wayland wayland-protocols libinput seatd \
    pipewire pipewire-alsa pipewire-pulse pipewire-jack wireplumber alsa-utils \
    bluez bluez-utils \
    networkmanager iwd wpa_supplicant wireless-regdb iw \
    linux-firmware-radeon linux-firmware-broadcom linux-firmware-whence \
    qt6-base qt6-declarative qt6-wayland qt6-svg \
    dbus polkit sudo openssh curl iproute2 iputils vim btop fastfetch starship \
    jq ripgrep socat tmux wl-clipboard zram-generator \
    ttf-jetbrains-mono-nerd noto-fonts weston \
    gtk3 epiphany netsurf

echo "=== ArchPOWER espresso base rootfs bootstrap COMPLETE ==="
