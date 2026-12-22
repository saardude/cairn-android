#!/usr/bin/env bash
# Rebuild what changed in work/<folder> and start it: run_host.sh <folder> <game folder> [flags]
cd "$(dirname "$0")/../.." || exit 2
bash tools/recomp/build_host.sh "$1" -O1 -DRT_TRACE $3 || exit 1
timeout 100 "work/$1/host.exe" "work/$1/image.bin" "$2" "$2/Cairn_Data/il2cpp_data" fmod=6c0350 powf=6c27f0 2>&1 | tail -45
