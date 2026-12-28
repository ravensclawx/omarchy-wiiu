# Omarchy for Wii U

**Full hardware-accelerated [Omarchy Linux](https://omarchy.org) running bare-metal on a Nintendo Wii U.**

3-core PowerPC Espresso SMP · Hardware-accelerated Latte GPU7 (Mesa 26.3.3 OpenGL 3.2 / GLES 3.0) · Hyprland Wayland compositor · Dual-head TV + GamePad display · Dual-channel HDMI & GamePad speaker audio · **HOME-button GamePad Touch Keyboard & Trackpad Deck** · **Wii U Night** custom theme · Seamless start-to-finish Omarchy boot splash.

🌐 **Website & Downloads:** [ravensclawx.github.io/omarchy-wiiu](https://ravensclawx.github.io/omarchy-wiiu/)  
📦 **SD Card Image:** [Latest Release (v1.1.0)](https://github.com/ravensclawx/omarchy-wiiu/releases/latest)

---

![Omarchy running on Nintendo Wii U with Wii U Night theme and Native GamePad Plugin](docs/assets/gamepad-plugin.png)

## What's New in v1.1.0

- **GamePad Touch Keyboard & Trackpad Deck (`HOME` button):** Press the physical **HOME** button on the Wii U GamePad at any time to summon an instant (`~20 ms`) Wayland virtual keyboard and trackpad right on the GamePad screen — **Split**, **Trackpad**, and **Keyboard** modes, hardware `L`/`ZL` left-click, `R`/`ZR` right-click, right-stick scroll, and zero window focus steal. Works seamlessly in both **Extend** and **Mirror TV** modes, so you can drive Omarchy with zero USB peripherals attached.
- **Wii U Night Default Theme:** Signature Kyoto Twilight Wii U wallpaper paired with the Tokyo Night color palette across Hyprland, Quickshell, `foot`, and native Omarchy apps.
- **Seamless Omarchy Boot Splash:** Custom key-free unencrypted `fw.img` bootloader + dual-head DRM/KMS `wiiu-boot-splash` (`1280×720` TV + `854×480` GamePad) handing straight into Quickshell — zero kernel console text or flicker from power-on to desktop.
- **Deep Espresso L2 & Quickshell Performance Tuning:** Asymmetric PowerPC Espresso cache affinity pins **Hyprland** to **CPU 1** (the 2 MiB L2 core) while isolating background daemons & IRQs to **CPU 0** (512 KiB L2); `QSG_RENDER_LOOP=basic` trims ~50 MiB of RAM (desktop idles at **~353 MiB / 1.73 GiB**) and cuts menu summon latency from `150 ms → 12 ms`; `foot-server` launches terminals in `~54 ms` — all with zero eye candy removed.
- **Refined `wiiu.gamepad` Bar Plugin & `wiiu-drc-ctl`:** Defaults to **Extend** mode (`Extend` / `Mirror TV` / `Off`, where `Off` sleeps the GamePad LCD with instant wake on any button), backlight IR-sag-compensated stationary battery gauge, direct Hyprland Unix socket IPC (`~14 ms` status), and `HandlePowerKey=ignore` to prevent accidental shutdowns on power/unplug events.

## What Works

| Subsystem | Status | Details |
| --- | --- | --- |
| **CPU (Espresso)** | ✅ Working | All 3 PowerPC 750CL-derived cores @ 1.24 GHz (Big-Endian PPC32 SMP) with asymmetric 2 MiB / 512 KiB L2 core pinning |
| **GPU (Latte GPU7 / RV770)** | ✅ HW Accelerated | Custom `radeon` KMS + Mesa 26.3.3 R600g (OpenGL 3.2 Core / OpenGL ES 3.0), Hyprland 0.57.2 |
| **TV Display (`HDMI-A-1`)** | ✅ Working | 1280×720 @ 60 Hz hardware page-flipping |
| **GamePad Display (`LVDS-1`)** | ✅ Working | 854×480 @ 60 Hz — **Extend** (default, below TV), **Mirror TV**, **Off** (LCD standby, press any button to wake), and **Power-Saving Mode** |
| **GamePad Touch Deck** | ✅ Working | Press **HOME** on the GamePad for instant Wayland virtual keyboard + trackpad (Split / Trackpad / Keyboard modes, hardware shoulder clicks & stick scroll) |
| **Audio** | ✅ Dual-Channel | Simultaneous **Wii U TV (HDMI)** (`WiiUTV`) and **Wii U GamePad Speakers / Headphone Jack** (`WiiUGamePad`) via PipeWire/WirePlumber |
| **Wii U GamePad Controls** | ✅ Working | Full buttons/sticks/triggers (official Nintendo SDL2 mapping), IR-compensated stationary battery status, 5-level backlight, WPS pairing with native ♠ ♥ ♦ ♣ symbols |
| **GamePad Touchscreen** | ✅ Working | Resistive touch exposed as an absolute pointer (`BTN_LEFT` clicks + smooth drags), auto-bound to `LVDS-1` in Extend or `HDMI-A-1` in Mirror |
| **Boot Experience** | ✅ Seamless | Key-free unencrypted `fw.img` + dual-head DRM/KMS `wiiu-boot-splash` → Omarchy desktop with zero boot console text |
| **Wi-Fi & Bluetooth** | ✅ Working | Onboard Broadcom Wi-Fi & Bluetooth via NetworkManager / BlueZ |
| **Omarchy Desktop** | ✅ Working | Full `omarchy-shell` (Quickshell), **Wii U Night** default theme + live theme switching, `foot`, `Folio`, `Omacalc`, `Plain`, native `wiiu.gamepad` bar plugin |

![Omarchy GamePad Touch Keyboard and Trackpad Deck on LVDS-1](docs/assets/gamepad-deck.png)

---

## Quick Start (3 Steps)

### Requirements
- A Nintendo Wii U with homebrew access (**Aroma**, **Tiramisu**, or **EnvironmentLoader** / `fw_img_payload`)
- An **8 GB or larger** SD / microSD card (UHS-I / A2 recommended; partition 2 automatically expands to fill the entire card on first boot)
- *(Optional)* A **USB keyboard and mouse** — or just use the built-in **HOME-button GamePad Touch Keyboard & Trackpad Deck** right out of the box!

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
3. Watch the seamless Omarchy boot splash carry straight from Starbuck ARM loader → Latte DRM KMS → Hyprland desktop (first boot automatically expands the root partition to fill your SD card).

### Default Credentials
- **User:** `omarchy` / **Password:** `omarchy` (auto-logs in on `tty1`, `wheel` sudo access)
- **Root:** `root` / **Password:** `omarchy`
- Change your passwords after connecting to Wi-Fi (`passwd`).

---

## Using the Wii U GamePad Plugin & Touch Deck

### GamePad Bar Plugin
Click the **Wii U GamePad icon** in the top-right Omarchy bar (or run `omarchy-shell wiiu.gamepad toggle`) to open the control panel:

- **Battery & Status:** Real-time, backlight-compensated charge percentage and charging/battery state from the DRH HID power supply.
- **Backlight (1–5) & Power-Saving Mode:** Adjusts GamePad LCD brightness directly over DRH and toggles the hardware power-saving backlight curve without causing battery readout dips.
- **GamePad Screen:** Switch live between **Extend** (default — 854×480 workspace positioned directly below your 1280×720 TV), **Mirror TV**, or **Off** (LCD standby; press any GamePad button to wake instantly). Touchscreen mapping follows automatically.
- **Pair GamePad:** Initiates bare-metal WPS pairing with the Wii U's real 4-symbol sequence (♠ ♥ ♦ ♣).

### GamePad Touch Keyboard & Trackpad Deck
Press the **HOME** button on the Wii U GamePad to toggle the native full-screen input deck on `LVDS-1`:

- **Modes:** Switch on the fly between **Split** (trackpad + full QWERTY keyboard), **Trackpad** (large precision touchpad), and **Keyboard** (full-size touch keys) — tap the top tabs or press **Y** on the GamePad.
- **Hardware Controls:** `L`/`ZL` left-click, `R`/`ZR` right-click, **Right Stick** smooth scrolling, tap-to-click & double-tap-to-drag, plus quick **Menu**, **Term**, and **Close** action buttons.
- **Zero Focus Steal:** Uses native Wayland `zwp_virtual_keyboard_v1` and `zwlr_virtual_pointer_v1`, sending keystrokes and pointer movement directly to whatever window is focused on the TV.

![Omarchy fastfetch on Nintendo Wii U](docs/assets/hero-fastfetch.png)

![Tiled Omarchy desktop apps running natively on Wii U](docs/assets/desktop-apps.png)

---

## How It Works (Engineering Highlights)

This port builds on top of `linux-wiiu` (`rewrite-6.6` + `rewrite-6.6-smp`) and **ArchPower** (Big-Endian PPC32), adding custom kernel, bootloader, compositor, and userspace engineering to make a 2012 PowerPC console run a modern GPU-accelerated Wayland desktop:

1. **Latte GPU7 (RV770) Hardware Acceleration (`patches/linux-wiiu/`):**
   Reverse-engineered Nintendo's `tcl.rpl`/`gx2.rpl` command submission & ring init — fixing `SURFACE_SYNC` flags (`ENGINE_ME` + `SH_ACTION_ENA`), `EVENT_WRITE`, RV770 `max_backends=2`, safe CRTC vblank/flip draining when hot-switching `LVDS-1`, and big-endian TTM/DRM handling so Mesa 26.3.3 `r600g` runs OpenGL 3.2 Core smoothly without GPU lockups.
2. **Dual-Channel Latte DSP Audio (`sound/ppc/gcn-ai.c`):**
   Upgraded `snd-gcn` to drive both Latte DSP DMA channels concurrently under a shared spinlock — exposing **Card 0 (`WiiUTV` — HDMI)** and **Card 1 (`WiiUGamePad` — GamePad Speakers/Headphones)** simultaneously at 48 kHz S16_BE.
3. **Asymmetric Espresso L2 Cache & Compositor Tuning:**
   The Wii U's Espresso CPU has **512 KiB L2** on Cores 0 & 2 and **2 MiB L2** on Core 1. Pinning Hyprland to Core 1 (`nice -12`), interactive UI (`quickshell` with `QSG_RENDER_LOOP=basic`, `foot-server`, `Xwayland`) to Cores 2 & 1, and background daemons + IRQs to Core 0 delivers desktop-class responsiveness at ~353 MiB idle RAM.
4. **Key-Free Seamless Boot Splash (`patches/linux-loader/`, `src/wiiu-boot-splash/`):**
   Builds an unencrypted homebrew ancast `fw.img` (`hb_flags = 0x0001`, zero Nintendo keys required) that paints the Omarchy wordmark across both TV and GamePad framebuffers, followed immediately by a dual-head `libdrm` KMS splash daemon (`wiiu-boot-splash`) in little-endian `XRGB8888` that hands off cleanly to Hyprland.
5. **Big-Endian Wayland Compositing (`patches/hyprgraphics/`, `patches/hyprland/`):**
   Added PPC32 big-endian DRM pixel-format swizzles to `hyprgraphics`, ported Omarchy's `held-pointer-without-keyboard-focus` fix to Hyprland so bar widgets drag off cleanly onto empty workspaces, and added per-output pointer binding for the GamePad touchscreen.
6. **Bare-Metal GamePad Control & Touch Deck (`src/wiiu-drc-ctl/`, `src/wiiu-gamepad-deck/`, `src/plugins/wiiu.gamepad/`):**
   Direct DRH radio control with backlight-compensated battery telemetry and direct Hyprland Unix socket IPC (`~14 ms`), paired with a native `wiiu-gamepad-deck` Wayland virtual-keyboard/pointer daemon + `DeckOverlay.qml` triggered by the physical **HOME** button.

---

## Repository Layout

```text
├── Dockerfile.builder              # Cross-compilation container (PPC32 + ARM)
├── patches/
│   ├── linux-wiiu/                 # Kernel 6.6.106 Latte GPU7, SMP, dual audio, DRC touch
│   ├── linux-loader/               # Key-free unencrypted fw.img + Omarchy boot splash
│   ├── hyprland/                   # Held pointer focus + GamePad pointer output binding
│   └── hyprgraphics/               # Big-endian PPC32 DRM format swizzles
├── src/
│   ├── wiiu-drc-ctl/               # Bare-metal Wii U GamePad DRH CLI & Hyprland IPC controller
│   ├── wiiu-gamepad-deck/          # HOME-button Wayland virtual keyboard + virtual pointer daemon
│   ├── wiiu-boot-splash/           # Dual-head libdrm KMS Omarchy boot splash
│   └── plugins/wiiu.gamepad/       # Omarchy Quickshell bar widget, popup panel & DeckOverlay
├── configs/                        # Wii U Night theme, WirePlumber audio names, Hyprland monitors, first-boot expand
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

Scripts, `wiiu-drc-ctl`, `wiiu-gamepad-deck`, `wiiu-boot-splash`, and the `wiiu.gamepad` plugin are licensed under the [MIT License](LICENSE). Kernel patches under `patches/linux-wiiu/` are licensed under **GPL-2.0-only**; `linux-loader` patches follow **GPL-2.0**; patches under `patches/hyprland/` and `patches/hyprgraphics/` follow **BSD-3-Clause**.
