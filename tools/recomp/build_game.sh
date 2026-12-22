#!/usr/bin/env bash
# Package Unity's Android player with the translated game code: build_game.sh <folder in work/> <game folder>
# The result, <folder>/arm/cairn.apk, contains game data and code: never share it.
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; O="$W/$1/${V:-fast}"; A=android/game; T="$O/game"; J="$(ls -d "$W"/tools/jdk/*/)bin"; B="$W/tools/build-tools/android-14"; P="$W/tools/platform/android-34/android.jar"; U="$W/unity/Variations/il2cpp/Release"
N="$W/tools/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
bash tools/recomp/build_arm.sh "$1" link || exit 1
mkdir -p "$T/classes" "$T/dex" "$T/lib"; python -I tools/recomp/exports.py "$W/$1/table.c" "$W/bridge/exports.h" || exit 1
CF="--target=aarch64-linux-android30 -march=armv8.4-a -fPIC -fvisibility=hidden -Iruntime -Iwork/bridge -O2 -g -DRT_TSO=2 $([ "$V" = arm ] && echo -DRT_TRACE || echo -DRT_IMG_SYMS=1) -w"
"$N" $CF -c runtime/engine_android.c -o "$T/engine_android.o" || exit 1
"$N" --target=aarch64-linux-android30 -shared -fuse-ld=lld -Wl,--strip-debug -Wl,-z,max-page-size=16384 -Wl,-soname,libil2cpp.so "@$O/objects.rsp" "$T/engine_android.o" -lm -ldl -laaudio -o "$T/lib/libil2cpp.so" || exit 1
cp "$U/Libs/arm64-v8a/libmain.so" "$T/lib/"; python -I tools/recomp/patch_engine.py "$U/Libs/arm64-v8a/libunity.so" "$T/lib/libunity.so" || exit 1
"$J/javac.exe" -nowarn -source 11 -target 11 -classpath "$P;$U/Classes/classes.jar" -d "$T/classes" $(find $A/src -name '*.java') 2>&1 | grep -E "error|\.java:" 
"$J/jar.exe" cf "$T/own.jar" -C "$T/classes" . || exit 1
"$J/java.exe" -cp "$B/lib/d8.jar" com.android.tools.r8.D8 --release --min-api 30 --lib "$P" --output "$T/dex" "$T/own.jar" "$U/Classes/classes.jar" 2>&1 | grep -E "^Error|rror:" 
"$B/aapt2.exe" compile --dir $A/res -o "$T/res.zip" && "$B/aapt2.exe" link -I "$P" --manifest $A/AndroidManifest.xml -o "$T/base.apk" "$T/res.zip" || exit 1
python -I tools/recomp/game_data.py "$2/Cairn_Data" "$W/unity/Data/Resources/unity default resources" "$T/base.apk" "$T/unaligned.apk" "$T/dex/classes.dex" "$T/lib" || exit 1
"$B/zipalign.exe" -f -p 4 "$T/unaligned.apk" "$T/aligned.apk" && "$J/java.exe" -jar "$B/lib/apksigner.jar" sign --ks "$W/tools/test.keystore" --ks-pass pass:android --out "$O/cairn.apk" "$T/aligned.apk" && rm "$T/unaligned.apk" "$T/aligned.apk" && ls -la "$O/cairn.apk" | awk '{print "cairn.apk", $5/1e6, "MB"}'
