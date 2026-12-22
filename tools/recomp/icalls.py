"""Signatures of the engine functions that Cairn's C# code calls, from its metadata, for converting between the Windows x64 and
ARM64 calling conventions.   python -I icalls.py <GameAssembly.dll> <global-metadata.dat> <out.c>

One code per value, return value first:  v nothing, i integer or pointer, f float, d double,
  h<n> struct of n floats, g<n> struct of n doubles, p<size> other struct of up to 16 bytes, m<size> bigger struct."""
import os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import x64toc as T

NAMES = "stringLiteral stringLiteralData string events properties methods parameterDefaultValues fieldDefaultValues defaultData fieldMarshaledSizes parameters fields genericParameters genericParameterConstraints genericContainers nestedTypes interfaces vtableMethods interfaceOffsets typeDefinitions images assemblies".split()


class Meta:
    def __init__(self, img, path):
        b = self.b = open(path, "rb").read()
        magic, ver = struct.unpack_from("<II", b)
        assert magic == 0xFAB11BAF and ver == 31, (hex(magic), ver)
        self.sec = {n: struct.unpack_from("<II", b, 8 + 8 * k) for k, n in enumerate(NAMES)}
        rows = lambda n, f: [struct.unpack_from(f, b, self.sec[n][0] + k) for k in range(0, self.sec[n][1], struct.calcsize(f))]
        self.types = rows("typeDefinitions", "<16i8HII")
        self.methods = rows("methods", "<7i4H")
        self.params = rows("parameters", "<3i")
        self.fields = rows("fields", "<3i")
        self.img = img
        n = len(self.types)
        pat, at = struct.pack("<Q", n), -1                          # the registration has this count twice, 16 bytes apart
        found = []
        while (at := img.mem.find(pat, at + 1)) >= 0:
            if at % 8 == 0 and img.mem[at + 16:at + 24] == pat and img.base < img.u64(at + 8) < img.base + img.size:
                found.append(at)
        assert len(found) == 1, found
        r = found[0]
        self.ntypes, self.ptypes = img.u64(r - 32) & 0xffffffff, img.u64(r - 24) - img.base
        self.sizes = img.u64(r + 24) - img.base

    def s(self, i):
        o = self.sec["string"][0] + i
        return self.b[o:self.b.index(b"\0", o)].decode()

    def type(self, i):
        p = self.img.u64(self.ptypes + 8 * i) - self.img.base
        data, bits = self.img.u64(p), struct.unpack_from("<I", self.img.mem, p + 8)[0]
        return data, bits & 0xffff, bits >> 16 & 0xff, bits >> 29 & 1      # data, attributes, kind, by reference

    def full(self, t):
        d = self.types[t]
        if d[3] >= 0:
            return self.full(self.type(d[3])[0]) + "/" + self.s(d[0])
        return (self.s(d[1]) + "." if self.s(d[1]) else "") + self.s(d[0])

    def size(self, t):
        return struct.unpack_from("<I", self.img.mem, self.img.u64(self.sizes + 8 * t) - self.img.base)[0] - 16

    def flat(self, i):
        """Kinds of the plain values inside a type: list of 'f', 'd', 'i'."""
        data, _, kind, byref = self.type(i)
        if byref: return ["i"]
        if kind == 12: return ["f"]
        if kind == 13: return ["d"]
        if kind != 17: return ["i"]
        d = self.types[data]
        if d[24] >> 1 & 1: return ["i"]                              # enum
        out = []
        for f in range(d[8], d[8] + d[18]):
            if not self.type(self.fields[f][1])[1] & 0x10: out += self.flat(self.fields[f][1])
        return out

    def code(self, i):
        data, _, kind, byref = self.type(i)
        if byref: return "i"
        if kind in (1, 12, 13): return {1: "v", 12: "f", 13: "d"}[kind]
        if kind == 21:                                               # generic: a class is a pointer, a struct would need work
            g = self.img.u64(data - self.img.base) - self.img.base   # Il2CppGenericClass.type
            return "?" if self.img.mem[g + 10] == 17 else "i"
        if kind != 17: return "i"
        d = self.types[data]
        if d[24] >> 1 & 1: return "i"
        n, fl = self.size(data), self.flat(i)
        if set(fl) == {"f"} and len(fl) <= 4 and n == 4 * len(fl): return f"h{len(fl)}"
        if set(fl) == {"d"} and len(fl) <= 4 and n == 8 * len(fl): return f"g{len(fl)}"
        return "i" if n in (1, 2, 4, 8) else f"p{n}" if n <= 16 else f"m{n}"

    def signature(self, m):
        return self.code(m[2]) + "".join(["i"] * (not m[7] & 0x10) + [self.code(self.params[k][2]) for k in range(m[4], m[4] + m[10])])


def main():
    m = Meta(T.Image(sys.argv[1]), sys.argv[2])
    icalls, pinvokes = {}, {}
    for x in m.methods:
        if x[8] & 0x1000: icalls.setdefault(m.full(x[1]) + "::" + m.s(x[0]), set()).add(m.signature(x))
        elif x[7] & 0x2000: pinvokes.setdefault(m.s(x[0]), set()).add(m.signature(x))
    text = {}
    for q in re.finditer(rb"(?<![\x20-\x7e])([\w.+/`]+::[\w.]+)\([^\x00]{0,300}\)\x00", m.img.mem): text[q.group(1).decode()] = 1
    named = {n: s for n, s in icalls.items()}
    bad = {n: s for n, s in named.items() if len(s) > 1 or any("?" in y for y in s)}
    print(f"{len(icalls)} internal calls, {len(set().union(*icalls.values()))} different signatures, {len(pinvokes)} imported functions")
    print("ambiguous or generic:", bad)
    print("in the DLL's text but not in metadata:", [t for t in text if t not in named][:20])
    odd = [(n, s) for n, s in named.items() if any(re.search(r"[pmgh]\d", y) for y in s)]
    print(len(odd), "pass structs by value, e.g.", odd[:12])
    with open(sys.argv[3], "w", newline="\n") as o:
        o.write('/* made by icalls.py */\n#include "bridge.h"\nconst icall_sig icall_sigs[] = {\n')
        o.writelines(f'{{ "{n}", "{sorted(s)[0]}" }},\n' for n, s in sorted(named.items(), key=lambda k: k[0].encode()))
        o.write(f"}};\nconst int icall_nsigs = {len(named)};\nconst icall_sig pinvoke_sigs[] = {{\n")
        o.writelines(f'{{ "{n}", "{sorted(s)[0]}" }},\n' for n, s in sorted(pinvokes.items(), key=lambda k: k[0].encode()))
        o.write(f"}};\nconst int pinvoke_nsigs = {len(pinvokes)};\n")
    for n in ("UnityEngine.Transform::get_position_Injected", "UnityEngine.Time::get_deltaTime", "UnityEngine.Mathf::PerlinNoise", "UnityEngine.Animator::SetFloatID", "UnityEngine.Physics::Internal_RaycastAll_Injected"): print(n, named.get(n))


main()
