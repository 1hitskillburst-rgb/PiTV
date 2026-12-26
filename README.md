# PiTV

**An ultra-lightweight, controller-first 10-foot TV operating environment for Raspberry Pi 5 (8 GB).**

PiTV turns a fresh **Raspberry Pi OS Lite (64-bit)** install into a fast-booting (~<15 s), low-memory (<600 MB idle excluding browser tabs) living-room appliance. It boots directly on `tty1` into a minimal Wayland session (`labwc`) running **Brave** as the single internet application, driven entirely by a Bluetooth **Xbox Wireless Controller**.

---

## Architecture Overview

| Component | Purpose | Language / Stack |
|---|---|---|
| **Compositor** | Single-app fullscreen Wayland shell + `wlr-layer-shell-v1` support | `labwc` + `wvkbd` (OSK) + `wlr-randr` |
| **Controller Daemon (`pitvd`)** | `epoll` + `inotify` `evdev` reader → virtual mouse/keyboard via `/dev/uinput`, Pointer & UI modes | Pure C (`libc` + Linux headers) |
| **Local Helper (`pitv-ctl`)** | Serves static launcher & exposes `127.0.0.1`-only, token-protected system API (`nmcli`, `bluetoothctl`, `wpctl`, `wlr-randr`, `systemctl`) | Pure C (`libc` + POSIX) |
| **10-Foot Launcher** | Fullscreen dark tile launcher, clock, status bar, settings & Guide overlay | Static HTML / CSS / Vanilla JS |
| **Browser** | Brave (`arm64` official apt repo) with managed policies, Shields locked ON, telemetry/bloat stripped | `brave-browser` (`--start-fullscreen`) |
| **Audio / Network / BT** | Headless PipeWire HDMI audio + BlueZ + NetworkManager | `pipewire`, `wireplumber`, `bluez`, `network-manager` |

### Important Hardware & Software Caveats

1. **Compositor (`labwc` vs `cage`):** `cage` does not implement `wlr-layer-shell-v1`, so Wayland on-screen keyboards (`wvkbd`) cannot render over Brave under `cage`. PiTV uses `labwc` configured as a borderless single-window kiosk (~15–20 MB extra RAM over `cage`) so `wvkbd` works system-wide on any website.
2. **Video Hardware Decode on Raspberry Pi 5:** The BCM2712 SoC only has a **stateless V4L2 HEVC (H.265)** hardware decoder—there is **no** hardware decode for H.264, VP9, or AV1, and stock Linux Brave/Chromium does not bridge VA-API to Pi 5's stateless HEVC block. 1080p60 YouTube (VP9/AV1/H.264) plays via **software decode** on the 4× Cortex-A76 cores; an active cooler is strongly recommended.
3. **Widevine DRM (`libwidevinecdm0`):** Raspberry Pi OS provides Widevine **L3 (software CDM)** via `libwidevinecdm0`, which PiTV links into Brave by default (toggleable with `--no-widevine`). Under L3 on Linux ARM64, services like Netflix, Disney+, and Prime Video are capped at **720p (or SD)** and may still reject Brave or Linux user-agents.

---

## Flashing & First-Boot Walkthrough

### Option A: Install on Raspberry Pi OS Lite (64-bit)
1. Flash **Raspberry Pi OS Lite (64-bit, Debian Bookworm or newer)** to a microSD card or NVMe SSD using [Raspberry Pi Imager](https://www.raspberrypi.com/software/).
2. In Raspberry Pi Imager OS Customisation:
   - Set hostname (e.g. `pitv`), create your user (e.g. `pitv` or `pi`), configure Wi-Fi (or plug in Ethernet), and enable **SSH**.
3. Boot the Pi 5, SSH in, and run:
   ```bash
   git clone https://github.com/1hitskillburst-rgb/PiTV.git
   cd PiTV
   sudo ./install.sh
   ```
4. Reboot when prompted:
   ```bash
   sudo reboot
   ```
5. On next boot, `tty1` logs in automatically into `labwc` + Brave showing the PiTV Launcher.

### Option B: Build a Pre-Configured Image (`pi-gen`)
See [`pi-gen/README.md`](pi-gen/README.md) to bake PiTV directly into a flashable `.img` using the PiTV `pi-gen` stage.

### Installer Flags (All Idempotent)
| Flag | Default | Description |
|---|---|---|
| `--with-xpadneo` | Off | Install `xpadneo` via DKMS instead of relying on in-kernel `hid_microsoft` + `disable_ertm=Y` |
| `--no-widevine` | Off | Skip installing/linking `libwidevinecdm0` |
| `--with-cec` | Off | Enable `cec-utils` HDMI-CEC TV power sync |
| `--no-unattended-upgrades` | Off | Disable automatic security + Brave apt updates |
| `--reset-config` | Off | Overwrite existing `/etc/pitv/*.conf` and `tiles.json` |
| `--user <name>` | `$SUDO_USER` / `pitv` | Target desktop/kiosk user account |

---

## Controller Pairing

### Prerequisites for Xbox Series X|S & One S Controllers
- **Update controller firmware first** via the Xbox Accessories app on Windows or an Xbox console. Outdated Series X|S BLE firmware commonly causes connect/disconnect loops on Linux.
- PiTV sets `disable_ertm=Y` and `JustWorksRepairing = always` / `FastConnectable = true` in BlueZ, using the in-kernel `hid_microsoft` driver by default (zero DKMS overhead). Pass `--with-xpadneo` to `install.sh` if your controller still has BLE quirks.

### Pairing Methods
1. **CLI (`pitv-pair`):**
   - Press the **Xbox button** to turn the controller ON (logo blinks *slowly* — NOT pairing mode yet).
   - Hold the small **Pair button on the top edge** (next to USB-C / LB) for **3 seconds** until the Xbox logo flashes **FAST**.
   - Run over SSH:
     ```bash
     sudo pitv-pair
     ```
2. **Launcher UI (Guided 4-Step Wizard):**
   - Click **Pair Controller** in the left sidebar or Quick Actions row, put the controller into **fast-blinking** pairing mode, and select **Scan & Pair Xbox Controller** to see live pairing progress.

> **Compatibility & Troubleshooting:**
> - **Pre-2016 Xbox One controllers** do not have Bluetooth — use a USB cable or Xbox Wireless Adapter.
> - **Already paired?** Just tap the Xbox button once (don't hold Pair) to reconnect in ~2 seconds.
> - **Mouse/controller/API issues?** Run `sudo pitv-doctor` over SSH or open **Settings → Diagnostics** in the launcher.

---

## Default Button Map

`pitvd` supports two modes—**Pointer Mode** (default in websites) and **UI Mode** (default in the PiTV Launcher and Overlay)—and auto-switches when the Launcher/Overlay gains or loses focus.

| Button / Input | Pointer Mode (Websites) | UI Mode (Launcher / Overlay) |
|---|---|---|
| **Left Stick** | Mouse cursor (radial deadzone + accel curve) | Mouse cursor (or focus fallback) |
| **LB + Left Stick** | Precision slow mouse cursor | Precision slow mouse cursor |
| **RB** | Browser Forward (`Alt+Right`) | Browser Forward (`Alt+Right`) |
| **Right Stick** | Smooth scroll (vertical & horizontal) | Smooth scroll |
| **D-Pad** | Arrow keys (`Up/Down/Left/Right`) | Spatial / UI navigation (`Up/Down/Left/Right`) |
| **LB + D-Pad Up / Down** | System volume Up / Down (`wpctl`) | System volume Up / Down (`wpctl`) |
| **LB + D-Pad Left / Right** | `Shift+Tab` / `Tab` | `Shift+Tab` / `Tab` |
| **A** | Left mouse click | Activate / Open (`Enter` or click) |
| **B** | Browser Back (`Alt+Left`) | Back / Close overlay (`Escape` / `Alt+Left`) |
| **X** | Right mouse click | Context click |
| **Y** | Toggle on-screen keyboard (`wvkbd`) | Toggle on-screen keyboard (`wvkbd`) |
| **LB + Y** | Focus address bar (`Ctrl+L`) | Focus address bar (`Ctrl+L`) |
| **LT / RT** | Page Up / Page Down | Page Up / Page Down |
| **Menu (Start)** | Return to PiTV Launcher (`Alt+Home`) | Focus Home / Settings |
| **View (Select)** | Reload page (`Ctrl+R`) | Refresh launcher status |
| **LS + RS (Click both sticks)** | Toggle Pointer ↔ UI mode manually | Toggle UI ↔ Pointer mode manually |
| **Guide (Xbox) — Tap** | Open / Toggle PiTV Overlay Menu | Close Overlay / Return to Launcher |
| **Guide (Xbox) — Hold 3s** | Open Power Menu (Reboot / Shutdown) | Open Power Menu (Reboot / Shutdown) |

---

## Configuration Files

| File | Purpose |
|---|---|
| `/etc/pitv/pitv.conf` | Runtime toggles: user, Brave zoom scale, port, CEC, unattended-upgrades |
| `/etc/pitv/mapping.conf` | Deadzone, sensitivity, precision scale, scroll speed, and button overrides for `pitvd` |
| `/var/lib/pitv/tiles.json` (symlinked at `/etc/pitv/tiles.json`) | Launcher bookmark tiles (name, `http://`/`https://` URL, icon/color, badge) |
| `/etc/pitv/extensions.conf` | List of Chrome Web Store extension IDs to force-install via Brave policy |
| `/etc/pitv/api.token` | Auto-generated 256-bit bearer token shared between `pitv-ctl` and the local launcher |
| `/etc/brave/policies/managed/pitv-policy.json` | Generated Brave managed policy (Shields, cookies, debloat, `ExtensionInstallForcelist`) |

---

## Adding or Editing Tiles

Edit `/etc/pitv/tiles.json` (no rebuild or restart required—just reload the launcher with **View**):

```json
[
  { "name": "YouTube", "url": "https://www.youtube.com/tv", "color": "#ff0033", "badge": "YT" },
  { "name": "Jellyfin", "url": "http://jellyfin.local:8096", "color": "#00a4dc", "badge": "JF" }
]
```

Or add/remove tiles directly from **Settings → Edit Tiles** inside the Launcher UI.

> **Password Storage Trade-off (`--password-store=basic`):** Because PiTV runs without a desktop keyring daemon (GNOME Keyring / KWallet), Brave is launched with `--password-store=basic`. Any site passwords you choose to save in Brave are stored unencrypted inside `/var/lib/pitv/brave-profile`. Avoid saving sensitive credentials or add `"PasswordManagerEnabled": false` to `/etc/brave/policies/managed/pitv-policy.json` if you prefer disabling password saving.

---

## Updating

```bash
cd /path/to/PiTV
git pull
sudo ./install.sh
```

`install.sh` is idempotent: it recompiles `pitvd` and `pitv-ctl`, updates launcher assets and systemd units, preserves your customized `/etc/pitv/tiles.json` and `/etc/pitv/mapping.conf` unless `--reset-config` is passed, and regenerates the Brave extension policy from `/etc/pitv/extensions.conf`.

System security packages and Brave Browser are updated automatically if `unattended-upgrades` is enabled (disable anytime with `sudo dpkg-reconfigure -plow unattended-upgrades` or `sudo systemctl disable --now unattended-upgrades`).

---

## Uninstalling / Reverting

Run the uninstall script to stop PiTV services, restore `getty@tty1`, remove `/etc/brave/policies/managed/pitv-policy.json`, restore sysctl/swap defaults, and optionally remove installed packages and `/var/lib/pitv`:

```bash
sudo ./uninstall.sh
```

---

## Repository Layout

```text
PiTV/
├── pitvd/          # C evdev -> uinput controller daemon + Makefile + simulated test harness
├── pitv-ctl/       # C 127.0.0.1-only token-protected launcher server + system helper
├── launcher/       # Static HTML/CSS/JS 10-foot UI launcher & Guide overlay
├── config/         # Systemd units, labwc config, Brave policies, mapping.conf, tiles.json, sysctl
├── scripts/        # pitv-session, pitv-pair, pitv-power, bench.sh
├── pi-gen/         # Optional pi-gen stage to build a flashable PiTV SD/NVMe image
├── docs/           # Architecture notes, Brave flags/DRM details, troubleshooting
├── install.sh      # Idempotent installer for Raspberry Pi OS Lite (64-bit)
├── uninstall.sh    # Clean revert script
└── BENCHMARKS.md   # Measurement methodology & benchmark results
```
