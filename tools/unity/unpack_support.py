"""Unpack chosen files from Unity's Android Support installer (NSIS, chunked LZMA) without running it.
python -I unpack_support.py <installer.exe> <output folder> <regex on path>     (output folder "-" lists only)"""
import collections, lzma, mmap, os, re, struct, sys
from concurrent.futures import ThreadPoolExecutor

src = open(sys.argv[1], "rb"); m = mmap.mmap(src.fileno(), 0, access=mmap.ACCESS_READ)
s = m.find(b"\xef\xbe\xad\xdeNullsoftInst") - 4
def unlzma(p, n):
    d, = struct.unpack_from("<I", m, p + 1)
    prop = m[p]
    f = {"id": lzma.FILTER_LZMA1, "dict_size": d, "lc": prop % 9, "lp": prop // 9 % 5, "pb": prop // 45}
    x = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[f]); return x.decompress(m[p + 5:p + n])
chunks, p, end = [], s + 36, s + 36
while m[p + 3] == 0x5d:                                         # 3 byte length, then LZMA properties and data
    n = int.from_bytes(m[p:p + 3], "little"); chunks.append((p + 3, n)); p += 3 + n
head = unlzma(*chunks[0])[8:]; chunks = chunks[1:]
blocks = [struct.unpack_from("<II", head, 4 + 8 * i) for i in range(8)]
st = head[blocks[3][0]:blocks[4][0]]
def text(k):
    r, i = "", 2 * k
    while True:
        c, = struct.unpack_from("<H", st, i); i += 2
        if not c: return r
        if c < 5: i += 2                                        # a variable such as $INSTDIR
        else: r += chr(c)
files, folder = [], ""
for i in range(blocks[2][1]):
    e = struct.unpack_from("<9i", head, blocks[2][0] + 36 * i)
    if e[0] == 11: folder = text(e[1])
    if e[0] == 20: files.append(((e[3] & 0xffffffff) | e[4] << 32, (folder + "\\" + text(e[2])).replace("\\", "/").strip("/")))
want = [(o, n) for o, n in files if re.search(sys.argv[3], n)]
first = len(unlzma(*chunks[0]))
print(len(chunks), "chunks of", first, "bytes;", len(files), "files;", len(want), "wanted")
if sys.argv[2] == "-":
    print("\n".join(n for _, n in want)); sys.exit()
cache = collections.OrderedDict()
pool = ThreadPoolExecutor(8)
def read(o, n):
    ks = range(o // first, (o + n - 1) // first + 1)
    for k in ks:
        if k not in cache: cache[k] = pool.submit(unlzma, *chunks[k])
    b = b"".join(cache[k].result() for k in ks)
    while len(cache) > max(40, len(ks)): cache.popitem(last=False)
    return b[o - ks[0] * first:][:n]
out = os.path.abspath(sys.argv[2]); total = 0
for o, n in sorted(set(want)):
    size, = struct.unpack("<Q", read(o, 8)); path = os.path.abspath(os.path.join(out, n))
    assert path.startswith(out + os.sep) and size < 1 << 31, (n, size)
    b = read(o + 8, size) if size else b""; assert len(b) == size, (n, size, len(b))
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, "wb").write(b); total += size
print("wrote", total, "bytes")
