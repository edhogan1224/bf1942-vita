// What the Vita app needs from the renderer besides render.h.
#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "hud.h"
#include "vfs.h"

namespace obf {

struct RenderStats {
    float stage[6] = {};  // ms of the last draw: sky and ground, animation states, bones, held weapons, objects, effects and first person
    unsigned draws = 0, triangles = 0, objects = 0;  // last frame's world: ground and meshes
    size_t mesh_bytes = 0;                           // vertex and index buffers, total
    float pose_ms = 0;                               // last frame: soldiers' bones, uploads included
    unsigned posed = 0, gpu_skinned = 0;             // soldiers posed; skinned shapes the GPU bends (the rest: CPU)
    // Added up over the frames since the reader last cleared it (the 10 s report).
    struct Sum {
        unsigned frames = 0, posed = 0, shapes = 0, cpu = 0, cpu_points = 0, skin_draws = 0, skin_triangles = 0, items = 0;
        float stage[6] = {}, pose[3] = {};  // pose: choosing and layers, bones and points on the cores, uploads
        float collect = 0, submit = 0;      // of the objects stage: choosing what is in view, the draw calls
        float fx[6] = {};                   // of the last stage: sea, far trees, see-through surfaces, tracers and effect shapes, sprites, first person
        unsigned sprites = 0;
    } sum;
    // Loading, in ms. textures is part of the others; encode (building mips, compressing) is part of textures.
    float load_ground = 0, load_soldiers = 0, load_meshes = 0, load_shaders = 0, load_textures = 0, load_encode = 0;
    unsigned shaders_cached = 0, shaders_compiled = 0;
};
extern RenderStats g_render_stats;

// Times the game's own distances: how far the haze begins and ends, how far off objects keep their detail. Before any Renderer.
struct ViewRange {
    float haze = 2, detail = 2;  // what is wanted
    float share = 1;             // how much of what is wanted above the original's own distances there is time for (ease())
    float busy = 0, late = 0;    // the last second or so: the main thread's ms per frame; share of frames that came late
    float now(float want) const { return want <= 1 ? want : 1 + (want - 1) * share; }
    // Heavy scenes pull the distances back towards the original's, slowly enough not to be noticed; they grow again after.
    void ease(float main_ms, bool was_late, float dt) {
        const float k = dt > 1 ? 1 : dt;
        busy += (main_ms - busy) * k, late += ((was_late ? 1.0f : 0.0f) - late) * k;
        if (busy > 29.5f || late > 0.1f) share -= 0.2f * dt;
        else if (busy < 26.5f && late < 0.02f) share += 0.04f * dt;
        share = share < 0 ? 0 : share > 1 ? 1 : share;
    }
    float lift = 0.35f;  // raises dark colours as a gamma of about 1.3 (the original's is the player's setting); 0: as they are
};
extern ViewRange g_view;

void set_shader_cache(const char* folder);  // compiled programs are kept here (made if missing); before any Renderer
void set_loading_hook(void (*hook)());  // called often while a Renderer is being built: keep the console awake here

// Quads over an empty screen: the menus, before any level is loaded. Frees its pictures when it goes.
class Screen2D {
public:
    explicit Screen2D(const Vfs& vfs);
    ~Screen2D();
    void draw(const std::vector<HudQuad>& quads, int w, int h);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace obf
