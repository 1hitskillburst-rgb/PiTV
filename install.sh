#!/bin/sh
# PiTV Idempotent Installer for Raspberry Pi OS Lite (64-bit, Debian Bookworm+)
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "Error: install.sh must be run as root (use sudo ./install.sh)" >&2
    exit 1
fi

REPO_DIR="$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)"

PITV_USER="${SUDO_USER:-pitv}"
[ "$PITV_USER" = "root" ] && PITV_USER="pitv"
PITV_XPADNEO=0
PITV_WIDEVINE=1
PITV_CEC=0
PITV_UNATTENDED_UPGRADES=1
RESET_CONFIG=0

while [ $# -gt 0 ]; do
    case "$1" in
        --user)
            if [ $# -lt 2 ]; then
                echo "Error: --user requires a username argument" >&2
                exit 1
            fi
            PITV_USER="$2"
            shift
            ;;
        --with-xpadneo)           PITV_XPADNEO=1 ;;
        --no-widevine)            PITV_WIDEVINE=0 ;;
        --with-cec)               PITV_CEC=1 ;;
        --no-unattended-upgrades) PITV_UNATTENDED_UPGRADES=0 ;;
        --reset-config)           RESET_CONFIG=1 ;;
        -h|--help)
            cat <<EOF
Usage: sudo ./install.sh [options]
  --user <name>               Kiosk user account (default: \$SUDO_USER or pitv)
  --with-xpadneo              Install xpadneo DKMS driver instead of in-kernel hid_microsoft
  --no-widevine               Skip libwidevinecdm0 DRM CDM installation/linking
  --with-cec                  Enable cec-utils HDMI-CEC TV power sync
  --no-unattended-upgrades    Disable unattended security + Brave updates
  --reset-config              Overwrite existing /etc/pitv/*.conf and tiles.json
EOF
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
    esac
    shift
done

if ! printf '%s' "$PITV_USER" | grep -Eq '^[a-z_][a-z0-9_-]{0,31}$' || [ "$PITV_USER" = "root" ]; then
    echo "Error: invalid username '$PITV_USER'" >&2
    exit 1
fi

echo "==> [1/8] Preparing user '$PITV_USER' and 'pitvd' service user..."
if ! id "$PITV_USER" >/dev/null 2>&1; then
    useradd -m -s /bin/bash "$PITV_USER"
fi
for grp in video input render audio bluetooth netdev; do
    if getent group "$grp" >/dev/null 2>&1; then
        usermod -aG "$grp" "$PITV_USER"
    fi
done

if ! id pitvd >/dev/null 2>&1; then
    useradd --system --no-create-home --shell /usr/sbin/nologin pitvd
fi
if getent group input >/dev/null 2>&1; then
    usermod -aG input pitvd
fi

PITV_UID="$(id -u "$PITV_USER")"
PITV_HOME="$(getent passwd "$PITV_USER" | cut -d: -f6)"
if [ -z "$PITV_HOME" ] || [ ! -d "$PITV_HOME" ]; then
    echo "Error: could not resolve home directory for '$PITV_USER'" >&2
    exit 1
fi

echo "==> [2/8] Configuring official Brave ARM64 apt repository..."
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y --no-install-recommends curl ca-certificates

curl -fsSLo /usr/share/keyrings/brave-browser-archive-keyring.gpg \
    https://brave-browser-apt-release.s3.brave.com/brave-browser-archive-keyring.gpg
curl -fsSLo /etc/apt/sources.list.d/brave-browser-release.sources \
    https://brave-browser-apt-release.s3.brave.com/brave-browser.sources

echo "==> [3/8] Installing Wayland, Brave, PipeWire, BlueZ, and build packages..."
apt-get update -qq
PKGS="labwc wvkbd wlr-randr brave-browser network-manager bluez rfkill \
cec-utils foot \
dmz-cursor-theme xcursor-themes fonts-dejavu-core \
pipewire pipewire-audio pipewire-pulse pipewire-alsa wireplumber libspa-0.2-bluetooth \
systemd-zram-generator gcc make libc6-dev linux-libc-dev util-linux"

[ "$PITV_CEC" -eq 1 ] && PKGS="$PKGS cec-utils"
[ "$PITV_UNATTENDED_UPGRADES" -eq 1 ] && PKGS="$PKGS unattended-upgrades"

# shellcheck disable=SC2086
apt-get install -y --no-install-recommends $PKGS

# Build upstream wvkbd-mobintl with overlay layer + PiTV D-Pad snapping patch
# so OSK renders ABOVE true --kiosk fullscreen Brave on labwc and snaps keys
# with the Xbox D-Pad like a Firestick remote.
WVKBD_PIN="a7a1d7fd0af0a0bb0bb5e193eb849078ad9095a6"
WVKBD_PATCH="$REPO_DIR/patches/wvkbd-dpad.patch"
WVKBD_STAMP="/etc/pitv/.wvkbd-patch.sha256"
WVKBD_HASH="$(sha256sum "$WVKBD_PATCH" | awk '{print $1}')"
if ! { [ -x /usr/local/bin/wvkbd-mobintl ] && [ -f "$WVKBD_STAMP" ] && [ "$(cat "$WVKBD_STAMP" 2>/dev/null || true)" = "$WVKBD_HASH" ]; }; then
    echo "==> Building overlay + D-Pad snapping wvkbd-mobintl (${WVKBD_PIN})..."
    apt-get install -y --no-install-recommends \
        libcairo2-dev libpango1.0-dev libwayland-dev libxkbcommon-dev \
        wayland-protocols pkg-config git patch
    WVKBD_TMP="$(mktemp -d /tmp/pitv-wvkbd.XXXXXX)"
    if git init -q "$WVKBD_TMP" && \
       git -C "$WVKBD_TMP" remote add origin https://github.com/jjsullivan5196/wvkbd.git && \
       git -C "$WVKBD_TMP" fetch -q --depth 1 origin "$WVKBD_PIN" && \
       git -C "$WVKBD_TMP" checkout -q --detach FETCH_HEAD && \
       patch -d "$WVKBD_TMP" -p1 < "$WVKBD_PATCH" && \
       make -C "$WVKBD_TMP" LAYOUT=mobintl wvkbd-mobintl; then
        install -m 0755 "$WVKBD_TMP/wvkbd-mobintl" /usr/local/bin/wvkbd-mobintl
        install -d -m 0755 /etc/pitv
        printf '%s\n' "$WVKBD_HASH" > "$WVKBD_STAMP"
    else
        echo "Warning: failed to build patched wvkbd-mobintl; falling back to existing binary." >&2
    fi
    rm -rf "$WVKBD_TMP"
fi

if [ "$PITV_WIDEVINE" -eq 1 ]; then
    if apt-cache show libwidevinecdm0 >/dev/null 2>&1; then
        apt-get install -y --no-install-recommends libwidevinecdm0 || true
    else
        echo "Warning: libwidevinecdm0 not found in apt; skipping Widevine."
    fi
fi

if [ "$PITV_XPADNEO" -eq 1 ]; then
    echo "==> Installing optional xpadneo DKMS driver..."
    apt-get install -y --no-install-recommends dkms git
    apt-get install -y --no-install-recommends linux-headers-rpi-2712 || \
        apt-get install -y --no-install-recommends linux-headers-rpi-v8 || \
        apt-get install -y --no-install-recommends raspberrypi-kernel-headers || true
    if [ ! -d /opt/xpadneo ]; then
        git clone --depth 1 https://github.com/atar-axis/xpadneo.git /opt/xpadneo
    fi
    (cd /opt/xpadneo && ./install.sh) || echo "Warning: xpadneo DKMS install returned non-zero"
fi

echo "==> [4/8] Building, testing, and installing pitvd and pitv-ctl..."
make -C "$REPO_DIR/pitvd" clean test install
make -C "$REPO_DIR/pitv-ctl" clean test install

echo "==> [5/8] Installing launcher, scripts, and configuration files..."
install -d -m 0755 /opt/pitv/launcher /etc/pitv /etc/pitv/labwc /var/lib/pitv/brave-profile/Default
install -m 0644 "$REPO_DIR"/launcher/* /opt/pitv/launcher/
install -m 0644 "$REPO_DIR/config/tiles.json" /opt/pitv/default-tiles.json

for s in pitv-session pitv-brave-loop pitv-overlay pitv-osk-toggle pitv-pair pitv-power pitv-gen-policy pitv-doctor; do
    install -m 0755 "$REPO_DIR/scripts/$s" "/usr/local/bin/$s"
done
install -m 0755 "$REPO_DIR/scripts/bench.sh" /usr/local/bin/pitv-bench

install -m 0644 "$REPO_DIR/config/labwc/rc.xml" /etc/pitv/labwc/rc.xml
install -m 0644 "$REPO_DIR/config/labwc/autostart" /etc/pitv/labwc/autostart
install -m 0644 "$REPO_DIR/config/labwc/environment" /etc/pitv/labwc/environment
install -m 0644 "$REPO_DIR/config/labwc/themerc-override" /etc/pitv/labwc/themerc-override

copy_cfg() {
    src="$1"
    dst="$2"
    mode="$3"
    if [ "$RESET_CONFIG" -eq 1 ] || [ ! -f "$dst" ]; then
        install -m "$mode" "$src" "$dst"
    fi
}

copy_cfg "$REPO_DIR/config/pitv.conf"       /etc/pitv/pitv.conf       0644
copy_cfg "$REPO_DIR/config/mapping.conf"    /etc/pitv/mapping.conf    0644
copy_cfg "$REPO_DIR/config/extensions.conf" /etc/pitv/extensions.conf 0644

# Writable tiles live in /var/lib/pitv/tiles.json for atomic rename() by pitv-ctl
if [ "$RESET_CONFIG" -eq 1 ] || [ ! -f /var/lib/pitv/tiles.json ]; then
    if [ -f /etc/pitv/tiles.json ] && [ ! -L /etc/pitv/tiles.json ] && [ "$RESET_CONFIG" -eq 0 ]; then
        install -m 0644 /etc/pitv/tiles.json /var/lib/pitv/tiles.json
    else
        install -m 0644 "$REPO_DIR/config/tiles.json" /var/lib/pitv/tiles.json
    fi
fi
ln -sfn /var/lib/pitv/tiles.json /etc/pitv/tiles.json

# Keep user & toggle flags synced in pitv.conf
sed -i "s/^PITV_USER=.*/PITV_USER=\"${PITV_USER}\"/" /etc/pitv/pitv.conf
sed -i "s/^PITV_WIDEVINE=.*/PITV_WIDEVINE=\"${PITV_WIDEVINE}\"/" /etc/pitv/pitv.conf
sed -i "s/^PITV_XPADNEO=.*/PITV_XPADNEO=\"${PITV_XPADNEO}\"/" /etc/pitv/pitv.conf
sed -i "s/^PITV_CEC=.*/PITV_CEC=\"${PITV_CEC}\"/" /etc/pitv/pitv.conf
sed -i "s/^PITV_UNATTENDED_UPGRADES=.*/PITV_UNATTENDED_UPGRADES=\"${PITV_UNATTENDED_UPGRADES}\"/" /etc/pitv/pitv.conf

# Generate local 256-bit API bearer token once
if [ ! -f /etc/pitv/api.token ]; then
    od -An -N32 -tx1 /dev/urandom | tr -d ' \n' > /etc/pitv/api.token
    printf '\n' >> /etc/pitv/api.token
fi
chown root:"$PITV_USER" /etc/pitv/api.token
chmod 0640 /etc/pitv/api.token

echo "==> [6/8] Configuring Brave policies, profile seed, and Widevine..."
/usr/local/bin/pitv-gen-policy

if [ ! -f /var/lib/pitv/brave-profile/Default/Preferences ]; then
    install -m 0644 "$REPO_DIR/config/brave-preferences-seed.json" \
        /var/lib/pitv/brave-profile/Default/Preferences
fi

if [ "$PITV_WIDEVINE" -eq 1 ] && [ -d /opt/WidevineCdm ]; then
    mkdir -p /opt/brave.com/brave /var/lib/pitv/brave-profile/WidevineCdm
    ln -sfn /opt/WidevineCdm /opt/brave.com/brave/WidevineCdm
    printf '{"Path":"/opt/WidevineCdm"}\n' > \
        /var/lib/pitv/brave-profile/WidevineCdm/latest-component-updated-widevine-cdm
fi
chown -R "$PITV_USER":"$PITV_USER" /var/lib/pitv

echo "==> [7/8] Applying system optimizations, Bluetooth, zram, udev, and watchdog..."
install -m 0644 "$REPO_DIR/config/sys/zram-generator.conf" /etc/systemd/zram-generator.conf
install -d -m 0755 /etc/systemd/journald.conf.d /etc/systemd/system.conf.d /etc/modprobe.d /etc/udev/rules.d /etc/modules-load.d
install -m 0644 "$REPO_DIR/config/sys/journald-pitv.conf" /etc/systemd/journald.conf.d/pitv.conf
install -m 0644 "$REPO_DIR/config/sys/watchdog-pitv.conf" /etc/systemd/system.conf.d/pitv-watchdog.conf
install -m 0644 "$REPO_DIR/config/sys/modprobe-bluetooth.conf" /etc/modprobe.d/pitv-bluetooth.conf
install -m 0644 "$REPO_DIR/config/sys/99-pitv-uinput.rules" /etc/udev/rules.d/99-pitv-uinput.rules
install -m 0644 "$REPO_DIR/config/sys/modules-pitv.conf" /etc/modules-load.d/pitv.conf
modprobe uinput >/dev/null 2>&1 || true
udevadm control --reload-rules >/dev/null 2>&1 || true
udevadm trigger --action=add --subsystem-match=misc --sysname-match=uinput >/dev/null 2>&1 || true
udevadm settle --timeout=5 >/dev/null 2>&1 || true
if [ -e /dev/uinput ]; then
    chgrp input /dev/uinput >/dev/null 2>&1 || true
    chmod 0660 /dev/uinput >/dev/null 2>&1 || true
fi
if [ -w /sys/module/bluetooth/parameters/disable_ertm ]; then
    echo Y > /sys/module/bluetooth/parameters/disable_ertm 2>/dev/null || true
fi

# Bluetooth main.conf tuning scoped strictly to [General] for Xbox Series X|S & One S
if [ -f /etc/bluetooth/main.conf ]; then
    cp -n /etc/bluetooth/main.conf /etc/bluetooth/main.conf.pitv.bak 2>/dev/null || true
    awk '
    BEGIN { in_gen=0; saw_gen=0; p=0; j=0; f=0 }
    /^[[:space:]]*\[/ {
        if (in_gen) {
            if (!p) print "Privacy = device"
            if (!j) print "JustWorksRepairing = always"
            if (!f) print "FastConnectable = true"
        }
        in_gen = ($0 ~ /^[[:space:]]*\[General\][[:space:]]*$/)
        if (in_gen) saw_gen = 1
        print; next
    }
    in_gen && /^[[:space:]]*#?[[:space:]]*Privacy[[:space:]]*=/ {
        print "Privacy = device"; p=1; next
    }
    in_gen && /^[[:space:]]*#?[[:space:]]*JustWorksRepairing[[:space:]]*=/ {
        print "JustWorksRepairing = always"; j=1; next
    }
    in_gen && /^[[:space:]]*#?[[:space:]]*FastConnectable[[:space:]]*=/ {
        print "FastConnectable = true"; f=1; next
    }
    { print }
    END {
        if (!saw_gen) {
            print "[General]"
            print "Privacy = device"
            print "JustWorksRepairing = always"
            print "FastConnectable = true"
        } else if (in_gen) {
            if (!p) print "Privacy = device"
            if (!j) print "JustWorksRepairing = always"
            if (!f) print "FastConnectable = true"
        }
    }' /etc/bluetooth/main.conf > /etc/bluetooth/main.conf.tmp && \
        mv /etc/bluetooth/main.conf.tmp /etc/bluetooth/main.conf
fi

# Sudoers (visudo-validated) & Polkit for pitv-ctl
sed "s/@PITV_USER@/${PITV_USER}/g" "$REPO_DIR/config/sys/pitv-sudoers" > /etc/sudoers.d/pitv.tmp
chmod 0440 /etc/sudoers.d/pitv.tmp
if command -v visudo >/dev/null 2>&1; then
    visudo -cf /etc/sudoers.d/pitv.tmp
fi
mv /etc/sudoers.d/pitv.tmp /etc/sudoers.d/pitv

if [ -d /etc/polkit-1/rules.d ]; then
    sed "s/@PITV_USER@/${PITV_USER}/g" "$REPO_DIR/config/sys/50-pitv.rules" > /etc/polkit-1/rules.d/50-pitv.rules
    chmod 0644 /etc/polkit-1/rules.d/50-pitv.rules
fi

# Disable disk swap
if systemctl list-unit-files | grep -q '^dphys-swapfile.service'; then
    systemctl disable --now dphys-swapfile.service >/dev/null 2>&1 || true
fi
swapoff -a >/dev/null 2>&1 || true

# Add noatime to root mount in /etc/fstab if missing (skip comment lines)
if [ -f /etc/fstab ]; then
    cp -n /etc/fstab /etc/fstab.pitv.bak 2>/dev/null || true
    if ! awk '!/^[[:space:]]*#/ && $2 == "/" && $4 ~ /(^|,)noatime(,|$)/ { found=1 } END { exit !found }' /etc/fstab; then
        awk '!/^[[:space:]]*#/ && $2 == "/" { $4 = $4 ",noatime" } { print }' /etc/fstab > /etc/fstab.tmp && mv /etc/fstab.tmp /etc/fstab
    fi
fi

# Quiet fast kernel boot cmdline
CMDLINE=""
if [ -f /boot/firmware/cmdline.txt ]; then
    CMDLINE="/boot/firmware/cmdline.txt"
elif [ -f /boot/cmdline.txt ]; then
    CMDLINE="/boot/cmdline.txt"
fi
if [ -n "$CMDLINE" ]; then
    cp -n "$CMDLINE" "${CMDLINE}.pitv.bak" 2>/dev/null || true
    line="$(tr '\n' ' ' < "$CMDLINE")"
    for opt in quiet loglevel=3 vt.global_cursor_default=0; do
        case " $line " in
            *" $opt "*) ;;
            *) line="$line $opt" ;;
        esac
    done
    printf '%s\n' "$(printf '%s' "$line" | sed 's/^ *//; s/  */ /g')" > "$CMDLINE"
fi

# Unattended-upgrades scope
if [ "$PITV_UNATTENDED_UPGRADES" -eq 1 ]; then
    install -m 0644 "$REPO_DIR/config/sys/50unattended-upgrades-pitv" \
        /etc/apt/apt.conf.d/50unattended-upgrades-pitv
    systemctl enable unattended-upgrades >/dev/null 2>&1 || true
else
    rm -f /etc/apt/apt.conf.d/50unattended-upgrades-pitv
    systemctl disable --now apt-daily.timer apt-daily-upgrade.timer >/dev/null 2>&1 || true
fi

# Mask unneeded background services (keep avahi-daemon for .local mDNS discovery)
for svc in cups cups-browsed triggerhappy ModemManager bluetooth-mesh; do
    if systemctl list-unit-files | grep -q "^${svc}.service"; then
        systemctl disable --now "${svc}.service" >/dev/null 2>&1 || true
        systemctl mask "${svc}.service" >/dev/null 2>&1 || true
    fi
done

echo "==> [8/8] Installing systemd units and tty1 autologin..."
sed "s/@PITV_USER@/${PITV_USER}/g" "$REPO_DIR/config/systemd/pitvd.service" > /etc/systemd/system/pitvd.service
chmod 0644 /etc/systemd/system/pitvd.service

sed -e "s/@PITV_USER@/${PITV_USER}/g" -e "s/@PITV_UID@/${PITV_UID}/g" \
    "$REPO_DIR/config/systemd/pitv-ctl.service" > /etc/systemd/system/pitv-ctl.service
chmod 0644 /etc/systemd/system/pitv-ctl.service

install -d -m 0755 /etc/systemd/system/getty@tty1.service.d
sed "s/@PITV_USER@/${PITV_USER}/g" "$REPO_DIR/config/systemd/autologin.conf" \
    > /etc/systemd/system/getty@tty1.service.d/autologin.conf
chmod 0644 /etc/systemd/system/getty@tty1.service.d/autologin.conf

# tty1 session launch hook in user's .bash_profile
BASH_PROF="${PITV_HOME}/.bash_profile"
touch "$BASH_PROF"
if ! grep -q "pitv-session" "$BASH_PROF"; then
    cat >> "$BASH_PROF" <<'EOF'

# Start PiTV Wayland session on tty1
if [ -z "${WAYLAND_DISPLAY:-}" ] && [ "$(tty 2>/dev/null)" = "/dev/tty1" ]; then
    exec /usr/local/bin/pitv-session
fi
EOF
fi
chown "$PITV_USER":"$PITV_USER" "$BASH_PROF"

systemctl daemon-reload
systemctl enable NetworkManager bluetooth pitvd pitv-ctl >/dev/null 2>&1 || true
systemctl restart pitvd pitv-ctl >/dev/null 2>&1 || true
loginctl enable-linger "$PITV_USER" >/dev/null 2>&1 || true

if [ "$PITV_CEC" -eq 1 ]; then
    install -m 0644 "$REPO_DIR/config/systemd/pitv-cec.service" /etc/systemd/system/pitv-cec.service
    systemctl daemon-reload
    systemctl enable pitv-cec.service >/dev/null 2>&1 || true
fi

echo ""
echo "PiTV installation complete!"
echo "Next steps:"
echo "  1. Pair your Xbox controller (One S / Series X|S with Bluetooth):"
echo "     a) Press the Xbox button to turn it on (slow blink)."
echo "     b) Hold the small PAIR button on TOP (next to LB / USB-C) for 3 s until the logo flashes FAST."
echo "     c) Run: sudo pitv-pair"
echo "  2. Reboot into PiTV:          sudo reboot"
echo "  3. If anything errors:        sudo pitv-doctor"
