"""Keep guest registers in C locals instead of the shared `cpu` struct.

Works on the text that x64toc emits, where registers always appear as c->r[N] and c->v[N]. A register is written
back to the struct before a call only if the callee may look at it, and reloaded afterwards only if the callee may
have changed it and the value is still wanted. What a callee reads and changes comes from an analysis of the whole
program. Indirect calls are assumed to follow the Windows x64 convention; check() reports code that does not.

Register sets are 32-bit masks: bits 0-15 are r[0..15], bits 16-31 are v[0..15]. rsp (bit 4) is handled apart: it
is always written back before a call, and a callee always returns with it 8 higher.
"""
import re

RSP, ALL = 1 << 4, 0xffffffff
NONVOL = sum(1 << n for n in (3, 5, 6, 7, 12, 13, 14, 15)) | sum(1 << 16 + n for n in range(6, 16))
VOL = ALL & ~NONVOL & ~RSP
ARGS = 1 << 1 | 1 << 2 | 1 << 8 | 1 << 9 | 0xf << 16
RETS = 1 | 1 << 16
IND = 0                                                 # key of the unknown callee
CPUID = 1

REG = re.compile(r"c->([rv])\[(\d+)\]")
WR = re.compile(r"c->([rv])\[(\d+)\](\.\w+\[[^\]]*\])?\s*(\+\+|--|[-+|&^]?=(?!=))")
CALL = re.compile(r"\bf_([0-9a-f]+)\(c\);|\brt_dispatch\(c, t\);|\brt_cpuid\(c\);")
GOTO = re.compile(r"\bgoto L_([0-9a-f]+);")
COND = re.compile(r"\b(?:if|for|while)\b")
RET = re.compile(r"^\s*c->r\[4\] \+= (\d+); return;$")
LABEL = re.compile(r"^L_([0-9a-f]+):;$")
PUSH = re.compile(r"\bpush64\(c, (.*?)\);")
POP = re.compile(r"\bpop64\(c\);")


def bit(m):
    return 1 << int(m[2]) + (16 if m[1] == "v" else 0)


class Node:
    __slots__ = ("use", "kill", "defs", "call", "tail", "ret", "succ", "roots")


def saved_regs(img, entry):
    """Registers the function's own unwind data says it saves, and therefore restores."""
    out, m = 0, img.mem
    for b, e in img.ranges.get(entry, ()):
        u = img.unwind.get(b)
        if u is None:
            continue
        n, i = m[u + 2], 0
        while i < n:
            c = m[u + 5 + 2 * i]
            op, info = c & 15, c >> 4
            if op in (0, 4, 5):
                out |= 1 << info
            elif op in (8, 9):
                out |= 1 << 16 + info
            i += 1 + (1 if op in (4, 8) else 2 if op in (5, 9) else (2 if info else 1) if op == 1 else 0)
    return out & NONVOL


def parse(lines):
    """One node per line. Lines are the body of the function, without prototype and closing brace."""
    at, nodes = {}, []
    for k, l in enumerate(lines):
        m = LABEL.match(l)
        if m:
            at[m[1]] = k
    for k, l in enumerate(lines):
        n = Node()
        n.use = n.kill = n.defs = 0
        n.call, n.tail, n.ret, n.succ, n.roots = None, False, False, [], []
        nodes.append(n)
        nxt = [k + 1] if k + 1 < len(lines) else []
        if LABEL.match(l):
            n.succ = nxt
            continue
        if "RT_EH_ENTER" in l:                          # resuming reloads everything, so those edges carry nothing backwards,
            n.succ = nxt                                # but the code they lead to is often reached in no other way
            n.roots = [at[t] for t in GOTO.findall(l)]
            continue
        cond, wr = COND.search(l), set()
        for m in WR.finditer(l):
            b = bit(m)
            wr.add(m.start())
            n.defs |= b
            if m[3] or m[4] != "=":
                n.use |= b
            elif not cond:
                n.kill |= b
        for m in REG.finditer(l):
            if m.start() not in wr:
                n.use |= bit(m)
        s = l.strip()
        c = CALL.search(l)
        if c:
            n.call = int(c[1], 16) if c[1] else CPUID if "cpuid" in c[0] else IND
            n.tail = l[c.end():].lstrip().startswith("return;")
        n.ret = bool(RET.match(l))
        if not n.ret and re.match(r"c->r\[4\] .*return;$", s):
            raise ValueError("unknown return form: " + l)
        if s.startswith("if (") or not (s.endswith(("return;", "return; }")) or s.startswith(("goto ", "switch "))):
            n.succ = nxt
        n.succ = n.succ + [at[t] for t in GOTO.findall(l)]
        n.use &= ~RSP
        n.kill &= ~RSP
        n.defs &= ~RSP
    return nodes


class Facts:
    """What the whole-program analysis needs to know about one function."""
    __slots__ = ("blocks", "calls", "own", "saved", "roots")

    def __init__(self, nodes, saved):
        """blocks: (use, kill, call or None, tail, ret, successors); a call or an exit ends its block."""
        roots = {r for n in nodes for r in n.roots}
        heads = {0} | roots | {s for k, n in enumerate(nodes) for s in n.succ if s != k + 1 or len(n.succ) != 1 or n.call is not None}
        index = {k: b for b, k in enumerate(sorted(heads))}
        self.blocks, self.calls, self.own, self.saved = [], set(), 0, saved
        self.roots = tuple(index[r] for r in sorted(roots))
        for h in sorted(heads):
            use = kill = 0
            k = h
            while True:
                n = nodes[k]
                use |= n.use & ~kill
                kill |= n.kill
                self.own |= n.defs
                if n.call is not None or n.ret or len(n.succ) != 1 or n.succ[0] in index:
                    break
                k = n.succ[0]
            if n.call is not None:
                self.calls.add(n.call)
            self.blocks.append((use, kill, n.call, n.tail, n.ret, tuple(index[s] for s in n.succ)))


class Solution:
    """Per function: RU may read on entry, MD always overwrites (volatile registers), MW may leave changed, LO wanted by callers."""

    def __init__(self, facts, log=lambda s: None):
        self.f = facts
        # rax too: calls through _guard_dispatch_icall_fptr reach a lone "jmp rax", which takes the real target there
        self.RU = {IND: ARGS | NONVOL | 1, CPUID: 1 | 2}
        self.MD = {IND: VOL, CPUID: 0xf}
        self.MW = {IND: VOL, CPUID: 0xf}
        self.LO = {}
        order = self._order()
        self._iterate(order, self.MD, VOL, self._md)
        self._iterate(order, self.MW, 0, self._mw)
        self._iterate(order, self.RU, 0, self._ru)
        for e in facts:
            self.LO[e] = NONVOL | RETS
        work, inq = list(reversed(order)), set(order)
        while work:
            e = work.pop()
            inq.discard(e)
            for g, live in self._after(e):
                if live & ~self.LO[g]:
                    self.LO[g] |= live
                    if g not in inq:
                        inq.add(g)
                        work.append(g)

    def key(self, g):
        return g if g in self.f or g == CPUID else IND

    def _order(self):
        """Callees before callers, as far as recursion allows."""
        out, seen = [], set()
        for r in self.f:
            if r in seen:
                continue
            seen.add(r)
            st = [(r, iter(self.f[r].calls))]
            while st:
                for g in st[-1][1]:
                    if g in self.f and g not in seen:
                        seen.add(g)
                        st.append((g, iter(self.f[g].calls)))
                        break
                else:
                    out.append(st.pop()[0])
        return out

    def _iterate(self, order, table, start, fn):
        for e in order:
            table[e] = start
        callers = {}
        for e in order:
            for g in self.f[e].calls:
                callers.setdefault(g, []).append(e)
        work, inq = list(reversed(order)), set(order)
        while work:
            e = work.pop()
            inq.discard(e)
            v = fn(self.f[e])
            if v != table[e]:
                table[e] = v
                for c in callers.get(e, ()):
                    if c not in inq:
                        inq.add(c)
                        work.append(c)

    def _mw(self, f):
        v = f.own
        for g in f.calls:
            v |= self.MW[self.key(g)]
        return v & ~f.saved & ~RSP

    def _md(self, f):
        """Registers written on every path to every return."""
        n = len(f.blocks)
        inn, work, out = [None] * n, [0, *f.roots], VOL
        for b in work:
            inn[b] = 0
        while work:
            b = work.pop()
            use, kill, call, tail, ret, succ = f.blocks[b]
            v = inn[b] | kill
            after = v | self.MD[self.key(call)] if call is not None and not tail else v
            for s in succ:
                w = after if inn[s] is None else inn[s] & after
                if w != inn[s]:
                    inn[s] = w
                    work.append(s)
        for b, (use, kill, call, tail, ret, succ) in enumerate(f.blocks):
            if inn[b] is not None and (ret or tail):
                out &= inn[b] | kill | (self.MD[self.key(call)] if tail else 0)
        return out & VOL

    def _live(self, f, exit_live):
        """Registers wanted at the start of each block."""
        n = len(f.blocks)
        live, changed = [0] * n, True
        while changed:
            changed = False
            for b in range(n - 1, -1, -1):
                v = self._block_live(f.blocks[b], live, exit_live)
                if v != live[b]:
                    live[b] = v
                    changed = True
        return live

    def _block_live(self, blk, live, exit_live):
        use, kill, call, tail, ret, succ = blk
        v = exit_live if ret else 0
        for s in succ:
            v |= live[s]
        if call is not None:
            g = self.key(call)
            t = exit_live if tail else v
            t = self.RU[g] | t & ~self.MD[g]
            v = v | t if tail else t
        return use | v & ~kill

    def _ru(self, f):
        return self._live(f, 0)[0]

    def _after(self, e):
        f = self.f[e]
        live = self._live(f, self.LO[e])
        for use, kill, call, tail, ret, succ in f.blocks:
            if call in self.f:
                v = self.LO[e] if tail else 0
                if not tail:
                    for s in succ:
                        v |= live[s]
                yield call, v & ~RSP

    def callee(self, call):
        g = self.key(call)
        return self.RU[g], self.MD[g], self.MW[g]

    def late(self):
        """Functions that read registers after an indirect call which the calling convention leaves undefined."""
        out = set()
        for e, f in self.f.items():
            if IND in map(self.key, f.calls):
                live = self._live(f, self.LO[e])
                for use, kill, call, tail, ret, succ in f.blocks:
                    if call is not None and not tail and self.key(call) == IND and any(live[s] & VOL & ~RETS for s in succ):
                        out.add(e)
        return out

    def check(self, taken):
        """Functions whose address is taken but that read registers an indirect call does not promise."""
        return {e: x for e in taken if e in self.RU and (x := self.RU[e] & ~self.RU[IND])}


def names(mask):
    return [("R%d" % n if n < 16 else "X%d" % (n - 16), "c->r[%d]" % n if n < 16 else "c->v[%d]" % (n - 16)) for n in range(32) if mask >> n & 1]


def store(mask):
    return "".join(f"{b} = {a}; " for a, b in names(mask))


def load(mask):
    return "".join(f"{a} = {b}; " for a, b in names(mask))


def rewrite(lines, nodes, callee, lo):
    """callee(call) -> (RU, MD, MW); lo: registers wanted by callers when this function returns."""
    n = len(nodes)
    pred = [[] for _ in nodes]
    for k, x in enumerate(nodes):
        for s in x.succ:
            pred[s].append(k)

    def before(k, after):
        x = nodes[k]
        v = lo if x.ret else after
        if x.call is not None:
            ru, md, _ = callee(x.call)
            t = ru | (lo if x.tail else after) & ~md
            v = after | t if x.tail else t
        return x.use | v & ~x.kill
    live, work, inq = [0] * n, list(range(n)), set(range(n))
    while work:                                         # backwards
        k = work.pop()
        inq.discard(k)
        a = 0
        for s in nodes[k].succ:
            a |= live[s]
        v = before(k, a)
        if v != live[k]:
            live[k] = v
            for p in pred[k]:
                if p not in inq:
                    inq.add(p)
                    work.append(p)

    def after_of(k):
        a = 0
        for s in nodes[k].succ:
            a |= live[s]
        return a

    def flush(k, d):
        x = nodes[k]
        if x.ret:
            return d & lo
        ru, md, mw = callee(x.call)
        return d & (ru | (lo if x.tail else after_of(k) & mw) & ~md)
    dirty, work = [None] * n, [0] + [r for x in nodes for r in x.roots]
    for k in work:
        dirty[k] = 0
    while work:                                         # forwards: registers whose newest value is only in the local
        k = work.pop()
        x = nodes[k]
        d = dirty[k] | x.defs
        if x.call is not None and not x.tail:
            d &= ~flush(k, d) & ~callee(x.call)[2]
        for s in x.succ:
            w = d | (dirty[s] or 0)
            if w != dirty[s]:
                dirty[s] = w
                work.append(s)
    used, out = 0, []
    for k, l in enumerate(lines):
        x = nodes[k]
        if dirty[k] is None and x.call is not None:
            out.append('    rt_trap(c, 0, "code that nothing was seen to reach"); return;')      # usually a jump table decoded as code
            continue
        used |= x.use | x.defs
        d = (dirty[k] or 0) | x.defs
        if x.ret:
            s = store(flush(k, d))
            l = f"    {s}return;"
        elif x.call is not None:
            m = CALL.search(l)
            fl = flush(k, d)
            used |= fl
            pre = store(fl) + ("" if x.call == CPUID else "@4 = R4; ")
            post = ""
            if not x.tail:
                ld = callee(x.call)[2] & after_of(k)
                used |= ld
                post = " " + ("" if x.call == CPUID else "R4 += 8; ") + load(ld).replace("c->r[", "@r[").replace("c->v[", "@v[")
            pre = pre.replace("c->r[", "@r[").replace("c->v[", "@v[")
            l = l[:m.start()] + pre + m[0] + post + l[m.end():]
        elif "RT_EH_ENTER" in l:
            l = l.replace("RT_EH_ENTER(c) { ", "RT_EH_ENTER(c) { @ALL ")
        if not x.ret:
            l = PUSH.sub(r"R4 -= 8; st64s(R4, \1);", l)
            l = POP.sub("ld64s(R4); R4 += 8;", l)
            l = REG.sub(lambda m: ("R" if m[1] == "r" else "X") + m[2], l)
        out.append(l)
    used |= RSP
    fix = lambda s: s.replace("@4 =", "c->r[4] =").replace("@r[", "c->r[").replace("@v[", "c->v[").replace("@ALL ", load(used))
    g = [f"{a} = {b}" for a, b in names(used & 0xffff)]
    v = [f"{a} = {b}" for a, b in names(used & 0xffff0000)]
    head = "    uint64_t " + ", ".join(g) + ";" + (" xmm " + ", ".join(v) + ";" if v else "")
    return [head] + [fix(l) if "@" in l else l for l in out]
