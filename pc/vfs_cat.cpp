// Reads the game's files out of its archives: vfs_cat <BF1942_DIR> <mod> (ls <prefix> | grep <text> <prefix> | <path>...)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <cstdlib>
#include <string>

#include <map>

#include "sm.h"
#include "vfs.h"

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "usage: vfs_cat <BF1942_DIR> <mod> (ls <prefix> | grep <text> <prefix> | <path>...)\n"), 1;
    obf::Vfs vfs;
    vfs.mount_mod(argv[1], argv[2]);
    if (!std::strcmp(argv[3], "ls") && argc > 4) {
        for (const std::string& p : vfs.paths(obf::Vfs::key(argv[4]))) std::printf("%s\n", p.c_str());
        return 0;
    }
    if (!std::strcmp(argv[3], "smline") && argc >= 7) {  // <mesh> <x> <z>: every collision face a vertical line through that place of the model meets
        const obf::SmMesh m = obf::sm_parse(vfs.read(obf::Vfs::key(argv[4])));
        const float px = static_cast<float>(std::atof(argv[5])), pz = static_cast<float>(std::atof(argv[6]));
        for (size_t c = 0; c < m.collision.size(); ++c) {
            const auto& cm = m.collision[c];
            auto V = [&](size_t f, size_t k, size_t a) { return cm.vertices[static_cast<size_t>(cm.faces[f * 3 + k]) * 3 + a]; };
            std::vector<std::pair<float, std::string>> hits;
            for (size_t g = 0; g < cm.material.size(); ++g) {
                const float ax = V(g, 0, 0), az = V(g, 0, 2);
                const float bx = V(g, 1, 0), bz = V(g, 1, 2);
                const float cx = V(g, 2, 0), cz = V(g, 2, 2);
                const float d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
                if (std::fabs(d) < 1e-6f) continue;
                const float l1 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / d;
                const float l2 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / d;
                if (l1 < 0 || l2 < 0 || 1 - l1 - l2 < 0) continue;
                // d's sign is the winding seen from above; the roofs' sign is the one that looks up (see sm99)
                char t[80];
                std::snprintf(t, sizeof t, "material %d, wound %s", cm.material[g], d > 0 ? "+" : "-");
                hits.push_back({l1 * V(g, 0, 1) + l2 * V(g, 1, 1) + (1 - l1 - l2) * V(g, 2, 1), t});
            }
            std::sort(hits.begin(), hits.end());
            std::printf("block %zu at %.1f / %.1f:", c, static_cast<double>(px), static_cast<double>(pz));
            for (auto& [y, t] : hits) std::printf("  %.2f (%s)", static_cast<double>(y), t.c_str());
            std::printf("\n");
        }
        return 0;
    }
    if (!std::strcmp(argv[3], "smmap") && argc >= 6) {  // <mesh> <cell m> [block]: the model from above, a letter per cell
        const obf::SmMesh m = obf::sm_parse(vfs.read(obf::Vfs::key(argv[4])));
        const float cell = static_cast<float>(std::atof(argv[5]));
        const size_t c = argc >= 7 ? static_cast<size_t>(std::atoi(argv[6])) : m.collision.size() - 1;
        const auto& cm = m.collision.at(c);
        auto V = [&](size_t f, size_t k, size_t a) { return cm.vertices[static_cast<size_t>(cm.faces[f * 3 + k]) * 3 + a]; };
        std::printf("%s block %zu, x from %.1f rightwards, z from %.1f downwards, %.1f m a letter\n", argv[4], c, static_cast<double>(m.bbox[0]), static_cast<double>(m.bbox[5]), static_cast<double>(cell));
        std::printf("  # kill face under a top   o kill face open to the sky   = floor under a top, no kill face   _ floor open to the sky   ^ a top only   . nothing\n");
        for (float pz = m.bbox[5] - cell / 2; pz > m.bbox[2]; pz -= cell) {
            std::printf("%6.1f ", static_cast<double>(pz));
            for (float px = m.bbox[0] + cell / 2; px < m.bbox[3]; px += cell) {
                bool kill = false;
                float ky = 0, lowest = 1e9f, highest = -1e9f;
                int n = 0;
                for (size_t g = 0; g < cm.material.size(); ++g) {
                    const float ax = V(g, 0, 0), az = V(g, 0, 2);
                    const float bx = V(g, 1, 0), bz = V(g, 1, 2);
                    const float cx = V(g, 2, 0), cz = V(g, 2, 2);
                    const float d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
                    if (std::fabs(d) < 1e-6f) continue;
                    const float l1 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / d;
                    const float l2 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / d;
                    if (l1 < 0 || l2 < 0 || 1 - l1 - l2 < 0) continue;
                    const float y = l1 * V(g, 0, 1) + l2 * V(g, 1, 1) + (1 - l1 - l2) * V(g, 2, 1);
                    if (cm.material[g] == 99) { kill = true, ky = y; continue; }
                    ++n, lowest = std::min(lowest, y), highest = std::max(highest, y);
                }
                const bool top = n > 0 && highest > (kill ? ky : lowest) + 1.0f;
                std::putchar(kill ? (top ? '#' : 'o') : n == 0 ? '.' : n == 1 ? (highest > 0 ? '^' : '_') : top ? '=' : '_');
            }
            std::putchar('\n');
        }
        return 0;
    }
    if (!std::strcmp(argv[3], "smray") && argc >= 11) {  // <mesh> x0 y0 z0 x1 y1 z1 [block]: the collision faces a straight line meets, in order
        const obf::SmMesh m = obf::sm_parse(vfs.read(obf::Vfs::key(argv[4])));
        float a[3], b[3];
        for (int k = 0; k < 3; ++k) a[k] = static_cast<float>(std::atof(argv[5 + k])), b[k] = static_cast<float>(std::atof(argv[8 + k]));
        const size_t c = argc >= 12 ? static_cast<size_t>(std::atoi(argv[11])) : m.collision.size() - 1;
        const auto& cm = m.collision.at(c);
        auto V = [&](size_t f, size_t k, size_t i) { return cm.vertices[static_cast<size_t>(cm.faces[f * 3 + k]) * 3 + i]; };
        const float dir[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        std::vector<std::pair<float, std::string>> hits;
        for (size_t g = 0; g < cm.material.size(); ++g) {
            const float e1[3] = {V(g, 1, 0) - V(g, 0, 0), V(g, 1, 1) - V(g, 0, 1), V(g, 1, 2) - V(g, 0, 2)}, e2[3] = {V(g, 2, 0) - V(g, 0, 0), V(g, 2, 1) - V(g, 0, 1), V(g, 2, 2) - V(g, 0, 2)};
            const float h[3] = {dir[1] * e2[2] - dir[2] * e2[1], dir[2] * e2[0] - dir[0] * e2[2], dir[0] * e2[1] - dir[1] * e2[0]};
            const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
            if (std::fabs(det) < 1e-9f) continue;
            const float sv[3] = {a[0] - V(g, 0, 0), a[1] - V(g, 0, 1), a[2] - V(g, 0, 2)};
            const float u = (sv[0] * h[0] + sv[1] * h[1] + sv[2] * h[2]) / det;
            const float q[3] = {sv[1] * e1[2] - sv[2] * e1[1], sv[2] * e1[0] - sv[0] * e1[2], sv[0] * e1[1] - sv[1] * e1[0]};
            const float v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) / det;
            const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (u < 0 || v < 0 || u + v > 1 || t < 0 || t > 1) continue;
            // det < 0: met from the side the roofs show the sky (checked with a line straight down)
            char text[120];
            std::snprintf(text, sizeof text, "%.2f/%.2f/%.2f material %d met from its %s", static_cast<double>(a[0] + dir[0] * t), static_cast<double>(a[1] + dir[1] * t), static_cast<double>(a[2] + dir[2] * t), cm.material[g], det < 0 ? "front" : "back");
            hits.push_back({t, text});
        }
        std::sort(hits.begin(), hits.end());
        std::printf("block %zu, %zu faces met:\n", c, hits.size());
        for (auto& [t, text] : hits) std::printf("  %s\n", text.c_str());
        return 0;
    }
    if (!std::strcmp(argv[3], "sm99")) {  // each face of material 99: which way it faces, and what the same block has above and below it
        for (int i = 4; i < argc; ++i) {
            const obf::SmMesh m = obf::sm_parse(vfs.read(obf::Vfs::key(argv[i])));
            for (size_t c = 0; c < m.collision.size(); ++c) {
                const auto& cm = m.collision[c];
                auto V = [&](size_t f, size_t k, size_t a) { return cm.vertices[static_cast<size_t>(cm.faces[f * 3 + k]) * 3 + a]; };
                // Which way round the faces are wound: the level faces with nothing over their middle look at the sky.
                float top[2] = {};
                for (size_t f = 0; f < cm.material.size(); ++f) {
                    if (cm.material[f] == 99) continue;
                    const float a1[3] = {V(f, 1, 0) - V(f, 0, 0), V(f, 1, 1) - V(f, 0, 1), V(f, 1, 2) - V(f, 0, 2)}, a2[3] = {V(f, 2, 0) - V(f, 0, 0), V(f, 2, 1) - V(f, 0, 1), V(f, 2, 2) - V(f, 0, 2)};
                    const float ny = a1[2] * a2[0] - a1[0] * a2[2], nx = a1[1] * a2[2] - a1[2] * a2[1], nz = a1[0] * a2[1] - a1[1] * a2[0];
                    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (len < 1e-6f || std::fabs(ny) / len < 0.9f) continue;
                    const float px = (V(f, 0, 0) + V(f, 1, 0) + V(f, 2, 0)) / 3, py = (V(f, 0, 1) + V(f, 1, 1) + V(f, 2, 1)) / 3, pz = (V(f, 0, 2) + V(f, 1, 2) + V(f, 2, 2)) / 3;
                    bool covered = false;
                    for (size_t g = 0; g < cm.material.size() && !covered; ++g) {
                        if (g == f) continue;
                        const float ax = V(g, 0, 0), az = V(g, 0, 2);
                        const float bx = V(g, 1, 0), bz = V(g, 1, 2);
                        const float cx = V(g, 2, 0), cz = V(g, 2, 2);
                        const float d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
                        if (std::fabs(d) < 1e-6f) continue;
                        const float l1 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / d;
                        const float l2 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / d;
                        if (l1 < 0 || l2 < 0 || 1 - l1 - l2 < 0) continue;
                        covered = l1 * V(g, 0, 1) + l2 * V(g, 1, 1) + (1 - l1 - l2) * V(g, 2, 1) > py + 0.01f;
                    }
                    if (!covered) top[ny > 0 ? 0 : 1] += len / 2;
                }
                std::printf("%s block %zu: level faces with nothing over them: %.0f m2 with normal y +1 by this reckoning, %.0f m2 with -1\n", argv[i], c, static_cast<double>(top[0]), static_cast<double>(top[1]));
                for (size_t f = 0; f < cm.material.size(); ++f) {
                    if (cm.material[f] != 99) continue;
                    const float e1[3] = {V(f, 1, 0) - V(f, 0, 0), V(f, 1, 1) - V(f, 0, 1), V(f, 1, 2) - V(f, 0, 2)}, e2[3] = {V(f, 2, 0) - V(f, 0, 0), V(f, 2, 1) - V(f, 0, 1), V(f, 2, 2) - V(f, 0, 2)};
                    const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), area = nl / 2;
                    std::printf("%s block %zu face %zu: area %.0f m2, normal y %.2f, at height %.2f;", argv[i], c, f, static_cast<double>(area), static_cast<double>(nl > 0 ? n[1] / nl : 0), static_cast<double>((V(f, 0, 1) + V(f, 1, 1) + V(f, 2, 1)) / 3));
                    // 16 points inside the face; a vertical line through each against the block's other faces
                    int open_up = 0, open_down = 0, pts = 0;
                    std::map<int, int> above, below;
                    float up_near = 1e9f, up_far = 0, down_near = 1e9f;
                    for (int a = 1; a <= 6; ++a)
                        for (int b = 1; a + b <= 7; ++b) {
                            const float u = static_cast<float>(a) / 8, w = static_cast<float>(b) / 8;
                            const float px = V(f, 0, 0) + e1[0] * u + e2[0] * w;
                            const float py = V(f, 0, 1) + e1[1] * u + e2[1] * w;
                            const float pz = V(f, 0, 2) + e1[2] * u + e2[2] * w;
                            float up = 1e9f, down = 1e9f;
                            int mu = -1, md = -1;
                            for (size_t g = 0; g < cm.material.size(); ++g) {
                                if (cm.material[g] == 99) continue;
                                const float ax = V(g, 0, 0), az = V(g, 0, 2);
                                const float bx = V(g, 1, 0), bz = V(g, 1, 2);
                                const float cx = V(g, 2, 0), cz = V(g, 2, 2);
                                const float d = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
                                if (std::fabs(d) < 1e-6f) continue;
                                const float l1 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / d;
                                const float l2 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / d;
                                const float l3 = 1 - l1 - l2;
                                if (l1 < 0 || l2 < 0 || l3 < 0) continue;
                                const float y = l1 * V(g, 0, 1) + l2 * V(g, 1, 1) + l3 * V(g, 2, 1);
                                if (y >= py && y - py < up) up = y - py, mu = cm.material[g];
                                if (y < py && py - y < down) down = py - y, md = cm.material[g];
                            }
                            ++pts;
                            if (mu < 0) ++open_up; else ++above[mu], up_near = std::min(up_near, up), up_far = std::max(up_far, up);
                            if (md < 0) ++open_down; else ++below[md], down_near = std::min(down_near, down);
                        }
                    std::printf(" of %d points: %d open to the sky", pts, open_up);
                    if (!above.empty()) {
                        std::printf(", above the rest %.2f to %.2f m up:", static_cast<double>(up_near), static_cast<double>(up_far));
                        for (auto& [k, v] : above) std::printf(" material %d x %d", k, v);
                    }
                    std::printf("; %d with nothing below", open_down);
                    if (!below.empty()) {
                        std::printf(", the rest from %.2f m down:", static_cast<double>(down_near));
                        for (auto& [k, v] : below) std::printf(" material %d x %d", k, v);
                    }
                    std::printf("\n");
                }
            }
        }
        return 0;
    }
    if (!std::strcmp(argv[3], "sm")) {  // collision blocks of meshes: faces per material, and the height they span
        for (int i = 4; i < argc; ++i) {
            const obf::SmMesh m = obf::sm_parse(vfs.read(obf::Vfs::key(argv[i])));
            std::printf("%s: box %.1f..%.1f x %.1f..%.1f x %.1f..%.1f\n", argv[i], m.bbox[0], m.bbox[3], m.bbox[1], m.bbox[4], m.bbox[2], m.bbox[5]);
            for (size_t c = 0; c < m.collision.size(); ++c) {
                std::map<int, int> n;
                for (uint16_t k : m.collision[c].material) ++n[k];
                std::printf("  block %zu: %zu faces;", c, m.collision[c].faces.size() / 3);
                for (auto& [k, v] : n) std::printf(" material %d x %d;", k, v);
                std::printf("\n");
                // where the faces of material 99 are (what touches one is destroyed)
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                const auto& cm = m.collision[c];
                for (size_t f = 0; f < cm.material.size(); ++f)
                    if (cm.material[f] == 99)
                        for (size_t k = 0; k < 3; ++k)
                            for (size_t a = 0; a < 3; ++a) {
                                const float x = cm.vertices[static_cast<size_t>(cm.faces[f * 3 + k]) * 3 + a];
                                lo[a] = std::min(lo[a], x), hi[a] = std::max(hi[a], x);
                            }
                if (lo[0] < 1e8f) std::printf("    material 99 spans %.1f..%.1f x %.1f..%.1f x %.1f..%.1f\n", lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
            }
        }
        return 0;
    }
    if (!std::strcmp(argv[3], "grep") && argc > 5) {  // the files under prefix that hold text (case ignored), with the lines
        std::string want = argv[4];
        for (char& c : want) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const std::string& p : vfs.paths(obf::Vfs::key(argv[5]))) {
            const auto d = vfs.read(p);
            std::string s(d.begin(), d.end()), low = s;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (size_t at = low.find(want); at != std::string::npos; at = low.find(want, at + 1)) {
                const size_t a = s.rfind('\n', at) + 1, b = s.find('\n', at);
                std::printf("%s: %s\n", p.c_str(), s.substr(a, b == std::string::npos ? std::string::npos : b - a).c_str());
            }
        }
        return 0;
    }
    for (int i = 3; i < argc; ++i) {
        const auto d = vfs.read(obf::Vfs::key(argv[i]));
        std::fwrite(d.data(), 1, d.size(), stdout);
    }
    return 0;
}
