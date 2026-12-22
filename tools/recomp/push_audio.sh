#!/usr/bin/env bash
# Copy the game's sound data (7.8 GB) into the app's own folder on the device; files already there are skipped, so it can be run again.
# usage: push_audio.sh <game folder>
cd "$(dirname "$0")/../.." || exit 2
ADB="$(pwd -W)/work/tools/adb/platform-tools/adb.exe"; D=/sdcard/Android/data/org.cairnport.game/files/StreamingAssets; export MSYS_NO_PATHCONV=1
free=$("$ADB" shell "df -k /sdcard | tail -1" < /dev/null | awk '{print int($4/1048576)}'); [ "${free:-0}" -ge 12 ] || { echo "only ${free:-0} GB free on the device, or it is not connected"; exit 1; }
# adb cannot create folders inside another app's folder; the device's shell can
(cd "$1/Cairn_Data/StreamingAssets" && find Audio -type d) | while read -r f; do echo "mkdir -p '$D/$f'"; done > work/audio_dirs.sh
"$ADB" push work/audio_dirs.sh /data/local/tmp/cairn/audio_dirs.sh < /dev/null | tail -1; "$ADB" shell "sh /data/local/tmp/cairn/audio_dirs.sh; rm /data/local/tmp/cairn/audio_dirs.sh" < /dev/null
"$ADB" push --sync "$1/Cairn_Data/StreamingAssets/Audio" $D/ < /dev/null | tail -2
"$ADB" shell "du -sh $D/Audio; ls $D/Audio/GeneratedSoundBanks/Windows | wc -l" < /dev/null
