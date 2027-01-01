"""Aim-down-sights table from the owner's game files: per hand weapon that zooms without a scope, its rear and front
sight as points on its main mesh (x: the mesh's middle; the highest point of the rear half and of the front quarter).
sights.py <game dir> <out file>"""
import os, re, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "upstream", "tools"))
import con_script
sys.modules.setdefault("con", con_script)  # sm.py asks for its older name
import sm

def templates(text, prefix):
    out, cur = [], None
    for line in text.splitlines():
        m = re.match(r"\s*" + prefix + r"\.(\w+)\s*(.*)", line, re.I)
        if not m: continue
        k, a = m.group(1).lower(), m.group(2).split()
        if k == "create" and len(a) > 1: cur = {"type": a[0].lower(), "name": a[1].lower()}; out.append(cur)
        elif cur is not None and a: cur.setdefault(k, a[0])
    return out

# Corrections seen on the Vita (2026-12-21). sg44: the highest rear point is the receiver behind the sight block, so
# the line ran through the block; its rear sight is the block's top (z 0.03-0.12), its front the post at the muzzle.
# type99: the top magazine fills the view, and the model has no offset front sight to look
# along, so it keeps the original's zoom (left out of the table): its rear sight drum is offset right (x 0.04), but its
# front post is centred behind the magazine. panzershreck: its sight frames are on the tube's left (x -0.025..-0.063,
# y 0.0-0.083 at z 0.23, -0.025-0.085 at z 0.61); the line runs through their middles, its first point moved 12 cm
# back along it so that the eye is 30 cm behind the rear frame (18 cm filled the screen with it).
# mp18: the right arm filled the lower half 18 cm behind the rear sight, more of it at 30 cm; the first point is moved
# 10 cm forward along the same line, so the eye sits 8 cm behind the rear sight (the renderer keeps 18 cm behind the
# first point).
FIXED = {"sg44": (0.0, 0.120, 0.080, 0.0, 0.126, 0.538),
         "panzershreck": (-0.0437, 0.0497, 0.111, -0.045, 0.030, 0.613),
         "mp18": (-0.0008, 0.0783, -0.0056, -0.0008, 0.0778, 0.3413)}
LEAVE_OUT = {"type99"}

def main(game, out):
    v = con_script.load_mod(game, "bf1942").vfs
    rows = []
    for p in sorted(v.files):
        if not re.match(r"objects/handweapons/[^/]+/objects\.con$", p): continue
        geo = {g["name"]: g for g in templates(v.read(p.replace("objects.con", "geometries.con")).decode("latin-1"), "GeometryTemplate")} if p.replace("objects.con", "geometries.con") in v.files else {}
        for b in templates(v.read(p).decode("latin-1"), "ObjectTemplate"):
            if b["type"] != "handfirearms" or "soldierzoomposition" not in b or b.get("usescope", "0") != "0": continue
            g = geo.get(b["name"])
            path = "standardmesh/%s.sm" % g["file"].lower() if g and "file" in g else ""
            if path not in v.files: print("no mesh:", b["name"]); continue
            if b["name"] in LEAVE_OUT: continue
            if b["name"] in FIXED:
                rows.append("%s %.4f %.4f %.4f %.4f %.4f %.4f" % ((b["name"],) + FIXED[b["name"]])); continue
            pts = [x[:3] for part in sm.parse(v.read(path))["lods"][0] for x in part["vertices"]]
            z0, z1 = min(q[2] for q in pts), max(q[2] for q in pts)
            xm = (min(q[0] for q in pts) + max(q[0] for q in pts)) / 2
            rear = max((q for q in pts if q[2] < z0 + 0.5 * (z1 - z0)), key=lambda q: q[1])
            front = max((q for q in pts if q[2] > z0 + 0.75 * (z1 - z0)), key=lambda q: q[1])
            rows.append("%s %.4f %.4f %.4f %.4f %.4f %.4f" % (b["name"], xm, rear[1], rear[2], xm, front[1], front[2]))
    with open(out, "w", newline="\n") as f: f.write("\n".join(rows) + "\n")
    print("\n".join(rows))

if __name__ == "__main__": main(*sys.argv[1:3])
