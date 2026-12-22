#!/usr/bin/env bash
# Original machine code versus translated C, 8 shards in parallel.
# usage: run_difftest.sh <python> <GameAssembly.dll> <new output folder name in work/> <functions per shard> <trials> [optimisation]
# KEEP=1 reuses the C already generated in that folder.
cd "$(dirname "$0")/../.." || exit 2
W="$(pwd -W)/work"; PY="$1"; DLL="$2"; O="$W/$3"; N="$4"; K="$5"; OPT="${6:--O1}"
if [ -z "$KEEP" ] && [ -e "$O" ]; then echo "$O already exists: choose a new folder name"; exit 2; fi
mkdir -p "$O"
export ZIG_GLOBAL_CACHE_DIR="$W/zigcache" ZIG_LOCAL_CACHE_DIR="$W/zigcache"
CF="$OPT -Iruntime -fno-sanitize=undefined -fwrapv -fno-strict-aliasing -ffp-contract=off -w"
one() {
  s=$1
  if [ -z "$KEEP" ]; then
    "$PY" -I tools/recomp/difftest.py "$DLL" "$O" "$s" 8 "$N" > "$O/gen$s.txt" 2>&1 || { echo "shard $s: generator failed"; tail -3 "$O/gen$s.txt"; return; }
  fi
  "$W/tools/zig/ziglang/zig.exe" cc -target x86_64-windows-gnu $CF "$O/shard$s.c" runtime/difftest_win.c -o "$O/shard$s.exe" > "$O/cc$s.txt" 2>&1 ||
    { echo "shard $s: compile failed"; grep -m5 error "$O/cc$s.txt"; return; }
  for _ in $(seq 60); do [ -f "$O/image.ready" ] && break; sleep 1; done
  first=0; killed=0; : > "$O/res$s.txt"
  while :; do                                   # a test that kills the process is recorded, then skipped
    "$O/shard$s.exe" "$O/image.bin" "$K" $first >> "$O/res$s.txt" 2> "$O/err$s.txt"; rc=$?
    grep -q "^DONE" "$O/res$s.txt" && break
    last=$(tail -1 "$O/err$s.txt" | tr -dc 0-9)
    [ -n "$last" ] || { echo "shard $s: harness did not start (exit $rc)"; return; }
    echo "KILLED $last" >> "$O/res$s.txt"; killed=$((killed + 1)); first=$((last + 1))
    [ $killed -gt 40 ] && { echo "shard $s: gave up after 40 process deaths"; break; }
  done
}
for s in 0 1 2 3 4 5 6 7; do one $s & done; wait
cat "$O"/gen?.txt | awk '{n += $3} END {print "functions selected:", n}'
echo "distinct instructions exercised: $(cat "$O"/shard?.mnem | tr -d '\r' | sed 's/$/\n/' | sort -u | grep -c .)"
cat "$O"/res?.txt | tr -d '\r' | awk '/^FN ok/{ok++} /^FN bad/{bad++} /^FN fault/{f++} /^KILLED/{k++} /^DONE/{r+=$2; b+=$3; t+=$4; d++}
  END {print "identical:", ok+0, " different:", bad+0, " always faulted (no evidence):", f+0, " killed the harness:", k+0
       print "shards finished:", d+0, "of 8  runs:", r, " both faulted:", b, " timed out:", t}'
grep -h MISMATCH "$O"/res?.txt | sed -E 's/MISMATCH f_[0-9a-f]+ trial [0-9]+: ([a-z ]+) [0-9]+.*/\1/' | sort | uniq -c
