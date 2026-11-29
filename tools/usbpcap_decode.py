#!/usr/bin/env python3
"""Decode USBPcap packets: list control (HID class) + bulk/interrupt OUT/IN data for one device."""
import struct, sys
sys.path.insert(0, __import__('os').path.dirname(__file__))
from pcapng_dump import packets
from collections import Counter

def parse(d):
    hl, irp, st, fn, info, bus, dev, ep, xt, dl = struct.unpack_from('<HQIHBHHBBI', d, 0)
    stage = d[27] if xt == 2 and hl >= 28 else None
    return dict(hl=hl, irp=irp, st=st, fn=fn, info=info, bus=bus, dev=dev, ep=ep, xt=xt, dl=dl, stage=stage, data=d[hl:])

if __name__ == '__main__':
    pk = list(packets(sys.argv[1]))
    t0 = pk[0][1]
    stats = Counter()
    for _, ts, d in pk:
        p = parse(d)
        stats[(p['dev'], p['ep'], p['xt'], p['info'] & 1)] += 1
    for k, v in sorted(stats.items()): print('dev %d ep 0x%02x xfer %d %s: %d' % (k[0], k[1], k[2], 'IN' if k[3] else 'OUT', v))

def control_transfers(path, dev=2):
    """Yield (t, setup_bytes, out_data, in_data) per control transfer; pairs submit+complete by irp."""
    pk = list(packets(path)); t0 = pk[0][1]
    pend = {}
    for _, ts, d in pk:
        p = parse(d)
        if p['dev'] != dev or p['xt'] != 2: continue
        if not (p['info'] & 1):   # submit (host->dev)
            pend[p['irp']] = (ts - t0, p['data'])
        else:
            t, sub = pend.pop(p['irp'], (ts - t0, b''))
            setup, out = sub[:8], sub[8:]
            yield t, setup, out, p['data']
