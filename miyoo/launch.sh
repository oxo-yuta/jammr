#!/bin/sh
# Jammr for OnionOS (Miyoo Mini / Mini Plus)
appdir=$(cd "$(dirname "$0")" && pwd)
cd "$appdir"

mkdir -p "$appdir/conf" "$appdir/exports"
export HOME="$appdir/conf"
export XDG_DATA_HOME="$appdir/conf"
export JAMMR_EXPORT_DIR="$appdir/exports"
# libSDL2 (the Miyoo build) also needs libGLESv2.so, which Onion keeps in parasyte/.
sysdir=/mnt/SDCARD/.tmp_update
export LD_LIBRARY_PATH="$appdir/lib:$LD_LIBRARY_PATH:/mnt/SDCARD/miyoo/lib:$sysdir/lib:$sysdir/lib/parasyte"
export SDL_AUDIODRIVER=mmiyoo
export JAMMR_DEBUG_INPUT=1  # log every button event to log.txt while the port is being tested

# The synth wants the CPU: same tuning the PICO-8 launcher uses.
echo performance > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor

# Free the audio device (mi_ao) from Onion's audioserver, like PICO-8 does.
. /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh

# The Miyoo SDL2 audio driver prints an underrun line to stdout constantly: drop stdout.
./jammr > /dev/null 2> "$appdir/log.txt"

echo ondemand > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
