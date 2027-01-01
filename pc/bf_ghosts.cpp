// Checks net_ghosts against the reference decoder: random bits are read as each kind of object update; the reading
// goes to <out>.txt and the bits to <out>.in, which out/temp/ghcheck.py reads with tools/bfnet.py in the same form.
// usage: bf_ghosts <out> [count per kind]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "net_ghosts.h"

using namespace obf::net;

static uint32_t g_seed = 777;
static uint32_t rnd() { return g_seed = g_seed * 1664525u + 1013904223u, g_seed >> 8 ^ g_seed << 24; }

static void put(FILE* f, const GhostUpdate& u) {
    std::fprintf(f, " %llu", static_cast<unsigned long long>(u.mask));
    for (const GhostValue& x : u.f)
        for (int i = 0; i < x.count; ++i) {
            if (!x.real) std::fprintf(f, " %lld", static_cast<long long>(x.v[i]));
            else if (x.v[i] != x.v[i]) std::fprintf(f, " nan");
            else std::fprintf(f, " %.9g", x.v[i]);
        }
}

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: bf_ghosts <out> [count per kind]"), 2;
    const int count = argc > 2 ? std::atoi(argv[2]) : 2000;
    FILE* in = std::fopen((std::string(argv[1]) + ".in").c_str(), "w");
    FILE* txt = std::fopen((std::string(argv[1]) + ".txt").c_str(), "w");
    if (!in || !txt) return std::puts("cannot write"), 1;
    static const char* kinds[] = {"soldier", "body7", "body5", "engine5", "engineX", "bundle", "firearm", "spring", "control_point", "kit", "projectile", "player",
                                  "score_manager", "spawn24", "spawn40", "t34-85", "hanomag", "stationary_mg", "vehicle_mg_seat", "control"};
    Base base;
    base.v[0] = 100.5, base.v[1] = 20.25, base.v[2] = -300.125;
    int read = 0, refused = 0;
    for (const char* kind : kinds)
        for (int n = 0; n < count; ++n) {
            Bytes d(200);
            const int thin = n % 4;  // 0: every bit a coin; more: fewer bits set, so sparse masks come too
            for (uint8_t& b : d) {
                uint32_t v = rnd();
                for (int k = 0; k < thin; ++k) v &= rnd();
                b = static_cast<uint8_t>(v);
            }
            BitReader r(d);
            GhostUpdate u;
            std::vector<GhostUpdate> many;
            bool good = false, list = false;
            int32_t frame = 0;
            bool flag = false;
            Base moved = base;
            const std::string k = kind;
            if (k == "soldier") good = read_soldier(r, base, u);
            else if (k == "body7") good = read_body(r, base, 7, u);
            else if (k == "body5") good = read_body(r, base, 5, u);
            else if (k == "engine5") good = read_engine(r, 5, u);
            else if (k == "engineX") good = read_engine(r, -1, u);
            else if (k == "bundle") good = read_bundle(r, u);
            else if (k == "firearm") good = read_firearm(r, 30, 1, u);
            else if (k == "spring") good = read_spring(r, u);
            else if (k == "control_point") good = read_control_point(r, u);
            else if (k == "kit") good = read_kit(r, u);
            else if (k == "projectile") good = read_projectile(r, base, u);
            else if (k == "player") good = read_player(r, u);
            else if (k == "score_manager") good = read_score_manager(r, u);
            else if (k == "spawn24") good = read_spawn_manager(r, 24, u);
            else if (k == "spawn40") good = read_spawn_manager(r, 40, u);
            else if (k == "control") good = read_control(r, frame, flag, moved);
            else good = read_parts(r, base, *known_parts(kind), many), list = true;
            std::fprintf(in, "%s ", kind);
            for (uint8_t b : d) std::fprintf(in, "%02x", b);
            std::fputc('\n', in);
            if (!good) {
                std::fprintf(txt, "%s FAIL\n", kind), ++refused;
                continue;
            }
            ++read;
            std::fprintf(txt, "%s %zu", kind, r.at());
            if (k == "control") {
                std::fprintf(txt, " %d %d", static_cast<int>(frame), flag ? 1 : 0);
                for (double v : moved.v) v != v ? std::fprintf(txt, " nan") : std::fprintf(txt, " %.9g", v);
            } else if (list)
                for (const GhostUpdate& x : many) put(txt, x);
            else put(txt, u);
            std::fputc('\n', txt);
        }
    std::fclose(in), std::fclose(txt);
    std::printf("%d updates read, %d refused (fields of unknown width)\n", read, refused);
    return 0;
}
