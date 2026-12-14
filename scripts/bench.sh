#!/bin/sh
# PiTV Raspberry Pi 5 Benchmark Script
# Run directly on the Pi 5 to measure boot time, idle RAM/CPU, and 1080p playback thermals.
set -u

echo "=== PiTV System Benchmark ($(date -Iseconds)) ==="
echo "--- Kernel & Hardware ---"
uname -a
tr -d '\0' < /proc/device-tree/model 2>/dev/null || true
echo ""

echo "--- Boot Time (systemd-analyze) ---"
systemd-analyze 2>/dev/null || echo "systemd-analyze unavailable"
systemd-analyze blame 2>/dev/null | head -n 12 || true

echo "--- Memory Footprint ---"
free -m

echo "--- PiTV Daemon Footprint ---"
# shellcheck disable=SC2009
ps -eo pid,comm,nice,%cpu,rss:10,vsz:10 --sort=-rss | grep -E 'PID|pitvd|pitv-ctl|labwc|wvkbd|pipewire|wireplumber|brave' || true

echo "--- Temperature & CPU Sample (10s) ---"
for i in 1 2 3 4 5; do
    temp_raw="$(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null || echo 0)"
    temp_c="$(awk -v t="$temp_raw" 'BEGIN { printf "%.1f", t/1000 }')"
    load="$(cut -d' ' -f1-3 /proc/loadavg)"
    freq_khz="$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null || echo 0)"
    freq_mhz="$((freq_khz / 1000))"
    throttled="$(vcgencmd get_throttled 2>/dev/null || echo 'n/a')"
    echo "sample=$i temp=${temp_c}C freq=${freq_mhz}MHz load=\"${load}\" ${throttled}"
    sleep 2
done
