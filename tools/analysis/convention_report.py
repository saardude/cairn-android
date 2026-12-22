"""Functions that themselves read registers which the Windows calling convention leaves undefined on entry.
usage: python -I convention_report.py <dll> [first rva] [last rva]"""
import collections, multiprocessing as mp, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "recomp"))
import reglocal as L, x64toc as T

def init(p):
    global I, M
    I, M = T.Image(p), T.make_md()

def one(es):
    out = []
    for e in es:
        try:
            f = T.Function(I, M, e); lines = f.emit_lines()
        except T.Unsupported:
            continue
        x = L.Solution({e: L.Facts(L.parse(lines[2:-1]), L.saved_regs(I, e))}).check([e]).get(e)
        if x: out.append((e, [n[0] for n in L.names(x)]))
    return out

if __name__ == "__main__":
    img = T.Image(sys.argv[1]); a, b = (int(x, 16) for x in (sys.argv[2:4] or ("0", "ffffffff")))
    es = sorted(e for e in set(img.ranges) | img.pointer_leaves() | img.gap_leaves() if a <= e < b)
    with mp.Pool(12, init, (sys.argv[1],)) as p:
        r = sorted(x for c in p.imap_unordered(one, [es[k:k + 300] for k in range(0, len(es), 300)]) for x in c)
    print(len(r), "of", len(es)); print(collections.Counter(" ".join(x[1]) for x in r).most_common(25))
    for e, n in r[:60]: print(f"{e:x}:{'/'.join(n)}", end="  ")
