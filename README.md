# Omarchy for Wii U

**Full hardware-accelerated [Omarchy Linux](https://omarchy.org) running bare-metal on a Nintendo Wii U.**

3-core PowerPC Espresso SMP · Hardware-accelerated Latte GPU7 (Mesa 26.3.3 OpenGL 3.2 / GLES 3.0) · Hyprland Wayland compositor · Dual-head TV + GamePad display · Dual-channel HDMI & GamePad speaker audio · Native Wii U GamePad bar plugin with live battery, backlight, display modes, hardware symbol pairing, and touchscreen control.

🌐 **Website & Downloads:** [ravensclawx.github.io/omarchy-wiiu](https://ravensclawx.github.io/omarchy-wiiu/)  
📦 **SD Card Image:** [Latest Release](https://github.com/ravensclawx/omarchy-wiiu/releases/latest)

---

![Omarchy running on Nintendo Wii U with Hardware OpenGL, Dual Audio, and Native Wii U GamePad Plugin](docs/assets/gamepad-plugin.png)

## What Works

| Subsystem | Status | Details |
| --- | --- | --- |
| **CPU (Espresso)** | ✅ Working | All 3 PowerPC 750CL-derived cores @ 1.24 GHz (Big-Endian PPC32 SMP) |
| **GPU (Latte GPU7 / RV770)** | ✅ HW Accelerated | Custom `radeon` KMS + Mesa 26.3.3 R600g (OpenGL 3.2 Core / OpenGL ES 3.0), Hyprland 0.57.2 |
| **TV Display (`HDMI-A-1`)** | ✅ Working | 1280×720 @ 60 Hz hardware page-flipping |
| **GamePad Display (`LVDS-1`)** | ✅ Working | 854×480 @ 60 Hz — **Mirror TV**, **Extend** (below TV), **Screen Off**, and **Power-Saving Mode** |
| **Audio** | ✅ Dual-Channel | Simultaneous **Wii U TV (HDMI)** (`WiiUTV`) and **Wii U GamePad Speakers / Headphone Jack** (`WiiUGamePad`) via PipeWire/WirePlumber |
| **Wii U GamePad Controls** | ✅ Working | Full buttons/sticks/triggers (official Nintendo SDL2 mapping), battery status, 5-level backlight, WPS pairing with native ♠ ♥ ♦ ♣ symbols |
| **GamePad Touchscreen** | ✅ Working | Resistive touch exposed as an absolute pointer (`BTN_LEFT` clicks + smooth drags), auto-bound to `HDMI-A-1` in Mirror or `LVDS-1` in Extend |
| **Wi-Fi & Bluetooth** | ✅ Working | Onboard Broadcom Wi-Fi & Bluetooth via NetworkManager / BlueZ |
| **Omarchy Desktop** | ✅ Working | Full `omarchy-shell` (Quickshell), Tokyo Night + live theme switching, `foot`, `Folio`, `Omacalc`, `Plain`, native `wiiu.gamepad` bar plugin |

![Omarchy fastfetch on Nintendo Wii U](docs/assets/hero-fastfetch.png)

---

## Quick Start (3 Steps)

### Requirements
- A Nintendo Wii U with homebrew access (**Aroma**, **Tiramisu**, or **EnvironmentLoader** / `fw_img_payload`)
- An **8 GB or larger** SD / microSD card (UHS-I / A2 recommended; partition 2 automatically expands to fill the entire card on first boot)
- A **USB keyboard and mouse** plugged into the Wii U's USB ports

### 1. Download the SD Image
Grab `omarchy-wiiu-sd.img.xz` from the [Releases page](https://github.com/ravensclawx/omarchy-wiiu/releases/latest) (verify with `SHA256SUMS.txt` if desired).

### 2. Flash to an SD Card
Flash `omarchy-wiiu-sd.img.xz` directly (no manual decompression required) using **Balena Etcher**, **Raspberry Pi Imager** (*Use custom*), or `dd`:

```bash
xzcat omarchy-wiiu-sd.img.xz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
```

> **Note:** Replace `/dev/sdX` with your SD card device. The image includes two partitions:
> - **Partition 1 (FAT32, 256 MB):** Wii U bootloader (`fw.img`, `wiiu/payload.elf`, `linux/dtbImage.wiiu`, `linux/boot.cfg`)
> - **Partition 2 (ext4, auto-expands on first boot):** Full ArchPower PPC32 + Omarchy root filesystem

### 3. Boot on Your Wii U
1. Insert the flashed SD card into your Wii U.
2. Launch `fw_img_payload` / `fw.img` through your Wii U homebrew loader (Aroma / Tiramisu / EnvironmentLoader).
3. Select **Omarchy Linux (Wii U 3-Core SMP)** at the `linux-loader` menu (it boots automatically after a few seconds).
4. First boot automatically expands the root filesystem and drops you straight into the Omarchy desktop!

### Default Credentials
- **User:** `omarchy` / **Password:** `omarchy` (auto-logs in on `tty1`, `wheel` sudo access)
- **Root:** `root` / **Password:** `omarchy`
- Change your passwords after connecting to Wi-Fi (`passwd`).

---

## Using the Wii U GamePad Plugin

Click the **Wii U GamePad icon** in the top-right Omarchy bar (or run `omarchy-shell wiiu.gamepad toggle`) to open the control panel:

- **Battery & Status:** Real-time charge percentage and charging/battery state from the DRH HID power supply.
- **Backlight (1–5) & Turn Off Display:** Adjusts GamePad LCD brightness directly over DRH; *Turn Off Display* puts the LCD to sleep while keeping buttons active (press any button to wake).
- **Power-Saving Mode:** Toggles the GamePad's hardware power-saving backlight curve.
- **GamePad Screen:** Switch live between **Mirror TV**, **Extend** (854×480 workspace positioned directly below your 1280×720 TV), or **Off**. Touchscreen mapping follows automatically.
- **Pair GamePad:** Initiates bare-metal WPS pairing with the Wii U's real 4-symbol sequence (♠ ♥ ♦ ♣).

![Tiled Omarchy desktop apps running natively on Wii U](docs/assets/desktop-apps.png)

---

## How It Works (Engineering Highlights)

This port builds on top of `linux-wiiu` (`rewrite-6.6` + `rewrite-6.6-smp`) and **ArchPower** (Big-Endian PPC32), adding custom kernel, compositor, and userspace engineering to make a 2012 PowerPC console run a modern GPU-accelerated Wayland desktop:

1. **Latte GPU7 (RV770) Hardware Acceleration (`patches/linux-wiiu/`):**
   Reverse-engineered Nintendo's `tcl.rpl`/`gx2.rpl` command submission & ring init — fixing `SURFACE_SYNC` flags (`ENGINE_ME` + `SH_ACTION_ENA`), `EVENT_WRITE`, RV770 `max_backends=2`, safe CRTC vblank/flip draining when hot-switching `LVDS-1`, and big-endian TTM/DRM handling so Mesa 26.3.3 `r600g` runs OpenGL 3.2 Core smoothly without GPU lockups.
2. **Dual-Channel Latte DSP Audio (`sound/ppc/gcn-ai.c`):**
   Upgraded `snd-gcn` to drive both Latte DSP DMA channels concurrently under a shared spinlock — exposing **Card 0 (`WiiUTV` — HDMI)** and **Card 1 (`WiiUGamePad` — GamePad Speakers/Headphones)** simultaneously at 48 kHz S16_BE.
3. **Big-Endian Wayland Compositing (`patches/hyprgraphics/`, `patches/hyprland/`):**
   Added PPC32 big-endian DRM pixel-format swizzles to `hyprgraphics`, ported Omarchy's `held-pointer-without-keyboard-focus` fix to Hyprland so bar widgets drag off cleanly onto empty workspaces, and added per-output pointer binding for the GamePad touchscreen.
4. **Bare-Metal GamePad Control (`src/wiiu-drc-ctl/`, `src/plugins/wiiu.gamepad/`, `hid-wiiu-drc.c`):**
   Direct DRH userspace control over the Wii U's internal 5 GHz GamePad radio (brightness, power-saving, display sleep/wake, native symbol WPS pairing) paired with a custom Omarchy Quickshell bar widget and a resistive-debounced absolute-pointer touchscreen driver.

---

## Repository Layout

```text
├── Dockerfile.builder              # Cross-compilation container (PPC32 + ARM)
├── patches/
│   ├── linux-wiiu/                 # Kernel 6.6.106 Latte GPU7, SMP, dual audio, DRC touch
│   ├── hyprland/                   # Held pointer focus + GamePad pointer output binding
│   └── hyprgraphics/               # Big-endian PPC32 DRM format swizzles
├── src/
│   ├── wiiu-drc-ctl/               # Bare-metal Wii U GamePad DRH CLI controller
│   └── plugins/wiiu.gamepad/       # Omarchy Quickshell bar widget & popup panel
├── configs/                        # WirePlumber audio names, SDL2 mapping, Hyprland monitors, first-boot expand
├── scripts/                        # Rootfs bootstrap, Omarchy install, and SD image builder
└── docs/                           # GitHub Pages showcase website
```

---

## Credits & Acknowledgments

- **[Omarchy](https://omarchy.org)** — for the desktop, shell, themes, and apps
- **[linux-wiiu](https://gitlab.com/linux-wiiu)** — Ash Logan, Emmanuel Gil Peyrot, and contributors for Wii U Linux kernel, `linux-loader`, and DRH reverse engineering
- **[ArchPower](https://archpower.k1ss.org)** — for keeping Big-Endian 32-bit PowerPC Arch Linux alive
- **Wii U Homebrew / Aroma / Tiramisu** — for `fw_img_payload` and Wii U system documentation
- **Hyprland, Quickshell, and Mesa R600g** communities

## License

Scripts, `wiiu-drc-ctl`, and the `wiiu.gamepad` plugin are licensed under the [MIT License](LICENSE). Kernel patches under `patches/linux-wiiu/` are licensed under **GPL-2.0-only**; patches under `patches/hyprland/` and `patches/hyprgraphics/` follow **BSD-3-Clause**.
