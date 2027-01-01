// Placed objects -> meshes with world transforms. Rules: docs/formats/con.md "Object placement".
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "con_script.h"
#include "mat.h"

namespace obf {

struct DrawItem {
    std::string mesh;  // VFS path of a .sm or .tm file
    Mat4 world;
    // AnimatedMesh only: .skn path, skeleton (.ske) and animation state, inherited from the owning templates.
    std::string skin, skeleton;
    std::vector<std::string> states;  // by setAnimationState index (soldiers: 0 lower body, 1 upper body)
    std::string lightmap;  // static .sm only: <level>/objectlightmaps/<file>_<x>-<y>-<z>.tga, if present
    std::string owner;     // lower-case name of the object template that holds the geometry
    bool spawned = false;  // placed by an ObjectSpawner (a vehicle), not part of the static level
    int spawn = -1;        // index into build_scene's spawn points, if spawned
    std::string bone;      // skeleton bone it follows: bindToSkeletonPart / useSkeletonPartAsMain (hand weapons)
    // Detail by distance from the camera, as the game's files set it (docs/formats/con_script.md, LOD).
    std::vector<float> lods;         // the geometry's setLodDistance by level: level i from lods[i] metres on
    float billboard = 0;             // .tm: from this distance on drawn as its flat picture (treemesh/billboards); 0 never
    float from = 0, to = 1e9f;       // shown only at these distances from `centre` (a LodObject with a DistanceSelector)
    float centre[3] = {};
    float uv_shift[2] = {};          // added to the texture coordinates (a tank's moving track)
    bool again = false;              // another view of what an earlier item already is (a building's outside): no collision
};
// Whether an item is shown to a camera at this place, and the level of its mesh to draw (0: the most detailed). zoom: 1, or
// less when looking through a scope, where things are as large as from nearer.
bool shown_at(const DrawItem& item, float x, float y, float z, float zoom = 1);
size_t level_at(const DrawItem& item, float distance, float zoom = 1);

// What an ObjectSpawner places (the template its team would get) and where.
struct SpawnPoint {
    std::string name;
    Mat4 world;
    int team = 0;  // teamOnVehicle 1: the spawner's team (setTeam) owns what it places, its spawn points included
    std::string label;  // the spawner instance's setName (lower case): objective targets
    float min_delay = -1, max_delay = -1;  // the spawner's MinSpawnDelay / MaxSpawnDelay (or SpawnDelay), s; -1 none
    float lost_time = -1, lost_far = 0, lost_damage = 0;  // TimeToLive, Distance, DamageWhenLost; see Game::respawn_vehicles
    std::vector<std::string> others;  // what the spawner places for the other owners of its flag (setObjectTemplate)
};

// skipped counts what could not be drawn, by reason ("treemesh", "missing template", ...).
// hide: child templates to leave out (lower-case name), e.g. first-person soldier parts.
// spawns: if given, receives every ObjectSpawner's placement (DrawItem::spawn indexes it).
std::vector<DrawItem> build_scene(const Con& con, const Vfs& vfs, std::map<std::string, int>& skipped,
                                  const std::function<bool(const std::string&)>& hide = nullptr,
                                  std::vector<SpawnPoint>* spawns = nullptr);

// Extra local transform of a template node (a moving part), by lower-case template name and the how-many-th visit of
// that name in pre-order (0 for the first). Applied after the node's setPosition / setRotation, so children follow.
using JointFn = std::function<Mat4(const std::string& name, int occurrence)>;
// One template tree (e.g. a vehicle) placed at world, without a level instance. ObjectSpawners inside it (a
// destroyer's landing craft) are not followed: what they place is a vehicle of its own.
std::vector<DrawItem> build_object(const Con& con, const Vfs& vfs, const std::string& name, const Mat4& world,
                                   std::map<std::string, int>& skipped, const JointFn& joint = nullptr,
                                   const std::function<bool(const std::string&)>& hide = nullptr, bool wreck = false);
// The same tree prepared for placing it every frame: its moving nodes (parents first) and, per draw item of build_object,
// the node it hangs from. A node's world = parent's world (or the object's) * local * joint; an item's = node's * local.
struct Rig {
    struct Node {
        int parent;  // -1: the object
        Mat4 local;
        std::string name;
        int occurrence;
        int joint = -1;  // free for the caller
    };
    struct Part {
        int node;
        Mat4 local;
        std::string owner;
    };
    std::vector<Node> nodes;
    std::vector<Part> parts;
    std::vector<Part> marks;  // FireArms templates, with or without a mesh: where each sits
};
Rig build_rig(const Con& con, const Vfs& vfs, const std::string& name, std::map<std::string, int>& skipped,
              const std::function<bool(const std::string& name, int occurrence)>& moves);
// "x/y/z" -> 3 floats; atof semantics, missing parts are 0.
void parse_vec3(const std::string& s, float out[3]);

}  // namespace obf
