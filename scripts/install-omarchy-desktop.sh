#!/bin/bash
set -euo pipefail

WORK="${WORK:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
ROOTFS="$WORK/rootfs"
STAGE="$WORK/pkg-stage"

echo "=== 1. Installing cross-compiled PowerPC espresso desktop stack into $ROOTFS ==="
# Copy binaries, shared libraries, QML modules, systemd units, desktop entries, terminfo, etc.
# Exclude development headers and static archives to keep the SD rootfs lean.
sudo rsync -a \
    --exclude='mesa' \
    --exclude='usr/include' \
    --exclude='usr/lib/*.a' \
    --exclude='usr/lib/pkgconfig' \
    --exclude='usr/lib/cmake' \
    --exclude='usr/share/doc' \
    --exclude='usr/share/man' \
    "$STAGE/" "$ROOTFS/"

if [ -d "$STAGE/mesa/usr/lib" ]; then
    echo "=== 1b. Installing patched PowerPC Mesa 26.3.3 (r600g big-endian fixes) ==="
    sudo rsync -a \
        --exclude='pkgconfig' \
        "$STAGE/mesa/usr/lib/" "$ROOTFS/usr/lib/"
fi

echo "=== 2. Installing stock Omarchy 4.6.1 files ==="
# Core Omarchy tree (/usr/share/omarchy: shell QML, Lua Hyprland defaults, scripts, themes, backgrounds)
sudo mkdir -p "$ROOTFS/usr/share/omarchy"
sudo rsync -a --delete /usr/share/omarchy/ "$ROOTFS/usr/share/omarchy/"

# Stock Omarchy CLI wrappers (/usr/bin/omarchy, /usr/bin/omarchy-*)
sudo cp -a /usr/bin/omarchy /usr/bin/omarchy-* "$ROOTFS/usr/bin/"

# xdg-terminal-exec (pure shell script)
if [ -f /usr/bin/xdg-terminal-exec ] && file /usr/bin/xdg-terminal-exec | grep -qi "script\|text"; then
    sudo cp -a /usr/bin/xdg-terminal-exec "$ROOTFS/usr/bin/"
fi

# System-wide Omarchy settings (from omarchy-settings, skipping x86/bootloader-only pieces)
sudo mkdir -p \
    "$ROOTFS/etc/profile.d" \
    "$ROOTFS/etc/fastfetch" \
    "$ROOTFS/etc/fonts/conf.d" \
    "$ROOTFS/etc/NetworkManager/conf.d" \
    "$ROOTFS/etc/NetworkManager/dispatcher.d" \
    "$ROOTFS/etc/pipewire/client.conf.d" \
    "$ROOTFS/etc/pipewire/jack.conf.d" \
    "$ROOTFS/usr/share/uwsm/env.d" \
    "$ROOTFS/usr/share/wayland-sessions" \
    "$ROOTFS/usr/share/xdg-terminal-exec" \
    "$ROOTFS/usr/share/pixmaps" \
    "$ROOTFS/usr/share/polkit-1/actions"

sudo cp -a /etc/profile.d/omarchy.sh "$ROOTFS/etc/profile.d/"
sudo cp -a /etc/fastfetch/config.jsonc "$ROOTFS/etc/fastfetch/"
sudo cp -a /etc/fonts/conf.d/50-omarchy.conf "$ROOTFS/etc/fonts/conf.d/"
sudo cp -a /etc/NetworkManager/conf.d/omarchy-*.conf "$ROOTFS/etc/NetworkManager/conf.d/"
sudo cp -a /etc/NetworkManager/dispatcher.d/90-omarchy-resync-time "$ROOTFS/etc/NetworkManager/dispatcher.d/"
sudo cp -a /etc/pipewire/client.conf.d/50-omarchy-rtkit.conf "$ROOTFS/etc/pipewire/client.conf.d/"
sudo cp -a /etc/pipewire/jack.conf.d/50-omarchy-rtkit.conf "$ROOTFS/etc/pipewire/jack.conf.d/"
sudo cp -a /usr/share/uwsm/env.d/10-omarchy "$ROOTFS/usr/share/uwsm/env.d/"
sudo cp -a /usr/share/omarchy/default/wayland-sessions/omarchy.desktop "$ROOTFS/usr/share/wayland-sessions/"
sudo cp -a /usr/share/xdg-terminal-exec/hyprland-xdg-terminals.list "$ROOTFS/usr/share/xdg-terminal-exec/"
sudo cp -a /usr/share/pixmaps/omarchy.png "$ROOTFS/usr/share/pixmaps/"
sudo cp -a /usr/share/polkit-1/actions/org.omarchy.*.policy "$ROOTFS/usr/share/polkit-1/actions/"
sudo cp -a /usr/share/omarchy/etc-overrides/os-release "$ROOTFS/etc/os-release"

# Ensure Wii U non-PCI Latte GPU driver override & R600_DEBUG are consistent across all env entrypoints
sudo tee "$ROOTFS/etc/environment" > /dev/null << 'EOF'
MESA_LOADER_DRIVER_OVERRIDE=r600
MESA_GLES_VERSION_OVERRIDE=3.0
R600_DEBUG=nosb,nohyperz,noscanouttiling
WEBKIT_DISABLE_DMABUF_RENDERER=1
EOF
sudo tee "$ROOTFS/etc/profile.d/05-wiiu-gpu.sh" > /dev/null << 'EOF'
export MESA_LOADER_DRIVER_OVERRIDE=r600
export MESA_GLES_VERSION_OVERRIDE=3.0
export R600_DEBUG=nosb,nohyperz,noscanouttiling
export WEBKIT_DISABLE_DMABUF_RENDERER=1
EOF
sudo tee "$ROOTFS/usr/share/uwsm/env.d/05-wiiu-gpu" > /dev/null << 'EOF'
# Nintendo Wii U Latte GPU7 is a non-PCI platform radeon device;
# Mesa ships r600_dri.so rather than radeon_dri.so, and Latte has no DRM format modifiers.
export MESA_LOADER_DRIVER_OVERRIDE=r600
export MESA_GLES_VERSION_OVERRIDE=3.0
export R600_DEBUG=nosb,nohyperz,noscanouttiling
export AQ_NO_MODIFIERS=1
export HYPRLAND_EGL_NO_MODIFIERS=1
export WEBKIT_DISABLE_DMABUF_RENDERER=1
EOF

# Prevent systemd idle sleep/suspend/hibernate on bare-metal Wii U
for unit in sleep.target suspend.target hibernate.target hybrid-sleep.target; do
    sudo ln -sf /dev/null "$ROOTFS/etc/systemd/system/$unit"
done

# Stock /etc/skel (excluding nvim lazygit bloat if not needed, keeping omarchy configs & migrations)
sudo mkdir -p "$ROOTFS/etc/skel/.config" "$ROOTFS/etc/skel/.local/state/omarchy"
sudo rsync -a /usr/share/omarchy/config/ "$ROOTFS/etc/skel/.config/"
if [ -d /etc/skel/.local/state/omarchy/migrations ]; then
    sudo rsync -a /etc/skel/.local/state/omarchy/migrations/ "$ROOTFS/etc/skel/.local/state/omarchy/migrations/"
fi
sudo cp -a /usr/share/omarchy/etc-overrides/dot.bashrc "$ROOTFS/etc/skel/.bashrc"

echo "=== 3. Running ldconfig & verifying dynamic links for PowerPC desktop binaries ==="
sudo chroot "$ROOTFS" /sbin/ldconfig
for bin in /usr/bin/Hyprland /usr/bin/hyprctl /usr/bin/quickshell /usr/bin/foot /usr/bin/swaybg; do
    echo "--- Checking $bin ---"
    MISSING=$(sudo chroot "$ROOTFS" /usr/bin/ldd "$bin" 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then
        echo "ERROR: Missing libraries for $bin:"
        echo "$MISSING"
        exit 1
    fi
done
echo "All PowerPC desktop binaries resolved 100% of shared libraries!"

echo "=== 4. Seeding omarchy user home with stock Omarchy 4.6.1 config & Tokyo Night theme ==="
sudo chroot "$ROOTFS" /bin/bash -euo pipefail -c '
HOME=/home/omarchy
mkdir -p "$HOME/.config" "$HOME/.local/state/omarchy/current" "$HOME/.cache"
cp -a /etc/skel/.config/. "$HOME/.config/"
cp -a /etc/skel/.local/. "$HOME/.local/"
cp -a /etc/skel/.bashrc "$HOME/.bashrc"

# Stock Omarchy branding files if present in /etc/skel or /usr/share/omarchy
mkdir -p "$HOME/.config/omarchy/branding"
cp -a /usr/share/omarchy/logo.txt "$HOME/.config/omarchy/branding/about.txt" 2>/dev/null || true
cp -a /usr/share/omarchy/logo.txt "$HOME/.config/omarchy/branding/screensaver.txt" 2>/dev/null || true

# Seed ~/.config/environment.d/05-wiiu-gpu.conf and ~/.bash_profile to launch stock Omarchy Hyprland via UWSM on tty1
mkdir -p "$HOME/.config/environment.d"
cat > "$HOME/.config/environment.d/05-wiiu-gpu.conf" << "ENVD"
MESA_LOADER_DRIVER_OVERRIDE=r600
MESA_GLES_VERSION_OVERRIDE=3.0
R600_DEBUG=nosb,nohyperz,noscanouttiling
WEBKIT_DISABLE_DMABUF_RENDERER=1
ENVD

# Default web browser for omarchy-launch-browser (epiphany / GNOME Web)
cat > "$HOME/.config/mimeapps.list" << "MIME"
[Default Applications]
x-scheme-handler/http=org.gnome.Epiphany.desktop
x-scheme-handler/https=org.gnome.Epiphany.desktop
text/html=org.gnome.Epiphany.desktop
MIME

cat > "$HOME/.bash_profile" << "PROFILE"
[[ -f ~/.bashrc ]] && . ~/.bashrc

if [[ -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} && "$(tty 2>/dev/null)" == "/dev/tty1" ]]; then
    export MESA_LOADER_DRIVER_OVERRIDE=r600
    export MESA_GLES_VERSION_OVERRIDE=3.0
    export R600_DEBUG=nosb,nohyperz,noscanouttiling
    if command -v uwsm >/dev/null 2>&1 && uwsm check may-start >/dev/null 2>&1; then
        exec uwsm start -g -1 -e -D Hyprland hyprland.desktop
    else
        exec start-hyprland
    fi
fi
PROFILE

# Enable PipeWire/WirePlumber user units for the omarchy user
mkdir -p "$HOME/.config/systemd/user/default.target.wants" \
         "$HOME/.config/systemd/user/sockets.target.wants" \
         "$HOME/.config/systemd/user/pipewire.service.wants"
ln -sf /usr/lib/systemd/user/pipewire.socket "$HOME/.config/systemd/user/sockets.target.wants/pipewire.socket"
ln -sf /usr/lib/systemd/user/pipewire-pulse.socket "$HOME/.config/systemd/user/sockets.target.wants/pipewire-pulse.socket"
ln -sf /usr/lib/systemd/user/wireplumber.service "$HOME/.config/systemd/user/pipewire.service.wants/wireplumber.service"

# Native 1x scale on the Wii U 1280x720 HDMI output (instead of 2x fallback)
if [ -f "$HOME/.config/hypr/monitors.lua" ] && ! grep -q "HDMI-A-1" "$HOME/.config/hypr/monitors.lua"; then
    cat >> "$HOME/.config/hypr/monitors.lua" << "MON"

-- Nintendo Wii U Latte HDMI 720p TV output at crisp native 1x scale
hl.env("GDK_SCALE", "1")
hl.monitor({ output = "HDMI-A-1", mode = "1280x720@59.97", position = "0x0", scale = 1 })
MON
fi

chown -R omarchy:omarchy "$HOME"
'

# Run stock omarchy-theme-set inside chroot as omarchy user to generate Tokyo Night themed configs
echo "=== 5. Generating stock Tokyo Night theme state for omarchy user ==="
sudo chroot --userspec=omarchy:omarchy "$ROOTFS" /bin/bash -lc '
export HOME=/home/omarchy
export USER=omarchy
export OMARCHY_PATH=/usr/share/omarchy
export XDG_RUNTIME_DIR=/tmp/omarchy-seed-runtime
mkdir -p "$XDG_RUNTIME_DIR"
omarchy-theme-set "Tokyo Night" || true
rm -rf "$XDG_RUNTIME_DIR"
ls -la "$HOME/.local/state/omarchy/current/" "$HOME/.local/state/omarchy/current/theme/"
'

# Refresh fontconfig cache inside rootfs
sudo chroot "$ROOTFS" /usr/bin/fc-cache -f

echo "=== Stock Omarchy 4.6.1 desktop installation COMPLETE! ==="
du -sh "$ROOTFS"
