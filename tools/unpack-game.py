"""The base game's data from the owner's World War II Anthology discs 1 and 2 -> user-inputs/BF1942/Mods/bf1942.
US English. No programs or libraries are unpacked, nothing from the discs is run."""
import os, re, sys
sys.dont_write_bytecode = True; sys.path.insert(0, os.path.dirname(__file__)); import iscab
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
c = iscab.Cab([R + '/Images of the discs I personally own/Battlefield 1942 - World War II Anthology (Disc %d).iso' % d for d in (1, 2)])
out, bad, n, size = R + '/user-inputs/BF1942/', [], 0, 0
for a, b, to in ((664, 743, ''), (636, 649, 'Mods/bf1942/Archives/'), (744, 783, 'Mods/bf1942/Archives/bf1942/'), (205, 253, '')):  # later ones win
    for f in c.files[a:b + 1]:
        if f['flags'] & 8 or not f['path'] or re.search(r'\.(exe|dll|vlu|016|256|bik|sys)$|^Patch Data', f['path'], re.I): continue
        p = os.path.abspath(out + to + f['path']); assert p.startswith(os.path.abspath(out) + os.sep)
        s = f
        while s['prev'] is not None: s = c.files[s['prev']]
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as o: good = c.unpack(s, o)
        n, size = n + 1, size + f['size']
        if not good: bad.append(f['path'])
print(n, 'files,', size >> 20, 'MiB, wrong size or MD5:', bad or 'none')
