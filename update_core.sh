#!/usr/bin/env bash
# ==============================================================================
# Update QMK Core & Sonix ChibiOS HAL from upstream SonixQMK
# Excludes keyboards/ so your standalone AttackShark M87 tree is never conflicted.
# ==============================================================================
set -e

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$REPO_ROOT"

echo "==> Fetching latest changes from SonixQMK upstream (sn32_develop)..."
git fetch https://github.com/SonixQMK/qmk_firmware.git sn32_develop

echo "==> Synchronizing core engine directories..."
git checkout FETCH_HEAD -- \
    quantum \
    tmk_core \
    platforms \
    drivers/eeprom \
    drivers/led \
    drivers/sensors \
    builddefs \
    data \
    Makefile

echo "==> Applying LED driver patches..."
if [ -f patches/drivers_led_sn32f2xx.c.patch ]; then
    patch -p1 < patches/drivers_led_sn32f2xx.c.patch
fi

echo "==> Updating hardware submodules (ChibiOS / ChibiOS-Contrib / LUFA)..."
git submodule update --init lib/chibios lib/chibios-contrib lib/lufa lib/printf

echo "==> Success! QMK Core updated cleanly without touching keyboards/attackshark_m87."
