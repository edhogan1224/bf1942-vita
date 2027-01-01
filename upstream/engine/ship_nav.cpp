#include "ship_nav.h"

#include <cstdio>

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

namespace obf {

namespace {
// shortcut: ours. A soldier steps up 0.45 m, needs 1.7 m of headroom, and leaves a ship where nothing of it lies below
// the side (to the sea, or a boat alongside); the original's soldier sizes and its bots' ship rules are unread.
constexpr float kStep = 0.38f, kHead = 1.7f, kSample = 0.25f;  // kStep: under the soldier's 0.4 m step up (Jolt's ExtendedUpdate default), which 0.45 m steps were not
}  // namespace

ShipNav ship_nav(const std::vector<float>& tris, const std::vector<float>& ladders) {
    ShipNav g;
    if (tris.size() < 9) return g;
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        if (!std::isfinite(tris[i]) || !std::isfinite(tris[i + 2])) continue;
        lo[0] = std::min(lo[0], tris[i]), hi[0] = std::max(hi[0], tris[i]);
        lo[1] = std::min(lo[1], tris[i + 2]), hi[1] = std::max(hi[1], tris[i + 2]);
    }
    if (!(hi[0] > lo[0]) || !(hi[1] > lo[1]) || hi[0] - lo[0] > 600 || hi[1] - lo[1] > 600) return g;
    g.x0 = lo[0] - 2 * g.cell, g.z0 = lo[1] - 2 * g.cell;
    g.nx = static_cast<int>(std::ceil((hi[0] - g.x0) / g.cell)) + 3, g.nz = static_cast<int>(std::ceil((hi[1] - g.z0) / g.cell)) + 3;
    const size_t cells = static_cast<size_t>(g.nx) * static_cast<size_t>(g.nz);
    // Every face sampled every 25 cm: upward faces are floors (and solid to those above), all faces are solid.
    // The samples lie in three flat lists, counted first and then filled: a list of its own for each cell took far more
    // than the samples themselves, and the Vita ran out of memory on every map with a big ship (2026-12-24).
    // Built a strip of rows at a time (with two rows to each side, which the wall and exit tests look at): a carrier's
    // samples all at once are 70 MiB, and the Vita ran out of memory on every map with a big ship (2026-12-24).
    g.first.assign(cells + 1, 0);
    std::vector<uint8_t> close;
    for (int b0 = 0; b0 < g.nz; b0 += 24) {
        const int b1 = std::min(g.nz, b0 + 24), m0 = std::max(0, b0 - 2), m1 = std::min(g.nz, b1 + 2);
        const size_t lbase = static_cast<size_t>(m0) * static_cast<size_t>(g.nx), lcells = static_cast<size_t>(m1 - m0) * static_cast<size_t>(g.nx);
        auto each = [&](const auto& put) {
            for (size_t t = 0; t + 8 < tris.size(); t += 9) {
                const float* a = &tris[t];
                const float* b = a + 3;
                const float* c = a + 6;
                const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (!(nl > 1e-8f) || !std::isfinite(nl)) continue;
                if (const float zl = (std::min({a[2], b[2], c[2]}) - g.z0) / g.cell, zh = (std::max({a[2], b[2], c[2]}) - g.z0) / g.cell; zh < static_cast<float>(m0) - 1 || zl > static_cast<float>(m1) + 1) continue;
                const bool up = std::fabs(n[1]) / nl > 0.7f;  // either winding: the files' faces are not all outward
                float e = 0;
                for (int k = 0; k < 3; ++k) {
                    const float* p = a + 3 * k;
                    const float* q = a + 3 * ((k + 1) % 3);
                    e = std::max(e, std::hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]));
                }
                const int s = std::clamp(static_cast<int>(std::ceil(e / kSample)), 1, 1200);
                for (int i = 0; i <= s; ++i)
                    for (int j = 0; i + j <= s; ++j) {
                        const float fa = static_cast<float>(i) / static_cast<float>(s), fb = static_cast<float>(j) / static_cast<float>(s);
                        const float x = a[0] + fa * u[0] + fb * v[0], y = a[1] + fa * u[1] + fb * v[1], z = a[2] + fa * u[2] + fb * v[2];
                        const int cx = static_cast<int>((x - g.x0) / g.cell), cz = static_cast<int>((z - g.z0) / g.cell);
                        if (cx < 0 || cz < m0 || cx >= g.nx || cz >= m1) continue;
                        const size_t ci = static_cast<size_t>(cz - m0) * static_cast<size_t>(g.nx) + static_cast<size_t>(cx);
                        put(ci, x, y, z, up);
                    }
            }
        };
        struct Flat {  // per cell ci, its values in [first[ci], first[ci + 1])
            std::vector<uint32_t> first;
            std::vector<float> v;
            struct Span {
                float* b;
                float* e;
                float* begin() const { return b; }
                float* end() const { return e; }
                size_t size() const { return static_cast<size_t>(e - b); }
                float& operator[](size_t i) const { return b[i]; }
            };
            Span operator[](size_t ci) { return {v.data() + first[ci], v.data() + first[ci + 1]}; }
        };
        Flat solid, floor, wall;  // wall: x, z, y of the samples of faces that are not floors
        solid.first.assign(lcells + 1, 0), floor.first.assign(lcells + 1, 0), wall.first.assign(lcells + 1, 0);
        each([&](size_t ci, float, float, float, bool up) { ++solid.first[ci + 1], up ? ++floor.first[ci + 1] : wall.first[ci + 1] += 3; });
        for (Flat* f : {&solid, &floor, &wall}) {
            for (size_t ci = 0; ci < lcells; ++ci) f->first[ci + 1] += f->first[ci];
            f->v.resize(f->first[lcells]);
        }
        {
            std::vector<uint32_t> at[3] = {solid.first, floor.first, wall.first};  // where each cell's next value goes
            each([&](size_t ci, float x, float y, float z, bool up) {
                solid.v[at[0][ci]++] = y;
                if (up) floor.v[at[1][ci]++] = y;
                else wall.v[at[2][ci]] = x, wall.v[at[2][ci] + 1] = z, wall.v[at[2][ci] + 2] = y, at[2][ci] += 3;
            });
        }
        g.work_bytes = std::max(g.work_bytes, (solid.v.size() + floor.v.size() + wall.v.size()) * sizeof(float) + 6 * (lcells + 1) * sizeof(uint32_t));
        for (size_t ci = 0; ci < lcells; ++ci) {  // sorted here for the whole strip: `blocked` looks at the rows beside too
            auto s = solid[ci];
            std::sort(s.begin(), s.end());
        }
        auto blocked = [&](size_t ci, float from, float to) {  // something solid strictly between the two heights
            const auto s = solid[ci - lbase];
            auto it = std::upper_bound(s.begin(), s.end(), from);
            return it != s.end() && *it < to;
        };
        for (size_t ci = static_cast<size_t>(b0) * static_cast<size_t>(g.nx); ci < static_cast<size_t>(b1) * static_cast<size_t>(g.nx); ++ci) {
            auto f = floor[ci - lbase];
            std::sort(f.begin(), f.end());
            g.first[ci] = static_cast<int>(g.level.size());
            for (size_t k = 0; k < f.size();) {  // a level: the top of floor samples within 15 cm of each other
                size_t e = k;
                while (e + 1 < f.size() && f[e + 1] - f[e] < 0.15f) ++e;
                const float h = f[e];
                // Room to stand, and nothing at body height within 32 cm of the cell's centre (a soldier is 30 cm round).
                bool room = !blocked(ci, h + 0.3f, h + kHead);
                const int cx = static_cast<int>(ci % static_cast<size_t>(g.nx)), cz = static_cast<int>(ci / static_cast<size_t>(g.nx));
                const float px = g.x0 + (static_cast<float>(cx) + 0.5f) * g.cell, pz = g.z0 + (static_cast<float>(cz) + 0.5f) * g.cell;
                float near = 1e9f;  // nearest wall at body height
                for (int oz = -2; oz <= 2 && room; ++oz)
                    for (int ox = -2; ox <= 2; ++ox) {
                        const int bx = cx + ox, bz = cz + oz;
                        if (bx < 0 || bz < 0 || bx >= g.nx || bz >= g.nz) continue;
                        if (bz < m0 || bz >= m1) continue;
                        const auto w = wall[static_cast<size_t>(bz - m0) * static_cast<size_t>(g.nx) + static_cast<size_t>(bx)];
                        for (size_t k = 0; k + 2 < w.size(); k += 3)
                            if (w[k + 2] > h + kStep && w[k + 2] < h + kHead) near = std::min(near, (w[k] - px) * (w[k] - px) + (w[k + 1] - pz) * (w[k + 1] - pz));
                    }
                room = room && near > 0.32f * 0.32f;
                if (room) g.level.push_back(h), close.push_back(near < 0.6f * 0.6f);
                k = e + 1;
            }
        }
        g.first[static_cast<size_t>(b1) * static_cast<size_t>(g.nx)] = static_cast<int>(g.level.size());
        g.exit.resize(g.level.size(), 0);
        const int dx[4] = {1, -1, 0, 0}, dz[4] = {0, 0, 1, -1};
        for (int cz = b0; cz < b1; ++cz)
            for (int cx = 0; cx < g.nx; ++cx) {
                const size_t ci = static_cast<size_t>(cz) * static_cast<size_t>(g.nx) + static_cast<size_t>(cx);
                for (int n = g.first[ci]; n < g.first[ci + 1]; ++n) {
                    const float h = g.level[static_cast<size_t>(n)];
                    for (int k = 0; k < 4; ++k) {
                        const int bx = cx + dx[k], bz = cz + dz[k];
                        if (bx < 0 || bz < 0 || bx >= g.nx || bz >= g.nz) {
                            g.exit[static_cast<size_t>(n)] = static_cast<uint8_t>(k + 1);
                            continue;
                        }
                        const size_t bi = static_cast<size_t>(bz) * static_cast<size_t>(g.nx) + static_cast<size_t>(bx);
                        if (!blocked(bi, h + kStep, h + kHead) && !g.exit[static_cast<size_t>(n)] && !blocked(bi, -1e30f, h + kHead)) g.exit[static_cast<size_t>(n)] = static_cast<uint8_t>(k + 1);
                    }
                }
            }
    }
    g.tight = std::move(close);
    // Ladders: the node nearest its box (within 1.5 m round it) at its foot (0.5 m below to 0.8 m above the box's
    // bottom) and at its top (1.5 m below to 0.3 m above the box's top: rails rise above the floor they reach) are joined.
    g.links.assign(g.level.size(), {});
    for (size_t k = 0; k + 5 < ladders.size(); k += 6) {
        const float* lo = &ladders[k];
        const float* hi = lo + 3;
        auto near = [&](float y, float below, float above) {
            int best = -1;
            float bd = 1e9f;
            const int x0c = static_cast<int>((lo[0] - 1.5f - g.x0) / g.cell), x1c = static_cast<int>((hi[0] + 1.5f - g.x0) / g.cell);
            const int z0c = static_cast<int>((lo[2] - 1.5f - g.z0) / g.cell), z1c = static_cast<int>((hi[2] + 1.5f - g.z0) / g.cell);
            for (int cz = std::max(0, z0c); cz <= std::min(g.nz - 1, z1c); ++cz)
                for (int cx = std::max(0, x0c); cx <= std::min(g.nx - 1, x1c); ++cx) {
                    const size_t ci = static_cast<size_t>(cz) * static_cast<size_t>(g.nx) + static_cast<size_t>(cx);
                    const float px = g.x0 + (static_cast<float>(cx) + 0.5f) * g.cell, pz = g.z0 + (static_cast<float>(cz) + 0.5f) * g.cell;
                    const float ox = px - std::clamp(px, lo[0], hi[0]), oz = pz - std::clamp(pz, lo[2], hi[2]);
                    for (int n = g.first[ci]; n < g.first[ci + 1]; ++n) {
                        const float dy = std::fabs(g.level[static_cast<size_t>(n)] - y);
                        if (g.level[static_cast<size_t>(n)] < y - below || g.level[static_cast<size_t>(n)] > y + above) continue;
                        const float d = dy + std::sqrt(ox * ox + oz * oz);
                        if (d < bd) bd = d, best = n;
                    }
                }
            return best;
        };
        const int a = near(lo[1], 0.5f, 0.8f), b = near(hi[1], 1.5f, 0.3f);
        if (a >= 0 && b >= 0 && a != b) g.links[static_cast<size_t>(a)].push_back(b), g.links[static_cast<size_t>(b)].push_back(a), ++g.ladders;
    }
    return g;
}

int ShipNav::cell_of(int n) const {
    auto it = std::upper_bound(first.begin(), first.end(), n);
    return static_cast<int>(it - first.begin()) - 1;
}
float ShipNav::node_x(int n) const { return x0 + (static_cast<float>(cell_of(n) % nx) + 0.5f) * cell; }
float ShipNav::node_z(int n) const { return z0 + (static_cast<float>(cell_of(n) / nx) + 0.5f) * cell; }

int ShipNav::node_at(float x, float y, float z) const {
    const int cx = static_cast<int>(std::floor((x - x0) / cell)), cz = static_cast<int>(std::floor((z - z0) / cell));
    int best = -1;
    float bd = 1e9f;
    for (int ox = -1; ox <= 1; ++ox)  // its own cell first, then the neighbours (a capsule's centre beside a wall)
        for (int oz = -1; oz <= 1; ++oz) {
            const int bx = cx + ox, bz = cz + oz;
            if (bx < 0 || bz < 0 || bx >= nx || bz >= nz) continue;
            const size_t ci = static_cast<size_t>(bz) * static_cast<size_t>(nx) + static_cast<size_t>(bx);
            for (int n = first[ci]; n < first[ci + 1]; ++n) {
                const float h = level[static_cast<size_t>(n)];
                if (h < y - 1.2f || h > y + 0.3f) continue;  // a floor 0.4 m over its feet is not where it stands (stood in a gap below one, it walked into its edge)
                const float d = std::fabs(h - y) + (ox || oz ? 1.0f : 0.0f);
                if (d < bd) bd = d, best = n;
            }
        }
    return best;
}

bool ShipNav::path(int from, float gx, float gz, std::vector<float>& out, float off[2], const std::vector<float>& boxes) const {
    auto in_box = [&](float x, float z) {
        for (size_t k = 0; k + 5 < boxes.size(); k += 6) {
            const float dx = x - boxes[k], dz = z - boxes[k + 1], a = dx * boxes[k + 2] + dz * boxes[k + 3], s = dz * boxes[k + 2] - dx * boxes[k + 3];
            if (std::fabs(a) < boxes[k + 4] + 0.4f && std::fabs(s) < boxes[k + 5] + 0.4f) return true;
        }
        return false;
    };
    out.clear(), off[0] = off[1] = 0;
    if (from < 0 || static_cast<size_t>(from) >= level.size()) return false;
    std::vector<float> dist(level.size(), 1e30f);
    std::vector<int> prev(level.size(), -1);
    using Q = std::pair<float, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
    dist[static_cast<size_t>(from)] = 0, q.push({0, from});
    // Best end: on board, the node nearest the goal (within 3 m of it); off board, the exit whose walk plus straight
    // distance to the goal is least.
    int on = -1, ex = -1;
    float on_d = 9, ex_cost = 1e30f;
    bool aboard = false;  // some floor within 3 m of the goal: it is on the ship, and no exit will do
    {
        const int gcx = static_cast<int>(std::floor((gx - x0) / cell)), gcz = static_cast<int>(std::floor((gz - z0) / cell));
        for (int ox = -6; ox <= 6 && !aboard; ++ox)
            for (int oz = -6; oz <= 6 && !aboard; ++oz) {
                const int bx = gcx + ox, bz = gcz + oz;
                if (bx < 0 || bz < 0 || bx >= nx || bz >= nz) continue;
                const size_t ci = static_cast<size_t>(bz) * static_cast<size_t>(nx) + static_cast<size_t>(bx);
                aboard = first[ci + 1] > first[ci];
            }
    }
    // No exit lies nearer the goal than the grid's own rectangle does: what an exit not yet reached costs at least.
    const float fx = std::max({x0 - gx, gx - (x0 + static_cast<float>(nx) * cell), 0.0f}), fz = std::max({z0 - gz, gz - (z0 + static_cast<float>(nz) * cell), 0.0f});
    const float far = std::hypot(fx, fz);
    const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!q.empty()) {
        auto [d, n] = q.top();
        q.pop();
        if (d > dist[static_cast<size_t>(n)]) continue;
        const int ci = cell_of(n), cx = ci % nx, cz = ci / nx;
        const float x = x0 + (static_cast<float>(cx) + 0.5f) * cell, z = z0 + (static_cast<float>(cz) + 0.5f) * cell, h = level[static_cast<size_t>(n)];
        const float g2 = (x - gx) * (x - gx) + (z - gz) * (z - gz);
        if (g2 < on_d) on_d = g2, on = n;
        if (!aboard && exit[static_cast<size_t>(n)] && d + std::sqrt(g2) < ex_cost) ex_cost = d + std::sqrt(g2), ex = n;
        // Nothing better than the best exit can still be found beyond it. (Was d > ex_cost alone: with a goal 500 m off
        // that never held and every search went over the whole ship.)
        if (!aboard && d + far > ex_cost) break;
        if (aboard && g2 <= 0.5f * cell * cell) break;  // the goal's own place: none is nearer
        for (int k = 0; k < 8; ++k) {
            const int bx = cx + dx[k], bz = cz + dz[k];
            if (bx < 0 || bz < 0 || bx >= nx || bz >= nz) continue;
            auto has = [&](int qx, int qz, float at) {  // a level within a step of `at` in that cell
                const size_t qi = static_cast<size_t>(qz) * static_cast<size_t>(nx) + static_cast<size_t>(qx);
                int best = -1;
                for (int m = first[qi]; m < first[qi + 1]; ++m)
                    if (std::fabs(level[static_cast<size_t>(m)] - at) <= kStep && (best < 0 || std::fabs(level[static_cast<size_t>(m)] - at) < std::fabs(level[static_cast<size_t>(best)] - at))) best = m;
                return best;
            };
            const int m = has(bx, bz, h);
            // Into a parked aircraft's box no, out of one yes (it may have stood beside it when the route was planned).
            if (m < 0 || (in_box(x0 + (static_cast<float>(bx) + 0.5f) * cell, z0 + (static_cast<float>(bz) + 0.5f) * cell) && !in_box(x, z))) continue;
            if (k >= 4 && (has(cx + dx[k], cz, h) < 0 || has(cx, cz + dz[k], h) < 0)) continue;  // no cutting a corner
            const float step = (k >= 4 ? 1.4142f : 1.0f) * cell * (tight[static_cast<size_t>(m)] ? 3.0f : 1.0f);
            if (d + step < dist[static_cast<size_t>(m)]) dist[static_cast<size_t>(m)] = d + step, prev[static_cast<size_t>(m)] = n, q.push({d + step, m});
        }
        if (!links.empty())
            for (int m : links[static_cast<size_t>(n)]) {  // up or down a ladder: its height, twice over (2.5 m/s against 4 walking)
                const float step = 2 * std::fabs(level[static_cast<size_t>(m)] - h) + 1;
                if (d + step < dist[static_cast<size_t>(m)]) dist[static_cast<size_t>(m)] = d + step, prev[static_cast<size_t>(m)] = n, q.push({d + step, m});
            }
    }
    const int end = aboard ? on : on >= 0 && on_d < 9 ? on : ex;
    if (end < 0) return false;
    std::vector<int> chain;
    for (int n = end; n >= 0; n = prev[static_cast<size_t>(n)]) chain.push_back(n);
    std::reverse(chain.begin(), chain.end());
    for (int n : chain) out.insert(out.end(), {node_x(n), level[static_cast<size_t>(n)], node_z(n)});
    if (end == ex && end != on) {
        static const float ox[4] = {1, -1, 0, 0}, oz[4] = {0, 0, 1, -1};
        const int k = exit[static_cast<size_t>(end)] - 1;
        off[0] = ox[k], off[1] = oz[k];
    }
    return true;
}

uint32_t ship_nav_key(const std::vector<float>& tris, const std::vector<float>& ladders) {
    uint32_t h = 2166136261u ^ 3u;  // the number: the file's layout and the builder's rules; raise it when either changes
    auto over = [&](const std::vector<float>& v) {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
        for (size_t i = 0, n = v.size() * sizeof(float); i < n; ++i) h = (h ^ p[i]) * 16777619u;
        h = (h ^ static_cast<uint32_t>(v.size())) * 16777619u;
    };
    over(tris), over(ladders);
    return h;
}

namespace {
template <class T>
bool put(std::FILE* f, const std::vector<T>& v) {
    const uint32_t n = static_cast<uint32_t>(v.size());
    return std::fwrite(&n, 4, 1, f) == 1 && (n == 0 || std::fwrite(v.data(), sizeof(T), n, f) == n);
}
template <class T>
bool get(std::FILE* f, std::vector<T>& v, uint32_t most) {
    uint32_t n = 0;
    if (std::fread(&n, 4, 1, f) != 1 || n > most) return false;
    v.resize(n);
    return n == 0 || std::fread(v.data(), sizeof(T), n, f) == n;
}
}  // namespace

bool ship_nav_save(const ShipNav& g, const std::string& file, uint32_t key) {
    std::FILE* f = std::fopen(file.c_str(), "wb");
    if (!f) return false;
    std::vector<int> link;  // node, count, the nodes; for the few nodes a ladder joins
    for (size_t n = 0; n < g.links.size(); ++n)
        if (!g.links[n].empty()) {
            link.push_back(static_cast<int>(n)), link.push_back(static_cast<int>(g.links[n].size()));
            link.insert(link.end(), g.links[n].begin(), g.links[n].end());
        }
    const float fl[3] = {g.cell, g.x0, g.z0};
    const int in[4] = {g.nx, g.nz, g.ladders, g.links.empty() ? 0 : 1};
    bool ok = std::fwrite(&key, 4, 1, f) == 1 && std::fwrite(fl, 4, 3, f) == 3 && std::fwrite(in, 4, 4, f) == 4;
    ok = ok && put(f, g.first) && put(f, g.level) && put(f, g.exit) && put(f, g.tight) && put(f, link);
    const uint32_t end = key ^ 0x5a5a5a5au;  // a file cut short is not taken
    ok = ok && std::fwrite(&end, 4, 1, f) == 1;
    ok = std::fclose(f) == 0 && ok;
    if (!ok) std::remove(file.c_str());
    return ok;
}

bool ship_nav_load(ShipNav& g, const std::string& file, uint32_t key) {
    std::FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) return false;
    ShipNav s;
    uint32_t k = 0, end = 0;
    float fl[3];
    int in[4];
    std::vector<int> link;
    constexpr uint32_t kMost = 4u << 20;
    bool ok = std::fread(&k, 4, 1, f) == 1 && k == key && std::fread(fl, 4, 3, f) == 3 && std::fread(in, 4, 4, f) == 4;
    ok = ok && get(f, s.first, kMost) && get(f, s.level, kMost) && get(f, s.exit, kMost) && get(f, s.tight, kMost) && get(f, link, kMost);
    ok = ok && std::fread(&end, 4, 1, f) == 1 && end == (key ^ 0x5a5a5a5au);
    std::fclose(f);
    if (!ok) return false;
    s.cell = fl[0], s.x0 = fl[1], s.z0 = fl[2], s.nx = in[0], s.nz = in[1], s.ladders = in[2];
    const size_t nodes = s.level.size();
    if (s.nx <= 0 || s.nz <= 0 || s.first.size() != static_cast<size_t>(s.nx) * static_cast<size_t>(s.nz) + 1 || s.exit.size() != nodes || s.tight.size() != nodes) return false;
    for (size_t c = 0; c < s.first.size(); ++c)
        if (s.first[c] < 0 || static_cast<size_t>(s.first[c]) > nodes || (c && s.first[c] < s.first[c - 1])) return false;
    if (in[3]) s.links.resize(nodes);
    for (size_t i = 0; i + 1 < link.size();) {
        const int n = link[i], count = link[i + 1];
        if (!in[3] || n < 0 || static_cast<size_t>(n) >= nodes || count < 0 || i + 2 + static_cast<size_t>(count) > link.size()) return false;
        for (int c = 0; c < count; ++c) {
            if (link[i + 2 + static_cast<size_t>(c)] < 0 || static_cast<size_t>(link[i + 2 + static_cast<size_t>(c)]) >= nodes) return false;
            s.links[static_cast<size_t>(n)].push_back(link[i + 2 + static_cast<size_t>(c)]);
        }
        i += 2 + static_cast<size_t>(count);
    }
    g = std::move(s);
    return true;
}

}  // namespace obf
