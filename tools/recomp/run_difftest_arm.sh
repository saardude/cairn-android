#!/usr/bin/env bash
# Accuracy test on the connected Android device, for a folder already made by run_difftest.sh.
# usage: run_difftest_arm.sh <folder in work/> <trials> [optimisation and flags]
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; O="$W/$1"; K="$2"; OPT="${3:--Os -DRT_STRICT_LOADS=1}"; export MSYS_NO_PATHCONV=1
ADB="$W/tools/adb/platform-tools/adb.exe"; CC="$W/tools/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
export ZIG_GLOBAL_CACHE_DIR="$W/zigcache" ZIG_LOCAL_CACHE_DIR="$W/zigcache"; mkdir -p "$O/arm"
CF="-Iruntime -fwrapv -fno-strict-aliasing -ffp-contract=off -w"
one() { s=$1
  "$W/tools/zig/ziglang/zig.exe" cc -target x86_64-windows-gnu -O1 -DRT_STRICT_LOADS=1 -fno-sanitize=undefined $CF "$O/shard$s.c" runtime/difftest_win.c -o "$O/arm/rec$s.exe" > "$O/arm/cc$s.txt" 2>&1 || { echo "shard $s: PC compile failed"; return; }
  RECORD="$O/arm/rec$s.bin" "$O/arm/rec$s.exe" "$O/image.bin" "$K" > "$O/arm/rec$s.txt" 2>/dev/null; grep -q ^DONE "$O/arm/rec$s.txt" || { echo "shard $s: recording failed"; return; }
  "$CC" --target=aarch64-linux-android30 -march=armv8.4-a -DRT_TSO=2 $OPT $CF "$O/shard$s.c" runtime/difftest_arm.c -lm -o "$O/arm/test$s" > "$O/arm/cca$s.txt" 2>&1 || { echo "shard $s: ARM compile failed"; grep -m3 error "$O/arm/cca$s.txt"; }; }
for s in 0 1 2 3 4 5 6 7; do one $s & done; wait
D=/data/local/tmp/cairn/diff_$(basename "$1"); "$ADB" shell "mkdir -p $D"
[ "$("$ADB" shell "stat -c %s $D/image.bin 2>/dev/null" | tr -d '\r')" = "$(stat -c %s "$O/image.bin")" ] || "$ADB" push "$O/image.bin" $D/image.bin > /dev/null
"$ADB" push "$O"/arm/test? "$O"/arm/rec?.bin $D/ 2>&1 | tail -1
"$ADB" shell "cd $D; chmod 755 test?; for s in 0 1 2 3 4 5 6 7; do ./test\$s image.bin rec\$s.bin > out\$s.txt 2>&1 & done; wait; cat out?.txt" | tr -d '\r' > "$O/arm/result.txt"
awk '/^FN ok/{ok++} /^FN bad/{bad++} /^FN fault/{f++} /^DONE/{r+=$2; b+=$3; t+=$4; x+=$6; d++}
  END {print "on ARM identical:", ok+0, " different:", bad+0, " always faulted (no evidence):", f+0; print "shards finished:", d+0, "of 8  runs:", r, " both faulted:", b, " timed out:", t, " unaligned fix-ups:", x}' "$O/arm/result.txt"
grep MISMATCH "$O/arm/result.txt" | sed -E 's/MISMATCH f_[0-9a-f]+ trial [0-9]+: ([a-z ]+).*/\1/' | sort | uniq -c; grep -v "^FN\|^DONE\|^MISM" "$O/arm/result.txt" | head -5
