"""Report sections, imports, function count and x86 instruction mix of a PE64 file (read-only)."""
import sys, random, struct, collections, pefile, capstone
path=sys.argv[1]; sample=int(sys.argv[2]) if len(sys.argv)>2 else 0
pe=pefile.PE(path,fast_load=True)
pe.parse_data_directories([pefile.DIRECTORY_ENTRY[k] for k in("IMAGE_DIRECTORY_ENTRY_IMPORT","IMAGE_DIRECTORY_ENTRY_EXPORT")])
print("FILE",path.replace("\\","/").split("/")[-1])
for s in pe.sections: print("  section",s.Name.rstrip(b"\0").decode("latin1"),f"{s.Misc_VirtualSize:,}")
for d in getattr(pe,"DIRECTORY_ENTRY_IMPORT",[]): print("  import",d.dll.decode(),len(d.imports))
ex=getattr(pe,"DIRECTORY_ENTRY_EXPORT",None); print("  exports",len(ex.symbols) if ex else 0)
dd=pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]; raw=pe.get_data(dd.VirtualAddress,dd.Size)
fn=[struct.unpack_from("<III",raw,i) for i in range(0,len(raw)-11,12)]; fn=[f for f in fn if f[0]]
print("  pdata functions",f"{len(fn):,}","code bytes",f"{sum(b-a for a,b,_ in fn):,}")
if sample:
    random.seed(1); md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64); c=collections.Counter(); bad=0; lock=0
    img=pe.get_memory_mapped_image()
    for a,b,_ in random.sample(fn,min(sample,len(fn))):
        end=a
        for ad,sz,m,o in md.disasm_lite(img[a:b],a):
            c[m]+=1; end=ad+sz; lock+=m.startswith("lock")
        bad+=end!=b
    t=sum(c.values()); run=0; need={}
    for i,(m,n) in enumerate(c.most_common(),1):
        run+=n
        for p in(90,99,99.9):
            if p not in need and run>=t*p/100: need[p]=i
    print("  sampled instrs",f"{t:,}","distinct",len(c),"not cleanly decoded fns",bad,"lock-prefixed",lock)
    print("  mnemonics needed for coverage %",need)
    print("  AVX-style",sum(n for m,n in c.items() if m.startswith("v")),"top",c.most_common(25))
