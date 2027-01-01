"""Vita-sized texture pack from the owner's download of ScureHD's High-Definition Remaster: for the listed textures,
the smaller level of the pack's own DXT picture that is `times` the original's size (no re-encoding), written as an
uncompressed archive the game mounts over its own.  hd_pack.py <list.pkl> <pack dir> <out.rfa> [times=2]"""
import os, pickle, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "upstream", "tools"))
import con_script

def cut(d, side):
    """DDS with its levels above `side` (largest edge) dropped."""
    h, w = struct.unpack_from("<II", d, 12)
    mips = max(1, struct.unpack_from("<I", d, 28)[0])
    fcc = d[84:88]
    blk = {b"DXT1": 8, b"DXT3": 16, b"DXT5": 16}[fcc]
    o, k = 128, 0
    while max(w, h) > side and k + 1 < mips:
        o += max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * blk
        w, h, k = max(1, w // 2), max(1, h // 2), k + 1
    if max(w, h) > side: return None  # no smaller level stored
    head = bytearray(d[:128])
    struct.pack_into("<II", head, 12, h, w)
    struct.pack_into("<I", head, 20, max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * blk)
    struct.pack_into("<I", head, 28, mips - k)
    return bytes(head) + d[o:], (w, h, mips - k)

def mark(d, old_side):
    """Says in the header's spare words how many levels are above the original's size: the loader leaves them out when
    graphics memory is short."""
    h, w = struct.unpack_from("<II", d, 12)
    extra = 0
    while max(w, h) >> extra > old_side: extra += 1
    head = bytearray(d[:128])
    head[32:36] = b"HDx1"; struct.pack_into("<I", head, 36, extra)
    return bytes(head) + d[128:]

def main(lst, pack, out, times="2"):
    times = int(times)
    h = con_script.Vfs(); h.mount(pack)
    files, total, per, count = [], 0, {}, {}
    only = [x for x in os.environ.get("LEVELS", "").lower().split(",") if x]  # a trial: these maps' own textures only
    groups = [x for x in os.environ.get("HD_GROUPS", "").split(",") if x]
    for group, rows in pickle.load(open(lst, "rb")).items():
        if groups and group not in groups: continue
        for name, old, new in rows:
            if only and name.startswith("bf1942/levels/") and name.split("/")[2] not in only: continue
            side = max(max(old[0], old[1]) * times, 256)
            r = cut(h.read(name), side)
            if not r: print("kept as it is (no smaller level):", name); continue
            files.append((name, mark(r[0], max(old[0], old[1])))); total += len(r[0])
            per[group] = per.get(group, 0) + len(r[0]); count[group] = count.get(group, 0) + 1
    with open(out, "wb") as f:
        f.write(struct.pack("<II", 0, 0))
        offs = []
        for name, d in files: offs.append(f.tell()); f.write(d)
        at = f.tell()
        f.write(struct.pack("<I", len(files)))
        for (name, d), o in zip(files, offs):
            n = name.encode("latin-1")
            f.write(struct.pack("<I", len(n)) + n + struct.pack("<6I", len(d), len(d), o, 0, 0, 0))
        f.seek(0); f.write(struct.pack("<I", at))
    for g in per: print(g, count[g], "textures", per[g] >> 20, "MiB")
    print(len(files), "textures,", total >> 20, "MiB")

if __name__ == "__main__": main(*sys.argv[1:])
