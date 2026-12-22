#!/usr/bin/env bash
# Package the launcher app with the compiler and Python for ARM64 Android. No game data goes in. Result: work/conv/launcher.apk
# DEBUG=1 makes an app that adb's run-as can look into. KEYSTORE and KEYPASS: the signing key; updates install only when signed with the same one.
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; A=android/launcher; T="$W/conv/apk"; J="$(ls -d "$W"/tools/jdk/*/)bin"; B="$W/tools/build-tools/android-14"; P="$W/tools/platform/android-34/android.jar"; Z="$(ls -d "$W"/dl/zig_arm/x/*/)"
mkdir -p "$T/classes" "$T/dex" "$T/lib/arm64-v8a"
cp -u "${Z}zig" "$T/lib/arm64-v8a/libzig.so"; cp "$W/device_tools/python" "$T/lib/arm64-v8a/libpythonmain.so"; cp "$W/device_tools/libpython3.14.so" "$T/lib/arm64-v8a/"
"$J/javac.exe" -nowarn -source 11 -target 11 -classpath "$P" -d "$T/classes" $(find $A/src -name '*.java') 2>&1 | grep -E "error|\.java:"
"$J/jar.exe" cf "$T/own.jar" -C "$T/classes" . && "$J/java.exe" -cp "$B/lib/d8.jar" com.android.tools.r8.D8 --release --min-api 30 --lib "$P" --output "$T/dex" "$T/own.jar" || exit 1
# the game's activity and second screen are built on Unity's classes, which are not ours to ship: they go in as a file and are loaded beside them
U="$W/unity/Variations/il2cpp/Release/Classes/classes.jar"; mkdir -p "$T/gclasses" "$T/gdex"
"$J/javac.exe" -nowarn -source 11 -target 11 -classpath "$P;$U" -d "$T/gclasses" $(find android/game/src -name '*.java') 2>&1 | grep -E "error|\.java:"
"$J/jar.exe" cf "$T/game.jar" -C "$T/gclasses" . && "$J/java.exe" -cp "$B/lib/d8.jar" com.android.tools.r8.D8 --release --min-api 30 --lib "$P" --classpath "$U" --output "$T/gdex" "$T/game.jar" || exit 1
"$B/aapt2.exe" compile --dir $A/res -o "$T/res.zip" && "$B/aapt2.exe" link ${DEBUG:+--debug-mode} -I "$P" --manifest $A/AndroidManifest.xml -o "$T/base.apk" "$T/res.zip" || exit 1
python -I tools/recomp/pack_kit.py "$W" "$T" "${VERSION:-0.1}" || exit 1
"$B/zipalign.exe" -f -p 4 "$T/u.apk" "$T/a.apk" && "$J/java.exe" -jar "$B/lib/apksigner.jar" sign --ks "${KEYSTORE:-$W/tools/test.keystore}" --ks-pass "pass:${KEYPASS:-android}" --out "$W/conv/launcher.apk" "$T/a.apk" && ls -la "$W/conv/launcher.apk" | awk '{print "launcher.apk", $5/1e6, "MB"}'
