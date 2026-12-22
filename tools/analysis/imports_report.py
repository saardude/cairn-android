"""Names of imported functions, il2cpp exports, TLS directory and thread-block (gs:) use of a PE64."""
import collections, os, random, re, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "recomp"))
import pefile
import x64toc as T
p = sys.argv[1]
pe = pefile.PE(p, fast_load=True)
pe.parse_data_directories([pefile.DIRECTORY_ENTRY[k] for k in ("IMAGE_DIRECTORY_ENTRY_IMPORT", "IMAGE_DIRECTORY_ENTRY_EXPORT", "IMAGE_DIRECTORY_ENTRY_TLS")])
for d in pe.DIRECTORY_ENTRY_IMPORT:
    print(d.dll.decode() + ":", " ".join((i.name or b"#%d" % (i.ordinal or 0)).decode() for i in d.imports))
print("EXPORTS:", " ".join(s.name.decode() for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name))
t = getattr(pe, "DIRECTORY_ENTRY_TLS", None)
if t:
    t = t.struct
    print("TLS size", t.EndAddressOfRawData - t.StartAddressOfRawData, "zero fill", t.SizeOfZeroFill, "callbacks", hex(t.AddressOfCallBacks))
print("entry point", hex(pe.OPTIONAL_HEADER.AddressOfEntryPoint))
img, md, c, t0 = T.Image(p), T.make_md(), collections.Counter(), time.time()
text = next(s for s in img.sections if s[0] == ".text")
fns = [e for e in img.ranges if text[1] <= e < text[1] + text[2]]
print(".text functions", len(fns))
random.Random(1).shuffle(fns)
for n, e in enumerate(fns):
    if time.time() - t0 > 45:
        print("scanned", n); break
    try:
        for i in T.Function(img, md, e).ins.values():
            if "gs:" in i.op_str:
                c[re.search(r"gs:\[[^\]]*\]", i.op_str)[0]] += 1
    except T.Unsupported:
        pass
print("gs use", c.most_common())
