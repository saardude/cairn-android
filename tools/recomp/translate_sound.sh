#!/usr/bin/env bash
# Translate the game's sound library and the effect libraries its sound data uses, to sit beside the game code.
# usage: translate_sound.sh <python> <game folder> <output folder name in work/>
cd "$(dirname "$0")/../.." || exit 2
PY="$1"; G="$2/Cairn_Data/Plugins/x86_64"; O="$(pwd -W)/work/$3"; mkdir -p "$O"
one() { "$PY" -I tools/recomp/genimage.py "$G/$1.dll" "$O/$1" all 150 "$3" "$2" > "$O/$1.log" 2>&1; echo "$1: $(tail -1 "$O/$1.log")"; }
one AkUnitySoundEngine 0x7400000 3 & one AkConvolutionReverb 0x7760000 1 & one AkSynthOne 0x77c0000 1 & one MasteringSuite 0x7800000 1 & one AkMotion 0x7850000 1 & wait
{ echo '#include "guest.h"'; for m in AkUnitySoundEngine AkConvolutionReverb AkSynthOne MasteringSuite AkMotion; do echo "extern const guest_module module_$m;"; done
  echo 'const guest_module *const guest_modules[] = { &module_AkUnitySoundEngine, &module_AkConvolutionReverb, &module_AkSynthOne, &module_MasteringSuite, &module_AkMotion, 0 };'; } > "$O/modules.c"
