// The engine's renderer (upstream/engine/render.cpp) for the Vita, behind the same render.h. What differs:
//  - ground colour tiles: one DXT texture per tile instead of a texture array (vitaGL has none), so the ground is cut
//    into sections that each use one tile, with three levels of detail and skirts hiding the cracks between them;
//  - small Cg programs instead of one large GLSL one (shaders_vita.h), fog and light per vertex;
//  - textures stay compressed (texture_vita.h); meshes use 16-bit indices where they fit;
//  - objects outside the view or fully in fog are skipped, the rest drawn sorted by program and texture.
// Not here: the collision wireframe (a desktop debugging view). Animation and weapon code is upstream's, unchanged.
#include "render.h"

#include <psp2/io/stat.h>
#include <vitaGL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>

#include "anim.h"
#include "dds.h"
#include "fog.h"
#include "ground_light.h"
#include "mat.h"
#include "render_vita.h"
#include "shaders_vita.h"
#include "anim_states.h"
#include "skinning_vita.h"
#include "sm.h"
#include "texture_vita.h"
#include "tm.h"
#include "water.h"
#include "workers_vita.h"

namespace obf {

RenderStats g_render_stats;
ViewRange g_view;
void set_loading_hook(void (*hook)()) { g_loading = hook; }

static std::string g_shader_cache;
void set_shader_cache(const char* folder) {
    g_shader_cache = folder;
    sceIoMkdir(folder, 0777);
}

namespace {

// Attribute slots, the same in every program and mesh. Skinned: an influence and its normal per bone from A_BONE on.
enum : GLuint { A_POS = 0, A_NRM = 1, A_UV = 2, A_CORNER = 3, A_BONE = 4 };

GLuint compile(GLenum type, const char* defines, const char* src) {
    GLuint s = glCreateShader(type);
    const char* parts[2] = {defines, src};
    glShaderSource(s, 2, parts, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("shader [") + defines + "]: " + log + src);
    }
    return s;
}

struct Program {
    GLuint id = 0;
    GLint vp = -1, cam = -1, right = -1, model = -1, tile = -1, tint = -1, alpha_only = -1, screen = -1, bones = -1;
    GLint ambient = -1, diffuse = -1, shade = -1, fade = -1, uv_shift = -1;
    unsigned view = 0;  // the view its per-view uniforms were last set for
    GLint loc(const char* name) const { return glGetUniformLocation(id, name); }
};

Program make_program(const char* defines, const char* vs, const char* fs, const std::vector<std::pair<GLuint, const char*>>& attributes) {
    if (g_loading) g_loading();
    Program p;
    p.id = glCreateProgram();
    // Compiled programs are kept on the memory card, named by a hash of everything that goes into them.
    uint64_t hash = 1469598103934665603ull;
    for (const char* s : {"1", defines, vs, fs})
        for (; *s; ++s) hash = (hash ^ static_cast<uint8_t>(*s)) * 1099511628211ull;
    char file[256] = "";
    if (!g_shader_cache.empty()) std::snprintf(file, sizeof file, "%s/%08x%08x.bin", g_shader_cache.c_str(), static_cast<unsigned>(hash >> 32), static_cast<unsigned>(hash));
    auto sum = [](const std::vector<uint8_t>& d) {
        uint32_t h = 2166136261u;
        for (size_t i = 12; i < d.size(); ++i) h = (h ^ d[i]) * 16777619u;
        return h;
    };
    std::vector<uint8_t> bin;  // sizes of the two shaders, checksum, the two shaders
    uint32_t head[3] = {};
    if (FILE* in = *file ? std::fopen(file, "rb") : nullptr) {
        std::fseek(in, 0, SEEK_END);
        long n = std::ftell(in);
        std::fseek(in, 0, SEEK_SET);
        bin.resize(n > 12 && n < (1 << 20) ? static_cast<size_t>(n) : 0);
        if (bin.size() && std::fread(bin.data(), 1, bin.size(), in) == bin.size()) std::memcpy(head, bin.data(), 12);
        std::fclose(in);
    }
    const bool cached = !bin.empty() && 12ull + head[0] + head[1] == bin.size() && head[2] == sum(bin);
    GLuint sh[2];
    if (cached) {
        sh[0] = glCreateShader(GL_CG_VERTEX_SHADER_EXT), sh[1] = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
        glShaderBinary(1, &sh[0], 0, &bin[12], static_cast<GLsizei>(head[0]));
        glShaderBinary(1, &sh[1], 0, &bin[12 + head[0]], static_cast<GLsizei>(head[1]));
        ++g_render_stats.shaders_cached;
    } else {
        sh[0] = compile(GL_CG_VERTEX_SHADER_EXT, defines, vs), sh[1] = compile(GL_CG_FRAGMENT_SHADER_EXT, defines, fs);
        ++g_render_stats.shaders_compiled;
        if (*file) {
            std::vector<uint8_t> buf(512 * 1024);
            GLsizei n[2] = {};
            vglGetShaderBinary(sh[0], 256 * 1024, &n[0], &buf[12]);
            vglGetShaderBinary(sh[1], 256 * 1024, &n[1], &buf[12 + static_cast<size_t>(n[0])]);
            buf.resize(12 + static_cast<size_t>(n[0] + n[1]));
            head[0] = static_cast<uint32_t>(n[0]), head[1] = static_cast<uint32_t>(n[1]), head[2] = sum(buf);
            std::memcpy(buf.data(), head, 12);
            if (FILE* out = std::fopen(file, "wb")) std::fwrite(buf.data(), 1, buf.size(), out), std::fclose(out);
        }
    }
    for (GLuint s : sh) glAttachShader(p.id, s);
    for (auto& [slot, name] : attributes) glBindAttribLocation(p.id, slot, name);
    glLinkProgram(p.id);
    GLint ok = 0;
    glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) throw std::runtime_error(std::string("program [") + defines + "] did not link");
    p.vp = p.loc("vp"), p.cam = p.loc("cam_pos"), p.right = p.loc("cam_right"), p.model = p.loc("model");
    p.tile = p.loc("tile"), p.tint = p.loc("tint"), p.alpha_only = p.loc("alpha_only"), p.screen = p.loc("screen"), p.bones = p.loc("bones");
    p.ambient = p.loc("ambient"), p.diffuse = p.loc("diffuse"), p.shade = p.loc("shade"), p.fade = p.loc("fade"), p.uv_shift = p.loc("uv_shift");
    glUseProgram(p.id);
    glUniform1i(p.loc("tex"), 0);
    glUniform1i(p.loc("lmap"), 1);
    glUniform1i(p.loc("detail"), 1);
    return p;
}

std::string text(const Vfs& vfs, const std::string& path) {
    auto b = vfs.read(path);
    return std::string(b.begin(), b.end());
}

// Textures by VFS path without extension; .dds first, then .tga. Missing or broken -> white.
class Textures {
public:
    Textures(const Vfs& vfs, std::vector<std::string> alt_paths) : vfs_(vfs), alt_(std::move(alt_paths)) {
        white_ = upload_image(Image{1, 1, {255, 255, 255, 255}});
    }
    Tex get(const std::string& name) {
        std::string key = Vfs::key(name);
        if (key.empty() || key.back() == '/') return white_;  // effect particles without a texture; a material that names none
        auto it = cache_.find(key);
        if (it != cache_.end()) return it->second;
        Tex t = white_;
        // shortcut: alternativePath is tried as "<alt>/<file name>" before the given path; unverified.
        std::vector<std::string> candidates;
        auto slash = key.rfind('/');
        for (auto& a : alt_) candidates.push_back(Vfs::key(a) + "/" + key.substr(slash == std::string::npos ? 0 : slash + 1));
        candidates.push_back(key);
        while (glGetError() != GL_NO_ERROR) {}
        for (auto& c : candidates) {
            try {
                if (vfs_.has(c + ".dds")) t = upload_dds(vfs_.read(c + ".dds"), true);  // without steps between its levels
                else if (vfs_.has(c + ".tga")) t = upload_image(tga(c + ".tga"));
                else continue;
                if (const GLenum e = glGetError(); e != GL_NO_ERROR) {  // [VMEM-bound or RAM-bound] no room for it: it would be drawn black
                    if (++refused <= 12) std::printf("texture %s: refused by the graphics library (error 0x%x), %u KiB + %u KiB of graphics memory free\n", c.c_str(), static_cast<unsigned>(e),
                                                     static_cast<unsigned>(vglMemFree(VGL_MEM_VRAM) >> 10), static_cast<unsigned>(vglMemFree(VGL_MEM_RAM) >> 10));
                }
            } catch (const std::exception& e) {
                std::fprintf(stderr, "texture %s: %s\n", c.c_str(), e.what());
                ++failed;
            }
            break;
        }
        if (t.id == white_.id) ++missing, std::fprintf(stderr, "texture %s: not found (drawn white)\n", key.c_str());
        return cache_[key] = t;
    }
    int missing = 0, failed = 0, refused = 0;
    void clear() {
        for (auto& [name, t] : cache_)
            if (t.id != white_.id) glDeleteTextures(1, &t.id);
        glDeleteTextures(1, &white_.id), cache_.clear();
    }

private:
    // An 8-bit object lightmap is indices into its level's palette.pal; the file's own colour map is a plain grey ramp
    // the original ignores (measured in the original by RefractorForge, docs/references.md).
    Image tga(const std::string& path) const {
        const size_t slash = path.rfind('/');
        const std::string pal = path.substr(0, slash + 1) + "palette.pal";
        if (path.find("/objectlightmaps/") == std::string::npos || !vfs_.has(pal)) return tga_decode(vfs_.read(path));
        const std::vector<uint8_t> colours = vfs_.read(pal);
        return tga_decode(vfs_.read(path), &colours);
    }
    const Vfs& vfs_;
    std::vector<std::string> alt_;
    std::map<std::string, Tex> cache_;
    Tex white_;
};

struct GpuMesh {
    GLuint vao = 0, vbo = 0;
    GLenum index_type = GL_UNSIGNED_INT;
    float centre[3] = {}, radius = 0;  // bounding sphere, model space
    struct Part {
        Tex tex;
        GLsizei count;
        size_t offset;  // bytes into the index buffer
        bool blend = false, additive = false;  // .rs transparent; blendDest one (effect meshes only)
        size_t step = 0;                       // leaves: bytes from one view's copy to the next (tm_view)
        bool cut = false;                      // holes: an alpha test (.rs alphaTestRef; leaves)
        bool lit = true;                       // .rs lighting
        float diffuse[3] = {1, 1, 1};          // .rs materialDiffuse
        bool lm_uv = true;                     // has lightmap coordinates: the game's far levels have them all 0
    };
    std::vector<Part> parts;  // offsets are written for 32-bit indices; upload_buffers halves them for 16-bit ones
    std::vector<std::vector<Part>> far;  // the levels after the first, for distance; an empty one is not drawn
    const std::vector<Part>& level(size_t l) const { return l == 0 || far.empty() ? parts : far[std::min(l, far.size()) - 1]; }
};

// One VBO (10 floats: pos, normal, uv, sprite corner) and one index buffer per mesh file.
void upload_buffers(GpuMesh& g, const std::vector<float>& verts, const std::vector<uint32_t>& idx, GLenum usage = GL_STATIC_DRAW) {
    if (verts.empty() || idx.empty()) return;  // vao stays 0: not drawn
    if (g_loading) g_loading();
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, pad = 0;
    for (size_t v = 0; v + 9 < verts.size(); v += 10) {
        for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], verts[v + k]), hi[k] = std::max(hi[k], verts[v + k]);
        pad = std::max({pad, std::fabs(verts[v + 8]), std::fabs(verts[v + 9])});  // sprites reach this far off their centre
    }
    for (size_t k = 0; k < 3; ++k) g.centre[k] = (lo[k] + hi[k]) / 2, g.radius += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    g.radius = std::sqrt(g.radius) + pad * 1.5f;
    GLuint ebo;
    glGenVertexArrays(1, &g.vao);
    glBindVertexArray(g.vao);
    glGenBuffers(1, &g.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * 4), verts.data(), usage);
    glGenBuffers(1, &ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    if (verts.size() / 10 <= 65535) {
        std::vector<uint16_t> small(idx.begin(), idx.end());
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(small.size() * 2), small.data(), GL_STATIC_DRAW);
        g.index_type = GL_UNSIGNED_SHORT;
        for (auto& p : g.parts) p.offset /= 2, p.step /= 2;
        for (auto& l : g.far)
            for (auto& p : l) p.offset /= 2;
        g_render_stats.mesh_bytes += small.size() * 2;
    } else {
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 4), idx.data(), GL_STATIC_DRAW);
        g_render_stats.mesh_bytes += idx.size() * 4;
    }
    g_render_stats.mesh_bytes += verts.size() * 4;
    glVertexAttribPointer(A_POS, 3, GL_FLOAT, GL_FALSE, 40, nullptr);
    glVertexAttribPointer(A_NRM, 3, GL_FLOAT, GL_FALSE, 40, reinterpret_cast<void*>(12));
    glVertexAttribPointer(A_UV, 2, GL_FLOAT, GL_FALSE, 40, reinterpret_cast<void*>(24));
    glVertexAttribPointer(A_CORNER, 2, GL_FLOAT, GL_FALSE, 40, reinterpret_cast<void*>(32));
    for (GLuint a = 0; a < 4; ++a) glEnableVertexAttribArray(a);
    glBindVertexArray(0);
}

// The first `levels` levels of a .sm. Textures come from the .rs next to it.
std::unique_ptr<GpuMesh> upload_sm(const SmMesh& m, const std::string& path, const Vfs& vfs, Textures& tex,
                                   std::vector<float>* keep_vertices = nullptr, std::vector<uint32_t>* keep_indices = nullptr, size_t levels = 1) {
    auto g = std::make_unique<GpuMesh>();
    if (m.lods.empty()) return g;
    std::string rs_path = path.substr(0, path.size() - 3) + ".rs";
    auto shaders = vfs.has(rs_path) ? rs_parse(text(vfs, rs_path)) : decltype(rs_parse("")){};
    std::vector<float> verts;
    std::vector<uint32_t> idx;
    for (size_t l = 0; l < std::min(levels, m.lods.size()); ++l) {
        if (l) g->far.emplace_back();
    for (auto& mat : m.lods[l]) {
        uint32_t base = static_cast<uint32_t>(verts.size() / 10);
        size_t fl = mat.stride / 4;
        bool lm_uv = false;  // seen on the Vita (2026-12-21): far houses black, from sampling texel 0,0 of their lightmap
        for (size_t v = 0; v < mat.vertex_count() && fl >= 10 && !lm_uv; ++v) lm_uv = mat.vertices[v * fl + 8] != 0 || mat.vertices[v * fl + 9] != 0;
        for (size_t v = 0; v < mat.vertex_count(); ++v) {
            verts.insert(verts.end(), mat.vertices.data() + v * fl, mat.vertices.data() + v * fl + 8);
            if (fl >= 10) verts.insert(verts.end(), mat.vertices.data() + v * fl + 8, mat.vertices.data() + v * fl + 10);
            else verts.insert(verts.end(), {0.f, 0.f});
        }
        size_t first = idx.size();
        for (uint32_t i : sm_triangles(mat)) idx.push_back(base + i);
        auto s = shaders.find(lower(mat.name));
        Tex t = s != shaders.end() && s->second.count("texture") ? tex.get(s->second.at("texture")) : tex.get("");
        bool blend = s != shaders.end() && s->second.count("transparent") && lower(s->second.at("transparent")) == "true";
        bool add = blend && s->second.count("blenddest") && lower(s->second.at("blenddest")) == "one";
        GpuMesh::Part part{t, static_cast<GLsizei>(idx.size() - first), first * 4, blend, add};
        // Alpha makes holes only where the game asks for it; elsewhere it is the shine of the paint.
        auto value = [&](const char* k) { return s != shaders.end() && s->second.count(k) ? lower(s->second.at(k)) : std::string(); };
        part.cut = t.cutout && !blend && std::atof(value("alphatestref").c_str()) > 0;
        part.lit = value("lighting") != "false";
        if (const std::string c = value("materialdiffuse"); !c.empty()) std::sscanf(c.c_str(), "%f %f %f", &part.diffuse[0], &part.diffuse[1], &part.diffuse[2]);
        part.lm_uv = lm_uv;
        (l ? g->far.back() : g->parts).push_back(part);
    }
    }
    upload_buffers(*g, verts, idx, GL_STATIC_DRAW);
    if (keep_vertices) *keep_vertices = std::move(verts);
    if (keep_indices) *keep_indices = idx;
    return g;
}

// A skinned mesh instance: its own vertex buffer, re-skinned every frame on the CPU.
// What every soldier with the same mesh, skin and skeleton files shares.
struct SkinShape {
    std::vector<float> base;  // 10 floats per vertex
    std::vector<uint32_t> idx, weld;  // weld: per vertex, the first at the same rest position (seams shade smoothly)
    std::vector<int> map, to_ske;
    float normal_sign = 1;    // posed face normals point the stored normals' way
    std::shared_ptr<GpuMesh> gpu;
    GpuSkin skin;             // influences 0: each soldier is bent on the CPU and has its own buffers
};

struct Animated {
    size_t item;
    std::shared_ptr<GpuMesh> gpu;
    std::shared_ptr<SkinShape> shape;
    std::vector<float> rows;  // this frame's bones for the shader
    std::shared_ptr<Skeleton> skeleton;
    std::shared_ptr<Skin> skin;
    std::vector<std::shared_ptr<Animation>> anims;
    float speed = 1, phase = 0;
    bool biped = false;
    const SoldierAnim* who = nullptr;  // the soldier it belongs to, this frame
    bool first = false;                // first person
    std::vector<std::shared_ptr<Animation>> anims0;  // as loaded from the item's states
    std::vector<Mat4> bones;  // last pose (model space)
    FastSkin fast;
    GLuint posed_vbo = 0;       // SkinVertex per vertex, rewritten when posed; uvs stay in the mesh's own buffer
    std::vector<Mat4> local;    // scratch
    std::vector<PoseLayer> layers;
    bool deform = false;        // in view: pose the points too, not only the bones
    int right_hand = -2;  // bone index; -1 none, -2 not looked for yet
    std::vector<Animated*> mates;  // this frame: the same soldier's other shapes on the same skeleton, which take its bones
    unsigned posed_in = 0;         // the frame it was last posed in (or kept its pose in)
    bool rest = false;             // this frame: keeps the last frame's pose (see the posing stage)
};

// Tree mesh: all three groups share one buffer; group 3 sprites carry corner offsets.
std::unique_ptr<GpuMesh> upload_tm(const TmMesh& m, Textures& tex) {
    auto g = std::make_unique<GpuMesh>();
    std::vector<uint32_t> idx(m.indices.begin(), m.indices.end());
    for (int gi = 0; gi < 3; ++gi)
        for (auto& p : m.groups[gi]) {
            const size_t all = static_cast<size_t>(p.count) * kTmIndicesPer[gi], count = static_cast<size_t>(p.count) * 3;
            if (p.first + all > idx.size()) throw std::runtime_error("TM: part outside index buffer");
            g->parts.push_back({tex.get(p.texture), static_cast<GLsizei>(count), static_cast<size_t>(p.first) * 4, false, false, all > count ? count * 4 : 0});
            g->parts.back().cut = g->parts.back().tex.cutout;
        }
    upload_buffers(*g, m.vertices, idx);
    return g;
}

Mat4 rigid_inverse(const Mat4& m) {  // rotation and translation only
    Mat4 r = Mat4::identity();
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) r.m[a * 4 + b] = m.m[b * 4 + a];
    for (int a = 0; a < 3; ++a) r.m[12 + a] = -(r.m[a] * m.m[12] + r.m[4 + a] * m.m[13] + r.m[8 + a] * m.m[14]);
    return r;
}

// The ground: sections of at most 32 x 32 cells, each inside one colour tile.
struct Terrain {
    struct Section {
        GLuint vao, vbo;
        float c[3], r;
        int tile;
    };
    std::vector<Section> sections;
    GLuint ib[3] = {};  // every 1st, 2nd, 4th grid line, with skirts
    GLsizei count[3] = {};
    std::vector<Tex> tiles;  // [a * ntiles + b], a along x, b along z
    int ntiles = 0;
    float tile_size = 0, cell = 0;
    Tex detail;
    float detail_scale = 0;
};

struct Frustum {
    float p[6][4];
    explicit Frustum(const Mat4& m) {
        for (int i = 0; i < 6; ++i) {  // rows of the view-projection: w + x, w - x, w + y, ...
            float s = i & 1 ? -1.0f : 1.0f, l = 0;
            for (int k = 0; k < 4; ++k) p[i][k] = m.m[k * 4 + 3] + s * m.m[k * 4 + i / 2];
            for (int k = 0; k < 3; ++k) l += p[i][k] * p[i][k];
            l = std::sqrt(l);
            for (float& v : p[i]) v /= l;
        }
    }
    bool sees(const float* c, float r) const {
        for (auto& q : p)
            if (q[0] * c[0] + q[1] * c[1] + q[2] * c[2] + q[3] < -r) return false;
        return true;
    }
};

bool is_tree(const std::string& mesh) { return mesh.size() > 3 && mesh.compare(mesh.size() - 3, 3, ".tm") == 0; }

enum { kCutout = 1, kLightmap = 2, kTree = 4, kSkinned = 8, kSkin1 = 16, kSkin2 = 32, kSkin4 = 64, kBlend = 128, kFade = 256, kScroll = 512 };  // mesh program variants

}  // namespace

struct Renderer::Impl {
    std::unique_ptr<Textures> textures;
    Terrain ground;
    Water sea;
    Tex sea_tex[3];  // the two layers, the normal map
    std::vector<GLuint> sea_cells;  // a vertex array per cell of the world, 0: all land
    GLuint sea_ring = 0;            // a square one step wide, drawn stretched
    int sea_side = 0;               // cells per side
    GLuint tracer_vao = 0, tracer_vbo = 0, hud_vao = 0, hud_vbo = 0, fx_vao = 0, fx_vbo = 0;
    std::map<int, Program> mesh_prog;
    bool scroll_ok = true;  // the kScroll variants (moving tracks) were made; without them tracks stand still
    Program ground_prog, ground_detail_prog, sky_prog, water_prog, line_prog, fx_mesh_prog, sprite_prog, hud_prog;
    unsigned view_id = 0;  // counts camera changes (world, then first-person arms)
    Mat4 cur_vp;
    Camera cur_cam;
    std::vector<char> tree_item;   // by scene item
    std::vector<GLuint> item_lm;   // by scene item: its lightmap, or 0
    std::string hud_font;
    Tex hud_tex, minimap_tex;
    std::map<std::string, Tex> menu_fonts;  // minimap: the colour tiles shrunk to one texture, water tinted: row = z, column = x
    float ws = 0, fogc[3] = {};
    std::string sky_rot;
    std::unique_ptr<GpuMesh> sky;
    std::map<std::string, std::unique_ptr<GpuMesh>> meshes;
    std::vector<const GpuMesh*> item_mesh;
    std::vector<Animated> animated;
    std::map<std::pair<const Animation*, const Skeleton*>, BonePairs> pairs;  // both live as long as the renderer
    Workers workers;
    std::vector<int> anim_of_item;  // scene item -> animated index, or -1
    AnimStates states;
    std::unordered_map<size_t, SoldierAnim> playing;  // by a soldier's first item
    std::map<std::string, std::shared_ptr<Animation>> anims;
    std::map<std::string, std::shared_ptr<Skeleton>> skeletons;  // by path
    // This frame's held-weapon parts, by scene item. Flat: as a std::map it was filled anew in every frame, a memory
    // block for every part of every soldier's weapon, and asked once for every item of the scene.
    struct Held {
        std::vector<int> slot;
        std::vector<std::pair<size_t, Mat4>> parts;
        void clear() {
            for (const auto& p : parts) slot[p.first] = -1;
            parts.clear();
        }
        Mat4& operator[](size_t i) {
            if (slot.size() <= i) slot.resize(i + 1, -1);
            if (slot[i] < 0) slot[i] = static_cast<int>(parts.size()), parts.push_back({i, Mat4::identity()});
            return parts[static_cast<size_t>(slot[i])].second;
        }
        const std::pair<size_t, Mat4>* find(size_t i) const { return i < slot.size() && slot[i] >= 0 ? &parts[static_cast<size_t>(slot[i])] : nullptr; }
        const std::pair<size_t, Mat4>* end() const { return nullptr; }
    } held;
    std::vector<const Skeleton*> held_ske;  // by scene item: a held part's weapon skeleton, once looked up
    std::vector<float> sprite_points;       // scratch: 6 corners of 9 numbers a sprite
    std::vector<GLuint> sprite_ids;
    std::unordered_map<const std::string*, GLuint> sprite_tex;  // an effect's picture by its name's own place (the templates stay)
    std::vector<int> held_bone;   // by scene item: the weapon bone it sits on, -1 not looked up yet
    size_t preload(const std::vector<std::string>& weapons, const std::vector<std::string>& pictures, const std::vector<std::string>& shapes);
    const Vfs& vfs;

    void use(Program& p) {
        glUseProgram(p.id);
        if (p.view == view_id) return;
        p.view = view_id;
        glUniformMatrix4fv(p.vp, 1, GL_FALSE, cur_vp.m);
        glUniform3f(p.cam, cur_cam.x, cur_cam.y, cur_cam.z);
        glUniform3f(p.right, std::cos(cur_cam.yaw), 0.0f, -std::sin(cur_cam.yaw));
    }
    void set_view(const Mat4& vp, const Camera& cam) { cur_vp = vp, cur_cam = cam, ++view_id; }
    void build_ground(const Heightmap& hm, const TerrainInfo& info);
    void draw_ground(const Frustum& f);
    void build_sea(const Vfs& vfs, const Heightmap& hm, const TerrainInfo& info, const Con& con);
    void draw_sea(const Frustum& f, float seconds);
    struct Draw {
        int variant;
        GLuint tex, lm;
        const GpuMesh* mesh;
        const GpuMesh::Part* part;
        const std::vector<float>* bones;
        const Mat4* model;
        size_t offset;
        float shade[3], fade[2], far;
        const float* scroll = nullptr;  // DrawItem::uv_shift when not zero (kScroll)
    };
    // Trees in the distance: each tree file's flat picture (eight views side by side), all in one texture, drawn in one go.
    struct Board {
        float u, v, du, dv;  // the first view, in the texture
        float radius, half, middle;
    };
    std::map<std::string, Board> boards;
    std::vector<const Board*> item_board;  // by scene item
    struct Flat {
        float far;
        const Board* board;
        const Mat4* at;
        float view, alpha, shade;
    };
    std::vector<Flat> flats;
    std::vector<float> flat_verts;
    Program board_prog;
    Tex board_tex;
    GLuint board_vao = 0, board_vbo = 0;
    void load_boards(const std::vector<DrawItem>& scene);
    void draw_boards();
    std::vector<Draw> list;  // kept between frames for its memory
    float fog_end = 0, haze_from = 0, haze_to = 0, haze_set = 0;  // the level's own haze; how many times that the programs have
    void set_haze() {  // follows g_view.ease()
        const float by = g_view.now(g_view.haze);
        if (std::fabs(by - haze_set) < 0.002f) return;
        haze_set = by, fog_end = haze_to * by;
        auto put = [&](Program& p) { glUseProgram(p.id), glUniform2f(p.loc("fog"), haze_from * by, 1 / std::max((haze_to - haze_from) * by, 1.0f)); };
        for (Program* p : {&ground_prog, &ground_detail_prog, &sky_prog, &water_prog, &line_prog, &fx_mesh_prog, &board_prog}) put(*p);
        for (auto& [v, p] : mesh_prog) put(p);
    }
    std::vector<Draw> clear;           // transparent surfaces, drawn after all the solid ones
    // What one stretch of the scene's items adds to this frame's lists: the stretches are looked through on all cores
    // (5.5 of Kursk's 28 ms of drawing went on this, on one), then joined in the items' order.
    struct Seen {
        std::vector<Draw> list, clear;
        std::vector<Flat> flats;
        unsigned objects = 0;
    };
    std::vector<Seen> seen;            // kept between frames for its memory
    void take(Seen& o) {
        list.insert(list.end(), o.list.begin(), o.list.end()), clear.insert(clear.end(), o.clear.begin(), o.clear.end());
        flats.insert(flats.end(), o.flats.begin(), o.flats.end()), g_render_stats.objects += o.objects;
        o.list.clear(), o.clear.clear(), o.flats.clear(), o.objects = 0;
    }
    GroundLight sunlight;
    const Heightmap* land;
    float shadow_ambient[3] = {10 / 255.0f, 10 / 255.0f, 10 / 255.0f};  // Terrain.ShadowAmbient: added to the shade's brightness
    float light[2][6] = {};            // ambient and diffuse: for things, for soldiers
    struct Swap {  // by scene item: a change of detail or of view (inside, outside) under way
        unsigned seen = 0, told = 0;  // the last frames its detail and its view were chosen in
        int level = 0, old = 0;
        float turn = 1, come = 1, gone = 0;
        bool here = true, left = false;
    };
    std::vector<Swap> swaps;
    unsigned frame_no = 1;
    std::vector<float> item_light;     // by scene item: 0 to 255, gliding from sun to shade; under 0: not seen yet
    float light_clock = -1;
    // How much of the sun reaches a thing at this place: the original looks at the ground under it, up to 15 m down.
    float light_at(float x, float y, float z) const {
        const float l = sunlight.at(x, z);
        if (l >= 255) return l;
        const int c = static_cast<int>(x / ground.cell), r = static_cast<int>(z / ground.cell);
        return r >= 0 && c >= 0 && r < land->n && c < land->n && y - land->height(r, c) > 15 ? 255 : l;
    }

    Impl(const Vfs& vfs, Con& con, const Heightmap& hm, const TerrainInfo& info, const std::vector<DrawItem>& scene, bool objects);
    std::shared_ptr<Animation> clip_anim(const AnimState::Clip& c) {
        if (c.baf.empty() || !vfs.has(c.baf)) return nullptr;
        auto& an = anims[c.baf];
        if (!an) an = std::make_shared<Animation>(baf_parse(vfs.read(c.baf)));
        return an;
    }
    // The same by the clip itself (the state table does not change): asked for every layer of every soldier in every
    // frame, where looking the file's name up twice was most of the 25 us a shape that choosing its layers took.
    std::unordered_map<const AnimState::Clip*, Animation*> clip_known;
    Animation* clip_fast(const AnimState::Clip& c) {
        const auto at = clip_known.find(&c);
        if (at != clip_known.end()) return at->second;
        return clip_known[&c] = clip_anim(c).get();
    }
    // A state's layers: the one fading out, if any, then the one it is in.
    void layers_of(const AnimPlay& p, bool first, const Skeleton* ske, std::vector<PoseLayer>& out) {
        auto put = [&](const AnimState* st, float phase, float weight) {
            if (!st) return;
            Animation* const an = clip_fast(st->of(first));
            if (!an) return;
            auto found = pairs.try_emplace({an, ske});
            if (found.second) found.first->second = bone_pairs(*ske, *an);
            out.push_back({an, &found.first->second, anim_frame(st->of(first), phase, an->frames), weight});
        };
        if (p.old) put(p.old, p.old_phase, 1);
        put(p.state, p.phase, p.old ? p.weight : 1);
    }
    void draw(const std::vector<DrawItem>& scene, const Camera& cam, int W, int H, float seconds, bool show_collision,
              const std::vector<float>& projectiles, const std::vector<SoldierView>& soldiers, const std::vector<Sprite>& sprites,
              const std::vector<MeshParticle>& fx_meshes);
    void draw_sprites(const std::vector<Sprite>& sprites, const Camera& cam);
    void draw_meshes(const std::vector<MeshParticle>& ms);
    std::unique_ptr<Effects> fx1p;  // the first-person muzzle flash, at the 1p weapon (drawn with the arms)
    float fx1p_shot = -1, fx1p_clock = -1;
};

// The pictures are DXT5 of 1024 x 128, 512 x 64 or (one) 256 x 32 with all their levels: their blocks are copied as they are.
void Renderer::Impl::load_boards(const std::vector<DrawItem>& scene) {
    struct Picture {
        std::vector<uint8_t> file;
        DdsView dds;
        int x = 0, y = 0;
    };
    std::map<std::string, Picture> found;
    for (const DrawItem& item : scene) {
        if (item.billboard <= 0 || !is_tree(item.mesh) || found.count(item.mesh)) continue;
        const size_t slash = item.mesh.rfind('/') + 1;
        const std::string name = "billboards/" + item.mesh.substr(slash, item.mesh.size() - slash - 3) + ".dds";
        for (const std::string& path : {item.mesh.substr(0, slash) + name, "treemesh/" + name})
            if (vfs.has(path)) try {
                    Picture p;
                    p.file = vfs.read(path), p.dds = dds_view(p.file);
                    if (p.dds.fmt != 5 || p.dds.w != 8 * p.dds.h || p.dds.w > 1024 || p.dds.w < 256 || p.dds.w & (p.dds.w - 1)) throw std::runtime_error("not a billboard");
                    Picture& kept = found[item.mesh] = std::move(p);
                    kept.dds = dds_view(kept.file);  // points into the file
                    break;
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "billboard %s: %s\n", path.c_str(), e.what());
                }
    }
    if (found.empty()) return;
    int y = 0, half = 0, levels = 5;
    for (auto& [mesh, p] : found)
        if (p.dds.w == 1024) p.y = y, y += 128;
    for (auto& [mesh, p] : found)
        if (p.dds.w < 1024) p.x = half % 2 * 512, p.y = y + half / 2 * 64, ++half;
    y += (half + 1) / 2 * 64;
    for (auto& [mesh, p] : found) {
        levels = std::min(levels, p.dds.levels);
        while (levels > 1 && p.dds.h >> (levels - 1) < 4) --levels;
    }
    int h = 64;
    while (h < y) h *= 2;
    board_tex = new_texture();
    for (int l = 0; l < levels; ++l) {
        const size_t row = static_cast<size_t>(1024 >> l) / 4 * 16;
        std::vector<uint8_t> all(row * static_cast<size_t>(h >> l) / 4);
        for (auto& [mesh, p] : found) {
            const size_t n = static_cast<size_t>(p.dds.w >> l) / 4 * 16, at = static_cast<size_t>(p.x >> l) / 4 * 16;
            for (size_t r = 0; r < static_cast<size_t>(p.dds.h >> l) / 4; ++r)
                std::memcpy(&all[(static_cast<size_t>(p.y >> l) / 4 + r) * row + at], p.dds.data + p.dds.level_offset(l) + r * n, n);
        }
        put_level(l, 5, 1024 >> l, h >> l, all.data(), all.size());
    }
    sampling(levels > 1, false, true);
    for (auto& [mesh, p] : found) {
        const TmMesh m = tm_parse(vfs.read(mesh));
        Board b;
        b.u = static_cast<float>(p.x) / 1024, b.v = static_cast<float>(p.y) / static_cast<float>(h);
        b.du = static_cast<float>(p.dds.w) / 8192, b.dv = static_cast<float>(p.dds.h) / static_cast<float>(h);
        b.radius = std::max({std::fabs(m.box[0]), std::fabs(m.box[3]), std::fabs(m.box[2]), std::fabs(m.box[5])});
        b.half = (m.box[4] - m.box[1]) / 2, b.middle = (m.box[4] + m.box[1]) / 2;
        boards[mesh] = b;
    }
    size_t trees = 0;
    for (const DrawItem& item : scene) trees += boards.count(item.mesh);
    trees = std::min<size_t>(trees, 16000);
    std::vector<uint16_t> idx;
    for (size_t i = 0; i < trees; ++i)
        for (size_t c : {0, 1, 2, 2, 1, 3}) idx.push_back(static_cast<uint16_t>(i * 4 + c));
    GLuint ebo;
    glGenVertexArrays(1, &board_vao), glBindVertexArray(board_vao);
    glGenBuffers(1, &board_vbo), glBindBuffer(GL_ARRAY_BUFFER, board_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 40, nullptr);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 40, reinterpret_cast<void*>(12));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 40, reinterpret_cast<void*>(28));
    for (GLuint a = 0; a < 3; ++a) glEnableVertexAttribArray(a);
    glGenBuffers(1, &ebo), glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    std::printf("tree pictures: %zu in a texture of 1024 x %d, %d levels, for %zu trees\n", found.size(), h, levels, trees);
}

// Upright quads facing the camera, farthest first, each the two nearest of the tree's eight pictures mixed by the angle
// (shaders/tree/billboard.pso).
void Renderer::Impl::draw_boards() {
    if (flats.empty()) return;
    std::sort(flats.begin(), flats.end(), [](const Flat& a, const Flat& b) { return a.far > b.far; });
    if (flats.size() > 16000) flats.resize(16000);
    flat_verts.clear();
    for (const Flat& f : flats) {
        const Board& b = *f.board;
        const Mat4& m = *f.at;
        const float sy = std::sqrt(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]), sx = std::sqrt(m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2]);
        float dx = cur_cam.x - m.m[12], dz = cur_cam.z - m.m[14];
        const float l = std::max(std::sqrt(dx * dx + dz * dz), 1e-3f), r = b.radius * sx;
        dx *= r / l, dz *= r / l;
        const float at = f.view + kTmViews - 0.5f;
        const int k = static_cast<int>(at);
        const float u0 = b.u + b.du * static_cast<float>(k % kTmViews), u1 = b.u + b.du * static_cast<float>((k + 1) % kTmViews), mix = at - static_cast<float>(k);
        for (int c = 0; c < 4; ++c) {
            const float side = c & 1 ? 1.0f : -1.0f, u = c & 1 ? b.du : 0.0f, v = c & 2 ? b.v : b.v + b.dv;
            flat_verts.insert(flat_verts.end(), {m.m[12] - dz * side, m.m[13] + (b.middle + (c & 2 ? b.half : -b.half)) * sy, m.m[14] + dx * side, u0 + u, v, u1 + u, v, mix, f.alpha, f.shade});
        }
    }
    use(board_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, board_tex.id);
    glBindVertexArray(board_vao);
    glBindBuffer(GL_ARRAY_BUFFER, board_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(flat_verts.size() * 4), flat_verts.data(), GL_STREAM_DRAW);
    glEnable(GL_BLEND), glDepthMask(GL_FALSE);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(flats.size() * 6), GL_UNSIGNED_SHORT, nullptr);
    glDepthMask(GL_TRUE), glDisable(GL_BLEND);
    ++g_render_stats.draws, g_render_stats.triangles += static_cast<unsigned>(flats.size()) * 2;
    flats.clear();
}

void Renderer::Impl::draw_meshes(const std::vector<MeshParticle>& ms) {
    if (ms.empty()) return;
    use(fx_mesh_prog);
    for (const MeshParticle& mp : ms) {
        auto& g = meshes[*mp.mesh];
        if (!g) {
            try {
                g = upload_sm(sm_parse(vfs.read(*mp.mesh)), *mp.mesh, vfs, *textures);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "mesh %s: %s\n", mp.mesh->c_str(), e.what());
                g = std::make_unique<GpuMesh>();
            }
        }
        if (!g->vao) continue;
        glUniformMatrix4fv(fx_mesh_prog.model, 1, GL_FALSE, mp.world.m);
        glUniform4f(fx_mesh_prog.tint, mp.rgba[0], mp.rgba[1], mp.rgba[2], mp.rgba[3]);
        glBindVertexArray(g->vao);
        for (auto& p : g->parts) {
            if (p.blend) glEnable(GL_BLEND), glDepthMask(GL_FALSE), glBlendFunc(GL_SRC_ALPHA, p.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            glBindTexture(GL_TEXTURE_2D, p.tex.id);
            glDrawElements(GL_TRIANGLES, p.count, g->index_type, reinterpret_cast<void*>(p.offset));
            if (p.blend) glDisable(GL_BLEND), glDepthMask(GL_TRUE), glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
    }
}

// Effect particles: camera-facing quads, farthest first, depth-tested without writing depth; BMOne adds, the rest
// blends by alpha. A texture of numAnimationFrames is read as a square grid of frames, row by row (unverified).
void Renderer::Impl::draw_sprites(const std::vector<Sprite>& sprites, const Camera& cam) {
    if (sprites.empty()) return;
    float cy = std::cos(cam.yaw), sy = std::sin(cam.yaw), cp = std::cos(cam.pitch), sp = std::sin(cam.pitch);
    float fwd[3] = {sy * cp, sp, cy * cp}, right[3] = {cy, 0, -sy};
    float up[3] = {fwd[1] * right[2] - fwd[2] * right[1], fwd[2] * right[0] - fwd[0] * right[2], fwd[0] * right[1] - fwd[1] * right[0]};
    std::vector<std::pair<float, const Sprite*>> order;
    order.reserve(sprites.size());
    for (const Sprite& s : sprites) {
        float d = (s.pos[0] - cam.x) * fwd[0] + (s.pos[1] - cam.y) * fwd[1] + (s.pos[2] - cam.z) * fwd[2];
        if (d > 0.1f) order.push_back({d, &s});
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    use(sprite_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(fx_vao);
    glBindBuffer(GL_ARRAY_BUFFER, fx_vbo);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    // All of them into one buffer, sent once; then a draw call for each run of one picture and blend mode. (Each run
    // was sent for itself, its picture looked up by name and its corners added a number at a time: 4.7 ms for 600.)
    sprite_points.resize(order.size() * 54);
    sprite_ids.resize(order.size());
    for (size_t i = 0; i < order.size(); ++i) {  // the pictures, here: one not seen yet is read and sent
        const Sprite& s = *order[i].second;
        const auto known = sprite_tex.find(s.texture);
        sprite_ids[i] = known != sprite_tex.end() ? known->second : (sprite_tex[s.texture] = textures->get(*s.texture).id);
    }
    // The corners, on all cores from 256 sprites up, 128 to a piece (1300 in a fight took 2.6 ms of the main thread's
    // 33.3 on the Vita, most of it here).
    auto corners = [&](size_t i) {
        const Sprite& s = *order[i].second;
        float* o = sprite_points.data() + i * 54;
        const int n = s.frames <= 1 ? 1 : std::max(1, static_cast<int>(std::lround(std::sqrt(static_cast<float>(s.frames)))));
        float nf = static_cast<float>(n), u0 = static_cast<float>(s.frame % n) / nf, v0 = static_cast<float>((s.frame / n) % n) / nf, du = 1.0f / nf;
        float h = s.size * 0.5f, w = h * (s.ratio > 0 ? s.ratio : 1.0f), ca = 1, sa = 0;
        if (s.rotation != 0) {
            const float a = s.rotation * 3.14159265f / 180;
            ca = std::cos(a), sa = std::sin(a);
        }
        float cx[4] = {-w, w, -w, w}, cyy[4] = {-h, -h, h, h}, uu[4] = {u0, u0 + du, u0, u0 + du}, vv[4] = {v0 + du, v0 + du, v0, v0};
        for (int c : {0, 1, 2, 2, 1, 3}) {
            float x = cx[c] * ca - cyy[c] * sa, y = cx[c] * sa + cyy[c] * ca;
            o[0] = s.pos[0] + right[0] * x + up[0] * y, o[1] = s.pos[1] + right[1] * x + up[1] * y, o[2] = s.pos[2] + right[2] * x + up[2] * y;
            o[3] = uu[c], o[4] = vv[c], o[5] = s.rgba[0], o[6] = s.rgba[1], o[7] = s.rgba[2], o[8] = s.rgba[3];
            o += 9;
        }
    };
    constexpr size_t kPiece = 128;
    if (order.size() >= 2 * kPiece)
        workers.run(static_cast<int>((order.size() + kPiece - 1) / kPiece), [&](int k) {
            for (size_t i = static_cast<size_t>(k) * kPiece, end = std::min(i + kPiece, order.size()); i < end; ++i) corners(i);
        });
    else
        for (size_t i = 0; i < order.size(); ++i) corners(i);
    if (order.empty()) return glDepthMask(GL_TRUE), glDisable(GL_BLEND);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sprite_points.size() * 4), sprite_points.data(), GL_STREAM_DRAW);
    for (size_t i = 0; i < order.size();) {
        const size_t from = i;
        const bool additive = order[i].second->additive;
        while (i < order.size() && sprite_ids[i] == sprite_ids[from] && order[i].second->additive == additive) ++i;
        glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, sprite_ids[from]);
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(from * 6), static_cast<GLsizei>((i - from) * 6));
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// The ground's vertices, one tile's section after another. Indices are shared by all sections.
void Renderer::Impl::build_ground(const Heightmap& hm, const TerrainInfo& info) {
    Terrain& g = ground;
    auto tile = [&](int a, int b) {
        char s[32];
        std::snprintf(s, sizeof s, "%02dx%02d.dds", a, b);
        return info.tex_base + s;
    };
    for (int a = 0; a < 64; ++a)  // some maps leave tiles out (open sea)
        for (int b = 0; b < 64; ++b)
            if (vfs.has(tile(a, b))) g.ntiles = std::max({g.ntiles, a + 1, b + 1});
    if (g.ntiles) g.ntiles = g.ntiles > 4 ? 8 : 4;  // every map's grid is one of the two: Baytown's last column is all sea, Kbely Airfield has a ninth to spare
    const int nt = std::max(g.ntiles, 1), n = hm.n;
    // shortcut: missing tiles are drawn neutral grey; what the original engine shows there is unverified.
    Image grey_img{4, 4, std::vector<uint8_t>(64, 110)};
    for (size_t k = 3; k < 64; k += 4) grey_img.rgba[k] = 255;
    g.tiles.assign(static_cast<size_t>(nt) * nt, upload_image(grey_img));
    const int mm_n = 512;  // minimap texels per side
    std::vector<uint8_t> mm(static_cast<size_t>(mm_n) * mm_n * 4, 110);
    for (int a = 0; a < g.ntiles; ++a)
        for (int b = 0; b < g.ntiles; ++b) {
            if (!vfs.has(tile(a, b))) continue;
            std::vector<uint8_t> file = vfs.read(tile(a, b));
            g.tiles[static_cast<size_t>(a * nt + b)] = upload_dds(file, true, true);
            // The tile's share of the minimap, nearest texel (u along x, v along z), from the smallest level that is
            // still fine enough.
            DdsView v = dds_view(file);
            int l = 0;
            while (l + 1 < v.levels && (v.w >> (l + 1)) >= mm_n / nt) ++l;
            Image img = dds_level(file, v, l);
            for (int i = a * mm_n / nt; i < (a + 1) * mm_n / nt; ++i)
                for (int j = b * mm_n / nt; j < (b + 1) * mm_n / nt; ++j) {
                    float fu = (static_cast<float>(i) + 0.5f) * static_cast<float>(nt) / mm_n - static_cast<float>(a);
                    float fv = (static_cast<float>(j) + 0.5f) * static_cast<float>(nt) / mm_n - static_cast<float>(b);
                    int px = std::clamp(static_cast<int>(fu * static_cast<float>(img.w)), 0, img.w - 1);
                    int py = std::clamp(static_cast<int>(fv * static_cast<float>(img.h)), 0, img.h - 1);
                    std::copy_n(&img.rgba[(static_cast<size_t>(py) * img.w + px) * 4], 4, &mm[(static_cast<size_t>(j) * mm_n + i) * 4]);
                }
        }
    const std::vector<uint8_t> shades = mm;  // before the water is drawn over it
    if (hm.n > 0 && info.world_size > 0)  // under water: tinted as the water plane is drawn
        for (int j = 0; j < mm_n; ++j)
            for (int i = 0; i < mm_n; ++i) {
                int row = std::min(hm.n - 1, j * hm.n / mm_n), col = std::min(hm.n - 1, i * hm.n / mm_n);
                if (hm.height(row, col) >= info.water_level) continue;
                uint8_t* c = &mm[(static_cast<size_t>(j) * mm_n + i) * 4];
                const float w[3] = {0.12f, 0.30f, 0.45f};
                for (int k = 0; k < 3; ++k) c[k] = static_cast<uint8_t>(static_cast<float>(c[k]) * 0.25f + w[k] * 255 * 0.75f);
            }
    for (size_t k = 3; k < mm.size(); k += 4) mm[k] = 255;
    minimap_tex = upload_image(Image{mm_n, mm_n, mm}, true);
    std::printf("colour tiles: %dx%d\n", g.ntiles, g.ntiles);
    if (const std::string bits = info.tex_base.substr(0, info.tex_base.rfind('/') + 1) + "lightmapshadowbits.lsb"; g.ntiles && vfs.has(bits)) try {
            sunlight.load(vfs.read(bits), info.world_size, std::clamp(static_cast<int>(info.world_size / 2), 256, 1024), [&](float x, float z) {
                const int i = std::min(static_cast<int>(x * mm_n), mm_n - 1), j = std::min(static_cast<int>(z * mm_n), mm_n - 1);
                if (!vfs.has(tile(i * nt / mm_n, j * nt / mm_n))) return -1.0f;
                const uint8_t* c = &shades[(static_cast<size_t>(j) * mm_n + static_cast<size_t>(i)) * 4];
                return static_cast<float>(c[0]) * 0.3f + static_cast<float>(c[1]) * 0.59f + static_cast<float>(c[2]) * 0.11f;
            });
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s: %s\n", bits.c_str(), e.what());
        }

    g.cell = info.world_size / static_cast<float>(n);
    g.tile_size = info.world_size / static_cast<float>(nt);
    int cells = 32;  // the largest power of two that divides a tile: no section crosses into a second one
    while (cells > 4 && (n % nt || (n / nt) % cells)) cells /= 2;
    if (n % nt || (n / nt) % cells) std::fprintf(stderr, "terrain: %d samples do not divide into %d tiles, seams may show\n", n, nt);
    const int w = cells + 1, rows = (n + cells - 1) / cells;
    std::vector<float> v;
    for (int sz = 0; sz < rows; ++sz)
        for (int sx = 0; sx < rows; ++sx) {
            v.clear();
            float lo = 1e9f, hi = -1e9f;
            auto put = [&](int i, int j, float drop) {  // past the last sample: folded onto it (no triangle area)
                int c = std::min(sx * cells + i, n - 1), r = std::min(sz * cells + j, n - 1);
                float h = hm.height(r, c);
                lo = std::min(lo, h - drop), hi = std::max(hi, h);
                v.insert(v.end(), {static_cast<float>(c) * g.cell, h - drop, static_cast<float>(r) * g.cell});
            };
            for (int j = 0; j < w; ++j)
                for (int i = 0; i < w; ++i) put(i, j, 0);
            const float drop = g.cell * 2;
            for (int k = 0; k < w; ++k) put(k, 0, drop);
            for (int k = 0; k < w; ++k) put(k, cells, drop);
            for (int k = 0; k < w; ++k) put(0, k, drop);
            for (int k = 0; k < w; ++k) put(cells, k, drop);
            Terrain::Section s{};
            float half = static_cast<float>(cells) * g.cell / 2;
            s.c[0] = static_cast<float>(sx * cells) * g.cell + half, s.c[1] = (lo + hi) / 2, s.c[2] = static_cast<float>(sz * cells) * g.cell + half;
            s.r = std::sqrt(half * half * 2 + (hi - lo) * (hi - lo) / 4);
            s.tile = std::min(static_cast<int>(s.c[0] / g.tile_size), nt - 1) * nt + std::min(static_cast<int>(s.c[2] / g.tile_size), nt - 1);
            glGenVertexArrays(1, &s.vao);
            glBindVertexArray(s.vao);
            glGenBuffers(1, &s.vbo);
            glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * 4), v.data(), GL_STATIC_DRAW);
            g_render_stats.mesh_bytes += v.size() * 4;
            glVertexAttribPointer(A_POS, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
            glEnableVertexAttribArray(A_POS);
            g.sections.push_back(s);
            if (g_loading && sx == 0) g_loading();
        }
    std::stable_sort(g.sections.begin(), g.sections.end(), [](const Terrain::Section& a, const Terrain::Section& b) { return a.tile < b.tile; });
    glBindVertexArray(0);
    glGenBuffers(3, g.ib);
    for (int l = 0; l < 3; ++l) {
        std::vector<uint16_t> ix;
        const int st = 1 << l;
        auto quad = [&](int a, int b, int c, int d) {
            for (int k : {a, c, b, b, c, d}) ix.push_back(static_cast<uint16_t>(k));
        };
        for (int j = 0; j < cells; j += st)
            for (int i = 0; i < cells; i += st) quad(j * w + i, j * w + i + st, (j + st) * w + i, (j + st) * w + i + st);
        const int sk = w * w;
        for (int k = 0; k < cells; k += st) {
            quad(k, k + st, sk + k, sk + k + st);
            quad(cells * w + k, cells * w + k + st, sk + w + k, sk + w + k + st);
            quad(k * w, (k + st) * w, sk + 2 * w + k, sk + 2 * w + k + st);
            quad(k * w + cells, (k + st) * w + cells, sk + 3 * w + k, sk + 3 * w + k + st);
        }
        g.count[l] = static_cast<GLsizei>(ix.size());
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ib[l]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(ix.size() * 2), ix.data(), GL_STATIC_DRAW);
    }
}

void Renderer::Impl::build_sea(const Vfs& vfs, const Heightmap& hm, const TerrainInfo& info, const Con& con) {
    sea = Water(con, info);
    if (sea.level == 0 || hm.n <= 0) return;  // level 0: the original draws none
    constexpr int G = Water::kGrid;
    for (int k = 0; k < 3; ++k) {
        const std::string& name = k < 2 ? sea.layer[k].texture : sea.normal.texture;
        if (name.empty()) continue;
        if (k < 2) {
            sea_tex[k] = textures->get(name);
            continue;
        }
        try {
            sea_tex[2] = upload_565(vfs.read(Vfs::key(name) + ".dds"));
        } catch (const std::exception& e) {
            std::fprintf(stderr, "normal map %s: %s\n", name.c_str(), e.what());
        }
    }
    sea_side = std::max(1, static_cast<int>(std::lround(ws / Water::kCell)));
    std::vector<float> grid;
    std::vector<uint16_t> idx;
    for (int j = 0; j < G; ++j)
        for (int i = 0; i < G; ++i) {
            grid.insert(grid.end(), {static_cast<float>(i), static_cast<float>(j)});
            const uint16_t a = static_cast<uint16_t>(j * G + i);
            if (i + 1 < G && j + 1 < G)
                for (int k : {0, G, 1, 1, G, G + 1}) idx.push_back(static_cast<uint16_t>(a + k));
        }
    std::vector<uint8_t> colours;
    std::vector<int> first(static_cast<size_t>(sea_side) * sea_side, -1);
    for (int z = 0; z < sea_side; ++z)
        for (int x = 0; x < sea_side; ++x) {
            const std::vector<uint8_t> c = sea.cell(hm, ws, x, z);
            if (c.empty()) continue;
            first[static_cast<size_t>(z * sea_side + x)] = static_cast<int>(colours.size());
            colours.insert(colours.end(), c.begin(), c.end());
        }
    const size_t ring = colours.size();  // four corners of open sea
    for (int k = 0; k < 4; ++k) {
        uint8_t c[4];
        sea.color(1e6f, c);
        colours.insert(colours.end(), {c[0], c[1], c[2], 255});
    }
    const float corners[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    GLuint b[4];
    glGenBuffers(4, b);
    glBindBuffer(GL_ARRAY_BUFFER, b[0]), glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(grid.size() * 4), grid.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, b[1]), glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(colours.size()), colours.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, b[3]), glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    auto array = [&](GLuint points, size_t colour) {
        GLuint v;
        glGenVertexArrays(1, &v);
        glBindVertexArray(v);
        glBindBuffer(GL_ARRAY_BUFFER, points);
        glVertexAttribPointer(A_POS, 2, GL_FLOAT, GL_FALSE, 8, nullptr), glEnableVertexAttribArray(A_POS);
        glBindBuffer(GL_ARRAY_BUFFER, b[1]);
        glVertexAttribPointer(A_NRM, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, reinterpret_cast<void*>(colour)), glEnableVertexAttribArray(A_NRM);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[2]);
        return v;
    };
    sea_ring = array(b[3], ring);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
    for (int f : first) sea_cells.push_back(f < 0 ? 0 : array(b[0], static_cast<size_t>(f)));
    glBindVertexArray(0);
    std::printf("sea: level %g m, %zu of %zu cells wet, layers %s, %s\n", static_cast<double>(sea.level), ring / (static_cast<size_t>(G) * G * 4),
                first.size(), sea.layer[0].texture.c_str(), sea.layer[1].texture.c_str());
}

void Renderer::Impl::draw_sea(const Frustum& f, float seconds) {
    if (!sea_ring) return;
    Program& p = water_prog;
    use(p);
    float a[2], b[2], n[2];
    sea.layer[0].offset(seconds, a), sea.layer[1].offset(seconds, b), sea.normal.offset(seconds, n);
    glUniform4f(p.loc("scroll"), a[0], a[1], b[0], b[1]);
    glUniform2f(p.loc("scroll_n"), n[0], n[1]);
    // Near the water the original takes finer levels of the normal map than its size on the screen asks for.
    glUniform1f(p.loc("bias"), std::min(0.0f, std::fabs(cur_cam.y - sea.level) * 0.3f - 5.0f));
    const GLint cell = p.loc("cell");
    glActiveTexture(GL_TEXTURE2), glBindTexture(GL_TEXTURE_2D, sea_tex[2].id);
    glActiveTexture(GL_TEXTURE1), glBindTexture(GL_TEXTURE_2D, sea_tex[1].id);
    glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, sea_tex[0].id);
    glEnable(GL_BLEND);
    constexpr float C = Water::kCell;
    const float far = std::max(fog_end, 200.0f);
    const int x0 = static_cast<int>(std::floor((cur_cam.x - far) / C)), x1 = static_cast<int>(std::floor((cur_cam.x + far) / C));
    const int z0 = static_cast<int>(std::floor((cur_cam.z - far) / C)), z1 = static_cast<int>(std::floor((cur_cam.z + far) / C));
    auto wrap = [&](int v) { return ((v % sea_side) + sea_side) % sea_side; };
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            const GLuint v = sea_cells[static_cast<size_t>(wrap(z) * sea_side + wrap(x))];
            const float c[3] = {(static_cast<float>(x) + 0.5f) * C, sea.level, (static_cast<float>(z) + 0.5f) * C};
            if (!v || !f.sees(c, C * 0.7072f)) continue;
            glUniform4f(cell, c[0] - C / 2, sea.level, c[2] - C / 2, Water::kStep);
            glBindVertexArray(v);
            glDrawElements(GL_TRIANGLES, (Water::kGrid - 1) * (Water::kGrid - 1) * 6, GL_UNSIGNED_SHORT, nullptr);
            ++g_render_stats.draws, g_render_stats.triangles += (Water::kGrid - 1) * (Water::kGrid - 1) * 2;
        }
    // Beyond, all is fog: squares of it round the cells, out to where the horizon hides the end.
    const float xa = static_cast<float>(x0) * C, xb = static_cast<float>(x1 + 1) * C, za = static_cast<float>(z0) * C, zb = static_cast<float>(z1 + 1) * C;
    const float S = std::max({2048.0f, xb - xa, zb - za});
    const float at[4][2] = {{xa, zb}, {xb, zb - S}, {xb - S, za - S}, {xa - S, za}};  // a pinwheel: no gaps, no overlap
    glBindVertexArray(sea_ring);
    for (auto& q : at) {
        glUniform4f(cell, q[0], sea.level, q[1], S);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        ++g_render_stats.draws, g_render_stats.triangles += 2;
    }
    glDisable(GL_BLEND);
}

void Renderer::Impl::draw_ground(const Frustum& f) {
    const Terrain& g = ground;
    const float step = g.cell / 4;  // the distances below are for 4 m cells
    const int nt = std::max(g.ntiles, 1);
    for (int pass = 0; pass < (g.detail_scale > 0 ? 2 : 1); ++pass) {  // near sections with the detail texture, then the rest
        const bool near_pass = g.detail_scale > 0 && pass == 0;
        Program& p = near_pass ? ground_detail_prog : ground_prog;
        use(p);
        if (near_pass) glActiveTexture(GL_TEXTURE1), glBindTexture(GL_TEXTURE_2D, g.detail.id), glActiveTexture(GL_TEXTURE0);
        int bound = -1;
        for (const Terrain::Section& s : g.sections) {
            float dx = s.c[0] - cur_cam.x, dy = s.c[1] - cur_cam.y, dz = s.c[2] - cur_cam.z, d = std::sqrt(dx * dx + dy * dy + dz * dz) - s.r;
            if (g.detail_scale > 0 && (d < 200) != near_pass) continue;
            if (!f.sees(s.c, s.r)) continue;
            if (s.tile != bound) {
                bound = s.tile;
                glBindTexture(GL_TEXTURE_2D, g.tiles[static_cast<size_t>(bound)].id);
                glUniform3f(p.tile, static_cast<float>(bound / nt) * g.tile_size, static_cast<float>(bound % nt) * g.tile_size, 1 / g.tile_size);
            }
            int l = d < 120 * step ? 0 : d < 350 * step ? 1 : 2;
            glBindVertexArray(s.vao);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ib[l]);
            glDrawElements(GL_TRIANGLES, g.count[l], GL_UNSIGNED_SHORT, nullptr);
            ++g_render_stats.draws, g_render_stats.triangles += static_cast<unsigned>(g.count[l]) / 3;
        }
    }
}

Renderer::Impl::Impl(const Vfs& vfs_, Con& con, const Heightmap& hm, const TerrainInfo& info, const std::vector<DrawItem>& scene, bool objects)
    : vfs(vfs_), land(&hm) {
    const Vfs& vfs = vfs_;
    ws = info.world_size;
    g_workers = &workers;
    {
        LoadTimer timer(g_render_stats.load_ground);
        build_ground(hm, info);
    }
    // Detail texture (Berlin: grey gravel, 512 x 512 DXT5), on unit 3.
    float detail_mean[3] = {0.5f, 0.5f, 0.5f}, detail_scale = 0;
    if (!info.detail.empty() && vfs.has(Vfs::key(info.detail) + ".dds")) {
        try {
            std::vector<uint8_t> file = vfs.read(Vfs::key(info.detail) + ".dds");
            Image d = dds_decode(file);
            double sum[3] = {};
            for (size_t i = 0; i + 3 < d.rgba.size(); i += 4)
                for (int k = 0; k < 3; ++k) sum[k] += d.rgba[i + static_cast<size_t>(k)];
            for (int k = 0; k < 3; ++k) detail_mean[k] = static_cast<float>(sum[k] / (255.0 * static_cast<double>(d.w) * d.h));
            ground.detail = upload_dds(file, true);
            ground.detail_scale = detail_scale = 1.0f / 4.0f;  // shortcut: one repeat per 4 m, pebble size matched by eye to the original
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "detail texture: %s\n", ex.what());
        }
    }

    // Meshes: one GPU copy per file, shared by all instances.
    std::vector<std::string> alt;
    for (auto& [method, args] : con.settings["texturemanager"])
        if (method == "alternativepath" && !args.empty()) alt.push_back(args[0]);
    textures = std::make_unique<Textures>(vfs, alt);
    build_sea(vfs, hm, info, con);
    // Level look: sky box, sun, fog and light colours (Init.con, Init/SkyAndSun.con).
    auto setting = [&](const std::string& sub, const std::string& key) -> std::string {
        std::string v;
        for (auto& [k, a] : con.settings[sub])
            if (k == key && !a.empty()) v = a[0];
        return v;
    };
    auto vec3_or = [&](const std::string& s, float x, float y, float z) {
        float v[3] = {x, y, z};
        if (!s.empty() && s.find('/') == std::string::npos) v[0] = v[1] = v[2] = static_cast<float>(std::atof(s.c_str()));  // one number: grey (Essen)
        else if (!s.empty()) parse_vec3(s, v);
        return std::vector<float>{v[0], v[1], v[2]};
    };
    auto sun = vec3_or(setting("sky", "sunlightdirectionvec"), 0.4f, 0.8f, 0.3f);
    auto amb = vec3_or(setting("renderer", "globalambientcolor"), 0.15f, 0.15f, 0.15f);
    auto amb2 = vec3_or(setting("renderer", "ambientcolor"), 0.1f, 0.1f, 0.1f);
    auto dif = vec3_or(setting("renderer", "diffusecolor"), 0.4f, 0.4f, 0.4f);
    const Fog haze = level_fog(con);
    auto fog = vec3_or(haze.color, 0.62f, 0.72f, 0.82f);
    std::copy(fog.begin(), fog.end(), fogc);
    haze_from = haze.start, haze_to = haze.end;
    // shortcut: the sky fogged as geometry 250 m away, with the fog from half the view distance on unless the level says
    // otherwise. Matches both original-client references: Berlin (fog 0-100 m) a uniform pale sepia sky, El Alamein a
    // clear blue one. The original's rule is unknown.
    const float sky_start = haze.own_start ? haze.start : haze.view * 0.5f;
    const float sky_fog = std::clamp((250.0f - sky_start) / std::max((haze.own_start ? haze.end : haze.view) - sky_start, 1.0f), 0.0f, 1.0f);
    auto tone = vec3_or(setting("treerenderer", "billboardlightscale"), 0.5f, 0.5f, 0.5f);
    auto shadow = vec3_or(setting("terrain", "shadowambient"), 10, 10, 10);
    auto ambs = vec3_or(setting("renderer", "animatedmeshambientcolor"), amb[0] + amb2[0], amb[1] + amb2[1], amb[2] + amb2[2]);
    const std::string factor = setting("renderer", "animatedmeshdiffusefactor");
    for (size_t k = 0; k < 3; ++k) {
        shadow_ambient[k] = shadow[k] / 255;
        light[0][k] = amb[k] + amb2[k], light[0][3 + k] = dif[k];
        light[1][k] = ambs[k], light[1][3 + k] = dif[k] * (factor.empty() ? 1.0f : static_cast<float>(std::atof(factor.c_str())));
    }
    sky_rot = setting("sky", "setrotangle");
    std::string sky_file;
    if (con.templates.count("geometrytemplate") && con.templates["geometrytemplate"].count("skybox"))
        for (auto& [k, a] : con.templates["geometrytemplate"]["skybox"].props)
            if (k == "file" && !a.empty()) sky_file = "standardmesh/" + Vfs::key(a[0]) + ".sm";

    states = anim_states(con.settings["animationstatemachine"], [&](const std::string& f) { return vfs.has(f); });
    fx1p = std::make_unique<Effects>(con);
    item_mesh.assign(scene.size(), nullptr);
    anim_of_item.assign(scene.size(), -1);
    std::map<std::string, std::shared_ptr<Skin>> skins;
    std::map<std::string, std::shared_ptr<SkinShape>> shapes;
    auto soldiers_timer = std::make_unique<LoadTimer>(g_render_stats.load_soldiers);
    int anim_errors = 0;
    for (size_t i = 0; i < scene.size(); ++i) {
        const DrawItem& item = scene[i];
        if (item.skin.empty()) continue;
        try {
            Animated a;
            a.item = i;
            auto& sk = skeletons[item.skeleton];
            if (!sk) sk = std::make_shared<Skeleton>(ske_parse(vfs.read(item.skeleton)));
            auto& sn = skins[item.skin];
            if (!sn) sn = std::make_shared<Skin>(skn_parse(vfs.read(item.skin)));
            a.skeleton = sk, a.skin = sn;
            // Biped rigs (soldiers): 3ds Max space turned Y-up facing +z by pose() (docs/formats/anim.md).
            a.biped = !sk->empty() && (*sk)[0].name == "Bip01";
            auto& shape = shapes[item.mesh + "|" + item.skin + "|" + item.skeleton];
            if (!shape) {
                auto made = std::make_shared<SkinShape>();
                SkinShape& s = *made;
                s.gpu = upload_sm(sm_parse(vfs.read(item.mesh)), item.mesh, vfs, *textures, &s.base, &s.idx);
                {  // weld by rest position; winding sign from the stored normals
                    size_t n = s.base.size() / 10;
                    std::map<std::array<float, 3>, uint32_t> at;
                    s.weld.resize(n);
                    for (size_t v = 0; v < n; ++v)
                        s.weld[v] = at.emplace(std::array<float, 3>{s.base[v * 10], s.base[v * 10 + 1], s.base[v * 10 + 2]}, static_cast<uint32_t>(v)).first->second;
                    double agree = 0;
                    for (size_t t = 0; t + 2 < s.idx.size(); t += 3) {
                        const float *p0 = &s.base[s.idx[t] * 10], *p1 = &s.base[s.idx[t + 1] * 10], *p2 = &s.base[s.idx[t + 2] * 10];
                        float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
                        float fn[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                        agree += fn[0] * p0[3] + fn[1] * p0[4] + fn[2] * p0[5];
                    }
                    s.normal_sign = agree < 0 ? -1.0f : 1.0f;
                }
                s.map = skin_map_fast(*sn, s.base, 10);
                s.to_ske = bone_index(*sn, *sk);
                if (s.gpu->vao) {
                    FastSkin fast;
                    fast.build(*sn, s.map, s.to_ske, s.weld, s.base, s.idx, sk->size(), s.normal_sign);
                    std::vector<Mat4> rest;
                    pose_fast(*sk, {}, a.biped, a.local, rest);
                    fast.deform(rest);
                    if (s.skin.build(*sn, s.map, s.to_ske, s.base, rest, fast.out)) {
                        const GLsizei st = static_cast<GLsizei>(s.skin.stride());
                        glBindVertexArray(s.gpu->vao);
                        glDeleteBuffers(1, &s.gpu->vbo);
                        glGenBuffers(1, &s.gpu->vbo);
                        glBindBuffer(GL_ARRAY_BUFFER, s.gpu->vbo);
                        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(s.skin.vertices.size()), s.skin.vertices.data(), GL_STATIC_DRAW);
                        for (GLuint at : {A_POS, A_NRM, A_CORNER}) glDisableVertexAttribArray(at);
                        glVertexAttribPointer(A_UV, 2, GL_FLOAT, GL_FALSE, st, nullptr);
                        for (int k = 0; k < s.skin.influences; ++k) {
                            const GLuint at = A_BONE + static_cast<GLuint>(k) * 2;
                            const size_t off = 8 + static_cast<size_t>(k) * 20;
                            glVertexAttribPointer(at, 4, GL_FLOAT, GL_FALSE, st, reinterpret_cast<void*>(off));
                            glVertexAttribPointer(at + 1, 4, GL_BYTE, GL_TRUE, st, reinterpret_cast<void*>(off + 16));
                            glEnableVertexAttribArray(at), glEnableVertexAttribArray(at + 1);
                        }
                        glBindVertexArray(0);
                        std::vector<uint8_t>().swap(s.skin.vertices), std::vector<float>().swap(s.base);
                        ++g_render_stats.gpu_skinned;
                    } else s.skin.influences = 0;
                }
                shape = made;
            }
            a.shape = shape, a.gpu = shape->gpu;
            if (!shape->skin.influences && a.gpu->vao) {  // bent on the CPU: its own mesh, with a small buffer for positions and normals
                a.gpu = upload_sm(sm_parse(vfs.read(item.mesh)), item.mesh, vfs, *textures);
                a.fast.build(*sn, shape->map, shape->to_ske, shape->weld, shape->base, shape->idx, sk->size(), shape->normal_sign);
                for (size_t v = 0; v < a.fast.out.size(); ++v) {  // the rest shape until first posed
                    std::memcpy(a.fast.out[v].pos, &shape->base[v * 10], 12);
                    for (size_t k = 0; k < 3; ++k) a.fast.out[v].nrm[k] = static_cast<int8_t>(shape->base[v * 10 + 3 + k] * 127);
                }
                glBindVertexArray(a.gpu->vao);
                glGenBuffers(1, &a.posed_vbo);
                glBindBuffer(GL_ARRAY_BUFFER, a.posed_vbo);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(a.fast.out.size() * sizeof(SkinVertex)), a.fast.out.data(), GL_DYNAMIC_DRAW);
                glVertexAttribPointer(A_POS, 3, GL_FLOAT, GL_FALSE, sizeof(SkinVertex), nullptr);
                glVertexAttribPointer(A_NRM, 3, GL_BYTE, GL_TRUE, sizeof(SkinVertex), reinterpret_cast<void*>(12));
                glBindVertexArray(0);
            }
            for (auto& name : item.states) {
                if (name.empty()) continue;
                // shortcut: weapon-specific states ("Ub_StandAim" + weapon) resolve to the first state with that prefix.
                auto st = states.lower_bound(name);
                while (st != states.end() && st->second.clip[0].baf.empty()) ++st;  // Ub_StandAim itself has no animation, only transitions
                if (st == states.end() || st->first.compare(0, name.size(), name) != 0 || !vfs.has(st->second.clip[0].baf)) continue;
                a.anims.push_back(clip_anim(st->second.clip[0]));
                a.speed = st->second.clip[0].speed;
            }
            a.phase = static_cast<float>(i % 17) / 17;  // shortcut: stands in for setUserRandomStartTime
            if (shape->skin.influences) {
                if (a.anims.empty()) a.gpu = upload_sm(sm_parse(vfs.read(item.mesh)), item.mesh, vfs, *textures);  // never posed: the mesh as it is
                else {  // the skeleton's rest pose until first posed
                    pose_fast(*sk, {}, a.biped, a.local, a.bones);
                    a.bones.push_back(Mat4::identity());
                    shape->skin.rows(a.bones, a.rows);
                }
            }
            item_mesh[i] = a.gpu.get();
            a.anims0 = a.anims;
            anim_of_item[i] = static_cast<int>(animated.size());
            animated.push_back(std::move(a));
        } catch (const std::exception& e) {
            std::fprintf(stderr, "animated %s: %s\n", item.mesh.c_str(), e.what());
            ++anim_errors;
        }
    }
    soldiers_timer.reset();
    auto meshes_timer = std::make_unique<LoadTimer>(g_render_stats.load_meshes);
    glGenVertexArrays(1, &tracer_vao);
    glBindVertexArray(tracer_vao);
    glGenBuffers(1, &tracer_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, tracer_vbo);
    glVertexAttribPointer(A_POS, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    glEnableVertexAttribArray(A_POS);
    glBindVertexArray(0);
    int mesh_errors = 0;
    std::map<std::string, size_t> levels;
    for (auto& item : scene) levels[item.mesh] = std::max(levels[item.mesh], std::max<size_t>(1, item.lods.size()));
    for (auto& item : scene) {
        if (!item.skin.empty() || meshes.count(item.mesh)) continue;
        try {
            bool tree = item.mesh.size() > 3 && item.mesh.compare(item.mesh.size() - 3, 3, ".tm") == 0;
            meshes[item.mesh] = tree ? upload_tm(tm_parse(vfs.read(item.mesh)), *textures)
                                     : upload_sm(sm_parse(vfs.read(item.mesh)), item.mesh, vfs, *textures, nullptr, nullptr, levels[item.mesh]);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "mesh %s: %s\n", item.mesh.c_str(), e.what());
            meshes[item.mesh] = std::make_unique<GpuMesh>();
            ++mesh_errors;
        }
    }
    for (size_t i = 0; i < scene.size(); ++i)
        if (!item_mesh[i] && meshes.count(scene[i].mesh)) item_mesh[i] = meshes[scene[i].mesh].get();
    load_boards(scene);
    item_light.assign(scene.size(), -1), swaps.assign(scene.size(), {});
    for (auto& item : scene) {
        tree_item.push_back(is_tree(item.mesh));
        item_board.push_back(boards.count(item.mesh) ? &boards[item.mesh] : nullptr);
        item_lm.push_back(item.lightmap.empty() ? 0 : textures->get(item.lightmap.substr(0, item.lightmap.size() - 4)).id);
    }
    if (!sky_file.empty() && vfs.has(sky_file)) sky = upload_sm(sm_parse(vfs.read(sky_file)), sky_file, vfs, *textures);
    if (objects)
        std::printf("meshes: %zu unique, %d errors; animated %zu (%zu with animation), %d errors; textures missing %d, failed %d, refused %d\n",
                    meshes.size(), mesh_errors, animated.size(),
                    static_cast<size_t>(std::count_if(animated.begin(), animated.end(), [](const Animated& a) { return !a.anims.empty(); })),
                    anim_errors, textures->missing, textures->failed, textures->refused);

    meshes_timer.reset();
    LoadTimer shaders_timer(g_render_stats.load_shaders);
    // Programs. Only the mesh variants that exist: lightmaps on static meshes, two-sided light on all but skinned ones.
    const std::vector<std::pair<GLuint, const char*>> full = {{A_POS, "pos"}, {A_NRM, "nrm"}, {A_UV, "uv"}, {A_CORNER, "corner"}};
    for (int kind : {0, static_cast<int>(kLightmap), static_cast<int>(kTree), static_cast<int>(kSkinned)})
        for (int cut : {0, static_cast<int>(kCutout)}) {
            std::string d;
            if (cut) d += "#define CUTOUT\n";
            if (kind == kLightmap) d += "#define LIGHTMAP\n";
            if (kind == kTree) d += "#define TREE\n";
            if (kind != kSkinned) d += "#define TWO_SIDED\n";
            mesh_prog[kind | cut] = make_program(d.c_str(), kMeshVs, kMeshFs, full);
            if (scroll_ok && (!kind || kind == kSkinned)) try {
                mesh_prog[kind | cut | kScroll] = make_program((d + "#define SCROLL\n").c_str(), kMeshVs, kMeshFs, full);
            } catch (const std::exception&) {
                scroll_ok = false;
            }
            if (kind != kSkinned) mesh_prog[kind | cut | kFade] = make_program((d + "#define FADE\n").c_str(), kMeshVs, kMeshFs, full);
            if (!cut && (!kind || kind == kSkinned)) mesh_prog[kind | kBlend] = make_program((d + "#define BLEND\n").c_str(), kMeshVs, kMeshFs, full);
        }
    for (int n : {1, 2, 4})
        for (int cut : {0, static_cast<int>(kCutout)}) {
            std::string d = "#define SKIN " + std::to_string(n) + "\n" + (cut ? "#define CUTOUT\n" : "");
            std::vector<std::pair<GLuint, const char*>> at = {{A_UV, "uv"}, {A_BONE, "inf0"}, {A_BONE + 1, "nb0"}};
            if (n > 1) at.insert(at.end(), {{A_BONE + 2, "inf1"}, {A_BONE + 3, "nb1"}});
            if (n > 2) at.insert(at.end(), {{A_BONE + 4, "inf2"}, {A_BONE + 5, "nb2"}, {A_BONE + 6, "inf3"}, {A_BONE + 7, "nb3"}});
            mesh_prog[(n == 1 ? kSkin1 : n == 2 ? kSkin2 : kSkin4) | cut] = make_program(d.c_str(), kMeshVs, kMeshFs, at);
            if (scroll_ok) try {
                mesh_prog[(n == 1 ? kSkin1 : n == 2 ? kSkin2 : kSkin4) | cut | kScroll] = make_program((d + "#define SCROLL\n").c_str(), kMeshVs, kMeshFs, at);
            } catch (const std::exception&) {
                scroll_ok = false;
            }
            if (!cut) mesh_prog[(n == 1 ? kSkin1 : n == 2 ? kSkin2 : kSkin4) | kBlend] = make_program((d + "#define BLEND\n").c_str(), kMeshVs, kMeshFs, at);
        }
    ground_prog = make_program("", kTerrainVs, kTerrainFs, {{A_POS, "pos"}});
    ground_detail_prog = make_program("#define DETAIL\n", kTerrainVs, kTerrainFs, {{A_POS, "pos"}});
    sky_prog = make_program("", kSkyVs, kSkyFs, {{A_POS, "pos"}, {A_UV, "uv"}});
    water_prog = make_program(sea.specular && sea_tex[2].id ? "#define GLINT\n" : "", kWaterVs, kWaterFs, {{A_POS, "grid"}, {A_NRM, "col"}});
    glUseProgram(water_prog.id);
    glUniform1i(water_prog.loc("layer2"), 1), glUniform1i(water_prog.loc("normals"), 2);
    glUniform3f(water_prog.loc("tiles"), sea.layer[0].tile, sea.layer[1].tile, sea.normal.tile);
    glUniform3f(water_prog.loc("light"), sea.light[0], sea.light[1], sea.light[2]);
    glUniform3f(water_prog.loc("specular"), sea.specular_color[0], sea.specular_color[1], sea.specular_color[2]);
    line_prog = make_program("", kLineVs, kLineFs, {{A_POS, "pos"}});
    fx_mesh_prog = make_program("", kFxMeshVs, kFxMeshFs, {{A_POS, "pos"}, {A_UV, "uv"}});
    board_prog = make_program("", kBoardVs, kBoardFs, {{0, "pos"}, {1, "uv"}, {2, "mix"}});
    sprite_prog = make_program("", kSpriteVs, kSpriteFs, {{0, "pos"}, {1, "uv"}, {2, "col"}});
    hud_prog = make_program("", kHudVs, kHudFs, {{0, "pos"}, {1, "uv"}, {2, "col"}});
    std::vector<Program*> all = {&ground_prog, &ground_detail_prog, &sky_prog, &water_prog, &line_prog, &fx_mesh_prog, &board_prog};
    for (auto& [v, p] : mesh_prog) all.push_back(&p);
    float l = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    for (Program* p : all) {
        glUseProgram(p->id);
        // sky.sunLightDirectionVec with x and z negated: lit this way, El Alamein's tanks come within ~15 % of the
        // original client's screenshot (as read, half as bright: their sunny side was in shade), and the sun stands
        // opposite the shadows baked into the colour tiles.
        glUniform3f(p->loc("sun_dir"), -sun[0] / l, sun[1] / l, -sun[2] / l);
        glUniform3f(p->loc("fog_color"), fogc[0], fogc[1], fogc[2]);
        glUniform1f(p->loc("detail_scale"), detail_scale);
        glUniform3f(p->loc("detail_mean"), detail_mean[0], detail_mean[1], detail_mean[2]);
        glUniform1f(p->loc("lift"), g_view.lift);
        glUniform3f(p->loc("tone"), 2 * tone[0], 2 * tone[1], 2 * tone[2]);
        glUniform1f(p->loc("sky_fog"), sky_fog);
    }
    set_haze();
    // Sprites and HUD quads rebuild their vertices every frame.
    auto quads = [](GLuint& vao, GLuint& vbo, int pos, int stride) {
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, pos, GL_FLOAT, GL_FALSE, stride, nullptr);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(static_cast<uintptr_t>(pos) * 4));
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(static_cast<uintptr_t>(pos) * 4 + 8));
        for (GLuint a = 0; a < 3; ++a) glEnableVertexAttribArray(a);
        glBindVertexArray(0);
    };
    quads(fx_vao, fx_vbo, 3, 36);
    quads(hud_vao, hud_vbo, 2, 32);
    glEnable(GL_DEPTH_TEST);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void Renderer::Impl::draw(const std::vector<DrawItem>& scene, const Camera& cam, int W, int H, float seconds, bool,
                          const std::vector<float>& projectiles, const std::vector<SoldierView>& soldiers, const std::vector<Sprite>& sprites,
                          const std::vector<MeshParticle>& fx_meshes) {
    SceUInt64 mark = sceKernelGetProcessTimeWide();
    auto stage = [&](int k) { const SceUInt64 n = sceKernelGetProcessTimeWide(); g_render_stats.stage[k] = static_cast<float>(n - mark) * 0.001f, g_render_stats.sum.stage[k] += g_render_stats.stage[k], mark = n; };
    ++g_render_stats.sum.frames;
    fx1p->step(fx1p_clock < 0 ? 0.0f : std::clamp(seconds - fx1p_clock, 0.0f, 0.1f));
    fx1p_clock = seconds;
        glViewport(0, 0, W, H);
        glClearColor(fogc[0], fogc[1], fogc[2], 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        g_render_stats.draws = g_render_stats.triangles = g_render_stats.objects = 0;
        // The original sees from 0.1 m on. Here only at the surface of the sea, where 0.5 m cuts it open before a swimmer's
        // eye; elsewhere 0.5 m keeps the depth of far things apart.
        const float from = sea.level != 0 && std::fabs(cam.y - sea.level) < 0.6f ? 0.1f : 0.5f;
        Mat4 vp = perspective(cam.fov, static_cast<float>(W) / static_cast<float>(H), from, std::max(ws * 2, 4000.0f)) *
                  view(cam.x, cam.y, cam.z, cam.yaw, cam.pitch);
        set_haze();
        set_view(vp, cam);
        const Frustum frustum(vp);
        if (sky && sky->vao) {  // box around the camera, behind everything
            use(sky_prog);
            Mat4 m = translate(cam.x, cam.y, cam.z) * rotation_ypr(static_cast<float>(std::atof(sky_rot.c_str())), 0, 0);
            glUniformMatrix4fv(sky_prog.model, 1, GL_FALSE, m.m);
            glDepthMask(GL_FALSE);
            glBindVertexArray(sky->vao);
            for (auto& p : sky->parts) {
                glBindTexture(GL_TEXTURE_2D, p.tex.id);
                glDrawElements(GL_TRIANGLES, p.count, sky->index_type, reinterpret_cast<void*>(p.offset));
            }
            glDepthMask(GL_TRUE);
        }
        draw_ground(frustum);
        stage(0);

        // Soldiers' animation states: the game says what each does, the original's state table how that looks.
        for (auto& a : animated) a.who = nullptr;
        for (const SoldierView& sv : soldiers)
            playing[sv.first].update(states, {sv.lower, sv.pose.empty() ? sv.upper : sv.pose, sv.act, sv.gun, sv.rest, sv.lower_hold, sv.act_at, sv.hold, sv.loop, sv.first_person}, seconds);
        for (const SoldierView& sv : soldiers)
            for (size_t i = sv.first; i < sv.first + sv.parts && i < anim_of_item.size(); ++i) {
                if (anim_of_item[i] < 0) continue;
                Animated& a = animated[static_cast<size_t>(anim_of_item[i])];
                if (!a.anims0.empty()) a.who = &playing[sv.first], a.first = sv.first_person;
            }
        // Skinning. A state's speed is in passes per second.
        // Bones are posed for every soldier within 300 m (weapons hang on them), points only for those in view; spread
        // over the cores, uploaded here.
        auto in_view = [&](const GpuMesh& g, const Mat4& at, bool posed) {
            float c[3], s = 0;
            for (int k = 0; k < 3; ++k) {
                c[k] = at.m[k] * g.centre[0] + at.m[4 + k] * g.centre[1] + at.m[8 + k] * g.centre[2] + at.m[12 + k];
                s = std::max(s, at.m[k * 4] * at.m[k * 4] + at.m[k * 4 + 1] * at.m[k * 4 + 1] + at.m[k * 4 + 2] * at.m[k * 4 + 2]);
            }
            float r = g.radius * std::sqrt(s);
            if (posed) r = r * 1.5f + 1;  // a pose reaches outside the rest shape
            float dx = c[0] - cam.x, dy = c[1] - cam.y, dz = c[2] - cam.z, far = std::min(fog_end, 1500.0f) + r;
            return dx * dx + dy * dy + dz * dz <= far * far && frustum.sees(c, r);
        };
        stage(1);
        const SceUInt64 pose_start = sceKernelGetProcessTimeWide();
        std::vector<Animated*> todo;
        std::vector<char> own(scene.size(), 0);  // the first-person body: drawn whatever the view says
        for (const SoldierView& sv : soldiers)
            if (sv.first_person) std::fill_n(own.begin() + static_cast<std::ptrdiff_t>(sv.first), std::min(sv.parts, own.size() - sv.first), 1);
        for (auto& a : animated) {
            a.deform = false;
            if (a.anims.empty()) continue;
            float dx = scene[a.item].world.m[12] - cam.x, dz = scene[a.item].world.m[14] - cam.z;
            if (dx * dx + dz * dz > 300.f * 300.f) continue;
            a.deform = a.gpu->vao && (own[a.item] || in_view(*a.gpu, scene[a.item].world, true));
            if (!a.deform) continue;  // neither it nor the weapon in its hand can be seen
            a.layers.clear(), a.mates.clear();
            // Beyond 40 m a soldier is posed in every second frame, half of them in each, and keeps the pose between
            // (15 poses a second, on a screen where he is under 30 points tall): ours, for the time of 64 soldiers in
            // one fight (Kbely Airfield: 40 in view, the main thread 0.1 ms over its 33.3). Only one posed in the
            // frame before has a pose to keep.
            a.rest = a.who && !a.first && !own[a.item] && dx * dx + dz * dz > 40.f * 40.f && a.posed_in + 1 == frame_no && !a.bones.empty() &&
                     ((frame_no + static_cast<unsigned>(reinterpret_cast<uintptr_t>(a.who) >> 6)) & 1);
            // A soldier's body, head and kit hang on one skeleton in one pose: posed once (Kursk: 155 shapes of some 60
            // soldiers in view were each posed for themselves).
            if (Animated* const lead = todo.empty() ? nullptr : todo.back();
                a.who && lead && lead->who == a.who && lead->skeleton == a.skeleton && lead->first == a.first && lead->biped == a.biped && (lead->anims.size() > 1) == (a.anims.size() > 1)) {
                lead->mates.push_back(&a);
                if (!a.rest) lead->rest = false;  // one of them has no pose to keep: all anew
                continue;
            }
            if (a.who) {
                // First person: the arms' animation only; the legs' lifted the hands (and the gun) into view.
                if (!a.first) layers_of(a.who->lower, false, a.skeleton.get(), a.layers);
                if (a.anims.size() > 1) layers_of(a.who->upper, a.first, a.skeleton.get(), a.layers);
            } else
                for (const auto& an : a.anims) {
                    if (!an || !an->frames) continue;
                    auto found = pairs.try_emplace({an.get(), a.skeleton.get()});
                    if (found.second) found.first->second = bone_pairs(*a.skeleton, *an);
                    const float turn = seconds * a.speed + a.phase;
                    a.layers.push_back({an.get(), &found.first->second, (turn - std::floor(turn)) * static_cast<float>(an->frames)});
                }
            todo.push_back(&a);
        }
        const SceUInt64 pose_chosen = sceKernelGetProcessTimeWide();
        workers.run(static_cast<int>(todo.size()), [&](int i) {
            Animated& a = *todo[static_cast<size_t>(i)];
            if (a.rest) return;  // bones and bent points as they were
            pose_fast(*a.skeleton, a.layers, a.biped, a.local, a.bones);
            for (Animated* m : a.mates) m->bones = a.bones;
            auto bend = [](Animated& x) {
                if (!x.deform) return;
                if (x.shape->skin.influences) x.bones.push_back(Mat4::identity()), x.shape->skin.rows(x.bones, x.rows);
                else x.fast.deform(x.bones);
            };
            bend(a);
            for (Animated* m : a.mates) bend(*m);
        });
        const SceUInt64 pose_bent = sceKernelGetProcessTimeWide();
        unsigned shapes = 0;
        auto upload = [&](Animated* a) {
            ++shapes;
            if (!a->deform || !a->posed_vbo) return;
            ++g_render_stats.sum.cpu, g_render_stats.sum.cpu_points += static_cast<unsigned>(a->fast.out.size());
            glBindBuffer(GL_ARRAY_BUFFER, a->posed_vbo);
            glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(a->fast.out.size() * sizeof(SkinVertex)), a->fast.out.data());
        };
        for (Animated* a : todo) {
            a->posed_in = frame_no;
            for (Animated* m : a->mates) m->posed_in = frame_no;
            if (a->rest) {  // nothing new to send
                shapes += 1 + static_cast<unsigned>(a->mates.size());
                continue;
            }
            upload(a);
            for (Animated* m : a->mates) upload(m);
        }

        g_render_stats.pose_ms = static_cast<float>(sceKernelGetProcessTimeWide() - pose_start) * 0.001f;
        g_render_stats.posed = static_cast<unsigned>(todo.size());
        g_render_stats.sum.shapes += shapes;
        {
            const SceUInt64 n = sceKernelGetProcessTimeWide();
            auto& sum = g_render_stats.sum;
            sum.posed += g_render_stats.posed, sum.pose[0] += static_cast<float>(pose_chosen - pose_start) * 0.001f;
            sum.pose[1] += static_cast<float>(pose_bent - pose_chosen) * 0.001f, sum.pose[2] += static_cast<float>(n - pose_bent) * 0.001f;
        }

        stage(2);
        // Held weapons: parts on their weapon-skeleton bones, the weapon's main bone (Base) on the soldier's right hand.
        // The main bone's frame is turned 180 degrees about y: as stored, the barrel points back through the body and
        // the left hand lies on its axis behind the grip; turned, the hand is on the forestock (unverified reading).
        held.clear();
        std::vector<PoseLayer> weapon_layers;
        std::vector<Mat4> weapon_local, wp;
        for (const SoldierView& sv : soldiers) {
            const Animated* body = nullptr;
            int rh = -1;
            for (size_t i = sv.first; i < sv.first + sv.parts && i < anim_of_item.size() && !body; ++i) {
                if (anim_of_item[i] < 0) continue;
                Animated& a = animated[static_cast<size_t>(anim_of_item[i])];
                if (a.right_hand == -2) {
                    a.right_hand = -1;
                    for (size_t b = 0; b < a.skeleton->size() && a.right_hand < 0; ++b)
                        if ((*a.skeleton)[b].name == "Bip01 R Hand") a.right_hand = static_cast<int>(b);
                }
                if (a.deform && !a.bones.empty() && a.right_hand >= 0) body = &a, rh = a.right_hand;
            }
            if (!body) continue;
            Mat4 at_hand = scene[body->item].world * body->bones[static_cast<size_t>(rh)];
            const Skeleton* posed = nullptr;  // the weapon skeleton `wp` and `at_root` are for: one pose serves all its parts
            Mat4 at_root = Mat4::identity();
            if (held_ske.size() < scene.size()) held_ske.resize(scene.size(), nullptr);
            for (size_t i = sv.held_first; i < sv.held_first + sv.held_parts && i < scene.size(); ++i) {
                const DrawItem& it = scene[i];
                if (!held_ske[i]) {
                    auto& found = skeletons[it.skeleton];
                    if (!found && vfs.has(it.skeleton)) found = std::make_shared<Skeleton>(ske_parse(vfs.read(it.skeleton)));
                    held_ske[i] = found.get();
                }
                const Skeleton* const ws = held_ske[i];
                if (!ws || ws->size() < 2) continue;
                // The weapon's own state (bolt, magazine, a thrown grenade) poses its skeleton, whose root is the hand.
                if (ws != posed) {
                    weapon_layers.clear();
                    layers_of(playing[sv.first].weapon, sv.first_person, ws, weapon_layers);
                    pose_fast(*ws, weapon_layers, false, weapon_local, wp);
                    at_root = at_hand * rigid_inverse(wp[0]), posed = ws;
                }
                if (held_bone.size() <= i) held_bone.resize(scene.size(), -1);
                if (held_bone[i] < 0) {
                    held_bone[i] = 1;
                    for (size_t b = 0; b < ws->size(); ++b)
                        // trailing spaces: No4.ske names its sight bone "SIKTE     " (seen on the Vita 2026-12-21: the
                        // No 4 sniper's scope fell back to the base bone, inside the stock)
                        if (lower((*ws)[b].name.substr(0, (*ws)[b].name.find_last_not_of(' ') + 1)) == it.bone) held_bone[i] = static_cast<int>(b);
                }
                const size_t bi = static_cast<size_t>(held_bone[i]);
                // The turn applies to the meshes, not to the bone offsets: turned with them, the Colt's slide sat
                // 4 cm behind the frame and the MP40's magazine under the pistol grip.
                held[i] = at_root * wp[bi] * rotation_ypr(180, 0, 0);
                // a new shot: the weapon's first-person muzzle emitters at its muzzle (the template's setPosition
                // for the effect, on the main bone's mesh frame), facing along the barrel
                if (sv.first_person && i == sv.held_first && sv.shot >= 0 && sv.shot != fx1p_shot && !sv.muzzle.empty()) {
                    fx1p_shot = sv.shot;
                    fx1p->spawn(sv.muzzle, at_root * wp[1] * rotation_ypr(180, 0, 0) * translate(sv.muzzle_pos[0], sv.muzzle_pos[1], sv.muzzle_pos[2]),
                                nullptr, 1);
                    fx1p->step(1e-4f);  // its first particles, this frame
                }
            }
        }

        stage(3);
        // First-person arms and their weapon: drawn last, over everything, with their own field of view.
        std::vector<char> overlay(scene.size(), 0);
        float fov1p = 0;
        for (const SoldierView& sv : soldiers) {
            if (!sv.first_person) continue;
            fov1p = sv.fov > 0 ? sv.fov : 1.0f;
            for (size_t i = sv.first; i < sv.first + sv.parts && i < scene.size(); ++i) overlay[i] = 1;
            for (size_t i = sv.held_first; i < sv.held_first + sv.held_parts && i < scene.size(); ++i) overlay[i] = 1;
        }
        const float zoom = std::min(1.0f, cam.fov);  // shortcut: whether the original counts a scope is unknown
        const float glide = light_clock < 0 ? 1.0f : std::clamp((seconds - light_clock) / 0.5f, 0.0f, 1.0f);  // m_shadowBorderFadeTime: half a second
        // Changes of detail dissolve within 0.4 s (by time, or who stands at that distance keeps seeing the pattern) and do
        // not flicker at their distance; the original switches at once.
        const float quick = light_clock < 0 ? 1.0f : std::clamp((seconds - light_clock) / 0.4f, 0.0f, 1.0f);
        light_clock = seconds;
        if (swaps.size() < scene.size()) swaps.resize(scene.size());
        ++frame_no;
        auto past = [](float d, float from, bool was) { return d >= (was ? from * 0.97f : from); };
        auto collect = [&](size_t i, const Frustum* f, Seen& o) {
            const GpuMesh* g = item_mesh[i];
            if (!g || !g->vao) return;
            const DrawItem& item = scene[i];
            auto hw = held.find(i);
            const Mat4& at = hw != held.end() ? hw->second : item.world;
            size_t level = 0, next = 0;
            float gone = 0, come = 1, far = 0;  // the share of the pixels that already show the next level; its own arrival
            if (f) {
                if (item.from > 0 || item.to < 1e9f) {  // one of several views of an object by distance (a building's inside and outside)
                    const float dx = cam.x - item.centre[0], dy = cam.y - item.centre[1], dz = cam.z - item.centre[2], d = std::sqrt(dx * dx + dy * dy + dz * dz) * zoom;
                    Swap& s = swaps[i];
                    const bool fresh = s.told + 1 != frame_no;
                    s.told = frame_no;
                    s.here = item.from <= 0 || past(d, item.from, s.here && !fresh), s.left = item.to < 1e9f && past(d, item.to, s.left && !fresh);
                    s.come = std::clamp(s.come + (s.here ? 1.0f : -1.0f) * (fresh ? 1.0f : quick), 0.0f, 1.0f);
                    s.gone = std::clamp(s.gone + (s.left ? 1.0f : -1.0f) * (fresh ? 1.0f : quick), 0.0f, 1.0f);
                    come = s.come, gone = s.gone;
                    if (come <= 0 || gone >= 1) return;
                }
                if (!in_view(*g, at, !item.skin.empty())) return;
                const float dx = at.m[12] - cam.x, dy = at.m[13] - cam.y, dz = at.m[14] - cam.z, d2 = dx * dx + dy * dy + dz * dz;
                far = std::sqrt(d2);
                if (i < item_board.size() && item_board[i]) {
                    // As TreeRenderer::drawTree: the picture comes and the tree goes over the second half of its distance.
                    const float d = std::sqrt(dx * dx + dz * dz) * zoom, w = std::clamp(d * 2 / item.billboard - 1, 0.0f, 1.0f);
                    if (w > 0) {
                        const float l = light_at(at.m[12], at.m[13], at.m[14]) / 255 + (shadow_ambient[0] + shadow_ambient[1] + shadow_ambient[2]) / 3;
                        o.flats.push_back({far, item_board[i], &at, tm_view(at, cam.x, cam.z), std::sin(w * 1.5707963f), std::min(l, 1.0f)});
                        ++o.objects;
                        if (w >= 1) return;
                        gone = 1 - std::cos(w * 1.5707963f);
                    }
                } else if (!g->far.empty()) {
                    // The original measures from the edge of the object: large ones keep their detail for longer.
                    const float d = std::sqrt(std::max(d2 - g->radius * g->radius, 0.0f)) * zoom / g_view.now(g_view.detail);
                    Swap& s = swaps[i];
                    int want = static_cast<int>(level_at(item, d, 1));
                    if (s.seen + 1 != frame_no) s.level = want, s.turn = 1;  // just come into view: at once
                    else {
                        if (want < s.level && static_cast<int>(level_at(item, d * 1.03f, 1)) >= s.level) want = s.level;
                        if (s.turn < 1) s.turn = std::min(s.turn + quick, 1.0f);
                        else if (want != s.level) s.old = s.level, s.level = want, s.turn = quick;
                    }
                    s.seen = frame_no, next = level = static_cast<size_t>(s.level);
                    if (s.turn < 1) level = static_cast<size_t>(s.old), gone = s.turn;
                }
            }
            const int kind = tree_item[i] ? kTree : !item.skin.empty() ? kSkinned : item_lm[i] ? kLightmap : 0;
            int v = kind;
            const std::vector<float>* bones = nullptr;
            if (v == kSkinned && anim_of_item[i] >= 0) {
                const Animated& a = animated[static_cast<size_t>(anim_of_item[i])];
                if (const int n = a.rows.empty() ? 0 : a.shape->skin.influences) {
                    v = n == 1 ? kSkin1 : n == 2 ? kSkin2 : kSkin4, bones = &a.rows;
                }
            }
            const float to = light_at(at.m[12], at.m[13], at.m[14]);
            float& lit = item_light[i];
            lit = lit < 0 ? to : lit + (to - lit) * glide;
            float shade[3];
            for (int k = 0; k < 3; ++k) shade[k] = std::min(lit / 255 + shadow_ambient[k], 1.0f);
            ++o.objects;
            const size_t side = v == kTree ? static_cast<size_t>(tm_view(at, cam.x, cam.z)) : 0;
            auto put = [&](size_t l, float lo, float hi) {  // the pixels from lo to hi
                for (auto& p : g->level(l)) {
                    const bool blend = p.blend && kind != kTree;
                    const int lv = v == kLightmap && !p.lm_uv ? 0 : v;  // a far level without lightmap coordinates: lit as unbaked
                    // Transparent surfaces have no baked light (StandardMeshShader::beginPass).
                    int variant = blend ? (lv == kLightmap ? 0 : lv) | kBlend : (p.cut ? lv | kCutout : lv) | ((lo > 0 || hi < 1) && kind != kSkinned ? kFade : 0);
                    const bool scroll = scroll_ok && (item.uv_shift[0] != 0 || item.uv_shift[1] != 0) && !(variant & (kBlend | kFade | kLightmap | kTree));
                    if (scroll) variant |= kScroll;
                    (blend ? o.clear : o.list).push_back({variant, p.tex.id, variant & kLightmap ? item_lm[i] : 0, g, &p, bones, &at, p.offset + side * p.step,
                                                      {shade[0], shade[1], shade[2]}, {lo, hi}, far, scroll ? item.uv_shift : nullptr});
                }
            };
            if (next != level) put(next, 0, gone), put(level, gone, 1);
            else put(level, gone, come);  // what comes fills from below, what goes empties from below
        };
        auto draw_one = [&](const Draw& d, const Draw* last, Program*& p) {
            const bool changed = !last || last->variant != d.variant;
            if (changed) p = &mesh_prog[d.variant], use(*p);
            if (d.lm && (!last || last->lm != d.lm)) glActiveTexture(GL_TEXTURE1), glBindTexture(GL_TEXTURE_2D, d.lm), glActiveTexture(GL_TEXTURE0);
            if (!last || last->tex != d.tex) glBindTexture(GL_TEXTURE_2D, d.tex);
            if (changed || last->model != d.model) glUniformMatrix4fv(p->model, 1, GL_FALSE, d.model->m);
            if (d.bones && (changed || last->bones != d.bones)) glUniform4fv(p->bones, static_cast<GLsizei>(d.bones->size() / 4), d.bones->data());
            if (!(d.variant & kLightmap)) {
                const float a = d.variant & kBlend ? d.fade[1] - d.fade[0] : 1.0f;
                if (changed || std::memcmp(last->shade, d.shade, sizeof d.shade) != 0 || a != (last->variant & kBlend ? last->fade[1] - last->fade[0] : 1.0f))
                    glUniform4f(p->shade, d.shade[0], d.shade[1], d.shade[2], a);
                const GpuMesh::Part &m = *d.part, *was = changed ? nullptr : last->part;
                if (!was || was->lit != m.lit || std::memcmp(was->diffuse, m.diffuse, sizeof m.diffuse) != 0) {
                    const float* l = light[d.variant & (kSkinned | kSkin1 | kSkin2 | kSkin4) ? 1 : 0];
                    if (m.lit) glUniform3f(p->ambient, l[0], l[1], l[2]), glUniform3f(p->diffuse, l[3] * m.diffuse[0], l[4] * m.diffuse[1], l[5] * m.diffuse[2]);
                    else glUniform3f(p->ambient, 0.5f, 0.5f, 0.5f), glUniform3f(p->diffuse, 0, 0, 0);  // the texture as it is
                }
            }
            if (d.scroll && (changed || last->scroll != d.scroll)) glUniform2f(p->uv_shift, d.scroll[0], d.scroll[1]);
            if (d.variant & kFade && (changed || last->fade[0] != d.fade[0] || last->fade[1] != d.fade[1])) glUniform2f(p->fade, d.fade[0], d.fade[1]);
            if (!last || last->mesh != d.mesh) glBindVertexArray(d.mesh->vao);
            glDrawElements(GL_TRIANGLES, d.part->count, d.mesh->index_type, reinterpret_cast<void*>(d.offset));
            ++g_render_stats.draws, g_render_stats.triangles += static_cast<unsigned>(d.part->count) / 3;
            if (d.variant & (kSkinned | kSkin1 | kSkin2 | kSkin4)) ++g_render_stats.sum.skin_draws, g_render_stats.sum.skin_triangles += static_cast<unsigned>(d.part->count) / 3;
        };
        auto draw_list = [&] {
            // Holes last: they cannot hide what is behind them until their pixels are shaded.
            std::sort(list.begin(), list.end(), [](const Draw& a, const Draw& b) {
                constexpr int kHoles = kCutout | kFade;
                if (a.variant != b.variant) return std::make_pair(a.variant & kHoles, a.variant) < std::make_pair(b.variant & kHoles, b.variant);
                if (a.tex != b.tex) return a.tex < b.tex;
                return a.model < b.model;
            });
            const Draw* last = nullptr;
            Program* p = nullptr;
            for (const Draw& d : list) draw_one(d, last, p), last = &d;
            list.clear();
        };
        auto draw_clear = [&] {  // wire, glass, nets: mixed with what is behind them, farthest first
            if (clear.empty()) return;
            std::stable_sort(clear.begin(), clear.end(), [](const Draw& a, const Draw& b) { return a.far > b.far; });
            glEnable(GL_BLEND), glDepthMask(GL_FALSE);
            const Draw* last = nullptr;
            Program* p = nullptr;
            for (const Draw& d : clear) {
                if (d.part->additive != (last && last->part->additive)) glBlendFunc(GL_SRC_ALPHA, d.part->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
                draw_one(d, last, p), last = &d;
            }
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_TRUE), glDisable(GL_BLEND);
            clear.clear();
        };
        const SceUInt64 collect_from = sceKernelGetProcessTimeWide();
        {
            constexpr size_t kStretch = 192;
            const size_t stretches = (scene.size() + kStretch - 1) / kStretch;
            if (seen.size() < stretches + 1) seen.resize(stretches + 1);
            workers.run(static_cast<int>(stretches), [&](int k) {
                Seen& o = seen[static_cast<size_t>(k)];
                for (size_t i = static_cast<size_t>(k) * kStretch, end = std::min(scene.size(), i + kStretch); i < end; ++i)
                    if (!overlay[i]) collect(i, &frustum, o);
            });
            for (size_t k = 0; k < stretches; ++k) take(seen[k]);
        }
        const SceUInt64 collect_to = sceKernelGetProcessTimeWide();
        g_render_stats.sum.items += static_cast<unsigned>(list.size());
        draw_list();
        g_render_stats.sum.collect += static_cast<float>(collect_to - collect_from) * 0.001f, g_render_stats.sum.submit += static_cast<float>(sceKernelGetProcessTimeWide() - collect_to) * 0.001f;
        stage(4);

        SceUInt64 fx_mark = sceKernelGetProcessTimeWide();
        auto fx_lap = [&](int k) { const SceUInt64 n = sceKernelGetProcessTimeWide(); g_render_stats.sum.fx[k] += static_cast<float>(n - fx_mark) * 0.001f, fx_mark = n; };
        draw_sea(frustum, seconds);
        fx_lap(0);
        draw_boards();
        fx_lap(1);
        draw_clear();
        fx_lap(2);
        {  // tracers: a 3 cm-per-m/s streak behind each projectile
            std::vector<float> lines;
            for (size_t i = 0; i + 5 < projectiles.size(); i += 6)
                for (float back : {0.0f, 0.03f})
                    for (size_t k = 0; k < 3; ++k) lines.push_back(projectiles[i + k] - projectiles[i + 3 + k] * back);
            if (!lines.empty()) {
                use(line_prog);
                glBindVertexArray(tracer_vao);
                glBindBuffer(GL_ARRAY_BUFFER, tracer_vbo);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * 4), lines.data(), GL_STREAM_DRAW);
                glLineWidth(3);  // a thrown grenade must be seen to be followed
                glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 3));
                glLineWidth(1);
            }
        }
        draw_meshes(fx_meshes);
        fx_lap(3);
        draw_sprites(sprites, cam);
        g_render_stats.sum.sprites += static_cast<unsigned>(sprites.size());
        fx_lap(4);
        if (fov1p > 0) {  // the 1p rig sits 0.2-0.5 m from the eye: a near plane of 5 cm, depth cleared
            glClear(GL_DEPTH_BUFFER_BIT);
            Mat4 to_eye = view(cam.x, cam.y, cam.z, cam.yaw, cam.pitch), lined = Mat4::identity();
            // Aiming down the sights: the whole rig is moved in front of the eye so that the weapon's rear and front
            // sight lie on the line of view, the rear one close to the eye.
            for (const SoldierView& sv : soldiers) {
                auto hw = held.end();
                for (size_t i = sv.held_first; i < sv.held_first + sv.held_parts && hw == held.end(); ++i)
                    if (i < scene.size() && scene[i].mesh.find("_base") != std::string::npos) hw = held.find(i);
                for (size_t i = sv.held_first; i < sv.held_first + sv.held_parts && hw == held.end(); ++i) hw = held.find(i);
                if (!sv.first_person || sv.aim <= 0 || hw == held.end()) continue;
                const Mat4 m = to_eye * hw->second;
                auto at = [&](const float* p, float w) {
                    return std::array<float, 3>{m.m[0] * p[0] + m.m[4] * p[1] + m.m[8] * p[2] + m.m[12] * w, m.m[1] * p[0] + m.m[5] * p[1] + m.m[9] * p[2] + m.m[13] * w,
                                                m.m[2] * p[0] + m.m[6] * p[1] + m.m[10] * p[2] + m.m[14] * w};
                };
                auto unit = [](std::array<float, 3> v) {
                    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    return l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{0, 0, 1};
                };
                auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
                    return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                };
                const float up0[3] = {0, 1, 0};
                const std::array<float, 3> r = at(sv.sight, 1), f = at(sv.sight + 3, 1), up = at(up0, 0);
                const std::array<float, 3> z = unit({r[0] - f[0], r[1] - f[1], r[2] - f[2]}), x = unit(cross(up, z)), y = cross(z, x);
                // The eye is just behind a long gun's rear sight, its stock under and behind the view; a pistol is
                // held out at arm's length. shortcut: 18 and 40 cm, fitted by eye.
                const bool long_gun = (f[0] - r[0]) * (f[0] - r[0]) + (f[1] - r[1]) * (f[1] - r[1]) + (f[2] - r[2]) * (f[2] - r[2]) > 0.25f * 0.25f;
                Mat4 frame = Mat4::identity();
                for (int k = 0; k < 3; ++k) frame.m[k] = x[static_cast<size_t>(k)], frame.m[4 + k] = y[static_cast<size_t>(k)], frame.m[8 + k] = z[static_cast<size_t>(k)], frame.m[12 + k] = r[static_cast<size_t>(k)];
                const Mat4 full = translate(0, 0, -(long_gun ? 0.18f : 0.40f)) * rigid_inverse(frame);
                const float s = sv.aim * sv.aim * (3 - 2 * sv.aim);
                for (int k = 0; k < 16; ++k) lined.m[k] += s * (full.m[k] - lined.m[k]);
            }
            Mat4 vp1 = perspective(fov1p, static_cast<float>(W) / static_cast<float>(H), 0.05f, 50.0f) * lined * to_eye;
            set_view(vp1, cam);
            for (size_t i = 0; i < scene.size(); ++i)
                if (overlay[i]) collect(i, nullptr, seen.back());
            take(seen.back());
            draw_list();
            draw_clear();
            draw_meshes(fx1p->meshes());
            draw_sprites(fx1p->sprites(), cam);
        }
        fx_lap(5);
        stage(5);
}

// Reads effects' pictures and shapes, and the animations these weapons and the bare bodies can ask for, so that no fight waits for the memory card.
size_t Renderer::Impl::preload(const std::vector<std::string>& weapons, const std::vector<std::string>& pictures, const std::vector<std::string>& shapes) {
    for (const std::string& t : pictures) {
        textures->get(t);
        if (g_loading) g_loading();
    }
    for (const std::string& m : shapes)
        if (auto& g = meshes[m]; !g) try {
                g = upload_sm(sm_parse(vfs.read(m)), m, vfs, *textures);
            } catch (const std::exception&) {  // said when it is drawn
            }
    for (const auto& [name, st] : states) {
        bool wanted = name.rfind("lb_", 0) == 0 || name.rfind("ub_die", 0) == 0;
        for (const std::string& w : weapons)
            wanted |= name.size() > w.size() && name.compare(name.size() - w.size(), w.size(), w) == 0;
        if (!wanted) wanted = name.rfind("weapon", 0) == 0 && std::any_of(weapons.begin(), weapons.end(), [&](const std::string& w) { return name.find(w) != std::string::npos; });
        if (!wanted) continue;
        for (bool first : {false, true}) try {
                if (!first || st.clips > 1) clip_anim(st.of(first));
            } catch (const std::exception&) {  // said when it is asked for
            }
        if (g_loading) g_loading();
    }
    return anims.size();
}

Renderer::Renderer(const Vfs& vfs, Con& con, const Heightmap& hm, const TerrainInfo& info, const std::vector<DrawItem>& scene, bool objects)
    : p_(std::make_unique<Impl>(vfs, con, hm, info, scene, objects)) {}

Renderer::~Renderer() { g_workers = nullptr; }
size_t Renderer::preload(const std::vector<std::string>& weapons, const std::vector<std::string>& textures, const std::vector<std::string>& meshes) {
    return p_->preload(weapons, textures, meshes);
}

void Renderer::draw(const std::vector<DrawItem>& scene, const Camera& cam, int w, int h, float seconds, bool show_collision,
                    const std::vector<float>& projectiles, const std::vector<SoldierView>& soldiers, const std::vector<Sprite>& sprites,
                    const std::vector<MeshParticle>& fx_meshes) {
    p_->draw(scene, cam, w, h, seconds, show_collision, projectiles, soldiers, sprites, fx_meshes);
}

const float* Renderer::clear_colour() const { return p_->fogc; }

namespace {

Tex font_image(const Vfs& vfs, const std::string& path, GLint filter) {  // sharp pixels: not compressed
    Image img{1, 1, {255, 255, 255, 255}};
    try {
        if (vfs.has(path)) img = tga_decode(vfs.read(path));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "font %s: %s\n", path.c_str(), e.what());
    }
    Tex t = new_texture();
    glBindTexture(GL_TEXTURE_2D, t.id);  // RGBA rows are always 4-byte aligned (vitaGL has no GL_UNPACK_ALIGNMENT: it reports 0x500)
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.w, img.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

// Screen-space quads in order, runs of one texture at a time. find: a quad's texture by name (fonts apart).
template <class F>
void draw_quads(const Program& prog, GLuint vao, GLuint vbo, const std::vector<HudQuad>& quads, int w, int h, F&& find) {
    if (quads.empty()) return;
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog.id);
    glUniform2f(prog.screen, static_cast<float>(w), static_cast<float>(h));
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    // All the quads into one buffer, sent once; then a draw call for each run. (Each run was sent for itself and its
    // corners added a number at a time: the spawn screen's 17 ms a frame, seen on the Vita 2026-12-24.)
    static std::vector<float> v;  // the main thread's only
    v.resize(quads.size() * 48);
    float* o = v.data();
    for (const HudQuad& q : quads) {
        float hw = q.w / 2, hh = q.h / 2, cx = q.x + hw, cy = q.y + hh, ca = 1, sa = 0;
        if (q.angle != 0) ca = std::cos(q.angle), sa = std::sin(q.angle);
        float x[2] = {-hw, hw}, y[2] = {-hh, hh}, u[2] = {q.u0, q.u1}, t[2] = {q.v0, q.v1};
        for (int c : {0, 1, 2, 2, 1, 3}) {
            int i = c & 1, j = c >> 1;
            o[0] = cx + x[i] * ca - y[j] * sa, o[1] = cy + x[i] * sa + y[j] * ca, o[2] = q.u0 < 0 ? -1.0f : u[i], o[3] = t[j];
            o[4] = q.rgba[0], o[5] = q.rgba[1], o[6] = q.rgba[2], o[7] = q.rgba[3];
            o += 8;
        }
    }
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * 4), v.data(), GL_STREAM_DRAW);
    for (size_t k = 0; k < quads.size();) {  // runs of one texture, in order
        const std::string& tex = quads[k].tex;
        const bool mask = quads[k].mask;
        const size_t from = k;
        while (k < quads.size() && quads[k].tex == tex) ++k;
        glBindTexture(GL_TEXTURE_2D, find(tex, mask));
        if (!tex.empty() && !mask && tex != "@minimap") {  // HUD art: no wrap, or the far edge bleeds in as a thin line
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glUniform1f(prog.alpha_only, tex.empty() || mask ? 1.0f : 0.0f);  // the font's gray TGA is coverage; other textures are colour
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(from * 6), static_cast<GLsizei>((k - from) * 6));
    }
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

}  // namespace

void Renderer::warm(const std::string& path) {
    Impl& p = *p_;
    if (path.size() < 5 || !p.vfs.has(path)) return;
    const std::string ext = path.substr(path.size() - 4);
    try {
        if (ext == ".baf") {
            if (auto& an = p.anims[path]; !an) an = std::make_shared<Animation>(baf_parse(p.vfs.read(path)));
        } else if (ext == ".ske") {
            if (auto& sk = p.skeletons[path]; !sk) sk = std::make_shared<Skeleton>(ske_parse(p.vfs.read(path)));
        }
    } catch (const std::exception&) {
    }
}

void Renderer::hud(const std::vector<HudQuad>& quads, int w, int h, const std::string& font_texture) {
    Impl& p = *p_;
    if (font_texture != p.hud_font) {
        if (p.hud_tex.id) glDeleteTextures(1, &p.hud_tex.id);
        p.hud_font = font_texture, p.hud_tex = font_image(p.vfs, font_texture, GL_NEAREST);  // pixel font, integer scales
    }
    draw_quads(p.hud_prog, p.hud_vao, p.hud_vbo, quads, w, h, [&](const std::string& tex, bool mask) {
        if (mask) {
            auto [it, fresh] = p.menu_fonts.try_emplace(tex);
            if (fresh) it->second = font_image(p.vfs, tex + ".tga", GL_LINEAR);
            return it->second.id;
        }
        return tex.empty() ? p.hud_tex.id : tex == "@minimap" ? p.minimap_tex.id : p.textures->get(tex).id;
    });
}

struct Screen2D::Impl {
    const Vfs& vfs;
    Textures textures;
    std::map<std::string, Tex> fonts;
    Program prog;
    GLuint vao = 0, vbo = 0;
    explicit Impl(const Vfs& v) : vfs(v), textures(v, {}) {
        prog = make_program("", kHudVs, kHudFs, {{0, "pos"}, {1, "uv"}, {2, "col"}});
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 32, nullptr);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(8));
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(16));
        for (GLuint a = 0; a < 3; ++a) glEnableVertexAttribArray(a);
        glBindVertexArray(0);
    }
};
Screen2D::Screen2D(const Vfs& vfs) : p_(new Impl(vfs)) {}
Screen2D::~Screen2D() {
    p_->textures.clear();
    for (auto& [name, t] : p_->fonts) glDeleteTextures(1, &t.id);
    glDeleteBuffers(1, &p_->vbo), glDeleteVertexArrays(1, &p_->vao), glDeleteProgram(p_->prog.id);
}
void Screen2D::draw(const std::vector<HudQuad>& quads, int w, int h) {
    draw_quads(p_->prog, p_->vao, p_->vbo, quads, w, h, [&](const std::string& tex, bool mask) {
        if (!mask) return p_->textures.get(tex).id;
        auto [it, fresh] = p_->fonts.try_emplace(tex);
        if (fresh) it->second = font_image(p_->vfs, tex + ".tga", GL_LINEAR);
        return it->second.id;
    });
}

void Renderer::save_ppm(const std::string& path, int w, int h) const {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) throw std::runtime_error("cannot write " + path);
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; --y) std::fwrite(&px[static_cast<size_t>(y) * w * 3], 1, static_cast<size_t>(w) * 3, f);
    std::fclose(f);
}


}  // namespace obf
