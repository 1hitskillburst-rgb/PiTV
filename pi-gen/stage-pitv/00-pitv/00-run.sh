#!/bin/bash -e

on_chroot << 'EOF'
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y --no-install-recommends git
rm -rf /tmp/PiTV
git clone --depth 1 https://github.com/1hitskillburst-rgb/PiTV.git /tmp/PiTV
/tmp/PiTV/install.sh --user "${FIRST_USER_NAME:-pitv}"
rm -rf /tmp/PiTV
apt-get clean
EOF
