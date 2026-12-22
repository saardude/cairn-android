"""Static recompiler: x86-64 functions of a Windows PE (Cairn's GameAssembly.dll) -> C.

Each guest function becomes `void f_<rva>(cpu *restrict c)` using runtime/x86rt.h. The output is derived from
the user's own game file: it belongs in work/ and must never be committed or shared.

Used as a library by coverage.py and difftest.py.
"""
import bisect
import re
import struct

import capstone
import pefile
from capstone import x86 as X

FN_PROTO = "void f_%x(cpu *restrict c)"


class Unsupported(Exception):
    pass


# ---------------------------------------------------------------- image
class Image:
    def __init__(self, path, shift=0):
        """shift: where this DLL sits in the combined guest image. All addresses here include it; tables inside the DLL do not."""
        pe = pefile.PE(path, fast_load=True)
        assert not shift & 0xffff
        self.shift = shift
        self.base = pe.OPTIONAL_HEADER.ImageBase - shift
        self.size = pe.OPTIONAL_HEADER.SizeOfImage + shift
        mem = bytearray(self.size)
        self.code, self.sections = [], []
        for s in pe.sections:
            d = s.get_data()[:max(s.Misc_VirtualSize, 0)]
            at = s.VirtualAddress + shift
            mem[at:at + len(d)] = d
            name = s.Name.rstrip(b"\0").decode("latin1")
            self.sections.append((name, at, s.Misc_VirtualSize, s.Characteristics))
            if s.Characteristics & 0x20000000:
                self.code.append((at, at + s.Misc_VirtualSize))
        self.mem = bytes(mem)
        dirs = pe.OPTIONAL_HEADER.DATA_DIRECTORY
        self._pdata(dirs[3].VirtualAddress + shift, dirs[3].Size)
        self._relocs(dirs[5].VirtualAddress + shift, dirs[5].Size)

    def u32(self, a):
        return struct.unpack_from("<I", self.mem, a)[0]

    def u64(self, a):
        return struct.unpack_from("<Q", self.mem, a)[0]

    def rva(self, a):
        """An image-relative address stored in one of the DLL's own tables."""
        return self.u32(a) + self.shift

    def in_code(self, a):
        return any(s <= a < e for s, e in self.code)

    def _pdata(self, rva, size):
        """Merge chained unwind entries (split or shrink-wrapped functions) into their parent."""
        ent = [struct.unpack_from("<III", self.mem, rva + i) for i in range(0, size - 11, 12)]
        ent = [(b + self.shift, e + self.shift, u + self.shift) for b, e, u in ent if b]
        parent = {}
        for b, _, u in ent:
            if u & 1:                                   # points at another RUNTIME_FUNCTION
                parent[b] = self.rva(u & ~1)
            elif (self.mem[u] >> 3) & 4:                # UNW_FLAG_CHAININFO
                n = self.mem[u + 2]
                parent[b] = self.rva(u + 4 + 2 * ((n + 1) & ~1))

        def root(b):
            for _ in range(32):
                if b not in parent or parent[b] == b:
                    return b
                b = parent[b]
            return b
        self.ranges = {}
        for b, e, _ in ent:
            self.ranges.setdefault(root(b), []).append((b, e))
        for r in self.ranges.values():
            r.sort()
        self.frag = sorted((b, e, root(b)) for b, e, _ in ent)
        self._fb = [f[0] for f in self.frag]
        self.unwind = {b: u for b, _, u in ent if not u & 1}
        self._resume_points()

    # ---- C++ exceptions: addresses inside a function where execution goes on after one of its catch blocks
    def _packed(self, p):
        """FuncInfo4 compressed unsigned integer -> (value, next position)"""
        b = self.mem[p]
        n = 1 if not b & 1 else 2 if not b & 2 else 3 if not b & 4 else 4 if not b & 8 else 5
        v = int.from_bytes(self.mem[p:p + min(n, 4)], "little") >> n if n < 5 else self.u32(p + 1)
        return v, p + n

    def _fh4(self, entry, p):
        """Continuation addresses named in a function's __CxxFrameHandler4 tables."""
        m, h = self.mem, self.mem[p]
        p += 1
        if h & 4:
            _, p = self._packed(p)
        p += 4 if h & 8 else 0
        if not h & 16:
            return
        q = self.rva(p)
        blocks, q = self._packed(q)
        for _ in range(blocks):
            for _ in range(3):
                _, q = self._packed(q)
            a, q = self.rva(q), q + 4
            n, a = self._packed(a)
            for _ in range(n):
                k = m[a]
                a += 1
                if k & 1:
                    _, a = self._packed(a)
                a += 4 if k & 2 else 0
                if k & 4:
                    _, a = self._packed(a)
                a += 4                                  # the catch block itself
                for _ in range(k >> 4 & 3):
                    if k & 8:
                        t, a = self.rva(a), a + 4
                    else:
                        t, a = self._packed(a)
                        t += entry
                    yield t

    def _resume_points(self):
        self.resume, by = {}, {}
        for b, u in self.unwind.items():
            if b in self.ranges and self.mem[u] >> 3 & 3 and not self.mem[u] >> 3 & 4:
                t = u + 4 + 2 * ((self.mem[u + 2] + 1) & ~1)
                by.setdefault(self.rva(t), []).append((b, self.rva(t + 4)))
        self.eh = {b for v in by.values() for b, _ in v}

        def add(t):
            o = self.owner(t) if self.in_code(t) else None
            if o in self.eh and t != o:
                self.resume.setdefault(o, set()).add(t)
        if by:                                          # the C++ handler is by far the most common one
            for b, p in max(by.values(), key=len):
                try:
                    for t in self._fh4(b, p):
                        add(t)
                except (IndexError, struct.error):
                    pass
        for s, e in self.code:                          # catch blocks that return an address: lea rax,[rip+x]
            for h in re.finditer(rb"\x48\x8d\x05(....)", self.mem[s:e], re.S):
                t = s + h.end() + struct.unpack("<i", h[1])[0]
                if s <= t < e and self.owner(t) not in (None, t):
                    if self.owner(s + h.start()) != self.owner(t):
                        add(t)

    def _relocs(self, rva, size):
        self.relocs, p = set(), rva
        while p < rva + size:
            page, n = struct.unpack_from("<II", self.mem, p)
            if not n:
                break
            for (v,) in struct.iter_unpack("<H", self.mem[p + 8:p + n]):
                if v >> 12 == 10:
                    self.relocs.add(page + self.shift + (v & 0xfff))
            p += n

    def owner(self, a):
        """Entry of the unwind-described function that contains a, or None."""
        i = bisect.bisect_right(self._fb, a) - 1
        return self.frag[i][2] if i >= 0 and a < self.frag[i][1] else None

    def leaf_range(self, a):
        """Code without unwind data runs, at most, up to the next described function."""
        i = bisect.bisect_right(self._fb, a)
        end = next(e for s, e in self.code if s <= a < e)
        return [(a, min(end, self._fb[i]) if i < len(self._fb) else end)]

    def pointer_leaves(self):
        """Leaf functions whose address is stored somewhere in the image (method tables, vtables)."""
        out = set()
        for r in self.relocs:
            t = self.u64(r) - self.base
            if 0 <= t < self.size and self.in_code(t) and self.owner(t) is None:
                out.add(t)
        return out

    def gap_leaves(self):
        """Aligned code after padding that no unwind entry describes: leaf functions reached in ways we cannot see."""
        out, m = set(), self.mem
        for s, e in self.code:
            p = s
            for b, fe, _ in [f for f in self.frag if s <= f[0] < e] + [(e, e, 0)]:
                q = (p + 15) & ~15
                while q < b:
                    if m[q] != 0xCC and (q == p or m[q - 1] == 0xCC):
                        out.add(q)
                    q += 16
                p = max(p, fe)
        return out


# ---------------------------------------------------------------- registers
GPR = {}
for _i, _n in enumerate(("ax", "cx", "dx", "bx", "sp", "bp", "si", "di")):
    GPR["r" + _n], GPR["e" + _n], GPR[_n] = (_i, 64, 0), (_i, 32, 0), (_i, 16, 0)
    GPR[(_n[0] + "l") if _i < 4 else _n + "l"] = (_i, 8, 0)
    if _i < 4:
        GPR[_n[0] + "h"] = (_i, 8, 1)
for _i in range(8, 16):
    GPR[f"r{_i}"], GPR[f"r{_i}d"], GPR[f"r{_i}w"], GPR[f"r{_i}b"] = (_i, 64, 0), (_i, 32, 0), (_i, 16, 0), (_i, 8, 0)

CC = {"o": "of", "no": "!of", "b": "cf", "ae": "!cf", "e": "zf", "ne": "!zf", "be": "(cf || zf)", "a": "(!cf && !zf)",
      "s": "sf", "ns": "!sf", "p": "pf", "np": "!pf", "l": "(sf != of)", "ge": "(sf == of)",
      "le": "(zf || sf != of)", "g": "(!zf && sf == of)"}
PRED = {"eq": 0, "lt": 1, "le": 2, "unord": 3, "neq": 4, "nlt": 5, "nle": 6, "ord": 7}
SARITH = {"add": "a + b", "sub": "a - b", "mul": "a * b", "div": "a / b", "min": "SSE_MIN(a, b)", "max": "SSE_MAX(a, b)"}
BITOPS = {"xorps": "a ^ b", "xorpd": "a ^ b", "pxor": "a ^ b", "andps": "a & b", "andpd": "a & b", "pand": "a & b",
          "orps": "a | b", "orpd": "a | b", "por": "a | b", "andnps": "~a & b", "andnpd": "~a & b", "pandn": "~a & b"}
# packed integer: name -> (lane field, lane count, C type of the lane value, expression)
PINT = {}
for _s, _f, _n in (("b", "b", 16), ("w", "w", 8), ("d", "u", 4), ("q", "q", 2)):
    PINT["padd" + _s], PINT["psub" + _s] = (_f, _n, "a + b"), (_f, _n, "a - b")
    PINT["pcmpeq" + _s] = (_f, _n, "a == b ? -1 : 0")
for _s, _f, _n in (("b", "sb", 16), ("w", "sw", 8), ("d", "i", 4), ("q", "sq", 2)):
    PINT["pcmpgt" + _s] = (_f, _n, "a > b ? -1 : 0")
    PINT["pmins" + _s], PINT["pmaxs" + _s] = (_f, _n, "SSE_MIN(a, b)"), (_f, _n, "SSE_MAX(a, b)")
for _s, _f, _n in (("b", "b", 16), ("w", "w", 8), ("d", "u", 4)):
    PINT["pminu" + _s], PINT["pmaxu" + _s] = (_f, _n, "SSE_MIN(a, b)"), (_f, _n, "SSE_MAX(a, b)")
PINT.update({"pmullw": ("w", 8, "(uint32_t)a * b"), "pmulhw": ("sw", 8, "((int32_t)a * b) >> 16"),
             "pmulhuw": ("w", 8, "((uint32_t)a * b) >> 16"), "pmulld": ("u", 4, "a * b"),
             "paddusb": ("b", 16, "sat_u8(a + b)"), "paddusw": ("w", 8, "sat_u16(a + b)"),
             "psubusb": ("b", 16, "sat_u8(a - b)"), "psubusw": ("w", 8, "sat_u16(a - b)"),
             "paddsb": ("sb", 16, "sat_s8(a + b)"), "paddsw": ("sw", 8, "sat_s16(a + b)"),
             "psubsb": ("sb", 16, "sat_s8(a - b)"), "psubsw": ("sw", 8, "sat_s16(a - b)"),
             "pavgb": ("b", 16, "(a + b + 1) >> 1"), "pavgw": ("w", 8, "(a + b + 1) >> 1")})
UNPCK = {"unpcklps": ("u", 4, 0), "unpckhps": ("u", 4, 1), "unpcklpd": ("q", 2, 0), "unpckhpd": ("q", 2, 1)}
for _s, _f, _n in (("bw", "b", 16), ("wd", "w", 8), ("dq", "u", 4), ("qdq", "q", 2)):
    UNPCK["punpckl" + _s], UNPCK["punpckh" + _s] = (_f, _n, 0), (_f, _n, 1)
PMOVX = {}
for _s, _f, _t, _n in (("bw", "b", "w", 8), ("bd", "b", "u", 4), ("bq", "b", "q", 2), ("wd", "w", "u", 4), ("wq", "w", "q", 2), ("dq", "u", "q", 2)):
    PMOVX["pmovzx" + _s] = (_f, _t, _n)
    PMOVX["pmovsx" + _s] = ({"b": "sb", "w": "sw", "u": "i"}[_f], _t, _n)
MOV128 = {"movaps", "movups", "movapd", "movupd", "movdqa", "movdqu", "movntps", "movntdq", "movntpd", "lddqu", "movntdqa"}
NOPS = {"nop", "pause", "prefetchnta", "prefetcht0", "prefetcht1", "prefetcht2", "prefetchw", "emms", "endbr64", "fnop"}


class Function:
    """Decodes one function by following its control flow, then emits C."""

    def __init__(self, img, md, entry, max_ins=200000, never_return=()):
        """never_return: calls that end the path. Without it, code after them is decoded too, which can be a jump table."""
        self.img, self.md, self.entry, self.never = img, md, entry, never_return
        self.ranges = list(img.ranges.get(entry) or img.leaf_range(entry))
        self.ins, self.labels, self.tables = {}, set(), {}
        self.calls, self.code_refs, self.unsupported = set(), set(), []
        self.indirect, self.noreturn, self.falls = False, set(), {}
        self._decode(max_ins)

    def at(self, rva):
        """An address in the image. The second form lets the ARM compiler use one symbol per megabyte (x86rt.h)."""
        if 0x1000 <= rva < len(self.img.mem):
            return f"IMG_AT({rva:#x}, {rva >> 20:02x}, {rva & 0xfffff:#x})"
        return f"(uint64_t)(IMG + {rva:#x})"

    def inside(self, a):
        return any(b <= a < e for b, e in self.ranges)

    def absorb(self, t):
        """A jump into the middle of another function's block (a shared tail): translate that block here as well."""
        o = self.img.owner(t)
        if o not in (None, t, self.entry) and not self.inside(t) and len(self.ranges) < 64:
            self.ranges += [(b, e) for b, e in self.img.ranges.get(o, ()) if b <= t < e]

    # -------------------------------------------------------- decoding
    def _decode(self, max_ins):
        work, mem = [self.entry], self.img.mem
        self.resume = {t for t in self.img.resume.get(self.entry, ()) if self.inside(t)}
        self.labels |= self.resume
        work += self.resume
        while work:
            a = work.pop()
            hist = []
            while a not in self.ins:
                if not self.inside(a):
                    if not hist:
                        raise Unsupported("flow leaves function")
                    if mem[a] == 0xCC or not self.img.in_code(a) or hist[-1].mnemonic == "call":
                        self.noreturn.add(hist[-1].address)     # padding: only reached if a noreturn call returned
                    else:
                        self.falls[hist[-1].address] = a        # runs on into the next function: a tail jump
                        self.calls.add(a)
                    break
                i = next(self.md.disasm(mem[a:a + 15], a, 1), None)
                if i is None:
                    raise Unsupported("undecodable bytes")
                self.ins[a] = i
                hist.append(i)
                if len(self.ins) > max_ins:
                    raise Unsupported("function too large")
                m = i.mnemonic
                nxt = a + i.size
                if m[0] == "j":
                    op = i.operands[0]
                    if op.type == X.X86_OP_IMM:
                        t = op.imm
                        self.absorb(t)
                        if self.inside(t):
                            self.labels.add(t)
                            work.append(t)
                        else:
                            self.calls.add(t)
                    elif op.type == X.X86_OP_REG:
                        tab = self._jump_table(hist)
                        if tab:
                            self.tables[a] = tab
                            for t in tab:
                                self.labels.add(t)
                                work.append(t)
                        else:
                            self.indirect = True
                    else:
                        self.indirect = True
                    if m == "jmp":
                        break
                elif m in ("ret", "int3", "ud2"):
                    break
                elif m == "call":
                    op = i.operands[0]
                    if op.type == X.X86_OP_IMM:
                        self.calls.add(op.imm)
                        if op.imm in self.never:
                            self.noreturn.add(a)
                            break
                    else:
                        self.indirect = True
                elif m == "lea":
                    mo = i.operands[1].mem
                    if mo.base == X.X86_REG_RIP and self.img.in_code(nxt + mo.disp):
                        self.code_refs.add(nxt + mo.disp)
                a = nxt
            else:
                if hist:                                # fell through into code decoded earlier
                    self.labels.add(a)

    def _jump_table(self, hist):
        """MSVC: mov r32,[image_base + idx*4 + table]; add r64,image_base; jmp r64"""
        for i in reversed(hist[-14:-1]):
            if i.mnemonic == "mov" and i.operands[1].type == X.X86_OP_MEM:
                mo = i.operands[1].mem
                if mo.scale == 4 and mo.index and mo.base and i.operands[0].size == 4 and 0 < mo.disp < self.img.size - self.img.shift - 4:
                    out, p = [], mo.disp + self.img.shift
                    while len(out) < 8192 and p + 4 <= self.img.size:
                        t = self.img.rva(p)
                        if not self.inside(t):
                            break
                        out.append(t)
                        p += 4
                    return sorted(set(out)) or None
        return None

    # -------------------------------------------------------- operands
    def rn(self, r):
        n = self.md.reg_name(r)
        if n not in GPR:
            raise Unsupported("address register " + n)
        return GPR[n]

    def addr(self, i, op, seg=True):
        mo, t = op.mem, []
        a32 = i.addr_size == 4                          # 32-bit addressing: the sum wraps at 32 bits
        if i.addr_size not in (4, 8) or a32 and mo.segment:
            raise Unsupported("address size")
        if mo.base == X.X86_REG_RIP:
            return self.at(i.address + i.size + mo.disp)
        if seg and mo.segment:
            s = self.md.reg_name(mo.segment)
            if s == "gs":
                t.append("c->gs_base")
            elif s == "fs":
                raise Unsupported("fs segment")
        if mo.base:
            t.append(f"c->r[{self.rn(mo.base)[0]}]")
        if mo.index and self.md.reg_name(mo.index) not in ("riz", "eiz"):      # riz/eiz: no index
            t.append(f"c->r[{self.rn(mo.index)[0]}] * {mo.scale}")
        if mo.disp or not t:
            t.append(f"{mo.disp & 0xffffffffffffffff:#x}ull")
        return ("(uint64_t)(uint32_t)(" if a32 else "(") + " + ".join(t) + ")"

    # C runtime code that only works on its caller's data: exception table decoding, memory and maths routines.
    # Its unaligned table reads would trap with ARM's ordered instructions.
    PLAIN = ((0x697700, 0x69b000), (0x6be000, 0x6c7600))

    def ls(self, op, i):
        """Suffix of the memory helpers: plain accesses where no other thread can interfere (the thread's own
        stack, constants), ordered ones elsewhere."""
        base = self.md.reg_name(op.mem.base) if op.mem.base else ""
        if base == "rsp" or any(a <= self.entry < b for a, b in self.PLAIN):
            return "s"
        if base == "rip":
            a = i.address + i.size + op.mem.disp - (self.img.base if i.address >= self.img.base else 0)
            return "s" if any(v <= a < v + n and not c & 0x80000000 for _, v, n, c in self.img.sections) else ""
        return ""

    def is_x(self, op):
        return op.type == X.X86_OP_REG and self.md.reg_name(op.reg).startswith("xmm")

    def xi(self, op):
        n = self.md.reg_name(op.reg)
        if not n.startswith("xmm"):
            raise Unsupported("reg " + n)
        return int(n[3:])

    def reg(self, r):
        n = self.md.reg_name(r)
        if n not in GPR:
            raise Unsupported("reg " + n)
        k, w, h = GPR[n]
        return f"c->r[{k}]" if w == 64 else f"(uint8_t)(c->r[{k}] >> 8)" if h else f"(uint{w}_t)c->r[{k}]"

    def setreg(self, r, e):
        n = self.md.reg_name(r)
        if n not in GPR:
            raise Unsupported("reg " + n)
        k, w, h = GPR[n]
        if w == 64:
            return f"c->r[{k}] = {e};"
        if w == 32:
            return f"c->r[{k}] = (uint32_t)({e});"
        if h:
            return f"c->r[{k}] = (c->r[{k}] & ~0xff00ull) | ((uint64_t)(uint8_t)({e}) << 8);"
        return f"c->r[{k}] = (c->r[{k}] & ~{(1 << w) - 1:#x}ull) | (uint{w}_t)({e});"

    def src(self, i, op, w=None):
        w = w or op.size * 8
        if op.type == X.X86_OP_REG:
            return self.reg(op.reg)
        if op.type == X.X86_OP_IMM:
            if w == 64 and i.imm_size == 8 and i.address + i.imm_offset in self.img.relocs:
                return self.at(op.imm - self.img.base & 0xffffffffffffffff)
            return f"(uint{w}_t){op.imm & ((1 << w) - 1):#x}ull"
        return f"ld{w}{self.ls(op, i)}({self.addr(i, op)})"

    def dst(self, i, op, e):
        if op.type == X.X86_OP_REG:
            return self.setreg(op.reg, e)
        return f"st{op.size * 8}{self.ls(op, i)}({self.addr(i, op)}, {e});"

    def x128(self, i, op):
        return f"c->v[{self.xi(op)}]" if op.type == X.X86_OP_REG else f"ld128({self.addr(i, op)})"

    def xs(self, i, op, w):
        """Raw bits of a scalar or low lane."""
        if self.is_x(op):
            return f"c->v[{self.xi(op)}].{'u' if w == 32 else 'q'}[0]"
        return f"ld{w}{self.ls(op, i)}({self.addr(i, op)})"

    # -------------------------------------------------------- emission
    def goto(self, t):
        if self.inside(t):
            return f"goto L_{t:x};"
        if self.img.owner(t) not in (None, t):
            raise Unsupported("jump into another function")
        return f"{{ f_{t:x}(c); return; }}"

    def emit(self):
        return self.finish(self.emit_lines())

    def finish(self, out):
        """Whole text of the function from the lines of emit_lines(), possibly after reglocal.rewrite()."""
        if self.resume:                                 # leaving the function takes its frame off the list
            k = next(k for k, l in enumerate(out) if "RT_EH_ENTER" in l)
            out = out[:k + 1] + [re.sub(r"\breturn;", "RT_EH_RETURN(c);", l) for l in out[k + 1:]]
        return "\n".join(out)

    def emit_lines(self):
        """Line 0 is the prototype, line 1 declares the flags, the last line closes the function."""
        x87 = " double fp0 = 0, fp1 = 0;" if any(i.mnemonic == "fprem" for i in self.ins.values()) else ""
        out = [FN_PROTO % self.entry + " {", f"    FLAGS;{x87} RT_ENTER(c, {self.entry:#x});"]
        if self.resume:
            out.append("    RT_EH_ENTER(c) { switch (c->resume) { " + " ".join(f"case {t:#x}: goto L_{t:x};" for t in sorted(self.resume))
                       + f' default: rt_trap(c, {self.entry:#x}, "resume point"); return; }} }}')
        order = sorted(self.ins)
        if order[0] != self.entry:
            self.labels.add(self.entry)
            out.append(f"    goto L_{self.entry:x};")
        for k, a in enumerate(order):
            i = self.ins[a]
            if a in self.labels:
                out.append(f"L_{a:x}:;")
            try:
                s = self.one(i)
            except Unsupported as e:
                self.unsupported.append((i.mnemonic, str(e)))
                s = f'rt_trap(c, {a:#x}, "unsupported {i.mnemonic}"); return;'
            out.append("    " + s)
            nxt = a + i.size
            if a in self.falls:
                out.append("    " + self.goto(self.falls[a]))
                continue
            if a in self.noreturn:
                out.append(f'    rt_trap(c, {a:#x}, "returned from a noreturn call"); return;')
                continue
            if i.mnemonic not in ("jmp", "ret", "int3", "ud2") and (k + 1 == len(order) or order[k + 1] != nxt):
                self.labels.add(nxt)
                out.append(f"    goto L_{nxt:x};")
        out.append("}")
        # labels discovered while emitting were always decoded before, so they only need placing
        placed = {l for l in out if l.startswith("L_")}
        if any(f"L_{a:x}:;" not in placed for a in self.labels):
            return self._emit_again()
        return out

    def _emit_again(self):
        if getattr(self, "_again", False):
            raise Unsupported("label not placed")
        self._again, self.unsupported = True, []
        return self.emit_lines()

    def call_ret(self, i):
        return f"push64(c, {self.at(i.address + i.size)});"

    def one(self, i):
        m, ops = i.mnemonic, i.operands
        f = getattr(self, "i_" + m.replace(" ", "_"), None)
        if f:
            return f(i, ops)
        if m in NOPS:
            return ";"
        if m.startswith("lock ") or m.startswith("xacquire") or m.startswith("xrelease"):
            return self.locked(i, m.split(" ", 1)[1], ops)
        if m.startswith("rep") and " " in m:
            return self.rep(i, *m.split(" ", 1))
        if m[0] == "j" and m[1:] in CC:
            return f"if ({CC[m[1:]]}) {self.goto(ops[0].imm)}"
        if m.startswith("set") and m[3:] in CC:
            return self.dst(i, ops[0], f"(uint8_t)({CC[m[3:]]})")
        if m.startswith("cmov") and m[4:] in CC:
            w = ops[0].size * 8                         # a 32-bit cmov clears the upper half even when not taken
            return f"{{ uint{w}_t s = {self.src(i, ops[1])}; {self.setreg(ops[0].reg, f'{CC[m[4:]]} ? s : {self.reg(ops[0].reg)}')} }}"
        if ops and any(self.is_x(o) for o in ops) or m.startswith("cvt") or m[0] == "p" and m not in ("push", "pop", "popcnt"):
            return self.sse(i, m, ops)
        raise Unsupported("mnemonic")

    # ---- integer
    def i_mov(self, i, o):
        return self.dst(i, o[0], self.src(i, o[1], o[0].size * 8))
    i_movabs = i_mov

    def i_movzx(self, i, o):
        return self.dst(i, o[0], self.src(i, o[1]))

    def i_movsx(self, i, o):
        return self.dst(i, o[0], f"(uint{o[0].size * 8}_t)(int{o[1].size * 8}_t){self.src(i, o[1])}")
    i_movsxd = i_movsx

    def i_lea(self, i, o):
        return self.setreg(o[0].reg, self.addr(i, o[1], seg=False))

    def arith(self, i, o, expr, flags, store=True, extra=""):
        w = o[0].size * 8
        d = self.dst(i, o[0], "r") if store else ""
        return (f"{{ uint{w}_t a = {self.src(i, o[0])}, b = {self.src(i, o[1], w)}; {extra}uint{w}_t r = {expr}; "
                f"{flags.replace('$', str(w))}; {d} }}")

    def i_add(self, i, o): return self.arith(i, o, "a + b", "F_ADD($, r, a, b)")
    def i_sub(self, i, o): return self.zero(i, o) or self.arith(i, o, "a - b", "F_SUB($, r, a, b)")
    def i_cmp(self, i, o): return self.arith(i, o, "a - b", "F_SUB($, r, a, b)", store=False)
    def const(self, i, o, imm, value):
        """and r,0 and or r,-1 also set a register whatever it held before."""
        if o[0].type == X.X86_OP_REG and o[1].type == X.X86_OP_IMM and o[0].size >= 4:
            w = o[0].size * 8
            if o[1].imm & ((1 << w) - 1) == imm & ((1 << w) - 1):
                return f"{{ uint{w}_t r = {value}; F_LOGIC({w}, r); {self.setreg(o[0].reg, 'r')} }}"

    def i_and(self, i, o): return self.const(i, o, 0, "0") or self.arith(i, o, "a & b", "F_LOGIC($, r)")
    def i_or(self, i, o): return self.const(i, o, -1, "-1") or self.arith(i, o, "a | b", "F_LOGIC($, r)")
    def i_xor(self, i, o): return self.zero(i, o) or self.arith(i, o, "a ^ b", "F_LOGIC($, r)")

    def zero(self, i, o):
        """xor r,r and sub r,r clear a register and do not depend on its old value."""
        if o[0].type == o[1].type == X.X86_OP_REG and o[0].reg == o[1].reg and o[0].size >= 4:
            return f"{{ uint32_t r = 0; F_LOGIC(32, r); {self.setreg(o[0].reg, '0')} }}"
    def i_test(self, i, o): return self.arith(i, o, "a & b", "F_LOGIC($, r)", store=False)
    def i_adc(self, i, o): return self.arith(i, o, "a + b + ci", "F_ADC($, r, a, b, ci)", extra="uint8_t ci = cf; ")
    def i_sbb(self, i, o): return self.arith(i, o, "a - b - ci", "F_SBB($, r, a, b, ci)", extra="uint8_t ci = cf; ")

    def unary(self, i, o, expr, flags):
        w = o[0].size * 8
        return f"{{ uint{w}_t a = {self.src(i, o[0])}, r = {expr}; {flags.replace('$', str(w))} {self.dst(i, o[0], 'r')} }}"

    def i_inc(self, i, o): return self.unary(i, o, "a + 1", "F_INC($, r);")
    def i_dec(self, i, o): return self.unary(i, o, "a - 1", "F_DEC($, r);")
    def i_not(self, i, o): return self.unary(i, o, "~a", "")
    def i_neg(self, i, o): return self.unary(i, o, "0 - a", "F_SUB($, r, (uint$_t)0, a);")

    def i_bswap(self, i, o):
        w = o[0].size * 8
        return self.setreg(o[0].reg, f"__builtin_bswap{w}({self.reg(o[0].reg)})")

    def shift(self, i, o, name, full=True):
        w = o[0].size * 8
        n = self.src(i, o[1], 8) if len(o) > 1 else "1"
        fl = ", &cf, &of, &zf, &sf, &pf" if full else ", &cf, &of"
        return self.dst(i, o[0], f"{name}{w}({self.src(i, o[0])}, {n}{fl})")

    def i_shl(self, i, o): return self.shift(i, o, "shl")
    i_sal = i_shl
    def i_shr(self, i, o): return self.shift(i, o, "shr")
    def i_sar(self, i, o): return self.shift(i, o, "sar")
    def i_rol(self, i, o): return self.shift(i, o, "rol", False)
    def i_ror(self, i, o): return self.shift(i, o, "ror", False)

    def shiftd(self, i, o, name):
        w = o[0].size * 8
        if w == 16:
            raise Unsupported("16-bit double shift")
        return self.dst(i, o[0], f"{name}{w}({self.src(i, o[0])}, {self.src(i, o[1])}, {self.src(i, o[2], 8)}, &cf, &of, &zf, &sf, &pf)")

    def i_shld(self, i, o): return self.shiftd(i, o, "shld")
    def i_shrd(self, i, o): return self.shiftd(i, o, "shrd")

    def wide(self, i, o, signed):
        w = o[0].size * 8
        t, W = ("int" if signed else "uint"), {8: "int32_t", 16: "int32_t", 32: "int64_t", 64: "__int128"}[w]
        W = W if signed else ("unsigned " + W if W[0] == "_" else "u" + W)
        return w, f"{t}{w}_t", W

    def i_mul(self, i, o, signed=False):
        w, T, W = self.wide(i, o, signed)
        s = f"{{ {W} p = ({W})({T}){'(uint8_t)c->r[0]' if w == 8 else f'(uint{w}_t)c->r[0]'} * ({T}){self.src(i, o[0])}; "
        s += f"cf = of = p != ({W})({T})p; " if signed else f"cf = of = (p >> {w}) != 0; "
        if w == 8:
            return s + "c->r[0] = (c->r[0] & ~0xffffull) | (uint16_t)p; }"
        ax, dx = {16: ("ax", "dx"), 32: ("eax", "edx"), 64: ("rax", "rdx")}[w]
        return s + self._set(ax, f"(uint{w}_t)p") + self._set(dx, f"(uint{w}_t)(p >> {w})") + " }"

    def _set(self, name, e):
        k, w, _ = GPR[name]
        return f"c->r[{k}] = (c->r[{k}] & ~0xffffull) | ({e}); " if w == 16 else f"c->r[{k}] = {e}; "

    def i_imul(self, i, o):
        if len(o) == 1:
            return self.i_mul(i, o, True)
        w, T, W = self.wide(i, o, True)
        a, b = (o[0], o[1]) if len(o) == 2 else (o[1], o[2])
        return (f"{{ {W} p = ({W})({T}){self.src(i, a, w)} * ({T}){self.src(i, b, w)}; cf = of = p != ({W})({T})p; "
                f"{self.setreg(o[0].reg, f'(uint{w}_t)p')} }}")

    def i_div(self, i, o, signed=False):
        w, T, W = self.wide(i, o, signed)
        U = {8: "uint32_t", 16: "uint32_t", 32: "uint64_t", 64: "unsigned __int128"}[w]
        n = "(uint16_t)c->r[0]" if w == 8 else f"((({U})(uint{w}_t)c->r[2] << {w}) | (uint{w}_t)c->r[0])"
        n = f"({W})(int16_t){n}" if signed and w == 8 else f"({W})(int32_t){n}" if signed and w == 16 else f"({W}){n}"
        trap = f'{{ rt_trap(c, {i.address:#x}, "divide"); return; }}'
        s = f"{{ {W} n = {n}; {T} d = ({T}){self.src(i, o[0])}; if (!d) {trap} "
        if signed:                                      # the quotient of MIN / -1 does not exist in W
            s += f"if (d == -1 && n <= ({W})(({W})1 << {w - 1}) * -1) {trap} "
        s += f"{W} q = n / d, m = n % d; if (q != ({W})({T})q) {trap} "
        if w == 8:
            return s + "c->r[0] = (c->r[0] & ~0xffffull) | (uint8_t)q | ((uint32_t)(uint8_t)m << 8); }"
        ax, dx = {16: ("ax", "dx"), 32: ("eax", "edx"), 64: ("rax", "rdx")}[w]
        return s + self._set(ax, f"(uint{w}_t)q") + self._set(dx, f"(uint{w}_t)m") + "}"

    def i_idiv(self, i, o): return self.i_div(i, o, True)
    def i_cbw(self, i, o): return self._set("ax", "(uint16_t)(int8_t)c->r[0]")
    def i_cwde(self, i, o): return "c->r[0] = (uint32_t)(int16_t)c->r[0];"
    def i_cdqe(self, i, o): return "c->r[0] = (uint64_t)(int32_t)c->r[0];"
    def i_cwd(self, i, o): return self._set("dx", "(uint16_t)((int16_t)c->r[0] >> 15)")
    def i_cdq(self, i, o): return "c->r[2] = (uint32_t)((int32_t)c->r[0] >> 31);"
    def i_cqo(self, i, o): return "c->r[2] = (uint64_t)((int64_t)c->r[0] >> 63);"

    def i_push(self, i, o):
        if o[0].type == X.X86_OP_IMM:
            return f"push64(c, {o[0].imm & 0xffffffffffffffff:#x}ull);"
        if o[0].size != 8:
            raise Unsupported("push size")
        return f"{{ uint64_t t = {self.src(i, o[0])}; push64(c, t); }}"

    def i_pop(self, i, o):
        if o[0].size != 8:
            raise Unsupported("pop size")
        return f"{{ uint64_t t = pop64(c); {self.dst(i, o[0], 't')} }}"

    def i_call(self, i, o):
        if o[0].type == X.X86_OP_IMM:
            t = o[0].imm
            if self.img.owner(t) not in (None, t):
                raise Unsupported("call into another function")
            return f"{self.call_ret(i)} f_{t:x}(c);"
        return f"{{ uint64_t t = {self.src(i, o[0])}; {self.call_ret(i)} rt_dispatch(c, t); }}"

    def i_ret(self, i, o):
        return f"c->r[4] += {8 + (o[0].imm if o else 0)}; return;"
    def i_repz_ret(self, i, o): return self.i_ret(i, o)
    i_rep_ret = i_bnd_ret = i_repz_ret

    def i_jmp(self, i, o):
        if o[0].type == X.X86_OP_IMM:
            return self.goto(o[0].imm)
        t = self.src(i, o[0])
        if i.address in self.tables:
            cs = " ".join(f"case {t:#x}: goto L_{t:x};" for t in self.tables[i.address])
            return f'switch ({t} - (uint64_t)IMG) {{ {cs} default: rt_trap(c, {i.address:#x}, "jump table"); return; }}'
        return f"{{ uint64_t t = {t}; rt_dispatch(c, t); return; }}"

    def i_int3(self, i, o): return f'rt_trap(c, {i.address:#x}, "int3"); return;'
    def i_ud2(self, i, o): return f'rt_trap(c, {i.address:#x}, "ud2"); return;'
    def i_int(self, i, o): return f'rt_trap(c, {i.address:#x}, "int {o[0].imm:#x}"); return;'
    def i_cpuid(self, i, o): return "rt_cpuid(c);"
    def i_mfence(self, i, o): return "__atomic_thread_fence(__ATOMIC_SEQ_CST);"
    i_sfence = i_lfence = i_mfence
    def i_stmxcsr(self, i, o): return f"st32{self.ls(o[0], i)}({self.addr(i, o[0])}, 0x1f80);"      # default rounding, all exceptions masked
    def i_ldmxcsr(self, i, o): return ";"
    i_fldcw = i_fnclex = i_ldmxcsr
    def i_fnstcw(self, i, o): return f"st16{self.ls(o[0], i)}({self.addr(i, o[0])}, 0x27f);"          # Windows' default x87 control word

    # The x87 unit is only used by the C runtime's fmod: two loads, fprem until done, two stores.
    def i_fld(self, i, o):
        if o[0].type != X.X86_OP_MEM or o[0].size != 8:
            raise Unsupported("x87 form")
        return f"{{ uint64_t t = ld64{self.ls(o[0], i)}({self.addr(i, o[0])}); fp1 = fp0; memcpy(&fp0, &t, 8); }}"

    def i_fstp(self, i, o):
        if o[0].type != X.X86_OP_MEM or o[0].size != 8:
            raise Unsupported("x87 form")
        return f"{{ uint64_t t; memcpy(&t, &fp0, 8); st64{self.ls(o[0], i)}({self.addr(i, o[0])}, t); fp0 = fp1; }}"

    def i_fprem(self, i, o): return "fp0 = __builtin_fmod(fp0, fp1);"
    def i_fnstsw(self, i, o): return self._set("ax", "0")                           # C2 clear: the remainder is complete

    def i_rcr(self, i, o):
        w = o[0].size * 8
        if o[0].type != X.X86_OP_REG or len(o) > 1 and (o[1].type != X.X86_OP_IMM or o[1].imm != 1):
            raise Unsupported("rcr form")
        return f"{{ uint{w}_t a = {self.src(i, o[0])}, r = a >> 1 | (uint{w}_t)cf << {w - 1}; cf = a & 1; of = (r ^ a) >> {w - 1} & 1; {self.setreg(o[0].reg, 'r')} }}"
    def i_stc(self, i, o): return "cf = 1;"
    def i_clc(self, i, o): return "cf = 0;"
    def i_cld(self, i, o): return ";"

    def bt(self, i, o, op):
        w = o[0].size * 8
        if o[0].type == X.X86_OP_MEM and o[1].type == X.X86_OP_REG:     # bit string addressing
            s = f"{{ int64_t n = (int{w}_t){self.src(i, o[1])}; uint64_t p = {self.addr(i, o[0])} + (n >> 3); uint8_t a = ld8(p), k = 1 << (n & 7); cf = (a & k) != 0; "
            return s + (f"st8(p, a {op}); }}" if op else "}")
        s = f"{{ uint{w}_t a = {self.src(i, o[0])}, k = (uint{w}_t)1 << ({self.src(i, o[1], w if o[1].type == X.X86_OP_REG else 8)} & {w - 1}); cf = (a & k) != 0; "
        return s + (self.dst(i, o[0], f"(uint{w}_t)(a {op})") + " }" if op else "}")

    def i_bt(self, i, o): return self.bt(i, o, "")
    def i_bts(self, i, o): return self.bt(i, o, "| k")
    def i_btr(self, i, o): return self.bt(i, o, "& ~k")
    def i_btc(self, i, o): return self.bt(i, o, "^ k")

    def bitscan(self, i, o, e):
        w = o[0].size * 8
        return f"{{ uint{w}_t s = {self.src(i, o[1])}; zf = s == 0; if (s) {self.setreg(o[0].reg, e.replace('$', 'll((uint64_t)s)'))} }}"

    def i_bsf(self, i, o): return self.bitscan(i, o, "__builtin_ctz$")
    def i_bsr(self, i, o): return self.bitscan(i, o, "63 - __builtin_clz$")

    def i_popcnt(self, i, o):
        w = o[0].size * 8
        return f"{{ uint{w}_t s = {self.src(i, o[1])}; cf = of = sf = pf = 0; zf = s == 0; {self.setreg(o[0].reg, '__builtin_popcountll(s)')} }}"

    def i_tzcnt(self, i, o):
        w = o[0].size * 8
        return f"{{ uint{w}_t s = {self.src(i, o[1])}, r = s ? __builtin_ctzll(s) : {w}; cf = !s; zf = !r; {self.setreg(o[0].reg, 'r')} }}"

    def i_lzcnt(self, i, o):
        w = o[0].size * 8
        return f"{{ uint{w}_t s = {self.src(i, o[1])}, r = s ? __builtin_clzll((uint64_t)s) - {64 - w} : {w}; cf = !s; zf = !r; {self.setreg(o[0].reg, 'r')} }}"

    # ---- atomics
    def i_xchg(self, i, o):
        w = o[0].size * 8
        if o[0].type == X.X86_OP_REG and o[1].type == X.X86_OP_REG:
            return f"{{ uint{w}_t a = {self.reg(o[0].reg)}, b = {self.reg(o[1].reg)}; {self.setreg(o[0].reg, 'b')} {self.setreg(o[1].reg, 'a')} }}"
        me, r = (o[0], o[1]) if o[0].type == X.X86_OP_MEM else (o[1], o[0])
        return f"{{ uint{w}_t t = __atomic_exchange_n((uint{w}_t *){self.addr(i, me)}, {self.reg(r.reg)}, __ATOMIC_SEQ_CST); {self.setreg(r.reg, 't')} }}"

    def i_xadd(self, i, o):
        return self.arith(i, o, "a + b", "F_ADD($, r, a, b)", store=False).rstrip("} ") + f" {self.setreg(o[1].reg, 'a')} {self.dst(i, o[0], 'r')} }}"

    def i_cmpxchg(self, i, o, atomic=False):
        w = o[0].size * 8
        acc = f"(uint{w}_t)c->r[0]"
        ax = {8: "al", 16: "ax", 32: "eax", 64: "rax"}[w]
        setax = f"c->r[0] = (c->r[0] & ~0xffull) | (uint8_t)a;" if w == 8 else self._set(ax, "a")
        if o[0].type != X.X86_OP_MEM:
            raise Unsupported("cmpxchg register form")
        return (f"{{ uint{w}_t e = {acc}, a = e, r; __atomic_compare_exchange_n((uint{w}_t *){self.addr(i, o[0])}, &a, {self.reg(o[1].reg)}, 0, "
                f"__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); r = e - a; F_SUB({w}, r, e, a); if (!zf) {{ {setax} }} }}")

    def locked(self, i, m, o):
        w = o[0].size * 8 if o else 0
        if m == "cmpxchg":
            return self.i_cmpxchg(i, o)
        if m == "xchg":
            return self.i_xchg(i, o)
        if m == "cmpxchg16b":
            return (f"{{ unsigned __int128 e = ((unsigned __int128)c->r[2] << 64) | c->r[0], n = ((unsigned __int128)c->r[1] << 64) | c->r[3]; "
                    f"zf = rt_cas128({self.addr(i, o[0])}, &e, n); if (!zf) {{ c->r[0] = (uint64_t)e; c->r[2] = (uint64_t)(e >> 64); }} }}")
        if o[0].type != X.X86_OP_MEM:
            raise Unsupported("lock on register")
        p = f"(uint{w}_t *){self.addr(i, o[0])}"
        if m == "or" and o[1].type == X.X86_OP_IMM and o[1].imm == 0:
            return "__atomic_thread_fence(__ATOMIC_SEQ_CST);"           # MSVC's full barrier
        fl = {"add": "F_ADD", "xadd": "F_ADD", "sub": "F_SUB", "and": "F_LOGIC", "or": "F_LOGIC", "xor": "F_LOGIC"}
        if m in fl:
            fn, op = ("add", "+") if m in ("add", "xadd") else ({"sub": ("sub", "-"), "and": ("and", "&"), "or": ("or", "|"), "xor": ("xor", "^")}[m])
            args = "r, a, b" if m in ("add", "xadd", "sub") else "r"
            s = f"{{ uint{w}_t b = {self.src(i, o[1], w)}, a = __atomic_fetch_{fn}({p}, b, __ATOMIC_SEQ_CST), r = a {op} b; {fl[m]}({w}, {args}); "
            return s + (self.setreg(o[1].reg, "a") if m == "xadd" else "") + " }"
        if m in ("inc", "dec"):
            fn, op = ("add", "+") if m == "inc" else ("sub", "-")
            return f"{{ uint{w}_t r = __atomic_fetch_{fn}({p}, 1, __ATOMIC_SEQ_CST) {op} 1; F_{m.upper()}({w}, r); }}"
        if m in ("bts", "btr", "btc"):
            if o[1].type == X.X86_OP_REG:
                n, ad = f"int64_t n = (int{w}_t){self.src(i, o[1])};", f"({self.addr(i, o[0])} + (n >> {w.bit_length() - 1}) * {w // 8})"
            else:
                n, ad = f"int64_t n = {o[1].imm};", self.addr(i, o[0])
            fn, k = {"bts": ("or", "k"), "btr": ("and", f"(uint{w}_t)~k"), "btc": ("xor", "k")}[m]
            return f"{{ {n} uint{w}_t k = (uint{w}_t)1 << (n & {w - 1}); cf = (__atomic_fetch_{fn}((uint{w}_t *){ad}, {k}, __ATOMIC_SEQ_CST) & k) != 0; }}"
        raise Unsupported("lock " + m)

    # ---- string instructions (direction flag is always clear in Win64 code)
    def rep(self, i, pre, m):
        n = {"b": 1, "w": 2, "d": 4, "q": 8}.get(m[-1])
        w = (n or 0) * 8
        if pre in ("rep", "repe", "repz") and m[:-1] == "movs" and n:
            return f"while (c->r[1]) {{ st{w}(c->r[7], ld{w}(c->r[6])); c->r[6] += {n}; c->r[7] += {n}; c->r[1]--; }}"
        if pre in ("rep", "repe", "repz") and m[:-1] == "stos" and n:
            return f"while (c->r[1]) {{ st{w}(c->r[7], (uint{w}_t)c->r[0]); c->r[7] += {n}; c->r[1]--; }}"
        if m[:-1] == "scas" and n:
            z = "zf" if pre in ("repne", "repnz") else "!zf"
            return (f"while (c->r[1]) {{ uint{w}_t a = (uint{w}_t)c->r[0], b = ld{w}(c->r[7]), r = a - b; F_SUB({w}, r, a, b); "
                    f"c->r[7] += {n}; c->r[1]--; if ({z}) break; }}")
        if m == "ret":
            return self.i_ret(i, i.operands)
        raise Unsupported("string op")

    # ---- SSE
    def sse(self, i, m, o):
        A = lambda k=0: f"c->v[{self.xi(o[k])}]"
        n = len(o)
        if m in MOV128:
            return f"{A()} = {self.x128(i, o[1])};" if self.is_x(o[0]) else f"st128({self.addr(i, o[0])}, {A(1)});"
        if m in ("movss", "movsd"):
            w, f = (32, "u") if m == "movss" else (64, "q")
            if not self.is_x(o[0]):
                return f"st{w}{self.ls(o[0], i)}({self.addr(i, o[0])}, {A(1)}.{f}[0]);"
            if self.is_x(o[1]):
                return f"{A()}.{f}[0] = {A(1)}.{f}[0];"
            return f"{{ xmm t = {{0}}; t.{f}[0] = ld{w}{self.ls(o[1], i)}({self.addr(i, o[1])}); {A()} = t; }}"
        if m in ("movd", "movq"):
            if self.is_x(o[0]):
                f, w = ("u", 32) if m == "movd" and o[1].size == 4 else ("q", 64)
                s = self.xs(i, o[1], w) if self.is_x(o[1]) or o[1].type == X.X86_OP_MEM else self.reg(o[1].reg)
                return f"{{ xmm t = {{0}}; t.{f}[0] = {s}; {A()} = t; }}"
            f = "u" if o[0].size == 4 else "q"
            return self.dst(i, o[0], f"{A(1)}.{f}[0]")
        if m in ("movlps", "movlpd", "movhps", "movhpd"):
            k = 1 if m[3] == "h" else 0
            return f"{A()}.q[{k}] = ld64{self.ls(o[1], i)}({self.addr(i, o[1])});" if self.is_x(o[0]) else f"st64{self.ls(o[0], i)}({self.addr(i, o[0])}, {A(1)}.q[{k}]);"
        if m == "movlhps":
            return f"{A()}.q[1] = {A(1)}.q[0];"
        if m == "movhlps":
            return f"{A()}.q[0] = {A(1)}.q[1];"
        if m in ("movddup", "movsldup", "movshdup"):
            if m == "movddup":
                return f"{{ uint64_t t = {self.xs(i, o[1], 64)}; {A()}.q[0] = t; {A()}.q[1] = t; }}"
            k = 1 if m == "movshdup" else 0
            return f"{{ xmm s = {self.x128(i, o[1])}; {A()}.u[0] = {A()}.u[1] = s.u[{k}]; {A()}.u[2] = {A()}.u[3] = s.u[{k + 2}]; }}"
        if m in ("xorps", "xorpd", "pxor") and self.is_x(o[1]) and o[0].reg == o[1].reg:
            return f"{A()} = (xmm){{0}};"
        if m in ("pcmpeqb", "pcmpeqw", "pcmpeqd") and self.is_x(o[1]) and o[0].reg == o[1].reg:
            return f"{A()} = (xmm){{ .q = {{ ~0ull, ~0ull }} }};"
        if m in BITOPS:
            return f"{{ xmm s = {self.x128(i, o[1])}; for (int k = 0; k < 2; k++) {{ uint64_t a = {A()}.q[k], b = s.q[k]; {A()}.q[k] = {BITOPS[m]}; }} }}"
        t = m[-2:]
        if t in ("ss", "sd", "ps", "pd"):
            f, T, w, cnt = ("f", "float", 32, 4) if t[1] == "s" else ("d", "double", 64, 2)
            U, b = ("u" if w == 32 else "q"), m[:-2]
            scalar = t[0] == "s"
            srcv = f"xmm s; s.{U}[0] = {self.xs(i, o[1], w)};" if scalar else f"xmm s = {self.x128(i, o[1])};" if n > 1 else ""
            loop = "" if scalar else f"for (int k = 0; k < {cnt}; k++) "
            k = "0" if scalar else "k"
            if b in SARITH:
                return f"{{ {srcv} {loop}{{ {T} a = {A()}.{f}[{k}], b = s.{f}[{k}]; {A()}.{f}[{k}] = {SARITH[b]}; }} }}"
            un = {"sqrt": f"__builtin_sqrt{'f' if w == 32 else ''}(b)", "rcp": "1.0f / b", "rsqrt": "1.0f / __builtin_sqrtf(b)"}
            if b in un:
                return f"{{ {srcv} {loop}{{ {T} b = s.{f}[{k}]; {A()}.{f}[{k}] = {un[b]}; }} }}"
            if b == "round":
                return f"{{ {srcv} {loop}{A()}.{f}[{k}] = rt_round{'f' if w == 32 else ''}(s.{f}[{k}], {o[2].imm}); }}"
            if b in ("ucomi", "comi"):
                return (f"{{ {srcv} {T} a = {A()}.{f}[0], b = s.{f}[0]; int un = a != a || b != b; "
                        f"zf = un || a == b; pf = un; cf = un || a < b; of = sf = 0; }}")
            if b.startswith("cmp"):
                p = PRED.get(b[3:]) if b[3:] else o[2].imm & 7
                if p is None:
                    raise Unsupported("compare predicate")
                return f"{{ {srcv} {loop}{{ {T} a = {A()}.{f}[{k}], b = s.{f}[{k}]; {A()}.{U}[{k}] = SSE_CMP({p}, a, b) ? ~(uint{w}_t)0 : 0; }} }}"
            if b == "movmsk":
                return self.setreg(o[0].reg, "|".join(f"((uint32_t)({A(1)}.{U}[{j}] >> {w - 1}) << {j})" for j in range(cnt)))
            if b == "shuf":
                im = o[2].imm
                if w == 32:
                    e = f"a.u[{im & 3}], a.u[{im >> 2 & 3}], s.u[{im >> 4 & 3}], s.u[{im >> 6 & 3}]"
                    return f"{{ {srcv} xmm a = {A()}; {A()} = (xmm){{ .u = {{ {e} }} }}; }}"
                return f"{{ {srcv} xmm a = {A()}; {A()} = (xmm){{ .q = {{ a.q[{im & 1}], s.q[{im >> 1 & 1}] }} }}; }}"
            if b == "blend":
                return f"{{ {srcv} " + " ".join(f"{A()}.{U}[{j}] = s.{U}[{j}];" for j in range(cnt) if o[2].imm >> j & 1) + " }"
            if b == "blendv":
                return f"{{ {srcv} for (int k = 0; k < {cnt}; k++) if (c->v[0].{U}[k] >> {w - 1}) {A()}.{U}[k] = s.{U}[k]; }}"
            if b in ("hadd",):
                h = cnt // 2
                e = [f"a.{f}[{2 * j}] + a.{f}[{2 * j + 1}]" for j in range(h)] + [f"s.{f}[{2 * j}] + s.{f}[{2 * j + 1}]" for j in range(h)]
                return f"{{ {srcv} xmm a = {A()}; {A()} = (xmm){{ .{f} = {{ {', '.join(e)} }} }}; }}"
        if m in UNPCK:
            f, cnt, hi = UNPCK[m]
            h = cnt // 2
            e = ", ".join(f"a.{f}[{j + hi * h}], s.{f}[{j + hi * h}]" for j in range(h))
            return f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; {A()} = (xmm){{ .{f} = {{ {e} }} }}; }}"
        if m.startswith("cvt"):
            return self.cvt(i, m, o, A)
        if m in PINT:
            f, cnt, e = PINT[m]
            T = {"b": "uint8_t", "w": "uint16_t", "u": "uint32_t", "q": "uint64_t", "sb": "int8_t", "sw": "int16_t", "i": "int32_t", "sq": "int64_t"}[f]
            return f"{{ xmm s = {self.x128(i, o[1])}; for (int k = 0; k < {cnt}; k++) {{ {T} a = {A()}.{f}[k], b = s.{f}[k]; {A()}.{f}[k] = ({T})({e}); }} }}"
        if m in PMOVX:
            f, d, cnt = PMOVX[m]
            s = self.x128(i, o[1]) if self.is_x(o[1]) else None
            if s is None:                               # memory form reads only the bytes it needs
                sz = o[1].size * 8
                s = f"(xmm){{ .{ {16: 'w', 32: 'u', 64: 'q'}[sz] } = {{ ld{sz}{self.ls(o[1], i)}({self.addr(i, o[1])}) }} }}"
            T = {"w": "uint16_t", "u": "uint32_t", "q": "uint64_t"}[d]
            return f"{{ xmm s = {s}, t; for (int k = 0; k < {cnt}; k++) t.{d}[k] = ({T})s.{f}[k]; {A()} = t; }}"
        if m in ("psllw", "pslld", "psllq", "psrlw", "psrld", "psrlq", "psraw", "psrad"):
            f, cnt, w = {"w": ("w", 8, 16), "d": ("u", 4, 32), "q": ("q", 2, 64)}[m[-1]]
            amt = f"{o[1].imm & 0xff}ull" if o[1].type == X.X86_OP_IMM else self.xs(i, o[1], 64)
            x = f"{A()}.{f}[k]"
            e = (f"(uint{w}_t)((int{w}_t){x} >> (n > {w - 1} ? {w - 1} : n))" if m[2:4] == "ra" else
                 f"n > {w - 1} ? 0 : (uint{w}_t)({x} {'<<' if m[2:4] == 'll' else '>>'} n)")
            return f"{{ uint64_t n = {amt}; for (int k = 0; k < {cnt}; k++) {x} = {e}; }}"
        if m in ("pslldq", "psrldq"):
            b, im = [], min(o[1].imm, 16)
            for j in range(16):
                q = j - im if m == "pslldq" else j + im
                b.append(f"a.b[{q}]" if 0 <= q < 16 else "0")
            return f"{{ xmm a = {A()}; {A()} = (xmm){{ .b = {{ {', '.join(b)} }} }}; }}"
        if m == "palignr":
            im = o[2].imm
            b = [f"s.b[{j + im}]" if j + im < 16 else f"a.b[{j + im - 16}]" if j + im < 32 else "0" for j in range(16)]
            return f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; {A()} = (xmm){{ .b = {{ {', '.join(b)} }} }}; }}"
        if m in ("pshufd", "pshuflw", "pshufhw"):
            im = o[2].imm
            sel = [im >> 2 * j & 3 for j in range(4)]
            if m == "pshufd":
                return f"{{ xmm s = {self.x128(i, o[1])}; {A()} = (xmm){{ .u = {{ {', '.join(f's.u[{q}]' for q in sel)} }} }}; }}"
            lo, hi = (sel, range(4)) if m == "pshuflw" else (range(4), sel)
            e = [f"s.w[{q}]" for q in lo] + [f"s.w[{q + 4}]" for q in hi]
            return f"{{ xmm s = {self.x128(i, o[1])}; {A()} = (xmm){{ .w = {{ {', '.join(e)} }} }}; }}"
        if m == "pshufb":
            return f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; for (int k = 0; k < 16; k++) {A()}.b[k] = s.b[k] & 0x80 ? 0 : a.b[s.b[k] & 15]; }}"
        if m == "pmovmskb":
            return f"{{ uint32_t r = 0; for (int k = 0; k < 16; k++) r |= (uint32_t)({A(1)}.b[k] >> 7) << k; {self.setreg(o[0].reg, 'r')} }}"
        if m == "pmuludq":
            return f"{{ xmm s = {self.x128(i, o[1])}; for (int k = 0; k < 2; k++) {A()}.q[k] = (uint64_t){A()}.u[k * 2] * s.u[k * 2]; }}"
        if m == "pmaddwd":
            return (f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; for (int k = 0; k < 4; k++) "
                    f"{A()}.u[k] = (uint32_t)(a.sw[2 * k] * s.sw[2 * k]) + (uint32_t)(a.sw[2 * k + 1] * s.sw[2 * k + 1]); }}")
        if m == "psadbw":
            return (f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; for (int h = 0; h < 2; h++) {{ uint32_t t = 0; for (int k = 0; k < 8; k++) "
                    f"{{ int d = a.b[h * 8 + k] - s.b[h * 8 + k]; t += d < 0 ? -d : d; }} {A()}.q[h] = t; }} }}")
        if m in ("packuswb", "packsswb", "packusdw", "packssdw"):
            f, d, h, fn = {"packuswb": ("sw", "b", 8, "sat_u8"), "packsswb": ("sw", "sb", 8, "sat_s8"),
                           "packusdw": ("i", "w", 4, "sat_u16"), "packssdw": ("i", "sw", 4, "sat_s16")}[m]
            return (f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}, t; for (int k = 0; k < {h}; k++) {{ t.{d}[k] = {fn}(a.{f}[k]); "
                    f"t.{d}[k + {h}] = {fn}(s.{f}[k]); }} {A()} = t; }}")
        if m in ("pabsb", "pabsw", "pabsd"):
            f, u, cnt = {"b": ("sb", "b", 16), "w": ("sw", "w", 8), "d": ("i", "u", 4)}[m[-1]]
            return f"{{ xmm s = {self.x128(i, o[1])}; for (int k = 0; k < {cnt}; k++) {A()}.{u}[k] = s.{f}[k] < 0 ? 0 - s.{u}[k] : s.{u}[k]; }}"
        if m in ("pinsrb", "pinsrw", "pinsrd", "pinsrq"):
            f, cnt, w = {"b": ("b", 16, 8), "w": ("w", 8, 16), "d": ("u", 4, 32), "q": ("q", 2, 64)}[m[-1]]
            s = self.reg(o[1].reg) if o[1].type == X.X86_OP_REG else f"ld{w}{self.ls(o[1], i)}({self.addr(i, o[1])})"
            return f"{A()}.{f}[{o[2].imm & (cnt - 1)}] = (uint{w}_t)({s});"
        if m in ("pextrb", "pextrw", "pextrd", "pextrq", "extractps"):
            f, cnt, w = {"b": ("b", 16, 8), "w": ("w", 8, 16), "d": ("u", 4, 32), "q": ("q", 2, 64), "s": ("u", 4, 32)}[m[-1]]
            e = f"{A(1)}.{f}[{o[2].imm & (cnt - 1)}]"
            return self.setreg(o[0].reg, e) if o[0].type == X.X86_OP_REG else f"st{w}{self.ls(o[0], i)}({self.addr(i, o[0])}, {e});"
        if m == "insertps":
            im = o[2].imm
            s = f"{A(1)}.u[{im >> 6 & 3}]" if self.is_x(o[1]) else f"ld32{self.ls(o[1], i)}({self.addr(i, o[1])})"
            return f"{{ uint32_t t = {s}; {A()}.u[{im >> 4 & 3}] = t; " + " ".join(f"{A()}.u[{j}] = 0;" for j in range(4) if im >> j & 1) + " }"
        if m == "ptest":
            return (f"{{ xmm a = {A()}, s = {self.x128(i, o[1])}; zf = !((a.q[0] & s.q[0]) | (a.q[1] & s.q[1])); "
                    f"cf = !((~a.q[0] & s.q[0]) | (~a.q[1] & s.q[1])); of = sf = pf = 0; }}")
        if m == "pblendw":
            return f"{{ xmm s = {self.x128(i, o[1])}; " + " ".join(f"{A()}.w[{j}] = s.w[{j}];" for j in range(8) if o[2].imm >> j & 1) + " }"
        raise Unsupported("sse")

    def cvt(self, i, m, o, A):
        isreg = lambda op: op.type == X.X86_OP_REG and not self.is_x(op)
        if m in ("cvtsi2ss", "cvtsi2sd"):
            f, T = ("f", "float") if m[-1] == "s" else ("d", "double")
            w = o[1].size * 8
            return f"{A()}.{f}[0] = ({T})(int{w}_t){self.src(i, o[1])};"
        if m in ("cvttss2si", "cvttsd2si", "cvtss2si", "cvtsd2si"):
            f, w = ("f", 32) if "ss2" in m else ("d", 64)
            d = o[0].size * 8
            v = f"s.{f}[0]" if m[3] == "t" else f"__builtin_rint(s.{f}[0])"
            fn = "cvtt_i32" if d == 32 else "cvtt_i64"
            return f"{{ xmm s; s.{'u' if w == 32 else 'q'}[0] = {self.xs(i, o[1], w)}; {self.setreg(o[0].reg, f'{fn}({v})')} }}"
        if m == "cvtss2sd":
            return f"{{ xmm s; s.u[0] = {self.xs(i, o[1], 32)}; {A()}.d[0] = s.f[0]; }}"
        if m == "cvtsd2ss":
            return f"{{ xmm s; s.q[0] = {self.xs(i, o[1], 64)}; {A()}.f[0] = (float)s.d[0]; }}"
        half = f"xmm s; s.q[0] = {self.xs(i, o[1], 64)};" if len(o) > 1 else ""
        if m == "cvtps2pd":
            return f"{{ {half} {A()} = (xmm){{ .d = {{ s.f[0], s.f[1] }} }}; }}"
        if m == "cvtdq2pd":
            return f"{{ {half} {A()} = (xmm){{ .d = {{ s.i[0], s.i[1] }} }}; }}"
        full = f"xmm s = {self.x128(i, o[1])};"
        if m == "cvtdq2ps":
            return f"{{ {full} for (int k = 0; k < 4; k++) {A()}.f[k] = (float)s.i[k]; }}"
        if m in ("cvttps2dq", "cvtps2dq"):
            v = "s.f[k]" if m[3] == "t" else "__builtin_rint(s.f[k])"
            return f"{{ {full} for (int k = 0; k < 4; k++) {A()}.u[k] = cvtt_i32({v}); }}"
        if m == "cvtpd2ps":
            return f"{{ {full} {A()} = (xmm){{ .f = {{ (float)s.d[0], (float)s.d[1], 0, 0 }} }}; }}"
        if m in ("cvttpd2dq", "cvtpd2dq"):
            v = "s.d[%d]" if m[3] == "t" else "__builtin_rint(s.d[%d])"
            return f"{{ {full} {A()} = (xmm){{ .u = {{ cvtt_i32({v % 0}), cvtt_i32({v % 1}), 0, 0 }} }}; }}"
        raise Unsupported("convert")


def make_md():
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    return md
