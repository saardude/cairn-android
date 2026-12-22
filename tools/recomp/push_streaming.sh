#!/usr/bin/env bash
# Copy part of the game's StreamingAssets to the connected device: push_streaming.sh <game folder> <item> [item ...]
# Items are names inside StreamingAssets, e.g. aa SAVEICON. Files go to the app's own external folder.
cd "$(dirname "$0")/../.." || exit 2
ADB="$(pwd -W)/work/tools/adb/platform-tools/adb.exe"; D=/sdcard/Android/data/org.cairnport.game/files/StreamingAssets; S="$1/Cairn_Data/StreamingAssets"; shift; export MSYS_NO_PATHCONV=1
"$ADB" shell "mkdir -p $D" < /dev/null
tar -C "$S" -cf - "$@" | "$ADB" exec-in "tar -xf - -C $D"
for i in "$@"; do echo "$i: $(find "$S/$i" -type f | wc -l) files here, $("$ADB" shell "find $D/$i -type f | wc -l; du -sh $D/$i | cut -f1" < /dev/null | tr '\r\n' '  ') on the device"; done
