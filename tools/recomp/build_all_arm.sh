#!/usr/bin/env bash
# Translate the whole game and build the ARM host: build_all_arm.sh <python> <game folder> <folder in work/>
cd "$(dirname "$0")/../.." || exit 2
"$1" -I tools/recomp/genimage.py "$2/GameAssembly.dll" "$(pwd -W)/work/$3" all 500 10 && bash tools/recomp/build_arm.sh "$3" all
