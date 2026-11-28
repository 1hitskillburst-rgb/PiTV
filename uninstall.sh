#!/bin/sh
# PiTV Uninstall / Revert Script
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "Error: uninstall.sh must be run as root (use sudo ./uninstall.sh)" >&2
    exit 1
fi

PURGE_DATA=0
if [ "${1:-}" = "--purge" ]; then
    PURGE_DATA=1
fi

PITV_USER="pitv"
if [ -f /etc/pitv/pitv.conf ]; then
    # shellcheck source=/dev/null
    . /etc/pitv/pitv.conf
fi
PITV_HOME="$(eval echo "~${PITV_USER:-pitv}")"

echo "==> Stopping and disabling PiTV services..."
for svc in pitv-ctl pitvd pitv-cec; do
    systemctl disable --now "${svc}.service" >/dev/null 2>&1 || true
    rm -f "/etc/systemd/system/${svc}.service"
done

rm -f /etc/systemd/system/getty@tty1.service.d/autologin.conf
rmdir /etc/systemd/system/getty@tty1.service.d 2>/dev/null || true

if [ -f "${PITV_HOME}/.bash_profile" ]; then
    sed -i '/# Start PiTV Wayland session on tty1/,/^fi$/d' "${PITV_HOME}/.bash_profile"
fi

echo "==> Removing Brave policies, sudoers, polkit, and sysctl drop-ins..."
rm -f /etc/brave/policies/managed/pitv-policy.json
rm -f /etc/sudoers.d/pitv
rm -f /etc/polkit-1/rules.d/50-pitv.rules
rm -f /etc/systemd/zram-generator.conf
rm -f /etc/systemd/journald.conf.d/pitv.conf
rm -f /etc/systemd/system.conf.d/pitv-watchdog.conf
rm -f /etc/modprobe.d/pitv-bluetooth.conf
rm -f /etc/apt/apt.conf.d/50unattended-upgrades-pitv
rm -f /opt/brave.com/brave/WidevineCdm

for f in /etc/bluetooth/main.conf /etc/fstab /boot/firmware/cmdline.txt /boot/cmdline.txt; do
    if [ -f "${f}.pitv.bak" ]; then
        mv "${f}.pitv.bak" "$f"
    fi
done

for svc in cups cups-browsed avahi-daemon triggerhappy ModemManager bluetooth-mesh; do
    systemctl unmask "${svc}.service" >/dev/null 2>&1 || true
done

rm -f /usr/local/bin/pitvd /usr/local/bin/pitv-ctl \
      /usr/local/bin/pitv-session /usr/local/bin/pitv-brave-loop \
      /usr/local/bin/pitv-overlay /usr/local/bin/pitv-osk-toggle \
      /usr/local/bin/pitv-pair /usr/local/bin/pitv-power \
      /usr/local/bin/pitv-gen-policy /usr/local/bin/pitv-bench
rm -rf /opt/pitv

if [ "$PURGE_DATA" -eq 1 ]; then
    rm -rf /etc/pitv /var/lib/pitv
    echo "Purged /etc/pitv and /var/lib/pitv."
else
    echo "Kept /etc/pitv and /var/lib/pitv (pass --purge to remove configs and Brave profile)."
fi

systemctl daemon-reload
echo "PiTV uninstalled. Reboot to return to stock Raspberry Pi OS Lite."
