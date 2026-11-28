# Building a Flashable PiTV Image with `pi-gen`

This optional `pi-gen` stage bakes PiTV into a ready-to-flash `.img` for Raspberry Pi 5 (64-bit arm64).

## Usage (on Debian/Ubuntu x86_64 or arm64 with Docker or native pi-gen deps)

```bash
git clone --branch arm64 https://github.com/RPi-Distro/pi-gen.git
cd pi-gen
cp -r /path/to/PiTV/pi-gen/stage-pitv ./stage-pitv

cat > config <<'EOF'
IMG_NAME="PiTV-arm64"
TARGET_HOSTNAME="pitv"
FIRST_USER_NAME="pitv"
FIRST_USER_PASS="pitv"
ENABLE_SSH=1
STAGE_LIST="stage0 stage1 stage2 stage-pitv"
EOF

sudo ./build-docker.sh   # or sudo ./build.sh
```

The resulting compressed `.img.xz` appears in `pi-gen/deploy/`.
