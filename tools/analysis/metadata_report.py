"""Count types/methods per assembly in a v31 global-metadata.dat (names and counts only)."""
import sys,struct
d=open(sys.argv[1],"rb").read(); sanity,ver=struct.unpack_from("<Ii",d,0); print("sanity",hex(sanity),"version",ver)
h=struct.unpack_from("<62i",d,8); P=[(h[i],h[i+1]) for i in range(0,62,2)]
S=P[2][0]; T=P[19]; I=P[20]
name=lambda i:d[S+i:d.index(b"\0",S+i)].decode("utf8","replace")
rows=[]
for o in range(I[0],I[0]+I[1],40):
    f=struct.unpack_from("<10i",d,o); m=0
    for t in range(f[2],f[2]+f[3]): m+=struct.unpack_from("<H",d,T[0]+t*88+64)[0]
    rows.append((m,f[3],name(f[0])))
print("assemblies",len(rows),"types",sum(r[1] for r in rows),"methods",sum(r[0] for r in rows))
for r in sorted(rows,reverse=True)[:45]: print("%7d methods %6d types  %s"%r)
