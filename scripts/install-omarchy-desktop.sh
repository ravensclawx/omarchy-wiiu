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

# Prevent brief Latte GPIO 0 (KEY_POWER) pulses from immediately powering off Omarchy;
# short press is handled safely by Hyprland's Power Menu, long press powers off.
sudo mkdir -p "$ROOTFS/etc/systemd/logind.conf.d"
sudo tee "$ROOTFS/etc/systemd/logind.conf.d/10-wiiu-powerkey.conf" >/dev/null <<'EOF'
[Login]
HandlePowerKey=ignore
HandlePowerKeyLongPress=poweroff
EOF

# Wii U Espresso Asymmetric L2 Cache (CPU 1 = 2048 KiB L2, CPU 0/2 = 512 KiB L2) & I/O performance tuning
sudo mkdir -p "$ROOTFS/etc/systemd/user/wayland-wm@hyprland.desktop.service.d" \
              "$ROOTFS/etc/systemd/user/app-graphical.slice.d" \
              "$ROOTFS/etc/sysctl.d" "$ROOTFS/etc/udev/rules.d" \
              "$ROOTFS/usr/local/bin" "$ROOTFS/etc/systemd/system/graphical.target.wants"

sudo tee "$ROOTFS/etc/systemd/user/wayland-wm@hyprland.desktop.service.d/10-wiiu-perf.conf" >/dev/null <<'EOF'
[Service]
Nice=-12
CPUAffinity=1
EOF

sudo tee "$ROOTFS/etc/systemd/user/app-graphical.slice.d/10-wiiu-perf.conf" >/dev/null <<'EOF'
[Slice]
CPUAffinity=0 1 2
EOF

sudo tee "$ROOTFS/etc/sysctl.d/99-wiiu-perf.conf" >/dev/null <<'EOF'
# Wii U Espresso (1.7 GiB RAM + MLC Btrfs + ZRAM) latency & cache tuning
vm.vfs_cache_pressure = 20
vm.dirty_writeback_centisecs = 1500
vm.dirty_expire_centisecs = 3000
vm.dirty_background_ratio = 5
vm.dirty_ratio = 15
vm.swappiness = 10
vm.page-cluster = 0
vm.stat_interval = 10
kernel.sched_autogroup_enabled = 1
kernel.printk = 0 0 0 0
EOF

sudo tee "$ROOTFS/etc/udev/rules.d/60-wiiu-sd-perf.rules" >/dev/null <<'EOF'
# Wii U flash storage tuning: zero-overhead scheduler, 512 KiB readahead, CPU-local I/O completion
ACTION=="add|change", KERNEL=="mmcblk[0-9]", ATTR{queue/scheduler}="none", ATTR{queue/read_ahead_kb}="512", ATTR{queue/rq_affinity}="2", ATTR{queue/add_random}="0"
ACTION=="add|change", KERNEL=="dm-[0-9]*", ATTR{queue/read_ahead_kb}="512", ATTR{queue/add_random}="0"
EOF

sudo tee "$ROOTFS/etc/systemd/system/wiiu-boot-splash.service" >/dev/null <<'EOF'
[Unit]
Description=Wii U Seamless Dual-Head DRM Omarchy Boot Splash
DefaultDependencies=no
After=dev-dri-card0.device
Before=getty@tty1.service

[Service]
Type=simple
ExecStart=/usr/local/bin/wiiu-boot-splash
StandardOutput=null
StandardError=null
EOF

sudo tee "$ROOTFS/etc/udev/rules.d/61-wiiu-boot-splash.rules" >/dev/null <<'EOF'
# Launch dual-head DRM Omarchy boot splash the instant radeon KMS creates card0
ACTION=="add", SUBSYSTEM=="drm", KERNEL=="card0", TAG+="systemd", ENV{SYSTEMD_WANTS}="wiiu-boot-splash.service"
EOF

# Tune Quickshell launch for Wii U: single shared GL render loop + CPU 2,1 affinity
if [ -f "$ROOTFS/usr/share/omarchy/bin/omarchy-launch-shell" ]; then
    sudo sed -i 's/wiiu_qs_prefix=(taskset -c 1 nice -n 5)/wiiu_qs_prefix=(taskset -c 2,1)/g' "$ROOTFS/usr/share/omarchy/bin/omarchy-launch-shell"
    sudo sed -i 's/wiiu_cov_prefix=(taskset -c 1 nice -n 5)/wiiu_cov_prefix=(taskset -c 2,1)/g' "$ROOTFS/usr/share/omarchy/bin/omarchy-launch-shell"
    if ! grep -q "QSG_RENDER_LOOP=" "$ROOTFS/usr/share/omarchy/bin/omarchy-launch-shell"; then
        sudo sed -i 's/QS_DISABLE_FILE_WATCHER=1/QSG_RENDER_LOOP=basic QS_DISABLE_FILE_WATCHER=1/g' "$ROOTFS/usr/share/omarchy/bin/omarchy-launch-shell"
    fi
fi

sudo tee "$ROOTFS/usr/local/bin/wiiu-cpu-tune" >/dev/null <<'EOF'
#!/bin/bash
# Wii U Espresso Asymmetric L2 Cache Optimizer:
#   CPU 0 (512 KiB L2): handles all hardware IRQs + background daemons
#   CPU 1 (2048 KiB L2 - 4x larger!): dedicated to Hyprland compositor
#   CPU 2 (512 KiB L2) + burst to CPU 1: Quickshell, foot-server, Xwayland, foreground apps

pin_proc() {
    local cpus="$1" nice_val="$2" name="$3"
    local pids tid comm
    pids=$(pgrep -x "$name" 2>/dev/null || true)
    for p in $pids; do
        taskset -a -pc "$cpus" "$p" >/dev/null 2>&1 || true
        if [[ -n "$nice_val" ]]; then
            for tid in /proc/"$p"/task/*; do
                tid=${tid##*/}
                comm=$(cat "/proc/$p/task/$tid/comm" 2>/dev/null || true)
                [[ "$comm" == *":disk$"* ]] && continue
                renice -n "$nice_val" -p "$tid" >/dev/null 2>&1 || true
            done
        fi
    done
}

pin_proc 1 -12 Hyprland
pin_proc 2,1 -4 quickshell
pin_proc 2,1 -4 foot
pin_proc 2,1 -2 Xwayland

for bg in NetworkManager udisksd polkitd gvfsd gvfsd-metadata \
          at-spi-bus-launcher at-spi2-registryd wireplumber pipewire \
          systemd-journald systemd-resolved bluetoothd iwd dconf-service \
          xdg-permission-store xdg-desktop-portal xdg-desktop-portal-gtk \
          gdbus uwsm wiiu-gamepad-deck; do
    pin_proc 0 "" "$bg"
done

for pat in "screensaver\.py" "omarchy-drive-automount" "omarchy-hyprland-monitor-watch"; do
    for p in $(pgrep -f "$pat" 2>/dev/null || true); do
        taskset -a -pc 0 "$p" >/dev/null 2>&1 || true
    done
done
EOF
sudo chmod 755 "$ROOTFS/usr/local/bin/wiiu-cpu-tune"

sudo tee "$ROOTFS/etc/systemd/system/wiiu-cpu-tune.service" >/dev/null <<'EOF'
[Unit]
Description=Wii U Espresso Asymmetric L2 Cache CPU Affinity Tuner
After=graphical.target

[Service]
Type=simple
CPUAffinity=0
ExecStart=/bin/bash -c "for i in $(seq 1 30); do pgrep -x quickshell >/dev/null && break; sleep 1; done; sleep 3; /usr/local/bin/wiiu-cpu-tune"

[Install]
WantedBy=graphical.target
EOF
sudo ln -sf /etc/systemd/system/wiiu-cpu-tune.service "$ROOTFS/etc/systemd/system/graphical.target.wants/wiiu-cpu-tune.service"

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

touch "$HOME/.hushlogin"

cat > "$HOME/.bash_profile" << "PROFILE"
[[ -f ~/.bashrc ]] && . ~/.bashrc

if [[ -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} && "$(tty 2>/dev/null)" == "/dev/tty1" ]]; then
    cat /usr/share/omarchy/default/hypr/*.lua \
        /usr/share/omarchy/default/hypr/*/*.lua \
        "$HOME"/.config/hypr/*.lua \
        "$HOME"/.local/state/omarchy/current/theme/*.lua >/dev/null 2>&1 || true
    export MESA_LOADER_DRIVER_OVERRIDE=r600
    export MESA_GLES_VERSION_OVERRIDE=3.0
    export R600_DEBUG=nosb,nohyperz,noscanouttiling
    if command -v uwsm >/dev/null 2>&1 && uwsm check may-start >/dev/null 2>&1; then
        exec uwsm start -g -1 -e -D Hyprland hyprland.desktop >/dev/null 2>&1
    else
        exec start-hyprland >/dev/null 2>&1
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

# Native 1x scale on the Wii U 1280x720 HDMI TV + Extend GamePad (LVDS-1) below TV by default
if [ -f "$HOME/.config/hypr/monitors.lua" ] && ! grep -q "HDMI-A-1" "$HOME/.config/hypr/monitors.lua"; then
    cat >> "$HOME/.config/hypr/monitors.lua" << "MON"

-- Wii U HDMI TV output (1280x720): native 1x scale instead of 2x fallback when EDID physical size is 0x0.
hl.monitor({ output = "HDMI-A-1", mode = "1280x720@59.97", position = "0x0", scale = 1 })
hl.env("GDK_SCALE", "1")
-- Wii U GamePad display (D2CRTC -> DRH 854x480@60): extend below TV by default; Mirror TV & Off available via GamePad bar plugin.
hl.monitor({ output = "LVDS-1", mode = "854x480@60", position = "213x720", scale = 1 })
hl.config({ input = { tablet = { output = "LVDS-1" } } })
MON
fi

# Suppress missing hyprland-guiutils popup & keep Wii U blur/animation tuning
if [ -f "$HOME/.config/hypr/looknfeel.lua" ] && ! grep -q "disable_hyprland_guiutils_check" "$HOME/.config/hypr/looknfeel.lua"; then
    cat >> "$HOME/.config/hypr/looknfeel.lua" << "LNF"

-- Wii U performance & clean startup overrides
hl.config({
  render = { direct_scanout = 1 },
  misc = {
    animate_manual_resizes = false,
    animate_mouse_windowdragging = false,
    disable_hyprland_logo = true,
    disable_splash_rendering = true,
    disable_hyprland_guiutils_check = true,
  },
  decoration = {
    blur = {
      new_optimizations = true,
      xray = true,
      noise = 0.0,
      popups = false,
    },
  },
})
LNF
fi

chown -R omarchy:omarchy "$HOME"
'

# Install custom Wii U Night default theme (Kyoto Twilight Wii U + Tokyo Night palette)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ -d "$SCRIPT_DIR/../configs/omarchy/themes/wii-u-night" ]; then
    sudo mkdir -p "$ROOTFS/home/omarchy/.config/omarchy/themes/wii-u-night/backgrounds"
    sudo cp -a "$SCRIPT_DIR/../configs/omarchy/themes/wii-u-night/colors.toml" \
               "$ROOTFS/home/omarchy/.config/omarchy/themes/wii-u-night/"
    sudo cp -a "$SCRIPT_DIR/../configs/omarchy/themes/wii-u-night/backgrounds/." \
               "$ROOTFS/home/omarchy/.config/omarchy/themes/wii-u-night/backgrounds/"
    sudo chroot "$ROOTFS" chown -R omarchy:omarchy /home/omarchy/.config/omarchy/themes/wii-u-night
fi

# Run omarchy-theme-set inside chroot as omarchy user to generate default Wii U Night themed configs
echo "=== 5. Generating default Wii U Night theme state for omarchy user ==="
sudo chroot --userspec=omarchy:omarchy "$ROOTFS" /bin/bash -lc '
export HOME=/home/omarchy
export USER=omarchy
export OMARCHY_PATH=/usr/share/omarchy
export XDG_RUNTIME_DIR=/tmp/omarchy-seed-runtime
mkdir -p "$XDG_RUNTIME_DIR"
omarchy-theme-set "Wii U Night" || omarchy-theme-set "Tokyo Night" || true
rm -rf "$XDG_RUNTIME_DIR"
ls -la "$HOME/.local/state/omarchy/current/" "$HOME/.local/state/omarchy/current/theme/"
'

# Refresh fontconfig cache inside rootfs
sudo chroot "$ROOTFS" /usr/bin/fc-cache -f

echo "=== Stock Omarchy 4.6.1 desktop installation COMPLETE! ==="
du -sh "$ROOTFS"
