# PiTV Architecture & Technical Notes

## 1. Wayland Compositor (`labwc` + `wvkbd`)
- `cage` was evaluated first, but `cage` intentionally omits `wlr-layer-shell-v1`. Because Wayland virtual keyboards (`wvkbd`, `squeekboard`) require `wlr-layer-shell-v1` to anchor above fullscreen applications, `wvkbd` cannot display under `cage`.
- `labwc` (~30–50 MB RSS) provides `wlr-layer-shell-v1`, allowing `wvkbd` to slide up cleanly over Brave when pressing **Y**, while `config/labwc/rc.xml` removes window decorations (`serverDecoration="no"`) and forces Brave fullscreen.
- Brave is launched with `--start-fullscreen` rather than `--kiosk` so the extension toolbar remains accessible when moving the pointer to the top edge or via `brave://extensions` in the Guide overlay.

## 2. Controller Daemon (`pitvd`) & Mode Auto-Switching
- `pitvd` is pure C (`libc` + Linux `evdev`/`uinput`/`epoll`/`inotify`/`timerfd`/`signalfd`).
- **Zero idle CPU:** When all sticks are within deadzone and the Guide button is not held, the 125 Hz `timerfd` is disarmed; `pitvd` blocks indefinitely inside `epoll_wait`.
- **Hotplug:** `inotify` on `/dev/input` opens new `event*` devices matching `BTN_SOUTH`/`BTN_GAMEPAD` + `ABS_X`/`ABS_Y` (ignoring its own `PiTV Virtual Input`).
- **Auto-switching:** `launcher/app.js` notifies `pitv-ctl` (`POST /api/mode`) on window `focus`/`blur`/`visibilitychange`, and `pitv-ctl` sends `"ui"` or `"pointer"` over `/run/pitv/pitvd.sock`. Pressing **LS + RS** toggles modes manually at any time.

## 3. Brave Flags, Video Decode, & Widevine DRM
- **Hardware decode on Pi 5 (BCM2712):** Pi 5 has a stateless V4L2 **HEVC (H.265)** decoder only—no hardware H.264, VP9, or AV1 decode. Stock Linux Brave/Chromium lacks a VA-API bridge to Pi 5's stateless HEVC driver, so `--enable-features=VaapiVideoDecoder` stays software-only and is omitted. `--ignore-gpu-blocklist --enable-gpu-rasterization --enable-zero-copy` keeps VideoCore VII GPU compositing/rasterization active.
- **YouTube codec guidance:** Pi 5's quad-core Cortex-A76 handles 1080p60 VP9/H.264 software decode comfortably with active cooling; 4K60 software decode will drop frames and raise SoC temperatures.
- **Widevine DRM:** `libwidevinecdm0` installs `/opt/WidevineCdm`, symlinked to `/opt/brave.com/brave/WidevineCdm`. Because ARM64 Linux only supports **Widevine L3** (software CDM), Netflix/Disney+/Prime Video cap playback at 720p (or SD) and may reject Linux/Brave user-agents.

## 4. Security Model (`pitv-ctl`)
- `pitv-ctl` binds exclusively to `127.0.0.1:8787`.
- All `/api/*` routes require a constant-time `Authorization: Bearer <token>` match against `/etc/pitv/api.token` (256-bit random hex, mode `0640 root:pitv`), preventing external websites from invoking local APIs.
- All system calls use `execvp()` with allowlisted binaries and validated arguments (`MAC` regex, safe identifier checks, bounded integers)—never `/bin/sh -c`.
