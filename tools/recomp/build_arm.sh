#!/usr/bin/env bash
# Compile a genimage.py output folder for ARM64 Android and link the test host.
# usage: build_arm.sh <folder in work/> <objects|link|all> [extra flags]      Objects go to <folder>/$V (default: fast).
# The translated sound libraries (translate_sound.sh) in work/$SOUND, sound1 unless told otherwise, are linked in; SOUND=none leaves them out.
# V=arm is the debugging build (TRACE), V=fast optimises for speed, V=lean for size (nearly equal in practice).
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; export O="$W/$1"; WHAT="$2"; shift 2
export CC="$W/tools/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
export V="${V:-fast}"; case $V in arm) VF="-DRT_TRACE" OPT=-Os;; fast*) VF="-DRT_IMG_SYMS=1 -mtune=cortex-x3" OPT=-O2;; *) VF="-DRT_IMG_SYMS=1 -mtune=cortex-x3" OPT=-Os;; esac; export OPT
export CF="--target=aarch64-linux-android30 -march=armv8.4-a -fPIC -fvisibility=hidden -Iruntime -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-asynchronous-unwind-tables -DRT_TSO=2 $VF -w $*"
mkdir -p "$O/$V"
one() { b=$(basename "$1" .c); o="$O/$V/$b.o"; [ "$o" -nt "$1" ] && [ "$o" -nt runtime/x86rt.h ] && return 0
  "$CC" $OPT $CF -c "$1" -o "$o.tmp" > "$O/$V/$b.log" 2>&1 && mv "$o.tmp" "$o" || { echo "FAILED $b: $(grep -m2 error "$O/$V/$b.log")"; return 1; }; }
export -f one
S="$W/${SOUND:-sound1}"; [ -f "$S/modules.c" ] || S=
[ "$WHAT" = link ] || python -I tools/recomp/unaligned.py mark "$O" ${S:+"$S"/*/} || exit 1
if [ "$WHAT" != link ]; then ls "$O"/*.c | xargs -P 12 -I{} bash -c 'one "{}"' || exit 1; echo "objects ready: $(ls "$O/$V"/*.o | wc -l)"; fi
if [ -n "$S" ] && [ "$WHAT" != link ]; then mkdir -p "$S/$V"; for m in "$S"/*/table_*.c; do d="$(dirname "$m")"; n="$(basename "$d")"; mkdir -p "$S/$V/$n"; ls "$d"/*.c | O="$S" V="$V/$n" xargs -P 12 -I{} bash -c 'one "{}"' || exit 1; done; O="$S" one "$S/modules.c" || exit 1; echo "sound objects ready: $(ls "$S/$V"/*/*.o | wc -l)"; fi
[ "$WHAT" = objects ] && exit 0
mkdir -p "$O/$V/host"
for f in host_android win32_android plugins_android unwind il2cpp_tests bridge bridge_tests game_patches sync_android sound_android rumble_android companion_android; do "$CC" -O2 -g $CF -c "runtime/$f.c" -o "$O/$V/host/$f.o" || exit 1; done
"$CC" -O2 $CF -c "$W/bridge/icall_sigs.c" -o "$O/$V/host/icall_sigs.o" || exit 1
ls "$O/$V"/*.o "$O/$V"/host/*.o ${S:+"$S/$V"/*.o "$S/$V"/*/*.o} | sed 's/.*/"&"/' > "$O/$V/objects.rsp"
"$CC" --target=aarch64-linux-android30 -fuse-ld=lld -Wl,--strip-debug -Wl,-z,max-page-size=16384 "@$O/$V/objects.rsp" -lm -laaudio -o "$O/$V/host_arm" && ls -la "$O/$V/host_arm" | awk '{print "host_arm", $5/1e6, "MB"}'
