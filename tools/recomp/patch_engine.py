"""Copies Unity 6000.0.72f1's Android libunity.so with small changes that let it read data built for Windows.
python -I patch_engine.py <libunity.so> <out>"""
import struct, sys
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
open(sys.argv[2], "wb").write(b)
