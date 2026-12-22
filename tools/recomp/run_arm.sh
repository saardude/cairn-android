#!/usr/bin/env bash
# Copy the ARM test host to the connected device and start it: run_arm.sh <folder in work/> <game folder> [environment, e.g. HOST_VERBOSE=1]
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; O="$W/$1"; ADB="$W/tools/adb/platform-tools/adb.exe"; D=/data/local/tmp/cairn; export MSYS_NO_PATHCONV=1
"$ADB" shell "mkdir -p $D/game"
put() { [ "$("$ADB" shell "md5sum $2 2>/dev/null" | cut -c1-32)" = "$(md5sum < "$1" | cut -c1-32)" ] || "$ADB" push "$1" "$2" | tail -1; }
put "$O/${V:-fast}/host_arm" $D/host_arm; put "$O/image.bin" $D/image.bin
for b in "$W/${SOUND:-sound1}"/*/*.bin; do [ -f "$b" ] && put "$b" $D/$(basename "$b"); done
"$ADB" shell "[ -f $D/il2cpp_data/Metadata/global-metadata.dat ]" || "$ADB" push "$2/Cairn_Data/il2cpp_data" $D/ | tail -1
"$ADB" shell "cd $D && chmod 755 host_arm && $3 timeout 110 ./host_arm $D/image.bin $D/game $D/il2cpp_data fmod=6c0350 powf=6c27f0; echo exit \$?" 2>&1 | tr -d '\r'
