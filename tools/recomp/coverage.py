"""How much of a PE64 can x64toc translate? Prints counts only, never code.

usage: python -I coverage.py <dll> [sample size, 0 = every function] [processes]
"""
import collections
import multiprocessing as mp
import os
import random
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import x64toc as T  # noqa: E402

IMG = MD = None


def init(path):
    global IMG, MD
    IMG, MD = T.Image(path), T.make_md()


def work(entries):
    r = collections.Counter()
    bad, calls, new = collections.Counter(), set(), set()
    for e in entries:
        r["functions"] += 1
        try:
            f = T.Function(IMG, MD, e)
            f.emit()
        except T.Unsupported as x:
            r["failed"] += 1
            bad["whole function: " + str(x)] += 1
            continue
        r["instructions"] += len(f.ins)
        r["tables"] += len(f.tables)
        if f.unsupported:
            r["partial"] += 1
            r["bad instructions"] += len(f.unsupported)
            bad.update({f"{m} ({w})" for m, w in f.unsupported})
        else:
            r["complete"] += 1
        for t in f.calls | f.code_refs:
            if IMG.in_code(t) and IMG.owner(t) is None:
                new.add(t)
    return r, bad, new


def main():
    path, n, procs = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 5000, int(sys.argv[3]) if len(sys.argv) > 3 else 12
    t0 = time.time()
    img = T.Image(path)
    known = set(img.ranges)
    leaves = img.pointer_leaves()
    print(f"functions with unwind data {len(known):,}, leaf functions found through pointers {len(leaves):,}", flush=True)
    todo = sorted(known | leaves)
    if n and n < len(todo):
        todo = random.Random(1).sample(todo, n)
    seen, r, bad, rnd = set(known | leaves), collections.Counter(), collections.Counter(), 0
    with mp.Pool(procs, init, (path,)) as pool:
        while todo:
            rnd += 1
            random.Random(2).shuffle(todo)
            new = set()
            for a, b, c in pool.imap_unordered(work, [todo[k:k + 200] for k in range(0, len(todo), 200)]):
                r.update(a)
                bad.update(b)
                new |= c
            todo = sorted(new - seen)
            seen |= new
            print(f"round {rnd}: {len(todo):,} further leaf functions reached by calls ({time.time() - t0:.0f}s)", flush=True)
    for k, v in r.items():
        print(f"  {k}: {v:,}")
    print(f"  fully translated: {100 * r['complete'] / r['functions']:.2f}% of functions, "
          f"{100 * (1 - r['bad instructions'] / max(1, r['instructions'])):.4f}% of instructions")
    print("  not handled (functions affected):")
    for k, v in bad.most_common(40):
        print(f"    {v:6,} {k}")


if __name__ == "__main__":
    main()
