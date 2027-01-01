"""Lists an ISO 9660 image (Joliet names when present). Reads only. iso_list.py <iso> -> size, date, path per file"""
import struct, sys
f = open(sys.argv[1], 'rb')
def sec(n, k=1): f.seek(n * 2048); return f.read(k * 2048)
root = None; jol = False
for n in range(16, 40):
    d = sec(n)
    if d[1:6] != b'CD001' or d[0] == 255: break
    if d[0] == 1: print('VOLUME', d[40:72].decode('latin1').strip(), '| publisher', d[318:446].decode('latin1').strip(), '| preparer', d[446:574].decode('latin1').strip(), '| app', d[574:702].decode('latin1').strip(), '| created', d[813:829].decode('latin1'), '| sectors', struct.unpack('<I', d[80:84])[0]); root = root or d[156:190]
    if d[0] == 2 and d[88:91] in (b'%/@', b'%/C', b'%/E'): root, jol = d[156:190], True
def walk(r, path, depth=0):
    lba, size = struct.unpack('<I', r[2:6])[0], struct.unpack('<I', r[10:14])[0]
    d = sec(lba, (size + 2047) // 2048); o = 0
    while o < size:
        n = d[o]
        if n == 0: o = (o // 2048 + 1) * 2048; continue
        e = d[o:o + n]; o += n; name = e[33:33 + e[32]]
        if name in (b'\0', b'\1'): continue
        name = name.decode('utf-16-be' if jol else 'latin1').split(';')[0]; t = e[18:21]
        if e[25] & 2: walk(e, path + name + '/', depth + 1)
        else: print(struct.unpack('<I', e[10:14])[0], '%d-%02d-%02d' % (1900 + t[0], t[1], t[2]), path + name)
walk(root, '/')
