"""Copies Unity 6000.0.72f1's Android libunity.so with small changes: it reads data built for Windows, and one search can be answered by our own code.
python -I patch_engine.py <libunity.so> <out>"""
import hashlib, struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
SHIFT = 0x4000                                                      # address minus file offset in .text
CHANGES = [
    # SerializedFile::ReadMetadata: files record their platform (Windows is 19, Android 13). Take every file as Android's.
    (0xa256a0, 0x7100343f, 0x528001a1),                             # cmp w1, #13  ->  mov w1, #13
    (0xa256ac, None, 0xd503201f),                                   # b.ne "created for another build target"  ->  nop
]
for at, old, new in CHANGES:
    have = struct.unpack_from("<I", b, at - SHIFT)[0]
    assert have == old if old else have & 0xff00001f == 0x54000001, (hex(at), hex(have))
    struct.pack_into("<I", b, at - SHIFT, new)

# ShaderPropertySheet::FindPropertyIndex: goes to the function whose address is at SLOT, or does the same search itself while there is none
# (runtime/engine_fast.h fills it in). SLOT is in the unused rest of the last page of the engine's zeroed data: nothing else is moved.
FIND, END, SLOT = 0x6b92fc, 0x6b9378, 0x1aefac0
CODE = [0xd000a1b0,                                                 # adrp x16, SLOT
        0xf9456210, 0xb4000050, 0xd61f0200,                         # ldr x16, [x16, #0xac0];  cbz x16, search;  br x16
        0x8b22cc09, 0xa9472528, 0xf940080b, 0xaa0803ea, 0xaa0903ec, # search: x8, x9 = range of this type;  x11 = names;  lo, hi = range
        0xeb0c015f, 0x54000102, 0x8b0c014d, 0xd341fdad, 0xb86d796e, 0x6b0101df, 0x9a8da54a, 0x9a8ca1ac, 0x17fffff8,     # the first name that is not smaller
        0xeb09015f, 0x540000c0, 0xb86a796e, 0x6b0101df, 0x54000061, 0x2a0a03e0, 0xd65f03c0, 0x12800000, 0xd65f03c0]     # its place, or -1
assert hashlib.sha256(b[FIND - SHIFT:END - SHIFT]).hexdigest() == "803d3a60fb5e75e2363d16600b7580c28f4f103b0e0454092caa791ae691bdda", "another engine"
phoff, count = struct.unpack_from("<Q", b, 32)[0], struct.unpack_from("<H", b, 56)[0]
loads = [p for p in (struct.unpack_from("<IIQQQQQQ", b, phoff + 56 * k) for k in range(count)) if p[0] == 1]
end = max(p[3] + p[6] for p in loads); last = max(loads, key=lambda p: p[3])
assert last[1] & 2 and end <= SLOT and SLOT + 8 <= (end + 4095 & ~4095) and last[3] + last[5] <= SLOT & ~4095, "no room for the slot"
assert len(CODE) * 4 <= END - FIND
struct.pack_into(f"<{len(CODE)}I", b, FIND - SHIFT, *CODE)
open(sys.argv[2], "wb").write(b)
