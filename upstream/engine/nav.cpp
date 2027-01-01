#include "nav.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <queue>
#include <stdexcept>

namespace obf {

NavGrid nav_parse(const std::vector<uint8_t>& d, float world_size) {
    if (d.size() < 32) throw std::runtime_error("path map: truncated header");
    uint32_t h[4];
    std::memcpy(h, d.data(), 16);
    if (h[0] != h[1] || h[3] != 0 || h[0] > 8 || h[2] > 10 || h[0] + h[2] > 13) throw std::runtime_error("path map: unsupported header");
    const uint32_t tiles = 1u << h[0], cells = 1u << h[2], words = cells * cells / 32;
    NavGrid g;
    g.n = static_cast<int>(tiles * cells);
    g.cell = world_size / static_cast<float>(g.n);
    if (!(g.cell > 0) || !std::isfinite(g.cell)) throw std::runtime_error("path map: bad world size");
    g.blocked.assign(static_cast<size_t>(g.n) * g.n, false);
    size_t o = 32, n = static_cast<size_t>(g.n);
    for (uint32_t t = 0; t < tiles * tiles; ++t) {
        if (o + 4 > d.size()) throw std::runtime_error("path map: truncated");
        uint32_t marker;
        std::memcpy(&marker, d.data() + o, 4);
        o += 4;
        size_t tx = t % tiles, tz = t / tiles;
        if (marker == 0xFFFFFFFFu) {  // cells x cells bits, rows of cells / 32 words, bit 0 = lowest x
            if (o + words * 4 > d.size()) throw std::runtime_error("path map: truncated tile");
            for (uint32_t r = 0; r < cells; ++r)
                for (uint32_t wi = 0; wi < cells / 32; ++wi) {
                    uint32_t w;
                    std::memcpy(&w, d.data() + o + (r * (cells / 32) + wi) * 4, 4);
                    for (uint32_t bit = 0; bit < 32 && w; ++bit)
                        if (w >> bit & 1u) g.blocked[(tz * cells + r) * n + tx * cells + wi * 32 + bit] = 1;
                }
            o += words * 4;
        } else if (marker == 1) {  // whole tile blocked
            for (uint32_t r = 0; r < cells; ++r) std::fill_n(g.blocked.begin() + static_cast<std::ptrdiff_t>((tz * cells + r) * n + tx * cells), cells, true);
        } else if (marker != 0) {
            throw std::runtime_error("path map: unknown tile marker");
        }
    }
    if (o != d.size()) throw std::runtime_error("path map: trailing data");
    return g;
}

NavGrid nav_coarse(const NavGrid& g, int f, bool half) {
    NavGrid c;
    if (f < 1 || g.n % f) throw std::runtime_error("nav_coarse: factor must divide the grid");
    c.n = g.n / f, c.cell = g.cell * static_cast<float>(f);
    c.blocked.assign(static_cast<size_t>(c.n) * c.n, false);
    for (int z = 0; z < c.n; ++z)
        for (int x = 0; x < c.n; ++x) {
            int s = 0;
            for (int j = 0; j < f; ++j)
                for (int k = 0; k < f; ++k) s += g.blocked[static_cast<size_t>(z * f + j) * g.n + x * f + k];
            c.blocked[static_cast<size_t>(z) * c.n + x] = half ? s * 2 >= f * f : s * 2 > f * f;
        }
    c.edge.assign(c.blocked.size(), false), c.verge = c.edge;
    auto beside = [&](auto&& hit, int x, int z) {
        for (int j = -1; j <= 1; ++j)
            for (int k = -1; k <= 1; ++k)
                if ((j || k) && hit(x + k, z + j)) return true;
        return false;
    };
    for (int z = 0; z < c.n; ++z)
        for (int x = 0; x < c.n; ++x)
            if (!c.at(x, z) && beside([&](int a, int b) { return c.at(a, b); }, x, z)) c.edge[static_cast<size_t>(z) * c.n + x] = true;
    for (int z = 0; z < c.n; ++z)
        for (int x = 0; x < c.n; ++x)
            if (const size_t i = static_cast<size_t>(z) * c.n + x; !c.blocked[i] && !c.edge[i] &&
                beside([&](int a, int b) { return a >= 0 && b >= 0 && a < c.n && b < c.n && c.edge[static_cast<size_t>(b) * c.n + a]; }, x, z))
                c.verge[i] = true;
    // 4 neighbours are enough: nav_path's diagonals need both side cells free.
    // Filled ring by ring: the rings stay small, where a depth-first list grew to millions of cells on open sea.
    c.area.assign(c.blocked.size(), 0);
    std::vector<int> todo, next;
    for (size_t i = 0, areas = 1; i < c.blocked.size(); ++i) {
        if (c.blocked[i] || c.area[i]) continue;
        const uint16_t number = static_cast<uint16_t>(std::min<size_t>(areas, NavGrid::many));
        c.area[i] = number, todo.assign(1, static_cast<int>(i));
        while (!todo.empty()) {
            next.clear();
            for (int k : todo) {
                int x = k % c.n, z = k / c.n;
                for (auto [nx, nz] : {std::pair(x + 1, z), {x - 1, z}, {x, z + 1}, {x, z - 1}})
                    if (!c.at(nx, nz) && !c.area[static_cast<size_t>(nz) * c.n + nx])
                        c.area[static_cast<size_t>(nz) * c.n + nx] = number, next.push_back(nz * c.n + nx);
            }
            todo.swap(next);
        }
        ++areas;
    }
    return c;
}

namespace {

bool line_free(const NavGrid& g, int x0, int z0, int x1, int z1) {  // cells along the segment, both ends included
    int dx = std::abs(x1 - x0), dz = std::abs(z1 - z0), sx = x0 < x1 ? 1 : -1, sz = z0 < z1 ? 1 : -1, err = dx - dz;
    for (;;) {
        if (g.at(x0, z0)) return false;
        if (x0 == x1 && z0 == z1) return true;
        int e2 = 2 * err;
        if (e2 > -dz && e2 < dx) {  // diagonal step: both side cells must be free (no corner cutting)
            if (g.at(x0 + sx, z0) || g.at(x0, z0 + sz)) return false;
        }
        if (e2 > -dz) err -= dz, x0 += sx;
        if (e2 < dx) err += dx, z0 += sz;
    }
}

}  // namespace

bool nav_clear(const NavGrid& g, float ax, float az, float bx, float bz, float r) {
    if (g.n <= 0) return true;
    const float dx = bx - ax, dz = bz - az, l = std::hypot(dx, dz);
    const float px = l > 1e-4f ? -dz / l * r : 0, pz = l > 1e-4f ? dx / l * r : 0;
    const int steps = std::max(1, static_cast<int>(l / 0.2f));
    auto at = [&](float x, float z) { return g.at(static_cast<int>(std::floor(x / g.cell)), static_cast<int>(std::floor(z / g.cell))); };
    for (int k = 0; k <= steps; ++k) {
        const float f = static_cast<float>(k) / static_cast<float>(steps), x = ax + dx * f, z = az + dz * f;
        if (at(x + px, z + pz) || at(x - px, z - pz) || at(x, z)) return false;
    }
    return true;
}

namespace {

bool nearest_free(const NavGrid& g, int& x, int& z, int far = 8, uint16_t area = 0) {  // area: only there; 0 anywhere
    for (int r = 0; r <= far; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx)
                if ((std::abs(dx) == r || std::abs(dz) == r) && !g.at(x + dx, z + dz) &&
                    (!area || g.area[static_cast<size_t>(z + dz) * g.n + static_cast<size_t>(x + dx)] == area)) return x += dx, z += dz, true;
    return false;
}

// Cost and predecessor of the cells a search touches, in 64 x 64 tiles taken when first touched: two whole arrays were
// 32 MB on a 2048 x 2048 map. The tiles go back to a pool after each search, at most `keep` of them stay allocated.
struct Search {
    static constexpr size_t side = 64, keep = 256;
    struct Tile {
        float cost[side * side];
        int from[side * side];
        uint8_t bad[side * side];
    };
    size_t n = 0, across = 0;
    std::vector<std::unique_ptr<Tile>> tiles, pool;
    std::vector<size_t> used;

    void start(size_t cells) {
        for (size_t t : used) {
            if (pool.size() < keep) pool.push_back(std::move(tiles[t]));
            tiles[t].reset();
        }
        used.clear();
        n = cells, across = (cells + side - 1) / side;
        if (tiles.size() < across * across) tiles.resize(across * across);
    }
    Tile& tile(size_t i) {
        const size_t t = i / n / side * across + i % n / side;
        if (!tiles[t]) {
            if (pool.empty()) tiles[t].reset(new Tile);
            else tiles[t] = std::move(pool.back()), pool.pop_back();
            std::fill_n(tiles[t]->cost, side * side, 1e30f), std::fill_n(tiles[t]->from, side * side, -1), std::fill_n(tiles[t]->bad, side * side, uint8_t{0});
            used.push_back(t);
        }
        return *tiles[t];
    }
    size_t in_tile(size_t i) const { return i / n % side * side + i % n % side; }
    float& cost(size_t i) { return tile(i).cost[in_tile(i)]; }
    int& from(size_t i) { return tile(i).from[in_tile(i)]; }
};

}  // namespace

std::vector<float> nav_path(const NavGrid& g, float ax, float az, float bx, float bz, int max_expand, const std::vector<NavBad>& bad, unsigned taste, float clearance, int tables) {
    if (g.n <= 0 || !std::isfinite(ax + az + bx + bz)) return {};
    auto cellof = [&](float v) { return std::clamp(static_cast<int>(std::floor(v / g.cell)), 0, g.n - 1); };
    int sx = cellof(ax), sz = cellof(az), gx = cellof(bx), gz = cellof(bz);
    if (!nearest_free(g, sx, sz)) return {};
    // Shut in (a doorway the coarse map closed): from the nearest cell within 12 that the goal can be reached from
    if (int x = gx, z = gz; !g.area.empty() && nearest_free(g, x, z)) {
        const uint16_t there = g.area[static_cast<size_t>(z) * g.n + static_cast<size_t>(x)];
        if (int a = sx, b = sz; there != g.area[static_cast<size_t>(sz) * g.n + static_cast<size_t>(sx)] && nearest_free(g, a, b, 12, there)) sx = a, sz = b;
    }
    // The goal: the nearest place to it (30 cells at most) that can be reached from here
    if (const uint16_t here = g.area.empty() ? uint16_t{0} : g.area[static_cast<size_t>(sz) * g.n + static_cast<size_t>(sx)];
        !nearest_free(g, gx, gz, 30, here == NavGrid::many ? uint16_t{0} : here)) return {};
    const size_t n = static_cast<size_t>(g.n), start = static_cast<size_t>(sz) * n + static_cast<size_t>(sx),
                 goal = static_cast<size_t>(gz) * n + static_cast<size_t>(gx);
    if (!g.area.empty() && g.area[start] != g.area[goal]) return {};  // both `many`: search and see
    // Tiles are kept between calls, so a set is not thread-safe. Two sets: the game thread searched (a bot's way to a
    // fixed gun) while the background planner was in here, and the Vita stopped on a write to a tile the other had
    // taken away (Guadalcanal, 2026-12-24).
    static Search sets[2];
    Search& s = sets[tables ? 1 : 0];
    s.start(n);
    for (const NavBad& b : bad)
        for (int z = cellof(b.z - b.r); z <= cellof(b.z + b.r); ++z)
            for (int x = cellof(b.x - b.r); x <= cellof(b.x + b.r); ++x)
                if (const size_t i = static_cast<size_t>(z) * n + static_cast<size_t>(x); i != goal) s.tile(i).bad[s.in_tile(i)] = 1;
    // What a step into a cell costs, per cell of its length
    auto price = [&](size_t i, uint8_t is_bad) {
        float p = g.edge.empty() ? 1.0f : g.edge[i] ? 1.8f : g.verge[i] ? 1.25f : 1.0f;
        if (is_bad) p += 12;
        if (taste) {
            unsigned k = static_cast<unsigned>(i % n >> 3) * 73856093u ^ static_cast<unsigned>(i / n >> 3) * 19349663u ^ taste * 83492791u;
            k ^= k >> 13, k *= 0x5bd1e995u, k ^= k >> 15;
            p *= 1 + 0.35f * static_cast<float>(k & 255) / 255;
        }
        return p;
    };
    using Item = std::pair<float, size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    // 15 % more than the least it can cost: a way at most that much dearer, found without flooding open ground on ties.
    auto h = [&](size_t i) {
        float dx = std::fabs(static_cast<float>(static_cast<int>(i % n) - gx)), dz = std::fabs(static_cast<float>(static_cast<int>(i / n) - gz));
        return 1.15f * (std::max(dx, dz) + 0.41421356f * std::min(dx, dz));  // octile distance
    };
    s.cost(start) = 0, open.push({h(start), start});
    int expanded = 0;
    while (!open.empty() && expanded < max_expand) {
        auto [f, i] = open.top();
        open.pop();
        if (i == goal) break;
        const float here = s.cost(i);
        if (f > here + h(i) + 1e-3f) continue;  // stale entry
        ++expanded;
        int x = static_cast<int>(i % n), z = static_cast<int>(i / n);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if ((!dx && !dz) || g.at(x + dx, z + dz) || (dx && dz && (g.at(x + dx, z) || g.at(x, z + dz)))) continue;
                size_t j = static_cast<size_t>(z + dz) * n + static_cast<size_t>(x + dx);
                Search::Tile& t = s.tile(j);
                const size_t k = s.in_tile(j);
                const float c = here + (dx && dz ? 1.41421356f : 1.0f) * price(j, t.bad[k]);
                if (c < t.cost[k]) t.cost[k] = c, t.from[k] = static_cast<int>(i), open.push({c + h(j), j});
            }
    }
    if (s.from(goal) < 0 && goal != start) return {};
    std::vector<size_t> cells;
    for (size_t i = goal; ; i = static_cast<size_t>(s.from(i))) {
        cells.push_back(i);
        if (i == start) break;
    }
    std::reverse(cells.begin(), cells.end());
    // String pulling: a waypoint stays where the straight line from the last one breaks, or would cost more than the way
    // found (along a wall, through something to go round).
    auto straight = [&](size_t a, size_t b) {
        const int ax2 = static_cast<int>(a % n), az2 = static_cast<int>(a / n), dx = static_cast<int>(b % n) - ax2, dz = static_cast<int>(b / n) - az2;
        const int steps = std::max({1, std::abs(dx), std::abs(dz)});
        const float each = std::hypot(static_cast<float>(dx), static_cast<float>(dz)) / static_cast<float>(steps);
        float sum = 0;
        for (int k = 1; k <= steps; ++k) {
            const size_t i = static_cast<size_t>(az2 + static_cast<int>(std::lround(static_cast<float>(dz * k) / static_cast<float>(steps)))) * n +
                             static_cast<size_t>(ax2 + static_cast<int>(std::lround(static_cast<float>(dx * k) / static_cast<float>(steps))));
            sum += each * price(i, s.tile(i).bad[s.in_tile(i)]);
        }
        return sum;
    };
    std::vector<float> out;
    size_t anchor = 0;
    auto push = [&](size_t i) { out.insert(out.end(), {(static_cast<float>(i % n) + 0.5f) * g.cell, (static_cast<float>(i / n) + 0.5f) * g.cell}); };
    auto mid = [&](size_t i, bool z) { return (static_cast<float>(z ? i / n : i % n) + 0.5f) * g.cell; };
    for (size_t k = 2; k < cells.size(); ++k) {
        size_t a = cells[anchor], c = cells[k];
        // room for a body along it, not only the cells the line's centre crosses (it grazed corners: bots walked into them)
        if (!line_free(g, static_cast<int>(a % n), static_cast<int>(a / n), static_cast<int>(c % n), static_cast<int>(c / n)) ||
            (clearance > 0 && !nav_clear(g, mid(a, false), mid(a, true), mid(c, false), mid(c, true), clearance)) ||
            straight(a, c) > 1.04f * (s.cost(c) - s.cost(a)) + 0.5f)
            push(cells[k - 1]), anchor = k - 1;
    }
    push(cells.back());
    return out;
}

}  // namespace obf
