"""Lists or unpacks InstallShield cabinets straight from ISO images. Reads the images only; runs nothing from them.
iscab.py list <iso> [<iso> ...]            first ISO holds data1.cab/.hdr, the others further volumes
iscab.py unpack <out folder> <wanted: regex on the path> <iso> [<iso> ...]"""
import hashlib, os, re, struct, sys, zlib

def iso_files(path):
    f = open(path, 'rb'); out = {}
    f.seek(16 * 2048); root = f.read(2048)[156:190]
    lba, size = struct.unpack('<I', root[2:6])[0], struct.unpack('<I', root[10:14])[0]
    f.seek(lba * 2048); d = f.read(size); o = 0
    while o < size:
        n = d[o]
        if n == 0: o = (o // 2048 + 1) * 2048; continue
        e = d[o:o + n]; o += n
        name = e[33:33 + e[32]].decode('latin1').split(';')[0].lower()
        if not e[25] & 2: out[name] = (f, struct.unpack('<I', e[2:6])[0] * 2048, struct.unpack('<I', e[10:14])[0])
    return out

class Cab:
    def __init__(self, isos):
        self.vol = {}
        for p in isos:
            for n, v in iso_files(p).items():
                if n == 'data1.hdr' and not hasattr(self, 'h'): v[0].seek(v[1]); self.h = v[0].read(v[2])
                m = re.fullmatch(r'data(\d+)\.cab', n)
                if m: self.vol.setdefault(int(m[1]), v)
        sig, ver, _, off, _ = struct.unpack('<5I', self.h[:20]); assert sig == 0x28635349, hex(sig)
        self.major = (ver >> 12) & 15 if ver >> 24 == 1 else (ver & 0xFFFF) // 100
        u = lambda o: struct.unpack('<I', self.h[off + o:off + o + 4])[0]
        t = self.t = off + u(12); self.dirs, self.n, t2 = u(0x1c), u(0x28), u(0x2c)
        assert self.major >= 6, self.major
        s = lambda o: self.h[t + o:self.h.index(b'\0', t + o)].decode('cp1252')
        dn = [s(struct.unpack('<I', self.h[t + i * 4:t + i * 4 + 4])[0]) for i in range(self.dirs)]
        self.files = []
        for i in range(self.n):
            d = self.h[t + t2 + i * 0x57:t + t2 + (i + 1) * 0x57]
            fl, ex, _, co, _, do, _ = struct.unpack('<H6I', d[:26]); md5 = d[26:42]
            no, di = struct.unpack('<IH', d[58:64]); prev, nxt, lf, vo = struct.unpack('<IIBH', d[76:87])
            self.files.append(dict(i=i, flags=fl, size=ex, packed=co, at=do, md5=md5, path=(dn[di] + '/' + s(no)).replace('\\', '/').strip('/') if no and di < len(dn) else '', vol=vo, prev=prev if lf & 1 else None))
    def data(self, f):  # the packed bytes, over as many volumes as they take
        left, v = f['packed'] if f['flags'] & 4 else f['size'], f['vol']; seed = 0
        while left > 0:
            fh, base, _ = self.vol[v]; fh.seek(base + 20); h = struct.unpack('<16I', fh.read(64))
            at, n = f['at'], left
            if f['flags'] & 1:
                if f['i'] == h[3] and h[10]: at, n = h[10], h[14]
                elif f['i'] == h[2] and h[4]: at, n = h[4], h[8]
            fh.seek(base + at); n = min(n, left); left -= n
            while n: b = fh.read(min(n, 1 << 20)); assert b; n -= len(b); yield b
            v += 1
    def unpack(self, f, out):
        buf, md = bytearray(), hashlib.md5(); total = 0
        if f['flags'] & 2: raise ValueError('scrambled: ' + f['path'])
        for b in self.data(f):
            if not f['flags'] & 4: out.write(b); md.update(b); total += len(b); continue
            buf += b; o = 0
            while o + 2 <= len(buf):
                n = buf[o] | buf[o + 1] << 8
                if o + 2 + n > len(buf): break
                x = zlib.decompress(bytes(buf[o + 2:o + 2 + n]), -15); o += 2 + n
                out.write(x); md.update(x); total += len(x)
            del buf[:o]
        return total == f['size'] and (md.digest() == f['md5'] or not any(f['md5']))

if __name__ == '__main__':
    if sys.argv[1] == 'list':
        c = Cab(sys.argv[2:]); print('version', c.major, 'volumes', sorted(c.vol), 'files', c.n)
        for f in c.files: print(f['size'], f['packed'], f['flags'], f['vol'], f['path'] or '(none)', '' if f['prev'] is None else '= %d' % f['prev'])
    else:
        out, want = sys.argv[2], re.compile(sys.argv[3], re.I); c = Cab(sys.argv[4:]); ok = bad = size = 0
        root = os.path.abspath(out)
        for f in c.files:
            if f['flags'] & 8 or not f['path'] or not want.search(f['path']): continue
            p = os.path.abspath(os.path.join(root, f['path'])); assert p.startswith(root + os.sep), f['path']
            src = f
            while src['prev'] is not None: src = c.files[src['prev']]
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, 'wb') as o: good = c.unpack(src, o)
            ok, bad, size = ok + good, bad + (not good), size + f['size']
            if not good: print('BAD', f['path'])
        print(ok, 'files correct (size and MD5),', bad, 'bad,', size >> 20, 'MiB')
        sys.exit(bad > 0)
