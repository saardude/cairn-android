#!/usr/bin/env bash
# Compile a genimage.py output folder and the PC host. Only missing or outdated objects are rebuilt.
# usage: build_host.sh <folder in work/> <optimisation, e.g. -O1> [extra flags]
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; O="$W/$1"; OPT="$2"; shift 2
export ZIG_GLOBAL_CACHE_DIR="$W/zigcache" ZIG_LOCAL_CACHE_DIR="$W/zigcache" ZIG="$W/tools/zig/ziglang/zig.exe" O
export NDKCC="$W/tools/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe" HDR="$W/tools/zig/ziglang/lib/libc/include/any-windows-any"
TGT="-target x86_64-windows-gnu"
export CF="$OPT -Iruntime -fno-sanitize=undefined -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-asynchronous-unwind-tables -w $*"
one() { b=$(basename "$1" .c); o="$O/$b.o"; [ "$o" -nt "$1" ] && [ "$o" -nt runtime/x86rt.h ] && return 0
  "$NDKCC" $CF --target=x86_64-w64-windows-gnu -isystem "$HDR" -c "$1" -o "$o" > "$O/$b.log" 2>&1 || { echo "FAILED $b: $(grep -m2 error "$O/$b.log")"; return 1; }; }
export -f one
ls "$O"/*.c | xargs -P 14 -I{} bash -c 'one "{}"' || exit 1
"$ZIG" cc $TGT $CF -c runtime/host_win.c -o "$O/host_win.obj" || exit 1
"$ZIG" cc $TGT $CF -c runtime/unwind.c -o "$O/unwind.obj" || exit 1
"$ZIG" cc $TGT $CF -c runtime/game_patches.c -o "$O/game_patches.obj" || exit 1
"$ZIG" cc $TGT $CF -c runtime/il2cpp_tests.c -o "$O/il2cpp_tests.obj" || exit 1
ls "$O"/*.o "$O"/*.obj | sed 's/.*/"&"/' > "$O/objects.rsp"
"$ZIG" cc $TGT $CF "@$O/objects.rsp" -o "$O/host.exe" && ls -la "$O/host.exe" | awk '{print "host.exe", $5/1e6, "MB"}'
