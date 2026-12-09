#!/usr/bin/env python3
"""
mkdlsrc.py -- a source archive for dlpiecetest (u-errant-0019): zooms 10
to 14 round zoom-8 tile (X8, Y8) and a ring of its neighbours, so a piece
cut from it has tiles on every side to leave out; gzip directories with
leaves; a repeated tile (as sea is) and runs of it; tile data clustered.
Each tile's bytes say which tile it is, so the test can check every one.

    mkdlsrc.py OUT X8 Y8

SPDX-License-Identifier: MIT
"""
import gzip, struct, sys

def zxy_to_id(z, x, y):
    acc = sum(1 << (2 * t) for t in range(z))
    n = 1 << z
    d = 0
    s = n // 2
    while s > 0:
        rx = 1 if x & s else 0
        ry = 1 if y & s else 0
        d += s * s * ((3 * rx) ^ ry)
        if ry == 0:
            if rx == 1:
                x, y = s - 1 - x, s - 1 - y
            x, y = y, x
        s //= 2
    return acc + d

def varint(v):
    out = bytearray()
    while v >= 0x80:
        out.append((v & 0x7f) | 0x80); v >>= 7
    out.append(v)
    return bytes(out)

def serialize(ents):
    b = bytearray(varint(len(ents)))
    last = 0
    for e in ents: b += varint(e[0] - last); last = e[0]
    for e in ents: b += varint(e[1])
    for e in ents: b += varint(e[3])
    for i, e in enumerate(ents):
        nxt = i > 0 and e[2] == ents[i-1][2] + ents[i-1][3]
        b += varint(0 if nxt else e[2] + 1)
    return gzip.compress(bytes(b), mtime=0)

SEA = b"SEA" * 40

def tile_bytes(z, x, y):
    if (x + y) % 7 == 0 or (z == 14 and x % 64 < 3):
        return SEA                              # repeats, and runs of them
    return ("%d/%d/%d " % (z, x, y)).encode() * (1 + (x * 31 + y) % 9)

def main():
    out, x8, y8 = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    tiles = {}
    for z in range(10, 15):
        k = z - 8
        for x in range((x8 - 1) << k, (x8 + 2) << k):
            for y in range((y8 - 1) << k, (y8 + 2) << k):
                tiles[zxy_to_id(z, x, y)] = tile_bytes(z, x, y)
    ids = sorted(tiles)
    data = bytearray(); where = {}; ents = []
    for i in ids:
        b = tiles[i]
        if b not in where:
            where[b] = len(data); data += b
        off = where[b]
        if ents and ents[-1][2] == off and ents[-1][0] + ents[-1][1] == i:
            ents[-1][1] += 1
        else:
            ents.append([i, 1, off, len(b)])
    leaves = bytearray(); root = []
    for a in range(0, len(ents), 500):
        d = serialize(ents[a:a + 500])
        root.append([ents[a][0], 0, len(leaves), len(d)])
        leaves += d
    rootb = serialize(root)
    meta = gzip.compress(b"{}", mtime=0)
    root_off = 127; meta_off = root_off + len(rootb); leaf_off = meta_off + len(meta)
    data_off = leaf_off + len(leaves)
    h = b"PMTiles" + bytes([3])
    h += struct.pack("<QQQQQQQQQQQ", root_off, len(rootb), meta_off, len(meta), leaf_off,
                     len(leaves), data_off, len(data), len(ids), len(ents), len(where))
    h += bytes([1, 2, 2, 1, 10, 14])
    h += struct.pack("<iiii", -1800000000, -850000000, 1800000000, 850000000)
    h += bytes([12]) + struct.pack("<ii", 0, 0)
    assert len(h) == 127
    open(out, "wb").write(h + rootb + meta + leaves + data)
    print("mkdlsrc: %d tiles, %d entries, %d blobs, %d leaves" %
          (len(ids), len(ents), len(where), len(root)))

main()
