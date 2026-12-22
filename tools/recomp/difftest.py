"""Differential test: run original functions of a PE64 and their translations on the same inputs.

Picks functions whose whole call tree is direct, small and fully translated and that never touch the
OS, writable globals or thread data, so both versions can run in one process. Writes C to work/.
usage: python -I difftest.py <dll> <out dir> <shard> <shards> <functions per shard> [max call tree]
"""
import os
import random
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reglocal as L  # noqa: E402
import x64toc as T  # noqa: E402

# ", 0x1f80);" is the fixed stmxcsr answer: the translation does not track the sticky floating-point exception flags
BAD = (", 0x1f80);", "rt_trap(c, 0", "rt_dispatch", "gs_base", "rt_cpuid", "rt_cas128")


def main():
    path, out, shard, shards, want = sys.argv[1], sys.argv[2], *map(int, sys.argv[3:6])
    maxtree = int(sys.argv[6]) if len(sys.argv) > 6 else int(os.environ.get("MAXTREE", 12))
    mintree = int(os.environ.get("MINTREE", 1))         # 3 or more: only functions that make calls
    img, md = T.Image(path), T.make_md()
    writable = [(a, a + n) for _, a, n, c in img.sections if c & 0x80000000]
    entries = sorted(set(img.ranges) | img.pointer_leaves())
    random.Random(7).shuffle(entries)
    if os.environ.get("ONLY"):                          # hexadecimal addresses, comma separated: test just these
        entries = [int(x, 16) for x in os.environ["ONLY"].split(",") for _ in range(shards)]
    cache = {}

    def get(e):
        """(C text, direct callees, instruction count, mnemonics), or None if not testable."""
        if e not in cache:
            cache[e] = None
            try:
                f = T.Function(img, md, e, 3000)
                lines = f.emit_lines()
                txt = f.finish(list(lines))
            except T.Unsupported:
                return None
            glob = [int(x, 16) for x in re.findall(r"IMG(?: \+ |_AT\()(0x[0-9a-f]+)", txt)]
            if f.unsupported or f.indirect or f.code_refs or any(b in txt.replace("rt_trap(c, 0x", "TRAP") for b in BAD):
                return None
            if any(a <= g < b for g in glob for a, b in writable):
                return None
            if {i.mnemonic for i in f.ins.values()} & {"rcpps", "rcpss", "rsqrtps", "rsqrtss", "stmxcsr"}:
                return None                             # approximations: the C version is exact on purpose
            if re.search(r'"(int 0x|ud2)', txt):
                return None
            cache[e] = (txt, f.calls, len(f.ins), {i.mnemonic for i in f.ins.values()}, f, lines)
        return cache[e]

    chosen, need, mnem = [], {}, set()
    for e in entries[shard::shards]:
        if len(chosen) >= want:
            break
        tree, work, ok = {}, [e], True
        while work and ok:
            x = work.pop()
            if x in tree:
                continue
            g = get(x)
            if g is None or len(tree) >= maxtree:
                ok = False
                break
            tree[x] = g[0]
            work += g[1]
        if ok and get(e)[2] >= 4 and len(tree) >= mintree:
            chosen.append(e)
            need.update(tree)
            for x in tree:
                mnem |= get(x)[3]
    if os.environ.get("LOCALS", "1") == "1":            # the pass under test: registers in C locals
        nodes = {x: L.parse(cache[x][5][2:-1]) for x in need}
        sol = L.Solution({x: L.Facts(nodes[x], L.saved_regs(img, x)) for x in need})
        for x in need:
            f, lines = cache[x][4], cache[x][5]
            need[x] = f.finish(lines[:2] + L.rewrite(lines[2:-1], nodes[x], sol.callee, sol.LO[x]) + lines[-1:])
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, f"shard{shard}.c"), "w", newline="\n") as f:
        f.write('#include "x86rt.h"\n')
        for x in sorted(need):
            f.write(T.FN_PROTO % x + ";\n")
        for x in sorted(need):
            f.write(need[x] + "\n")
        f.write("typedef struct { uint32_t rva; void (*fn)(cpu *restrict); } entry;\nconst entry tests[] = {\n")
        f.writelines(f"{{ {x:#x}, f_{x:x} }},\n" for x in chosen)
        f.write("};\nconst unsigned ntests = sizeof tests / sizeof *tests;\n")
    if shard == 0:
      with open(os.path.join(out, "image.bin"), "wb") as f:               # relocatable image for the harness
        rel = sorted(img.relocs)
        f.write(struct.pack("<QII", img.base, img.size, len(rel)) + struct.pack(f"<{len(rel)}I", *rel) + img.mem)
    if shard == 0:
        open(os.path.join(out, "image.ready"), "w").close()
    with open(os.path.join(out, f"shard{shard}.mnem"), "w") as f:
        f.write("\n".join(sorted(mnem)))
    print(f"shard {shard}: {len(chosen)} functions to test, {len(need)} translated, {len(mnem)} distinct instructions")


if __name__ == "__main__":
    main()
