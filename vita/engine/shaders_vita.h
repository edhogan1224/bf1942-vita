// The renderer's shaders, in Cg: vitaGL's GLSL translator drops lowp / mediump / highp, so only Cg gives control over
// precision. lift: how far the dark parts are raised (ViewRange). float for positions, distances and texture coordinates (a 2 km world needs it); half for colours, light
// and fog, which the GPU computes two at a time. Small programs instead of one with branches: the GPU has no cheap
// dynamic branching, and discard (cut-out textures) switches off hidden surface removal, so only those meshes pay it.
#pragma once

namespace obf {

// Fog and light per vertex. fog: start, 1 / (end - start). Ground: colour + detail - 0.5, as the original (D3D "add signed");
// the detail gives way to its average, detail_mean, from 60 to 200 m.
inline const char* kTerrainVs = R"(
void main(float3 pos, uniform float4x4 vp, uniform float3 cam_pos, uniform float3 tile, uniform float2 fog, uniform float detail_scale,
          out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0, out float2 o_duv : TEXCOORD1, out float2 o_ff : TEXCOORD2) {
    float2 local = pos.xz - tile.xy;
    float d = distance(pos, cam_pos);
    o_uv = local * tile.z;
    o_duv = local * detail_scale;
    o_ff = float2(saturate((d - fog.x) * fog.y), 1.0 - smoothstep(60.0, 200.0, d));
    o_pos = mul(float4(pos, 1.0), vp);
})";
inline const char* kTerrainFs = R"(
half4 main(float2 uv : TEXCOORD0, float2 duv : TEXCOORD1, half2 ff : TEXCOORD2, uniform sampler2D tex
#ifdef DETAIL
    , uniform sampler2D detail
#endif
    , uniform float3 detail_mean, uniform float lift, uniform float3 fog_color) : COLOR {
    half3 c = tex2D(tex, uv).rgb;
#ifdef DETAIL
    c = saturate(c + lerp(half3(detail_mean), half3(tex2D(detail, duv).rgb), ff.y) - 0.5);
#else
    c = saturate(c + half3(detail_mean) - 0.5);
#endif
    c = lerp(c, sqrt(c), half(lift));
    return half4(lerp(c, half3(fog_color), ff.x), 1.0);
})";

// light: front face, back face (game winding is mixed, so both are lit), fog.
// SKIN 1, 2 or 4: that many bones per vertex. inf: weight x the point in the bone's space; w holds 2 x the bone's number
// + the weight. nrm: the normal in the bone's space. bones: three rows per bone.
inline const char* kMeshVs = R"(
#ifdef SKIN
uniform float4 bones[192];
void bend(float4 inf, float4 nb, inout float3 p, inout float3 n) {
    float b = floor(inf.w * 0.5);
    float w = inf.w - b * 2.0;
    int k = int(b) * 3;
    float4 r0 = bones[k], r1 = bones[k + 1], r2 = bones[k + 2], o = float4(inf.xyz, w);
    p += float3(dot(r0, o), dot(r1, o), dot(r2, o));
    n += w * float3(dot(r0.xyz, nb.xyz), dot(r1.xyz, nb.xyz), dot(r2.xyz, nb.xyz));
}
#endif
void main(
#ifdef SKIN
          float2 uv, float4 inf0, float4 nb0,
#if SKIN > 1
          float4 inf1, float4 nb1,
#endif
#if SKIN > 2
          float4 inf2, float4 nb2, float4 inf3, float4 nb3,
#endif
#else
          float3 pos, float3 nrm, float2 uv,
#endif
#if defined(TREE) || defined(LIGHTMAP)
          float2 corner,
#endif
          uniform float4x4 vp, uniform float4x4 model, uniform float3 cam_pos, uniform float2 fog,
#ifdef SCROLL
          uniform float2 uv_shift,
#endif
#ifdef TREE
          uniform float3 cam_right,
#endif
#ifndef LIGHTMAP
          uniform float3 sun_dir,
#else
          out float2 o_luv : TEXCOORD2,
#endif
          out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0, out float3 o_light : TEXCOORD1) {
#ifdef SKIN
    float3 pos = float3(0.0, 0.0, 0.0), nrm = float3(0.0, 0.0, 0.0);
    bend(inf0, nb0, pos, nrm);
#if SKIN > 1
    bend(inf1, nb1, pos, nrm);
#endif
#if SKIN > 2
    bend(inf2, nb2, pos, nrm);
    bend(inf3, nb3, pos, nrm);
#endif
#endif
    float3 w = mul(float4(pos, 1.0), model).xyz;
    float2 lit = float2(0.0, 0.0);
#ifndef LIGHTMAP
    float3 n = normalize(mul(float4(nrm, 0.0), model).xyz);
#ifdef TREE  // sprites: cylindrical billboards, they face the camera and stay upright
    if (any(corner)) {
        w += (cam_right * corner.x - float3(0.0, 1.0, 0.0) * corner.y) * length(model[0].xyz);
        n = float3(0.0, 1.0, 0.0);
    }
#endif
    float d = dot(n, sun_dir);
    lit = float2(max(d, 0.0), max(-d, 0.0));
#else
    o_luv = corner;
#endif
    o_light = float3(lit, saturate((distance(w, cam_pos) - fog.x) * fog.y));
#ifdef SCROLL
    o_uv = uv + uv_shift;
#else
    o_uv = uv;
#endif
    o_pos = mul(float4(w, 1.0), vp);
})";
// shade: the baked shadow the object stands in (rgb), its opacity (a). FADE: one detail level gives way to the next by single
// pixels, those between fade.x and fade.y of a fixed pattern. BLEND: a surface the game calls transparent.
inline const char* kMeshFs = R"(
half4 main(
#ifdef FADE
    float4 at : WPOS, uniform float2 fade,
#endif
    float2 uv : TEXCOORD0, half3 light : TEXCOORD1,
#ifdef LIGHTMAP
    float2 luv : TEXCOORD2, uniform sampler2D lmap,
#else
    uniform float3 ambient, uniform float3 diffuse, uniform float4 shade,
#ifdef TWO_SIDED
    float face : FACE,
#endif
#endif
    uniform sampler2D tex, uniform float lift, uniform float3 fog_color) : COLOR {
#ifdef FADE
    float p = frac(52.9829189 * frac(dot(at.xy, float2(0.06711056, 0.00583715))));
    if (p < fade.x || p >= fade.y) discard;
#endif
    half4 c = tex2D(tex, uv);
#ifdef CUTOUT  // a finer level than the colour's: averaged alpha loses thin twigs, the full-size one breaks into specks
    if (tex2Dbias(tex, float4(uv, 0.0, -1.0)).a < 0.4) discard;
#endif
#ifdef LIGHTMAP
    c.rgb = min(c.rgb * tex2D(lmap, luv).rgb * 2.0, half3(1.0, 1.0, 1.0));  // clipped before the fog, as D3D modulate2x
#else
#ifdef TWO_SIDED
    half k = face > 0.0 ? light.x : light.y;
#else
    half k = light.x;
#endif
    // As the original's surface pass: light up to 1, twice the texture times it up to 1, then the shadow it stands in.
    half3 l = saturate(half3(ambient) + half3(diffuse) * k);
    c.rgb = saturate(2.0 * c.rgb * l) * half3(shade.rgb);
#endif
    c.rgb = lerp(c.rgb, sqrt(c.rgb), half(lift));
#ifdef BLEND
    half a = c.a * half(shade.a);
#else
    half a = 1.0;
#endif
    return half4(lerp(c.rgb, half3(fog_color), light.z), a);
})";

inline const char* kSkyVs = R"(
void main(float3 pos, float2 uv, uniform float4x4 vp, uniform float4x4 model, out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0) {
    o_uv = uv;
    o_pos = mul(mul(float4(pos, 1.0), model), vp);
})";
inline const char* kSkyFs = R"(
half4 main(float2 uv : TEXCOORD0, uniform sampler2D tex, uniform float3 fog_color, uniform float sky_fog) : COLOR {
    return half4(lerp(half3(tex2D(tex, uv).rgb), half3(fog_color), half(sky_fog)), 1.0);
})";

// Water (docs/formats/water.md): two scrolling layers multiplied with the colour for the depth, plus the sun's glint from the
// normal map. grid counts 16 m steps from the cell's corner (cell: x, level, z, metres per step); the half vector is float:
// its two halves cancel where the glint is.
inline const char* kWaterVs = R"(
void main(float2 grid, float4 col, uniform float4x4 vp, uniform float3 cam_pos, uniform float4 cell, uniform float3 tiles,
          uniform float4 scroll, uniform float2 scroll_n, uniform float2 fog,
          out float4 o_pos : POSITION, out float4 o_uv : TEXCOORD0, out float2 o_uvn : TEXCOORD1, out float3 o_eye : TEXCOORD2,
          out float o_f : TEXCOORD3, out float4 o_col : COLOR0) {
    float3 w = float3(cell.x + grid.x * cell.w, cell.y, cell.z + grid.y * cell.w);
    o_uv = float4(grid * tiles.x, grid * tiles.y) + scroll;
    o_uvn = grid * tiles.z + scroll_n;
    o_eye = cam_pos - w;
    o_f = saturate((distance(w, cam_pos) - fog.x) * fog.y);
    o_col = col;
    o_pos = mul(float4(w, 1.0), vp);
})";
inline const char* kWaterFs = R"(
half4 main(float4 uv : TEXCOORD0, float2 uvn : TEXCOORD1, float3 eye : TEXCOORD2, half f : TEXCOORD3, half4 col : COLOR0,
           uniform sampler2D tex, uniform sampler2D layer2, uniform float3 fog_color
#ifdef GLINT
    , uniform sampler2D normals, uniform float3 light, uniform float3 specular, uniform float bias
#endif
    ) : COLOR {
    half3 c = half3(tex2D(tex, uv.xy).rgb) * half3(tex2D(layer2, uv.zw).rgb) * col.rgb;
#ifdef GLINT
    half3 n = half3(tex2Dbias(normals, float4(uvn, 0.0, bias)).rgb) * 2.0 - 1.0;
    half3 h = half3(normalize(normalize(eye) + light));
    c += half3(specular) * saturate(dot(n, h));
#endif
    return half4(lerp(c, half3(fog_color), f), col.a);
})";

inline const char* kLineVs = R"(
void main(float3 pos, uniform float4x4 vp, out float4 o_pos : POSITION) { o_pos = mul(float4(pos, 1.0), vp); })";
inline const char* kLineFs = R"(
half4 main() : COLOR { return half4(1.0, 0.85, 0.25, 1.0); })";  // yellow (the user, 2026-12-29; it was red)

inline const char* kFxMeshVs = R"(
void main(float3 pos, float2 uv, uniform float4x4 vp, uniform float4x4 model, uniform float3 cam_pos, uniform float2 fog,
          out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0, out float o_f : TEXCOORD1) {
    float3 w = mul(float4(pos, 1.0), model).xyz;
    o_uv = uv;
    o_f = saturate((distance(w, cam_pos) - fog.x) * fog.y);
    o_pos = mul(float4(w, 1.0), vp);
})";
inline const char* kFxMeshFs = R"(
half4 main(float2 uv : TEXCOORD0, half f : TEXCOORD1, uniform sampler2D tex, uniform float4 tint, uniform float3 fog_color) : COLOR {
    half4 c = half4(tex2D(tex, uv)) * half4(tint);
    return half4(lerp(c.rgb, half3(fog_color), f), c.a);
})";

// A distant tree: two of its eight pictures mixed (mix.x: towards the second), mix.y fades it in, mix.z is the shadow it
// stands in. tone: twice the level's TreeRenderer.billboardLightScale (shaders/tree/billboard.pso).
inline const char* kBoardVs = R"(
void main(float3 pos, float4 uv, float3 mix, uniform float4x4 vp, uniform float3 cam_pos, uniform float2 fog,
          out float4 o_pos : POSITION, out float4 o_uv : TEXCOORD0, out float4 o_mix : TEXCOORD1) {
    o_uv = uv;
    o_mix = float4(mix, saturate((distance(pos, cam_pos) - fog.x) * fog.y));
    o_pos = mul(float4(pos, 1.0), vp);
})";
inline const char* kBoardFs = R"(
half4 main(float4 uv : TEXCOORD0, half4 mix : TEXCOORD1, uniform sampler2D tex, uniform float3 tone, uniform float lift, uniform float3 fog_color) : COLOR {
    half4 c = lerp(half4(tex2D(tex, uv.xy)), half4(tex2D(tex, uv.zw)), mix.x);
    half3 l = saturate(c.rgb * half3(tone)) * mix.z;
    return half4(lerp(lerp(l, sqrt(l), half(lift)), half3(fog_color), mix.w), c.a * mix.y);
})";

inline const char* kSpriteVs = R"(
void main(float3 pos, float2 uv, float4 col, uniform float4x4 vp, out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0, out float4 o_col : COLOR0) {
    o_uv = uv;
    o_col = col;
    o_pos = mul(float4(pos, 1.0), vp);
})";
inline const char* kSpriteFs = R"(
half4 main(float2 uv : TEXCOORD0, half4 col : COLOR0, uniform sampler2D tex) : COLOR { return half4(tex2D(tex, uv)) * col; })";

inline const char* kHudVs = R"(
void main(float2 pos, float2 uv, float4 col, uniform float2 screen, out float4 o_pos : POSITION, out float2 o_uv : TEXCOORD0, out float4 o_col : COLOR0) {
    o_uv = uv;
    o_col = col;
    o_pos = float4(pos.x / screen.x * 2.0 - 1.0, 1.0 - pos.y / screen.y * 2.0, 0.0, 1.0);
})";
inline const char* kHudFs = R"(
half4 main(float2 uv : TEXCOORD0, half4 col : COLOR0, uniform sampler2D tex, uniform float alpha_only) : COLOR {
    half4 t = tex2D(tex, uv);
    half4 m = alpha_only > 0.5 ? half4(1.0, 1.0, 1.0, t.a) : t;
    return col * (uv.x < -0.5 ? half4(1.0, 1.0, 1.0, 1.0) : m);
})";

}  // namespace obf
