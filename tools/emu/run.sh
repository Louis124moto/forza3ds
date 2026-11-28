#!/usr/bin/env bash
# Runs a 3DSX headless in the Azahar libretro core and saves screenshots.
#   tools/emu/run.sh <azahar_libretro.so> <game.3dsx> <script.txt> <work-dir>
# The core is published at github.com/azahar-emu/azahar/releases (libretro
# linux build); libretro.h comes from RetroArch's libretro-common/include.
# LIBRETRO_INCLUDE must name the folder holding libretro.h.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$4"
cc -O2 -I"${LIBRETRO_INCLUDE:?folder of libretro.h}" -o "$4/frontend" "$here/frontend.c" -ldl
exec "$4/frontend" "$1" "$2" "$3" "$4"
