"""film.rgb (480 x 272 RGB frames, bottom row first, as the playable test saves them) -> animated GIF. No libraries.
gif.py <film.rgb> <out.gif> [frames per second]"""
import struct, sys
W, H = 480, 272
d = open(sys.argv[1], 'rb').read(); n = len(d) // (W * H * 3); delay = round(100 / float(sys.argv[3] if len(sys.argv) > 3 else 8))
# one palette for the film: median cut over a sample of its pixels
px = [tuple(d[i:i + 3]) for i in range(0, n * W * H * 3, 3 * 397)]
boxes = [px]
while len(boxes) < 256:
    def spread(b): return max(max(p[c] for p in b) - min(p[c] for p in b) for c in range(3)) * len(b) ** 0.5 if len(b) > 1 else -1
    s = [spread(b) for b in boxes]; i = s.index(max(s)); b = boxes.pop(i)
    c = max(range(3), key=lambda c: max(p[c] for p in b) - min(p[c] for p in b))
    b.sort(key=lambda p: p[c]); m = len(b) // 2; boxes += [b[:m], b[m:]]
pal = [tuple(sum(p[c] for p in b) // len(b) for c in range(3)) for b in boxes]
near = {}
def nearest(k):
    if k not in near:
        r, g, b = (k >> 10 & 31) * 8 + 4, (k >> 5 & 31) * 8 + 4, (k & 31) * 8 + 4
        near[k] = min(range(256), key=lambda i: (pal[i][0] - r) ** 2 * 2 + (pal[i][1] - g) ** 2 * 4 + (pal[i][2] - b) ** 2)
    return near[k]
def lzw(ix):
    out, acc, bits, size = bytearray(), 0, 0, 9
    def put(c):
        nonlocal acc, bits
        acc |= c << bits; bits += size
        while bits >= 8: out.append(acc & 255); acc >>= 8; bits -= 8
    put(256); t = {}; nxt = 258; w = ix[0]
    for k in ix[1:]:
        c = t.get((w, k))
        if c is not None: w = c; continue
        put(w); t[(w, k)] = nxt; nxt += 1
        if nxt - 1 == 1 << size and size < 12: size += 1
        if nxt == 4096: put(256); t = {}; nxt = 258; size = 9
        w = k
    put(w); put(257)
    if bits: out.append(acc & 255)
    return bytes(out)
o = bytearray(b'GIF89a' + struct.pack('<HHBBB', W, H, 0xF7, 0, 0) + b''.join(bytes(p) for p in pal) + b'!\xff\x0bNETSCAPE2.0\x03\x01\0\0\0')
for f in range(n):
    ix = []
    for y in reversed(range(H)):
        r = d[(f * H + y) * W * 3:(f * H + y + 1) * W * 3]
        ix += [nearest((r[x] >> 3) << 10 | (r[x + 1] >> 3) << 5 | r[x + 2] >> 3) for x in range(0, W * 3, 3)]
    o += b'!\xf9\x04\x04' + struct.pack('<H', delay) + b'\0\0,' + struct.pack('<HHHHB', 0, 0, W, H, 0) + b'\x08'
    z = lzw(ix)
    for i in range(0, len(z), 255): o += bytes([len(z[i:i + 255])]) + z[i:i + 255]
    o += b'\0'
open(sys.argv[2], 'wb').write(o + b';'); print(n, 'frames,', len(o) >> 10, 'KiB')
