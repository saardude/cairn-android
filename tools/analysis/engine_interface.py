"""What Unity's Android engine and Cairn's Windows code expect from each other.
python -I engine_interface.py <libunity.so> <GameAssembly.dll> <table.c from genimage.py>"""
import re, sys
so = open(sys.argv[1], "rb").read(); dll = open(sys.argv[2], "rb").read(); tab = open(sys.argv[3]).read()
S = lambda b, p: {m.group(1).decode() for m in re.finditer(rb"(?<![\x20-\x7e])(" + p + rb")\x00", b)}
want = S(so, rb"il2cpp_[a-z0-9_]+"); have = set(re.findall(r'\{ "(il2cpp_\w+|[A-Za-z]\w+)", 0x', tab))
print(f"il2cpp functions the engine looks up: {len(want)}; not exported by the game: {sorted(want - have)}")
icall = rb"(?:UnityEngine|Unity|UnityEngineInternal)[\w.+/]*::[\w.]+(?:\([^\x00]{0,200}\))?"
a, b = S(so, icall), S(dll, icall)
base = lambda s: {x.split("(")[0].replace("/", "+") for x in s}
A, B = base(a), base(b)
print(f"internal calls: engine offers {len(A)}, game code names {len(B)}, in both {len(A & B)}")
miss = sorted(B - A); print("named by the game, not found in the engine:", len(miss)); print("\n".join("   " + m for m in miss[:70]))
