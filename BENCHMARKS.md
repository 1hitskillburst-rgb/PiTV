# PiTV Benchmarks & Measurement Methodology

> **Environment Note:** PiTV was authored on a non-Pi host without access to physical Raspberry Pi 5 hardware. Numbers marked **Target / Pending Measurement** must be captured directly on a Raspberry Pi 5 (8 GB) using `/usr/local/bin/pitv-bench` (`scripts/bench.sh`).

---

## 1. Measurement Script

After installing PiTV and rebooting on the Raspberry Pi 5, run over SSH:

```bash
sudo pitv-bench
```

To measure 1080p60 YouTube playback, open a 1080p60 video in Brave on the TV, wait 60 seconds for thermal steady state, and run `sudo pitv-bench` in SSH.

---

## 2. Expected Resource Targets & Baseline Table

| Metric | Target | Measured on Pi 5 (8 GB) | Notes |
|---|---|---|---|
| **Kernel + Userspace Boot to `pitv-ctl` / `tty1`** | < 15 s total to usable launcher | *Pending Pi 5 run* | Measured via `systemd-analyze` + Brave first paint |
| **Idle System RAM (excluding Brave tabs)** | < 600 MB | *Pending Pi 5 run* | Includes `labwc` (~35–50 MB), `pipewire`+`wireplumber` (~15 MB), `NetworkManager`, `bluez`, `pitvd`, `pitv-ctl` |
| **`pitvd` RSS / Idle CPU** | < 5 MB RSS, < 1% CPU | *Pending Pi 5 run* | `timerfd` disarmed at rest (`epoll_wait` blocks with 0% CPU) |
| **`pitv-ctl` RSS / Idle CPU** | < 5 MB RSS, 0% CPU | *Pending Pi 5 run* | Single-threaded blocking `accept()` on `127.0.0.1:8787` |
| **Brave Launcher Tab RAM** | ~250–350 MB | *Pending Pi 5 run* | Cache stored on tmpfs (`$XDG_RUNTIME_DIR/pitv-brave-cache`) |
| **Brave + YouTube 1080p60 CPU & Temp** | Smooth playback, < 75 °C w/ active cooler | *Pending Pi 5 run* | Software VP9/H.264 decode on 4× Cortex-A76; active cooler recommended |

---

## 3. Default Extensions RAM Cost Methodology

To measure the incremental RSS of each extension in `/etc/pitv/extensions.conf`:
1. Boot with an empty `/etc/pitv/extensions.conf` (`sudo pitv-gen-policy` + restart Brave), open YouTube TV, record total `brave` RSS (`ps -C brave -o rss= | awk '{s+=$1} END {print s/1024 " MB"}'`).
2. Enable **SponsorBlock** (`mnjggcdmjocbbbhaepdhchncahnbgone`), regenerate policy, restart Brave, measure delta.
3. Enable **Return YouTube Dislike** (`gebbhagfogifgggkldgodflihgfeippi`), regenerate policy, restart Brave, measure delta.
4. Optionally enable **uBlock Origin Lite** (`ddkjiahejlhfcafbddmgiahcphecmpfh`), regenerate policy, restart Brave, measure delta.

| Extension | ID | Status in Default Config | Measured RSS Delta |
|---|---|---|---|
| **SponsorBlock** | `mnjggcdmjocbbbhaepdhchncahnbgone` | Enabled | *Pending Pi 5 run (~15–30 MB typical)* |
| **Return YouTube Dislike** | `gebbhagfogifgggkldgodflihgfeippi` | Enabled | *Pending Pi 5 run (~10–20 MB typical)* |
| **uBlock Origin Lite (MV3)** | `ddkjiahejlhfcafbddmgiahcphecmpfh` | Commented out (opt-in) | *Pending Pi 5 run (~20–40 MB typical)* |

---

## 4. Brave Extension Popups with Xbox Controller

- Brave is launched with `--start-fullscreen` (not `--kiosk`) so moving the pointer (Left Stick) to the top edge reveals the toolbar, and clicking an extension icon opens its popup.
- Clicking inside extension popups works via **Left Stick + A** (Pointer mode).
- **Known limitation:** Because Chromium extension popups capture keyboard focus and auto-dismiss on focus loss, opening `wvkbd` (**Y**) while an extension popup is open may close the popup. Configure extension settings via `brave://extensions` (reachable from the Guide overlay) when text entry is required.
