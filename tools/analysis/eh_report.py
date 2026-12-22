"""Exception handlers of a PE64: which handlers functions use, and how many catch blocks and resume points there are."""
import collections, os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "recomp"))
import x64toc as T
img = T.Image(sys.argv[1]); c = collections.Counter(); first = {}
for b, _, r in img.frag:
    if b != r: continue
    u = img.unwind.get(b)
    if u is None: continue
    fl = img.mem[u] >> 3
    if fl & 3:
        n = img.mem[u + 2]; h = img.u32(u + 4 + 2 * ((n + 1) & ~1)); d = img.u32(u + 8 + 2 * ((n + 1) & ~1)); c[h] += 1
        first.setdefault(h, (hex(b), hex(d), hex(img.u32(d)) if d < img.size - 4 else None))
print("functions with handlers", sum(c.values()), "of", len(img.ranges))
for h, n in c.most_common(12): print(hex(h), n, first[h])
print("functions with resume points", len(img.resume), "points", sum(map(len, img.resume.values())))
