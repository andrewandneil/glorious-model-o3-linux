#!/usr/bin/env python3
"""Minimal pcapng reader: prints link types and per-packet summary for USB captures."""
import struct, sys
from collections import Counter

def blocks(data):
    off = 0; endian = '<'
    while off + 12 <= len(data):
        btype, blen = struct.unpack_from(endian + 'II', data, off)
        if btype == 0x0A0D0D0A:
            bom = data[off+8:off+12]
            endian = '<' if bom == b'\x4d\x3c\x2b\x1a' else '>'
            btype, blen = struct.unpack_from(endian + 'II', data, off)
        yield btype, data[off+8:off+blen-4], endian
        off += blen

def packets(path):
    data = open(path, 'rb').read()
    ifaces = []
    for btype, body, e in blocks(data):
        if btype == 1:
            lt, _, snap = struct.unpack_from(e + 'HHI', body, 0); ifaces.append(lt)
        elif btype == 6:
            iid, th, tl, cap, orig = struct.unpack_from(e + 'IIIII', body, 0)
            ts = ((th << 32) | tl) / 1e6
            yield ifaces[iid], ts, body[20:20+cap]

if __name__ == '__main__':
    pk = list(packets(sys.argv[1]))
    print('packets', len(pk), 'linktypes', Counter(p[0] for p in pk))
    for lt, ts, d in pk[:5]:
        print(lt, ts, d[:64].hex(' '))
