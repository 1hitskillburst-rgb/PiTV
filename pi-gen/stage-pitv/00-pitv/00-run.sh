#!/bin/bash -e

TARGET_USER="${FIRST_USER_NAME:-pitv}"
printf 'PITV_BUILD_USER=%q\n' "$TARGET_USER" > "${ROOTFS_DIR}/tmp/pitv-build.env"

on_chroot << 'EOF'
export DEBIAN_FRONTEND=noninteractive
if [ -f /tmp/pitv-build.env ]; then
    # shellcheck source=/dev/null
    . /tmp/pitv-build.env
    rm -f /tmp/pitv-build.env
fi
apt-get update -qq
apt-get install -y --no-install-recommends git
rm -rf /tmp/PiTV
git clone --depth 1 https://github.com/1hitskillburst-rgb/PiTV.git /tmp/PiTV
/tmp/PiTV/install.sh --user "${PITV_BUILD_USER:-pitv}"
rm -rf /tmp/PiTV
apt-get clean
EOF
