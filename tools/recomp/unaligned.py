"""Functions with many unaligned memory accesses, which trap on ARM (see runtime/unaligned.h).
  unaligned.py find <log of a run with PERF=2> <libil2cpp.so of that run> <llvm-nm>   adds the busiest ones to unaligned.txt
  unaligned.py mark <folders with translated C ...>                                   gives the listed functions the trap-free accesses; can be repeated"""
import bisect, collections, glob, os, re, subprocess, sys
LIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), "unaligned.txt")
known = {l.split()[0] for l in open(LIST)} if os.path.exists(LIST) else set()
PLAIN = {f"f_{int(l.split()[0][2:], 16) - int(os.environ.get('SHIFT', '0'), 0):x}" for l in open(LIST.replace("unaligned.txt", "plain.txt"))}      # pure calculation in the sound library: runtime/plain.h instead. SHIFT=0x7400000 for an accuracy test of that library alone
if sys.argv[1] == "find":
    syms = sorted((int(p[0], 16), p[2]) for p in (l.split() for l in subprocess.run([sys.argv[4], sys.argv[3]], capture_output=True, text=True).stdout.splitlines()) if len(p) == 3 and p[1] in "tT")
    base = next(a for a, n in syms if n == "rt_dispatch"); at = [a for a, _ in syms]; n = collections.Counter(); spots = collections.defaultdict(set)
    for l in open(sys.argv[2], errors="replace"):
        if l.startswith("UN "): _, o, k = l.split(); f = syms[bisect.bisect_right(at, base + int(o)) - 1][1]; n[f] += int(k); spots[f].add(o)
    total = sum(n.values()); print(f"{total} accesses in {len(n)} functions")
    for f, k in n.most_common(12): print(f"  {100 * k / total:5.1f}%  {f}  {len(spots[f])} places")
    print("not translated code:", [(f, k) for f, k in n.most_common() if not f.startswith(("f_", "orig_f_"))][:8])
    new = {re.sub("^orig_", "", f) for f in n if f.startswith(("f_", "orig_f_"))} - known
    with open(LIST, "w", newline="\n") as o: o.write("".join(f + "\n" for f in sorted(known | new)))
    print(len(new), "added,", len(known | new), "listed")
else:
    done = files = 0
    for p in (p for d in sys.argv[2:] for p in glob.glob(d + "/*.c")):
        s = open(p, encoding="utf8").read(); t = s
        for m in reversed(list(re.finditer(r'(?m)^(?:static )?(?:__attribute__\(\(\w+\)\) )?void (?:orig_)?(f_[0-9a-f]+)\(cpu \*restrict c\) \{', s))):
            if m[1] not in known | PLAIN: continue
            h = "plain" if m[1] in PLAIN else "unaligned"
            done += 1
            if s[:m.start()].endswith(f'#include "{h}.h"\n'): continue
            e = s.index("\n}", m.end()) + 2; a = m.start(); z = e
            if s[:a].endswith('#include "unaligned.h"\n'): a -= len('#include "unaligned.h"\n'); z += len('\n#include "unaligned_end.h"')
            body = s[m.start():e].replace("while (R1) { st8(R7, ld8(R6)); R6 += 1; R7 += 1; R1--; }", "rt_copy8(&R7, &R6, &R1);") if h == "plain" else s[m.start():e]
            t = t[:a] + f'#include "{h}.h"\n' + body + f'\n#include "{h}_end.h"' + t[z:]
        if t != s: open(p, "w", encoding="utf8", newline="\n").write(t); files += 1
    print(f"unaligned accesses: {done} functions marked, {files} files changed")
