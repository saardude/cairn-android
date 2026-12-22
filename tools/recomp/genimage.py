"""Translate a whole PE64 (or some sections of it) into compilable C chunks for runtime/host_win.c.

usage: python -I genimage.py <dll> <new out dir> <sections, comma separated, or all> [functions per chunk] [processes] [shift]
With a shift the DLL is one more library beside the game code, that many bytes into the guest image (see guest_module in runtime/guest.h).
Functions outside the chosen sections that are called directly become stubs that report themselves.
PART_MB=5 in the environment splits large chunks into chunk_*_1.c and so on, for a device with little memory.
Writes chunk_*.c, table.c, image.bin. Everything written is derived from the game: keep it in work/.
"""
import os
import pickle
import random
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pefile  # noqa: E402
import pool as workers  # noqa: E402
import reglocal as L  # noqa: E402
import x64toc as T  # noqa: E402

IMG = MD = OUT = None
PART = int(float(os.environ.get("PART_MB", "0")) * 1e6)      # split pieces of more than this many MB of C; 0 leaves them whole
# Cairn 1.1.638: IL2CPP's raise exception, rethrow, null reference, index out of range, Exception::Raise
NEVER_RETURN = {0x60b6e0, 0x60b710, 0x60b720, 0x60b730, 0x620f60}
# Functions the port changes: the translation is named orig_f_<rva>, runtime/game_patches.c supplies f_<rva>
PATCHED = {0x3b7ca30, 0x4b5b670, 0x4b5b710, 0x7437440, 0x74be240}


def init(path, out, shift):
    global IMG, MD, OUT
    IMG, MD, OUT = T.Image(path, shift), T.make_md(), out


def work(job):
    name, entries = job
    calls, new, bad, done, facts, refs = set(), set(), [], [], {}, set()
    for e in entries:
        try:
            try:
                f = T.Function(IMG, MD, e)
                lines = f.emit_lines()
            except T.Unsupported:
                f = T.Function(IMG, MD, e, never_return=NEVER_RETURN)
                lines = f.emit_lines()
        except T.Unsupported as x:
            bad.append((e, str(x)))
            done.append((e, None, f'rt_trap(c, {e:#x}, "not translated: {x}");'))
            continue
        done.append((e, bool(f.resume), lines))
        facts[e] = L.Facts(L.parse(lines[2:-1]), L.saved_regs(IMG, e))
        refs |= f.code_refs
        calls |= f.calls
        new |= {t for t in f.calls | f.code_refs if IMG.in_code(t) and IMG.owner(t) is None}
    with open(os.path.join(OUT, name + ".tmp"), "wb") as o:                 # for write(), once the whole program is known
        pickle.dump((done, calls), o, 5)
    return set(entries), calls, new, bad, facts, refs


class Resumes:
    def __init__(self, resume):
        self.resume = resume


def write(job):
    name, callee, lo = job
    with open(os.path.join(OUT, name + ".tmp"), "rb") as o:
        done, calls = pickle.load(o)
    get, txt = lambda g: callee.get(g, callee[L.IND]), []
    for e, resume, lines in done:
        if resume is None:
            txt.append(T.FN_PROTO % e + f" {{ {lines} }}")
            continue
        body = lines[2:-1]
        t = T.Function.finish(Resumes(resume), lines[:2] + L.rewrite(body, L.parse(body), get, lo[e]) + lines[-1:])
        if e in PATCHED:
            t = t.replace(f"void f_{e:x}(", f"void orig_f_{e:x}(", 1)
        txt.append(t)
    head, parts, size = '#include "x86rt.h"\n' + "".join(T.FN_PROTO % x + ";\n" for x in sorted(calls | {d[0] for d in done})), [[]], 0
    for t in txt:
        if PART and size and size + len(t) > PART:      # a large piece takes the compiler too much memory on a handheld
            parts.append([])
            size = 0
        parts[-1].append(t)
        size += len(t)
    for k, part in enumerate(parts):
        s, p = head + "\n".join(part) + "\n", os.path.join(OUT, name + (f"_{k}" if k else "") + ".c")
        if not os.path.exists(p) or open(p, encoding="utf8", newline="").read() != s:   # keeps the object file valid
            with open(p, "w", encoding="utf8", newline="\n") as o:
                o.write(s)


def main():
    path, out, sections = sys.argv[1], sys.argv[2], sys.argv[3]
    per, procs = int(sys.argv[4]) if len(sys.argv) > 4 else 600, int(sys.argv[5]) if len(sys.argv) > 5 else 12
    shift = int(sys.argv[6], 0) if len(sys.argv) > 6 else 0
    os.makedirs(out, exist_ok=True)                     # an existing folder is refreshed
    t0, img = time.time(), T.Image(path, shift)
    ok = [(a, a + n) for name, a, n, c in img.sections if c & 0x20000000 and (sections == "all" or name in sections.split(","))]
    chosen = lambda a: any(s <= a < e for s, e in ok)
    todo = sorted(e for e in set(img.ranges) | img.pointer_leaves() | img.gap_leaves() if chosen(e))
    done, calls, bad, n, facts, refs, names = set(), set(), [], 0, {}, set(), {}
    ticks, tell = [0], (lambda phase, total: (ticks.__setitem__(0, ticks[0] + 1), print(f"@{phase} {ticks[0]} {total}", flush=True))) if os.environ.get("PROGRESS") else lambda *_: None
    with workers.make(procs, init, (path, out, shift)) as pool:
        while todo:
            jobs = [todo[k:k + per] for k in range(0, len(todo), per)]
            jobs = [(f"chunk_{n + k:04d}", j) for k, j in enumerate(jobs)]
            n += len(jobs)
            random.Random(1).shuffle(jobs)
            new = set()
            names.update(jobs)
            for d, c, nw, b, fa, rf in pool.imap_unordered(work, jobs):
                tell("translate", n)
                facts.update(fa)
                refs |= rf
                done |= d
                calls |= c
                new |= nw
                bad += b
            todo = sorted(x for x in new - done if chosen(x))
        t1 = time.time()
        sol = L.Solution(facts)
        called = {g for f in facts.values() for g in f.calls}
        taken = refs | {img.u64(r) - img.base for r in img.relocs} | (set(facts) - called)
        odd = sol.check(taken)
        print(f"translated in {t1 - t0:.0f}s, registers analysed in {time.time() - t1:.0f}s; "
              f"{len(odd)} functions reachable indirectly read registers outside the calling convention (see convention_report.py)", flush=True)
        jobs = []
        for name, es in names.items():
            gs = {sol.key(g) for e in es if e in facts for g in facts[e].calls} | {L.IND}
            jobs.append((name, {g: sol.callee(g) for g in gs}, {e: sol.LO[e] for e in es if e in facts}))
        ticks[0] = 0
        for _ in pool.imap_unordered(write, jobs):
            tell("write", len(jobs))
        for name in names:
            os.remove(os.path.join(out, name + ".tmp"))
    pe = pefile.PE(path, fast_load=True)
    pe.parse_data_directories([pefile.DIRECTORY_ENTRY[k] for k in ("IMAGE_DIRECTORY_ENTRY_IMPORT", "IMAGE_DIRECTORY_ENTRY_EXPORT", "IMAGE_DIRECTORY_ENTRY_TLS")])
    stubs = sorted(calls - done)
    dll = os.path.splitext(os.path.basename(path))[0]
    kind = "static const" if shift else "const"         # another DLL's tables are reached through its guest_module
    with open(os.path.join(out, f"table_{dll}.c" if shift else "table.c"), "w", newline="\n") as o:
        o.write('#include "x86rt.h"\n#include "guest.h"\n')
        if shift:
            o.write("#define guest_fns fns\n#define guest_imports imports\n#define guest_exports exports\n")
        o.writelines(T.FN_PROTO % x + ";\n" for x in sorted(done))
        o.writelines(T.FN_PROTO % x + f' {{ rt_missing(c, {x:#x}); }}\n' for x in stubs)
        o.write(kind + " guest_fn guest_fns[] = {\n" + "".join(f"{{ {x:#x}, f_{x:x} }},\n" for x in sorted(done | set(stubs))) + "};\n")
        if not shift:
            o.write(f"const uint32_t guest_nfns = {len(done) + len(stubs)};\n")
        o.write(kind + " guest_import guest_imports[] = {\n")
        for d in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
            for i in d.imports:
                o.write(f'{{ {i.address - pe.OPTIONAL_HEADER.ImageBase + shift:#x}, "{d.dll.decode()}", {"0" if i.import_by_ordinal else chr(34) + i.name.decode() + chr(34)}, {i.ordinal or 0} }},\n')
        o.write("{ 0 } };\n" + kind + " guest_export guest_exports[] = {\n")
        o.writelines(f'{{ "{s.name.decode()}", {s.address + shift:#x} }},\n' for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name)
        b, tls = pe.OPTIONAL_HEADER.ImageBase - shift, "0, 0, 0, 0"
        if hasattr(pe, "DIRECTORY_ENTRY_TLS"):
            t = pe.DIRECTORY_ENTRY_TLS.struct
            tls = (f"{t.StartAddressOfRawData - b:#x}, {t.EndAddressOfRawData - t.StartAddressOfRawData + t.SizeOfZeroFill}, "
                   f"{t.AddressOfIndex - b:#x}, {t.AddressOfCallBacks - b if t.AddressOfCallBacks else 0:#x}")
        pd = pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
        info = f"{{ {pe.OPTIONAL_HEADER.AddressOfEntryPoint + shift:#x}, {tls}, {pd.VirtualAddress + shift:#x}, {pd.Size} }}"
        if shift:
            o.write(f'{{ 0 }} }};\nconst guest_module module_{dll} = {{ "{dll}", {shift:#x}, {img.size - shift:#x}, fns, {len(done) + len(stubs)}, imports, exports, {info} }};\n')
        else:
            o.write(f"{{ 0 }} }};\nconst guest_info guest = {info};\n")
    with open(os.path.join(out, dll + ".bin" if shift else "image.bin"), "wb") as f:
        rel = sorted(r - shift for r in img.relocs)
        f.write(struct.pack("<QII", img.base + shift, img.size - shift, len(rel)) + struct.pack(f"<{len(rel)}I", *rel) + img.mem[shift:])
    print(f"{len(done):,} functions in {n} chunks, {len(stubs):,} stubs, {len(bad)} not translated, {time.time() - t0:.0f}s")


if __name__ == "__main__":
    main()
