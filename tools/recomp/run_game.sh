#!/usr/bin/env bash
# Install and start the packaged game: run_game.sh <folder in work/> [seconds to watch] [environment, e.g. "HOST_VERBOSE=1"]
# SHOTS="5 10" takes more screenshots after so many seconds (screen_5.png ...), PRESS="12:a 15:ls:0,-32767_3" uses the controller then (see pad.sh; _3 holds for 3 seconds).
# Saves the port's own log, Unity's log and a screenshot next to the APK.
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; O="$W/$1/${V:-fast}"; ADB="$W/tools/adb/platform-tools/adb.exe"; N=org.cairnport.game; D=/sdcard/Android/data/$N/files; export MSYS_NO_PATHCONV=1
exec < /dev/null
have="$("$ADB" shell "p=\$(pm path $N 2>/dev/null | cut -d: -f2); [ -n \"\$p\" ] && md5sum \$p" | cut -c1-32)"
[ "$have" = "$(md5sum < "$O/cairn.apk" | cut -c1-32)" ] || "$ADB" install --no-incremental -r "$O/cairn.apk" 2>&1 | tail -1
"$ADB" shell "am force-stop $N; mkdir -p $D"
[ "$("$ADB" shell "md5sum $D/image.bin 2>/dev/null" | cut -c1-32)" = "$(md5sum < "$W/$1/image.bin" | cut -c1-32)" ] || "$ADB" push "$W/$1/image.bin" $D/image.bin | tail -1
for b in "$W/${SOUND:-sound1}"/*/*.bin; do [ -f "$b" ] || continue; d=$D/$(basename "$b")          # SILENT=1: without them the game runs with stand-ins for its sound library
  [ -z "$SILENT" ] || { "$ADB" shell "rm -f $d"; continue; }; [ "$("$ADB" shell "md5sum $d 2>/dev/null" | cut -c1-32)" = "$(md5sum < "$b" | cut -c1-32)" ] || "$ADB" push "$b" $d | tail -1; done
"$ADB" push tools/recomp/pad.sh /data/local/tmp/cairn/pad.sh > /dev/null
"$ADB" shell "rm -f $D/log.txt; echo '$3' | tr ' ' '\n' > $D/env.txt; logcat -c; am start -W -n $N/.GameActivity | grep -E 'Error|Status'; i=0; while [ \$i -lt ${2:-20} ] && { [ \$i -lt 3 ] || pidof $N > /dev/null; }; do sleep 1; i=\$((i+1)); case ' $SHOTS ' in *\" \$i \"*) screencap -p /data/local/tmp/cairn/s\$i.png;; esac; for k in $PRESS; do [ \"\${k%%:*}\" = \$i ] && sh /data/local/tmp/cairn/pad.sh \$(echo \${k#*:} | tr _ ' ') & done; done; pidof $N > /dev/null && echo \"still running after \$i s\" || echo \"ended within \$i s\"; screencap -p /data/local/tmp/cairn/s.png"
for i in $SHOTS; do "$ADB" pull /data/local/tmp/cairn/s$i.png "$O/screen_$i.png" > /dev/null 2>&1 && "$ADB" shell "rm /data/local/tmp/cairn/s$i.png"; done
"$ADB" pull /data/local/tmp/cairn/s.png "$O/screen.png" > /dev/null; "$ADB" shell "rm /data/local/tmp/cairn/s.png; cat $D/log.txt 2>/dev/null" | tr -d '\r' > "$O/log.txt"
"$ADB" logcat -d | tr -d '\r' > "$O/logcat.txt"; "$ADB" shell "am force-stop $N"; wc -l "$O/log.txt" "$O/logcat.txt" | head -2
