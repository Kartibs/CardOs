#!/bin/sh
# Assemble la carte SD (sdcard.img) a partir de genimage.cfg
set -e
BOARD_DIR="$(dirname "$0")"
exec support/scripts/genimage.sh -c "${BOARD_DIR}/genimage.cfg"
