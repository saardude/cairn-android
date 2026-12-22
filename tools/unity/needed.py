"""Which parts of Unity's Android Support installer hold the few files the port needs, so that a player downloads 10 MB of it instead of 503.
python -I needed.py <installer.exe> <url> <out.json>       (reuses unpack_support.py)"""
import hashlib, json, os, sys
args = sys.argv[1:]; here = os.path.dirname(os.path.abspath(__file__)); sys.argv = ["", args[0], "-", r"il2cpp/Release/(Libs/arm64-v8a/lib(unity|main)\.so|Classes/classes\.jar)$|Data/Resources/unity default resources$"]
s = open(here + "/unpack_support.py").read(); exec(s[:s.index('if sys.argv[2] == "-":')])
files, need = [], set()
for o, n in want:
    k = o // first; b = b"".join(unlzma(*chunks[j]) for j in (k, k + 1))[o - k * first:]; size, = struct.unpack("<Q", b[:8]); o += 8
    ks = range(o // first, (o + size - 1) // first + 1); need |= set(ks); d = b"".join(unlzma(*chunks[j]) for j in ks)[o - ks[0] * first:][:size]
    files.append([n.split("/")[-1], o, size, hashlib.sha256(d).hexdigest()])
ranges = []
for k in sorted(need):
    a, n = chunks[k]
    if ranges and a - ranges[-1][1] < 64: ranges[-1][1] = a + n
    else: ranges.append([a, a + n])
json.dump({"url": args[1], "total": os.path.getsize(args[0]), "size": first, "ranges": ranges, "chunks": [[k, *chunks[k]] for k in sorted(need)], "files": files}, open(args[2], "w"), indent=1)
print(files, ranges, sum(b - a for a, b in ranges) / 1e6, "MB")
