// Checks net_events against the reference decoder: makes payloads of every event kind with made-up values, writes
// them to <out>.bin (u32 length + bytes each) and what they hold to <out>.txt. tools/bfnet.py must read the same
// (out/temp/evcheck.py prints its reading in the same form). Also reads each back and writes it again.
// usage: bf_events <out> [count]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "net_events.h"

using namespace obf::net;

static uint32_t g_seed = 12345;
static uint32_t rnd() { return g_seed = g_seed * 1664525u + 1013904223u, g_seed >> 8 ^ g_seed << 24; }
static uint32_t below(uint32_t n) { return rnd() % n; }
static std::string junk(size_t n) {
    std::string s(n, '\0');
    for (char& c : s) c = static_cast<char>(rnd());
    return s;
}
static int64_t bitsof(int n) { return n >= 32 ? rnd() : rnd() & ((1u << n) - 1); }

static Event make(int id) {
    Event e(id);
    const char* lay = event_layout(id);
    if (lay[0] != '*') {
        for (const char* p = lay; *p;) {
            const char c = *p++;
            const int n = static_cast<int>(std::strtol(p, const_cast<char**>(&p), 10));
            while (*p == ' ') ++p;
            if (c == 'u') e.num(bitsof(n));
            else if (c == 'b') e.num(below(2));
            else if (c == 's') {
                const int64_t m = bitsof(n - 1);
                e.num(below(2) ? -m : m);
            } else if (c == 'r') e.bytes(junk(static_cast<size_t>(n)));
            else e.bytes(junk(below(21)));
        }
        return e;
    }
    switch (id) {
        case 7:
            e.num(rnd()).num(below(65536)).num(below(2));
            if (e.n(2))
                for (int i = 0; i < 6; ++i) e.real(static_cast<float>(static_cast<int>(below(200000)) - 100000) / 64.f);
            break;
        case 19: e.num(below(2)).num(below(256)).bytes(junk(below(30))).bytes(junk(below(30))); break;
        case 25: {
            const uint32_t a = below(256), b = below(256);
            std::string x = junk((a + 7) / 8), y = junk((b + 7) / 8);
            if (a & 7) x.back() = static_cast<char>(static_cast<uint8_t>(x.back()) & ((1u << (a & 7)) - 1));
            if (b & 7) y.back() = static_cast<char>(static_cast<uint8_t>(y.back()) & ((1u << (b & 7)) - 1));
            e.num(a).bytes(x).num(b).bytes(y).num(rnd());
            break;
        }
        case 36:
            e.num(below(3) ? below(5) : 5);
            if (e.n(0) == 5) e.bytes(junk(5)).bytes(junk(below(40)));
            break;
        case 40:
            e.num(below(2));
            if (e.n(0)) {
                e.num(below(2)).num(below(2)).num(below(2));
                if (!e.n(2)) e.num(below(256));
                e.num(below(256));
            }
            e.bytes(junk(below(16)));
            break;
        case 42:
            e.num(below(11)).num(below(256));
            if (e.n(0) == 3 || e.n(0) == 6) e.num(below(256)).num(rnd()).num(below(256));
            break;
        case 43:
            e.num(below(2));
            if (e.n(0)) e.num(rnd()).num(below(65536)).bytes(junk(below(60)));
            break;
        default:
            e.num(below(256)).num(below(256));
            for (int i = 0; i < 10; ++i) e.num(rnd()).num(below(65536));
    }
    return e;
}

static void hex(FILE* f, const std::string& s) {
    std::fputc(' ', f);
    if (s.empty()) std::fputc('-', f);
    for (char c : s) std::fprintf(f, "%02x", static_cast<uint8_t>(c));
}

static void print(FILE* f, const Bytes& d) {
    Payload p;
    size_t end = 0;
    const bool good = read_payload(d, p, &end);
    std::fprintf(f, "P %u %s\n", static_cast<unsigned>(p.mask), good ? "ok" : "BAD");
    if (p.mask & 1) {
        std::fprintf(f, "A %zu %d", p.actions.size(), static_cast<int>(p.first_frame));
        for (const Action& a : p.actions) {
            for (uint16_t v : a.v) std::fprintf(f, " %u", static_cast<unsigned>(v));
            std::fprintf(f, " %u", static_cast<unsigned>(a.w));
        }
        std::fputc('\n', f);
    }
    if (p.mask & 2) {
        std::fprintf(f, "E %d %d %zu\n", p.block, p.block_flag ? 1 : 0, p.events.size());
        for (const Event& e : p.events) {
            std::fprintf(f, "e %d %s", e.id, event_name(e.id));
            for (size_t i = 0; i < e.f.size(); ++i) {
                const Field& x = e.f[i];
                if (e.id == 25 && (i == 0 || i == 2)) continue;  // the reference keeps only the bits, as one number
                if (e.id == 25 && x.kind == Field::kBytes) {
                    std::string digits;
                    for (size_t k = x.b.size(); k-- > 0;) {
                        char two[3];
                        std::snprintf(two, sizeof two, "%02x", static_cast<uint8_t>(x.b[k]));
                        digits += two;
                    }
                    const size_t first = digits.find_first_not_of('0');
                    std::fprintf(f, " %s", first == std::string::npos ? "0" : digits.c_str() + first);
                } else if (x.kind == Field::kNumber) std::fprintf(f, " %lld", static_cast<long long>(x.n));
                else if (x.kind == Field::kBytes) hex(f, x.b);
                else {
                    uint32_t u;
                    std::memcpy(&u, &x.f, 4);
                    std::fprintf(f, " f%08x", static_cast<unsigned>(u));
                }
            }
            std::fputc('\n', f);
        }
    }
    if (p.mask & 4) {
        std::fprintf(f, "G %u %d %zu", static_cast<unsigned>(p.tick), p.control ? static_cast<int>(p.control_bits) : -1, p.ghosts.size());
        for (const GhostEntry& g : p.ghosts) {
            std::fprintf(f, " %d:%d", g.kind, g.id);
            if (g.kind == 1) std::fprintf(f, ":%d:%zu", g.flag ? 1 : 0, g.bits);
        }
        std::fputc('\n', f);
    }
    std::fprintf(f, "X %zu\n", end);
}

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: bf_events <out> [count]"), 2;
    const int count = argc > 2 ? std::atoi(argv[2]) : 3000;
    FILE* bin = std::fopen((std::string(argv[1]) + ".bin").c_str(), "wb");
    FILE* txt = std::fopen((std::string(argv[1]) + ".txt").c_str(), "w");
    if (!bin || !txt) return std::puts("cannot write"), 1;
    std::vector<int> ids;
    for (int id = 0; id < 128; ++id)
        if (event_name(id)) ids.push_back(id);
    int bad = 0, events = 0;
    for (int n = 0; n < count; ++n) {
        Payload p;
        const bool client = n % 3 == 0;
        if (client && below(4)) {
            p.first_frame = static_cast<int32_t>(below(2000000)) - 1000;
            for (uint32_t i = 0, m = 1 + below(5); i < m; ++i) {
                Action a;
                for (uint16_t& v : a.v) v = static_cast<uint16_t>(below(4096));
                a.w = rnd();
                p.actions.push_back(a);
            }
        }
        if (!client || below(2) || p.actions.empty()) {
            p.block = static_cast<int>(below(32)), p.block_flag = below(2) != 0;
            for (uint32_t i = 0, m = 1 + below(6); i < m; ++i) p.events.push_back(make(n < static_cast<int>(ids.size()) ? ids[static_cast<size_t>(n)] : ids[below(static_cast<uint32_t>(ids.size()))]));
            events += static_cast<int>(p.events.size());
        }
        Bytes d = write_payload(p);
        if (!client && below(2)) {  // a server's: ghosts after the events, written here by hand
            BitWriter w;
            BitReader r(d);
            size_t end = 0;
            Payload q;
            read_payload(d, q, &end);
            w.u(r.u(6) | 4u, 6);
            for (size_t i = 6; i < end; ++i) w.u(r.u(1), 1);
            w.u(rnd(), 32);
            const uint32_t entries = below(6);
            const bool control = below(2) != 0;
            w.u(entries, 8), w.u(control ? 1 : 0, 1);
            if (control) {
                const uint32_t size = 200 + below(300);
                w.u(size, 12), w.s(static_cast<int32_t>(below(100000)), 32), w.u(below(2), 1), w.u(0, 2);
                for (uint32_t i = 35; i < size; ++i) w.u(below(2), 1);
            }
            for (uint32_t i = 0; i < entries; ++i) {
                const uint32_t kind = below(3) == 2 ? 3 : below(2);
                w.u(kind, 2), w.u(below(65536), 16);
                if (kind == 1) {
                    const uint32_t size = below(700);
                    w.u(below(2), 1), w.u(size, 11);
                    for (uint32_t k = 0; k < size; ++k) w.u(below(2), 1);
                }
            }
            d = w.bytes();
        }
        // read back, and for a client's payload write again: the same bytes must come
        Payload back;
        size_t end = 0;
        if (!read_payload(d, back, &end) || d.size() * 8 - end >= 8) ++bad, std::printf("payload %d: not read to its end\n", n);
        else if (!(back.mask & 4) && write_payload(back) != d) ++bad, std::printf("payload %d: written again it differs\n", n);
        const uint32_t len = static_cast<uint32_t>(d.size());
        std::fwrite(&len, 4, 1, bin), std::fwrite(d.data(), 1, d.size(), bin);
        print(txt, d);
    }
    std::fclose(bin), std::fclose(txt);
    std::printf("%d payloads, %d events of %zu kinds, %d bad\n", count, events, ids.size(), bad);
    return bad ? 1 : 0;
}
