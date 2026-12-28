#!/usr/bin/env python3
"""Seed inputs for fuzz_disc and fuzz_card: tiny disc images and card files with made-up contents (no game data).  usage: python3 -I gen_seeds.py <seeds dir>"""
import bz2, lzma, os, struct, sys, zlib
out = sys.argv[1]
os.makedirs(out + '/disc', exist_ok=True); os.makedirs(out + '/card', exist_ok=True)
def w(name, lay, body, seek=0x012345): open(f'{out}/disc/{name}.bin', 'wb').write(bytes([lay]) + seek.to_bytes(3, 'big') + body)
be = lambda v: struct.pack('>I', v)
names = b'a\0dir\0b.bin\0'
fst = b'\1\0\0\0' + be(0) + be(4) + b'\0\0\0\0' + be(0x600) + be(16) + b'\1\0\0\2' + be(0) + be(4) + b'\0\0\0\6' + be(0x700) + be(32) + names
head = bytearray(0x440); head[0:6] = b'GMPE01'; head[7] = 1; head[0x1c:0x20] = b'\xc2\x33\x9f\x3d'
head[0x420:0x424] = be(0x500); head[0x424:0x428] = be(0x440); head[0x428:0x42c] = be(len(fst))
plain = (bytes(head) + fst).ljust(0x500, b'\0') + bytes(range(256)) * 3
CH = 0x8000
disc = plain.ljust(CH, b'\0') + b'xyz' * 40 + b'\0' * (CH - 120)
w('iso', 0, plain); w('fst', 3, fst, 0x10000)
w('ciso', 1, b'CISO' + struct.pack('<I', CH) + b'\1' + b'\0' * 55 + plain)
w('inflate_dyn', 2, zlib.compress(plain, 9), 0x3000); w('inflate_stored', 2, zlib.compress(b'abc' * 9, 0), 100)
c = zlib.compressobj(9, zlib.DEFLATED, 15, 8, zlib.Z_FIXED); w('inflate_fixed', 2, c.compress(b'fixed fixed fixed') + c.flush(), 64)
bs = 0x800; blocks = [disc[i:i + bs] for i in range(0, 0x2000, bs)]; tab = b''; dat = b''
for i, b in enumerate(blocks):
    z = zlib.compress(b, 9)
    if i == 1: tab += struct.pack('<Q', len(dat) | 1 << 63); dat += b
    else: tab += struct.pack('<Q', len(dat)); dat += z
w('gcz', 0, struct.pack('<IIQQII', 0xB10BC001, 0, len(dat), 0x2000, bs, len(blocks)) + tab + b'\0' * 4 * len(blocks) + dat)
def zstd_raw(b):   # one frame, single segment, RLE / raw blocks
    r = b'\x28\xb5\x2f\xfd' + b'\xa0' + struct.pack('<I', len(b)); at = 0; bl = []
    while at < len(b):
        if len(set(b[at:at + 4096])) == 1: bl.append((1, len(b[at:at + 4096]), b[at:at + 1]))
        else: bl.append((0, len(b[at:at + 4096]), b[at:at + 4096]))
        at += 4096
    for i, (t, n, x) in enumerate(bl): r += struct.pack('<I', (1 if i == len(bl) - 1 else 0) | t << 1 | n << 3)[:3] + x
    return r
f1 = [{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 16}]; f2 = [{'id': lzma.FILTER_LZMA2, 'dict_size': 1 << 16}]
def dict2(n):
    for p in range(41):
        if (2 | p & 1) << (p // 2 + 11) >= n: return bytes([p])
METH = {0: (lambda b: b, b''), 2: (bz2.compress, b''), 3: (lambda b: lzma.compress(b, lzma.FORMAT_RAW, filters=f1), lzma._encode_filter_properties(f1[0])),
        4: (lambda b: lzma.compress(b, lzma.FORMAT_RAW, filters=f2), dict2(1 << 16)), 5: (zstd_raw, b'')}
def wia(rvz, m, packed=False):
    comp, props = METH[m]; body = bytearray(0x48 + 0xDC); grp = b''
    for i in range(2):
        g = disc[i * CH:(i + 1) * CH]; pk = 0
        if packed: g = be(0x600) + g[:0x600] + be(0x80000000 | CH - 0x600) + bytes(range(68)); pk = len(g)
        z = comp(g); z += b'\0' * (-len(z) % 4)
        grp += be(len(body) // 4) + be(len(z) | (0x80000000 if rvz and m else 0)) + (be(pk) if rvz else b''); body += z
    raw = struct.pack('>QQII', 0x80, 2 * CH - 0x80, 0, 2)
    ro = len(body); rz = comp(raw); body += rz; body += b'\0' * (-len(body) % 4); go = len(body); gz = comp(grp); body += gz
    ds = be(1) + be(m) + be(5) + be(CH) + disc[:0x80] + be(0) + be(0x30) + b'\0' * 8 + b'\0' * 20 + be(1) + struct.pack('>Q', ro) + be(len(rz)) + be(2) + struct.pack('>Q', go) + be(len(gz)) + bytes([len(props)]) + props.ljust(7, b'\0')
    assert len(ds) == 0xDC, len(ds)
    h = (b'RVZ\1' if rvz else b'WIA\1') + be(0x01000000) + be(0x00030000 if rvz else 0x00080000) + be(0xDC) + b'\0' * 20 + struct.pack('>QQ', 2 * CH, len(body)) + b'\0' * 20
    assert len(h) == 0x48
    body[0:0x48 + 0xDC] = h + ds
    return bytes(body)
w('rvz_none_packed', 0, wia(True, 0, True)); w('rvz_zstd', 0, wia(True, 5)); w('rvz_zstd_packed', 0, wia(True, 5, True))
w('rvz_bz2', 0, wia(True, 2)); w('rvz_lzma', 0, wia(True, 3)); w('wia_lzma2', 0, wia(False, 4)); w('wia_bz2', 0, wia(False, 2))
h = bytearray(b'\xff' * 0x40); h[0:6] = b'GMPE01'; h[8:40] = b'MARIPA4BOX0'.ljust(32, b'\0'); h[0x38:0x3a] = struct.pack('>H', 1)
open(out + '/card/gci.bin', 'wb').write(b'\0' + bytes(h) + b'save bytes'); h[0x38:0x3a] = struct.pack('>H', 2)
open(out + '/card/box_good.bin', 'wb').write(bytes([2 | 8 | 16]) + bytes(h) + b'\xff' * 257)   # 16 KiB, checksum right (sum 0xFFFF, stored 0)
open(out + '/card/box_bad.bin', 'wb').write(bytes([2 | 8 | 16]) + bytes(h) + b'\xff' * 256)
