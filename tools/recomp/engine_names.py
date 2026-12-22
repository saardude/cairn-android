"""Filter: puts function names behind unity+<address>.   ... | python -I engine_names.py <libunity.sym.so>"""
import bisect, os, re, subprocess, sys
sys.stdin.reconfigure(encoding="utf8", errors="replace"); sys.stdout.reconfigure(encoding="utf8", errors="replace")
text = sys.stdin.read()
if "unity+" in text:
    nm = os.getcwd().replace("\\", "/") + "/work/tools/ndk/android-ndk-r27c/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-nm.exe"
    rows = sorted((int(l[:16], 16), l[19:]) for l in subprocess.run([nm, "-C", sys.argv[1]], capture_output=True, encoding="utf8", errors="replace").stdout.splitlines() if l[17:18] in ("t", "T"))
    at = [r[0] for r in rows]
    def name(m):
        v = int(m[1], 16); a, n = rows[bisect.bisect(at, v) - 1]
        return f"\n    {n.split('(')[0][-90:]}+{v - a:x}"
    text = re.sub(r" ?unity\+([0-9a-f]+)", name, text)
print(text, end="")
