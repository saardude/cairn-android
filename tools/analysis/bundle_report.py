"""Summarise shader platforms and texture formats in bundles, within a time budget."""
import sys,time,collections,UnityPy
GP={4:"D3D11",5:"GLES2",9:"GLES3",14:"Metal",15:"GLCore",18:"Vulkan",21:"Switch",25:"D3D12",23:"XboxOneD3D12"}
t0=time.time(); budget=float(sys.argv[1])
for p in sys.argv[2:]:
    try: env=UnityPy.load(p)
    except Exception as e: print("ERR",p,repr(e)[:200]); continue
    types=collections.Counter(o.type.name for o in env.objects); print("==",p.split("/")[-1],dict(types.most_common(14)),f"load {time.time()-t0:.0f}s",flush=True)
    tex=collections.Counter(); px=collections.Counter(); sh=[]; done=0
    for o in env.objects:
        if time.time()-t0>budget: print("  (time budget reached)"); break
        n=o.type.name
        try:
            if n=="Texture2D":
                r=o.read(); k=getattr(r.m_TextureFormat,"name",str(r.m_TextureFormat)); tex[k]+=1; px[k]+=r.m_CompleteImageSize
            elif n=="Shader":
                r=o.read(); pf=r.m_ParsedForm; sh.append((pf.m_Name,[GP.get(int(x),int(x)) for x in r.platforms],len(pf.m_SubShaders),o.byte_size))
            elif n=="ComputeShader": tex["(ComputeShader)"]+=1
        except Exception as e: tex["read-error "+type(e).__name__]+=1
    if tex: print("  textures",dict(tex)); print("  MB",{k:round(v/1e6) for k,v in px.items()})
    if sh:
        print("  shaders",len(sh),"platform sets",collections.Counter(str(s[1]) for s in sh)); 
        for s in sorted(sh,key=lambda s:-s[3])[:30]: print("   ",round(s[3]/1e6,1),"MB",s[0])
        print("  all names:",", ".join(s[0] for s in sh)[:3500])
