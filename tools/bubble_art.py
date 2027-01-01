"""The Vita bubble's pictures, made from the owner's own game files. Standard library only; reads the inputs only.

  bubble_art.py sources <disc 1 .iso> <folder>     Setup.bmp off the disc into the folder (the .tga files are put
                                                   there with out/pc/vfs_cat), and a .png of each to look at
  bubble_art.py make <folder> <out folder>         icon0.png, bg0.png, startup.png, pic0.png: 8-bit PNGs with a
                                                   palette, which is what the Vita takes for a bubble

The pictures hold the game's own art, so they stay out of the repository (out/ is not in it)."""
import struct, sys, zlib, os


def iso_file(iso, want):
    f = open(iso, 'rb')
    def sec(n, k=1): f.seek(n * 2048); return f.read(k * 2048)
    root = None
    for n in range(16, 40):
        d = sec(n)
        if d[1:6] != b'CD001' or d[0] == 255: break
        if d[0] == 1 and root is None: root = d[156:190]
    lba, size = struct.unpack('<I', root[2:6])[0], struct.unpack('<I', root[10:14])[0]
    d = sec(lba, (size + 2047) // 2048); o = 0
    while o < size:
        n = d[o]
        if n == 0: o = (o // 2048 + 1) * 2048; continue
        e = d[o:o + n]; o += n
        name = e[33:33 + e[32]].decode('latin1').split(';')[0]
        if name.upper() == want.upper():
            f.seek(struct.unpack('<I', e[2:6])[0] * 2048); return f.read(struct.unpack('<I', e[10:14])[0])
    raise SystemExit(want + ' is not in the root of ' + iso)


def bmp(d):  # -> w, h, rows of RGB bytes, top row first
    off, = struct.unpack('<I', d[10:14]); hs, w, h, planes, bpp, comp = struct.unpack('<IiiHHI', d[14:34])
    if comp != 0 or bpp not in (8, 24): raise SystemExit('BMP kind not read: %d bits, compression %d' % (bpp, comp))
    flip = h > 0; h = abs(h); stride = (w * bpp // 8 + 3) & ~3; rows = []
    pal = d[14 + hs:14 + hs + 1024]
    for y in range(h):
        r = d[off + y * stride:off + y * stride + w * bpp // 8]
        if bpp == 24: rows.append(bytes(r[i + 2 - 2 * (i % 3)] for i in range(len(r))))
        else: rows.append(b''.join(bytes((pal[p * 4 + 2], pal[p * 4 + 1], pal[p * 4])) for p in r))
    return w, h, rows[::-1] if flip else rows


def tga(d):  # kinds 2 and 10, 24 or 32 bits -> w, h, rows of RGB
    idl, cmt, kind = d[0], d[1], d[2]; w, h, bpp, desc = struct.unpack('<HHBB', d[12:18])
    if cmt or kind not in (2, 10) or bpp not in (24, 32): raise SystemExit('TGA kind not read: %d, %d bits' % (kind, bpp))
    n = bpp // 8; o = 18 + idl; px = bytearray()
    if kind == 2: px = d[o:o + w * h * n]
    else:
        while len(px) < w * h * n:
            c = d[o]; o += 1; k = (c & 127) + 1
            if c & 128: px += d[o:o + n] * k; o += n
            else: px += d[o:o + k * n]; o += k * n
    rows = [bytes(b for x in range(w) for b in (px[(y * w + x) * n + 2], px[(y * w + x) * n + 1], px[(y * w + x) * n])) for y in range(h)]
    return w, h, rows if desc & 32 else rows[::-1]


def chunk(t, c): return struct.pack('>I', len(c)) + t + c + struct.pack('>I', zlib.crc32(t + c) & 0xffffffff)


def png24(path, w, h, rows):
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(b''.join(b'\0' + r for r in rows), 9)) + chunk(b'IEND', b''))


def load(path):
    d = open(path, 'rb').read()
    return bmp(d) if d[:2] == b'BM' else tga(d)


if __name__ == '__main__' and len(sys.argv) > 3 and sys.argv[1] == 'sources':
    os.makedirs(sys.argv[3], exist_ok=True)
    open(os.path.join(sys.argv[3], 'Setup.bmp'), 'wb').write(iso_file(sys.argv[2], 'Setup.bmp'))
    for n in sorted(os.listdir(sys.argv[3])):
        if n.lower().endswith(('.bmp', '.tga')):
            w, h, rows = load(os.path.join(sys.argv[3], n))
            png24(os.path.join(sys.argv[3], n[:-4] + '.png'), w, h, rows); print(n, w, 'x', h)


def weights(n_in, n_out):  # a triangle as wide as the step (shrinking) or as one pixel (growing)
    s = n_in / n_out; r = max(s, 1.0); out = []
    for i in range(n_out):
        c = (i + 0.5) * s - 0.5; ws = []
        for j in range(int(c - r) - 1, int(c + r) + 2):
            k = 1 - abs(j - c) / r
            if k > 0: ws.append((min(max(j, 0), n_in - 1), k))
        t = sum(k for _, k in ws); out.append([(j, k / t) for j, k in ws])
    return out


def resize(img, W, H):
    w, h, rows = img; wx = weights(w, W); wy = weights(h, H); tmp = []
    for r in rows:
        o = bytearray(W * 3)
        for x, ws in enumerate(wx):
            for k in range(3): o[x * 3 + k] = int(sum(r[j * 3 + k] * t for j, t in ws) + 0.5)
        tmp.append(o)
    out = []
    for ws in wy:
        o = bytearray(W * 3)
        for i in range(W * 3): o[i] = int(sum(tmp[j][i] * t for j, t in ws) + 0.5)
        out.append(bytes(o))
    return W, H, out


def crop(img, x, y, W, H): return W, H, [r[x * 3:(x + W) * 3] for r in img[2][y:y + H]]


def cover(img, W, H):  # fills W x H: scaled until both sides reach, the overhang cut off evenly
    w, h, _ = img; s = max(W / w, H / h); a, b = max(W, round(w * s)), max(H, round(h * s))
    return crop(resize(img, a, b), (a - W) // 2, (b - H) // 2, W, H)


def paste(dst, src, x, y):
    rows = [bytearray(r) for r in dst[2]]
    for i, r in enumerate(src[2]): rows[y + i][x * 3:(x + src[0]) * 3] = r
    return dst[0], dst[1], [bytes(r) for r in rows]


def png8(path, img):  # 256 colours by median cut, the error carried on (Floyd-Steinberg)
    w, h, rows = img; hist = {}
    for r in rows:
        for i in range(0, w * 3, 3):
            k = (r[i] >> 2, r[i + 1] >> 2, r[i + 2] >> 2); hist[k] = hist.get(k, 0) + 1
    boxes = [list(hist.items())]
    while len(boxes) < 256:
        best = None
        for bi, b in enumerate(boxes):
            if len(b) < 2: continue
            for c in range(3):
                lo = min(e[0][c] for e in b); hi = max(e[0][c] for e in b)
                score = (hi - lo) * sum(e[1] for e in b) ** 0.5
                if best is None or score > best[0]: best = (score, bi, c)
        if best is None or best[0] == 0: break
        _, bi, c = best; b = sorted(boxes[bi], key=lambda e: e[0][c]); half = sum(e[1] for e in b) / 2; run = 0; cut = 1
        for i, e in enumerate(b):
            run += e[1]
            if run >= half: cut = min(max(i, 1), len(b) - 1); break
        boxes[bi:bi + 1] = [b[:cut], b[cut:]]
    pal = []
    for b in boxes:
        n = sum(e[1] for e in b); pal.append(tuple(min(255, int(sum((e[0][c] * 4 + 2) * e[1] for e in b) / n + 0.5)) for c in range(3)))
    near = {}
    def pick(r, g, b):
        k = (r >> 2, g >> 2, b >> 2); v = near.get(k)
        if v is None:
            v = min(range(len(pal)), key=lambda i: (pal[i][0] - r) ** 2 + (pal[i][1] - g) ** 2 + (pal[i][2] - b) ** 2); near[k] = v
        return v
    out = []; err = [0.0] * ((w + 2) * 3)
    for r in rows:
        nxt = [0.0] * ((w + 2) * 3); o = bytearray(w); e = [0.0, 0.0, 0.0]
        for x in range(w):
            c = [min(255, max(0, int(r[x * 3 + k] + err[(x + 1) * 3 + k] + e[k] + 0.5))) for k in range(3)]
            p = pick(*c); o[x] = p
            for k in range(3):
                d = c[k] - pal[p][k]; e[k] = d * 7 / 16
                nxt[x * 3 + k] += d * 3 / 16; nxt[(x + 1) * 3 + k] += d * 5 / 16; nxt[(x + 2) * 3 + k] += d / 16
        out.append(b'\0' + bytes(o)); err = nxt
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0)) + chunk(b'PLTE', b''.join(bytes(p) for p in pal)) +
                           chunk(b'IDAT', zlib.compress(b''.join(out), 9)) + chunk(b'IEND', b''))
    print(os.path.basename(path), w, 'x', h, len(pal), 'colours,', os.path.getsize(path), 'bytes')


if __name__ == '__main__' and len(sys.argv) > 3 and sys.argv[1] == 'make':
    src, to = sys.argv[2], sys.argv[3]; os.makedirs(to, exist_ok=True)
    setup = load(os.path.join(src, 'Setup.bmp'))          # the installer's picture, with the game's name: disc 1
    back = load(os.path.join(src, 'background.tga'))      # the main menu's backdrop: menu.rfa
    landing = load(os.path.join(src, 'western.tga'))      # a loading picture: menu.rfa
    # the bubble: the named picture alone and whole, not stretched, black above and below it (the owner, 2027-01-01:
    # "this should be the icon0 and the startup")
    band = resize(setup, 128, round(128 * setup[1] / setup[0]))
    png8(os.path.join(to, 'icon0.png'), paste((128, 128, [bytes(128 * 3)] * 128), band, 0, (128 - band[1]) // 2))
    # the gate: the named picture as wide as the gate and moved up, so that "1942" and its lines end above the Start
    # button the Vita lays over rows 120 to 152 or so (the owner, 2027-01-01). 28 rows of the top are off the gate;
    # below the picture's end the gate shows its own last rows turned over (coat and ground, none of the name).
    wide = resize(setup, 280, round(280 * setup[1] / setup[0]))
    rows = wide[2][28:28 + 158]
    png8(os.path.join(to, 'startup.png'), (280, 158, rows + wide[2][::-1][:158 - len(rows)]))
    png8(os.path.join(to, 'bg0.png'), cover(landing, 840, 500))      # behind the gate
    png8(os.path.join(to, 'pic0.png'), cover(back, 960, 544))       # while the game starts: what its menu then shows
