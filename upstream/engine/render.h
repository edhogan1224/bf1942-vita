// OpenGL 3.3 renderer for the map viewer: terrain, colour tiles, water, sky, static, tree and skinned meshes
// (skinned on the CPU), collision wireframes, tracers. Needs a current GL context.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "con_script.h"
#include "game.h"
#include "hud.h"
#include "scene.h"
#include "terrain.h"
#include "vfs.h"

namespace obf {

class Renderer {
public:
    // Uploads everything the scene uses; scene items must not be added or removed afterwards.
    Renderer(const Vfs& vfs, Con& con, const Heightmap& hm, const TerrainInfo& info, const std::vector<DrawItem>& scene, bool objects);
    ~Renderer();
    // seconds: animation clock; projectiles: 6 floats each (position, velocity), drawn as tracers; sprites: effects.
    void draw(const std::vector<DrawItem>& scene, const Camera& cam, int w, int h, float seconds, bool show_collision,
              const std::vector<float>& projectiles, const std::vector<SoldierView>& soldiers, const std::vector<Sprite>& sprites = {},
              const std::vector<MeshParticle>& fx_meshes = {});
    // Reads now what the first fight would otherwise wait for: the animations these weapons use, effects' textures and
    // meshes. Returns the number of animations held. (The Vita renderer only.)
    size_t preload(const std::vector<std::string>& weapons, const std::vector<std::string>& textures, const std::vector<std::string>& meshes);
    // Screen-space quads over the frame; font_texture: VFS path of the font image (loaded once).
    void hud(const std::vector<HudQuad>& quads, int w, int h, const std::string& font_texture);
    // A file some battle asked for late (an animation .baf or a skeleton .ske): read now. Others are left alone.
    // The Vita's renderer only; elsewhere it is not defined and not called.
    void warm(const std::string& path);
    void save_ppm(const std::string& path, int w, int h) const;
    const float* clear_colour() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace obf
