# PiTV Architecture & Technical Notes

## 1. Wayland Compositor (`labwc` + `wvkbd`)
- `cage` was evaluated first, but `cage` intentionally omits `wlr-layer-shell-v1`. Because Wayland virtual keyboards (`wvkbd`, `squeekboard`) require `wlr-layer-shell-v1` to anchor above fullscreen applications, `wvkbd` cannot display under `cage`.
- `labwc` (~30–50 MB RSS) provides `wlr-layer-shell-v1`, allowing `wvkbd` to slide up cleanly over Brave when pressing **Y**, while `config/labwc/rc.xml` removes window decorations (`serverDecoration="no"`) and forces Brave fullscreen.
- Brave is launched with `--start-fullscreen` rather than `--kiosk` so the extension toolbar remains accessible when moving the pointer to the top edge or via `brave://extensions` opened from the Guide overlay or Settings (`POST /api/open`).

## 2. Controller Daemon (`pitvd`) & Mode Auto-Switching
- `pitvd` is pure C (`libc` + Linux `evdev`/`uinput`/`epoll`/`inotify`/`timerfd`/`signalfd`) running as an unprivileged `pitvd` system user (`SupplementaryGroups=input` + `/etc/udev/rules.d/99-pitv-uinput.rules`, `Nice=-5`).
- **Zero idle CPU:** When all sticks are within radial deadzone and the Guide button is not held, the 125 Hz `timerfd` is disarmed; `pitvd` blocks indefinitely inside `epoll_wait`.
- **Xbox BLE `hid_microsoft` compatibility:** Handles both `BTN_MODE`/`BTN_SELECT`/`ABS_Z`/`ABS_RZ` (`xpad`/`xpadneo`) and `KEY_HOMEPAGE`/`KEY_BACK`/`ABS_BRAKE`/`ABS_GAS` (stock BlueZ `hid_microsoft`) while grabbing physical gamepads (`EVIOCGRAB`) and tracking per-input virtual keycodes to avoid stuck keys on release or disconnect.
- **Hotplug & Virtual Devices:** `inotify` on `/dev/input` opens new `event*` devices matching `BTN_SOUTH` + `ABS_X`/`ABS_Y` (ignoring its own `PiTV Virtual Keyboard`, `PiTV Virtual Mouse`, and legacy `PiTV Virtual Input`). `pitvd` creates **two separate `BUS_USB` `/dev/uinput` devices** (`PiTV Virtual Keyboard` and `PiTV Virtual Mouse`) so `udev`/`libinput` classify them cleanly as `ID_INPUT_KEYBOARD=1` and `ID_INPUT_MOUSE=1`.
- **Auto-switching:** `launcher/app.js` notifies `pitv-ctl` (`POST /api/mode`) on window `focus`/`blur`/`visibilitychange`, and `pitv-ctl` sends `"ui"` or `"pointer"` over `/run/pitv/pitvd.sock` (`0660`, owned `pitvd:@PITV_USER@`). Pressing **LS + RS** toggles modes manually at any time.

## 3. Brave Flags, Video Decode, & Widevine DRM
- **Hardware decode on Pi 5 (BCM2712):** Pi 5 has a stateless V4L2 **HEVC (H.265)** decoder only—no hardware H.264, VP9, or AV1 decode. Stock Linux Brave/Chromium lacks a VA-API bridge to Pi 5's stateless HEVC driver, so `--enable-features=VaapiVideoDecoder` stays software-only and is omitted. `--ignore-gpu-blocklist --enable-gpu-rasterization` keeps VideoCore VII GPU compositing/rasterization active (`--enable-zero-copy` is omitted to avoid GPU crashes and invisible cursor planes on Pi 5 `labwc`/Wayland). `--disk-cache-size=134217728` caps the `$XDG_RUNTIME_DIR` tmpfs cache at 128 MB so PipeWire/Wayland sockets cannot be starved.
- **YouTube codec guidance:** Pi 5's quad-core Cortex-A76 handles 1080p60 VP9/H.264 software decode comfortably with active cooling; 4K60 software decode will drop frames and raise SoC temperatures.
- **Widevine DRM:** `libwidevinecdm0` installs `/opt/WidevineCdm`, symlinked to `/opt/brave.com/brave/WidevineCdm`. Because ARM64 Linux only supports **Widevine L3** (software CDM), Netflix/Disney+/Prime Video cap playback at 720p (or SD) and may reject Linux/Brave user-agents.
- **Cookie & Shields Policy:** `BlockThirdPartyCookies: true` keeps first-party streaming logins persistent while blocking third-party trackers, and `BraveShieldsEnabledForUrls` locks Shields ON.

## 4. Security Model (`pitv-ctl`)
- `pitv-ctl` binds exclusively to `127.0.0.1` (`PITV_PORT`, default `8787`) with a 4-worker pthread pool, 5 s socket timeouts, and 15 s subprocess timeouts.
- Rejects non-loopback `Host` headers (blocking DNS rebinding) and sends `X-Frame-Options: DENY` and a strict `Content-Security-Policy`.
- **Secret handling:** `pitv-brave-loop` and `pitv-overlay` bootstrap sessions via a mode-`0600` HTML form in `$XDG_RUNTIME_DIR` that `POST`s the 256-bit token (`/etc/pitv/api.token`) to `/auth`, setting an `HttpOnly; SameSite=Lax; Max-Age=2592000` `pitv_auth` cookie (allowing the `file://` → `http://127.0.0.1` bootstrap redirect while blocking cross-site CSRF `POST`/`fetch` calls)—so no secret appears in `/proc/<pid>/cmdline`, query strings, or browser history.
- **Input validation:** `POST /api/tiles` parses and re-serializes the JSON array strictly, accepting only `http://` and `https://` URLs and `#hex` colors before atomically replacing `/var/lib/pitv/tiles.json`. All subprocess calls use `execvp()` after closing inherited FDs, with allowlisted commands/URLs and validated arguments (`MAC`, identifiers, non-`-` SSIDs).
