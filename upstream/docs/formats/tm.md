# TM tree mesh format

Status: **verified** — `tools/tm.py` and `engine/tm.cpp` parse all 130 `.tm` files in bf1942, XPack1 and XPack2; rendered on Wake (palms) and Battle of the Bulge (pines with sprites).

Little-endian. Strings are `u32 length` + bytes.

## Layout

| Field | Notes |
|---|---|
| `u32 version` | always 3 |
| `u32`, `u32` | always 0, 8 |
| `f32 bbox[6]` | min xyz, max xyz |
| 24 bytes | always 0 |
| 3 material groups | each `u32 n`, then `n × { u32 first_index, u32 count, string texture }` |
| `u32` | always 0 |
| collision block | optional, starts with `fa c2 97 eb` (same as `.sm` collision data), **no size field**; 78 of 111 base files |
| `u32 nverts`, `nverts × 44 bytes` | vertices |
| `u32 nindices`, `nindices × u16` | indices; the file ends here |

Because the collision block has no size, readers locate the geometry from the end of the file: `nindices` is known from the groups, and the vertex count is the first `n` whose `u32` sits `44 n + 4` bytes before the index count.

## Groups

| Group | `count` unit | Use |
|---|---|---|
| 1 | 24 indices = 1 triangle × 8 views | leaves |
| 2 | 3 indices (triangle) | trunks, branches |
| 3 | 24 indices = 1 triangle × 8 views | camera-facing sprites (conifer branches) |

`nindices = 24·Σcount₁ + 3·Σcount₂ + 24·Σcount₃` — holds for every retail file.

A block of group 1 or 3 is `count` triangles written **eight times**, copy k sorted back to front as seen from 45·(k + ½)° round the tree (0° its +z, on towards +x). Draw one copy. Verified on all 156 blocks of bf1942: the eight hold the same triangles, 92 % of neighbours in that order.

## Billboards (`treeMesh/billboards/<name>.dds`)

`GeometryTemplate.billboard 1`, `billboardDistance 50`: the tree turns into a flat upright picture: with w running from 0 at half that distance (measured level, times the zoom) to 1 at all of it, the picture has sin(w · 90°) of its opacity and the tree cos(w · 90°) (decompiled `TreeRenderer::drawTree`, its default settings). The file (DXT5, 1024 × 128 or 512 × 64) holds eight views side by side, k as above; `shaders/tree/billboard.pso` mixes two of them by a factor and multiplies by 2 × vertex colour. A view is 2 r wide (r: farthest reach of the header's box in x or z) and as high as the box. Framing and view order from RefractorForge, seen to match on Wake's palms. The vertex colour is the shadow the tree stands in ([terrain.md](terrain.md)) × `TreeRenderer.billboardLightScale` (0.5 if not given). 13 of the trees have no picture.

## Vertex (44 bytes)

`f32 pos[3]`, `f32 normal[3]`, `u32 colour` (`0x80808080` on geometry, 0 on sprites), `f32 uv[2]`, `f32 corner[2]`.

Sprite vertices (group 3) share their quad's centre in `pos`, have a zero normal, and carry the corner offset in `corner` (e.g. ±1.179). Geometry vertices have `corner = 0`. The viewer draws sprites as upright (cylindrical) billboards; the sign convention of `corner.y` was chosen visually.
