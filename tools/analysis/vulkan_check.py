"""For each shader: does it carry a non-empty Vulkan blob, and is there SPIR-V in it? Usage: vulkan_check.py BUDGET SHARD SHARDS FILES..."""
import sys,time,struct,UnityPy
from UnityPy.helpers import CompressionHelper as C
t0=time.time(); budget,shard,shards=float(sys.argv[1]),int(sys.argv[2]),int(sys.argv[3]); files=sys.argv[4:]
n=vk=d3d=sp=chk=cs=err=0; missing=[]; seen=0
flat=lambda x:[z for y in x for z in flat(y)] if isinstance(x,(list,tuple)) else [x]
for i,p in enumerate(files):
    if i%shards!=shard: continue
    if time.time()-t0>budget: print("BUDGET REACHED"); break
    seen+=1
    try: env=UnityPy.load(p)
    except Exception as e: err+=1; continue
    for o in env.objects:
        if o.type.name=="ComputeShader": cs+=1
        if o.type.name!="Shader": continue
        try:
            r=o.read(); n+=1; pl=[int(x) for x in r.platforms]
            d3d+=4 in pl
            if 18 not in pl or sum(flat(r.compressedLengths[pl.index(18)]))==0: missing.append(r.m_ParsedForm.m_Name); continue
            vk+=1; k=pl.index(18); off=flat(r.offsets[k])[0]; cl=flat(r.compressedLengths[k])[0]; dl=flat(r.decompressedLengths[k])[0]
            if dl<30_000_000:
                raw=bytes(r.compressedBlob[off:off+cl]); chk+=1
                b=bytes(C.decompress_lz4(raw,dl)); sp+=(b"\x03\x02\x23\x07" in b) or (b"SMOL" in b) or (b"LOMS" in b)
        except Exception as e: err+=1; last=repr(e)[:150]
print(f"files {seen} shaders {n} d3d11 {d3d} vulkan-nonempty {vk} first-blob-checked {chk} spirv-magic {sp} compute-shaders {cs} errors {err}", missing[:10], globals().get("last",""))
