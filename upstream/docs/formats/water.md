# The sea and the haze

Status: **settings read from the `Init.con` of all 21 bf1942 levels; the drawing rules come from the Mac client decompilation ([references.md](../references.md)), in our own words.** Code: `engine/water.*`, `engine/fog.h`, drawn by the Vita renderer only; `engine/render.cpp` still draws one flat colour and uses the old fog rule.

## Settings (`Water.*` in `Init.con`)

| Setting | Meaning | Without it |
|---|---|---|
| `texLayer1`, `texLayer2` | two colour textures, multiplied | `texture/layer1`, `texture/layer2` (we: none) |
| `normalMap` | slopes of the ripples, green up; 512² 16-bit 5-6-5 DDS | `texture/normalmap` (we: none) |
| `tileLayer1`, `tileLayer2`, `tileNormalmap` | repeats every 16 m | 1 |
| `scrollLayer1`, `scrollLayer2`, `scrollNormalmap` | repeats a second | 0 |
| `scrollDirection1`, `scrollDirection2`, `scrollDirectionNormalmap` | direction of it, made length 1 | 1/0, 0/1, 1/0 |
| `color` or `shallowColor` | colour at the shore; both names for one value is an inference (Wake alone uses the second) | 1 |
| `deepColor` | colour from `waterColorDepth` metres on; one number alone is read as all three (inference) | 0.3 |
| `waterColorDepth`, `waterAlphaDepth` | metres until the deep colour, until opaque | 5, 1.7 |
| `waterShallowAlpha` | opacity where the ground is above the water | 0 |
| `specularEnable`, `specularColor` | the glint of the sun | off, 1 |
| `lightDirection`, `specularStreakFactor` | towards the sun; its height times the factor draws the glint out | 0/1/0, 1 |

`GeometryTemplate.waterLevel` is the height; 0 means no water (Battleaxe, Gazala, Aberdeen).

## Drawing

- Flat: no waves. Cells of 256 m, 17 × 17 points, repeated beyond the edges of the world; cells that are all land are left out. Seen from both sides, unlit.
- Each point has a colour and an opacity from the depth of the ground below it. Texture coordinates count 16 m steps from the cell's corner, so tilings that do not fit 256 m show seams in the original too (Invasion of the Philippines).
- Colour = layer 1 × layer 2 × point colour, plus `specularColor` × (normal · half), no power. Half is between the direction to the eye and the sun's. The normal map is read from finer levels when the eye is low: level offset min(0, 0.3 × eye height over the water − 5).
- The original does this in two passes, each with half the fog; one pass gives the same sum.
- The level's environment map is not used for the water.
- Ours: beyond the cells, four large squares of fog colour reach the horizon.

## Haze

`Game.setViewDistance` d sets both ends: start d/4 − 50, end d − 50 (d/4 and d where d/4 is not above 50). `renderer.fogStart` and `fogEnd` count only after it and only below d, so the values of Omaha Beach, Coral Sea and Liberation of Caen, given before it, are lost. `fogLinearStart` / `fogLinearEnd` are not commands of the original. Colour: `renderer.fogColorVec`, on Midway `setFogColorVec`.
