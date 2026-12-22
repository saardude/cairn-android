"""Print graphics/player/quality settings relevant to a port."""
import sys,json,UnityPy
env=UnityPy.load(sys.argv[1])
for o in env.objects:
    n=o.type.name
    if n in("GraphicsSettings","QualitySettings","PlayerSettings","BuildSettings"):
        try:t=o.read_typetree()
        except Exception as e: print(n,"ERR",repr(e)[:200]); continue
        keep={k:v for k,v in t.items() if any(x in k.lower() for x in("pipeline","colorspace","graphicsapi","quality","tier","version","jobs","stereo","backend","enabledvr","level")) and "scenes" not in k.lower()}
        print("==",n); print(json.dumps(keep,default=str)[:3500])
