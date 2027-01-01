"""The expansions' data from the owner's World War II Anthology discs 3 and 4 -> user-inputs/BF1942/Mods/XPack1 and XPack2.
Same rules as unpack-game.py: read only, no programs or libraries, nothing from the discs is run. Films and music stay out until something plays them."""
import os, re, sys
sys.dont_write_bytecode = True; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import iscab
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
for disc, mod in ((3, 'XPack1'), (4, 'XPack2')):
    c = iscab.Cab([R + '/Images of the discs I personally own/Battlefield 1942 - World War II Anthology (Disc %d).iso' % disc])
    out, bad, n, size = os.path.abspath(R + '/user-inputs/BF1942/Mods/' + mod), [], 0, 0
    for f in c.files:
        if f['flags'] & 8 or not re.fullmatch(r'(Archives/.*\.rfa|[^/]*\.(con|dat)|Settings/.*\.con)', f['path'], re.I): continue
        p = os.path.abspath(os.path.join(out, f['path'])); assert p.startswith(out + os.sep)
        s = f
        while s['prev'] is not None: s = c.files[s['prev']]
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if os.path.exists(p): print('twice on the disc:', f['path'], f['size'], 'was', os.path.getsize(p))
        with open(p, 'wb') as o: good = c.unpack(s, o)
        n, size = n + 1, size + f['size']
        if not good: bad.append(f['path'])
    print(mod, n, 'files,', size >> 20, 'MiB, wrong size or MD5:', bad or 'none')
