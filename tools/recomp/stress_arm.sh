#!/usr/bin/env bash
# Repeat the host tests on the device with very frequent collections: stress_arm.sh <host_arm file> <runs> [GC_EVERY]
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; ADB="$W/tools/adb/platform-tools/adb.exe"; D=/data/local/tmp/cairn; export MSYS_NO_PATHCONV=1
"$ADB" push "$1" $D/host_stress | tail -1
"$ADB" shell "cd $D; rm -f stall.txt; chmod 755 host_stress; i=0; while [ \$i -lt $2 ]; do ( STALL_AFTER=50 GC_EVERY=${3:-100} timeout 60 ./host_stress image.bin $D/game $D/il2cpp_data > stress\$i.txt 2>&1; echo exit \$? >> stress\$i.txt ) & i=\$((i+1)); [ \$((i % 3)) = 0 ] && wait; done; wait; for f in stress*.txt; do echo \"\$f \$(grep -c ^PASS \$f) pass \$(grep -c ^FAIL \$f) fail \$(grep -E 'STOP|rounds' \$f | tr '\\n' ' ') \$(tail -1 \$f)\"; done; grep -l STOP stress*.txt | head -1 | xargs -r cat > stall.txt; rm -f stress[0-9]*.txt" | tr -d '\r'
