// Asks Battlefield 1942 servers what they are playing, as the original's server list does (GameSpy v1 query).
// usage: bf_servers lan [seconds]          broadcast on the local network (port 22000), list who answers
//        bf_servers <ip> [query port]      one server (23000 by default), with its players
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>

#include "net.h"
#include "net_udp.h"

using namespace obf::net;

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: bf_servers lan [seconds] | <ip> [query port] | master <host> [port]"), 2;
    if (std::string(argv[1]) == "master") {  // the internet list: one question to a master server
        if (argc < 3) return std::puts("usage: bf_servers master <host> [port]"), 2;
        Tcp tcp(argv[2], static_cast<uint16_t>(argc > 3 ? std::atoi(argv[3]) : 28900));
        if (!tcp.ok()) return std::puts("the master could not be reached"), 1;
        std::string said;
        while (master_challenge(said).size() < 6 && tcp.more(said)) {}
        const std::string word = master_challenge(said);
        if (word.empty()) return std::printf("no greeting (%zu bytes came)\n", said.size()), 1;
        tcp.send(master_request(word));
        std::string list;
        std::vector<MasterEntry> entries;
        while (!read_master_list(list, entries) && tcp.more(list)) {}
        if (!read_master_list(list, entries)) {
            std::printf("no list: %zu bytes came:", list.size());
            for (size_t i = 0; i < list.size(); ++i)
                if (i < 48 || i + 24 >= list.size()) std::printf(" %02x", static_cast<uint8_t>(list[i]));
            return std::puts(""), 1;
        }
        std::printf("%zu servers on the master's list\n", entries.size());
        for (size_t i = 0; i < entries.size() && i < 5; ++i) {
            Address a;
            a.ip = entries[i].ip, a.port = entries[i].port;
            std::printf("  %s:%u\n", a.text().c_str(), static_cast<unsigned>(a.port));
        }
        return 0;
    }
    const bool lan = std::string(argv[1]) == "lan";
    Udp udp(0, lan);
    if (!udp.ok()) return std::puts("no socket"), 1;
    Address to;
    if (lan) to.ip = 0xFFFFFFFF, to.port = 22000;
    else if (!Address::parse(argv[1], static_cast<uint16_t>(argc > 2 ? std::atoi(argv[2]) : 23000), to)) return std::puts("not an address"), 2;
    const double wait = lan && argc > 2 ? std::atof(argv[2]) : 2.0;
    std::map<std::string, ServerInfo> found;
    const auto t0 = std::chrono::steady_clock::now();
    auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    double asked = -10;
    bool asked_players = false;
    while (since() < wait) {
        if (since() - asked >= 1.0) {  // the original asks about once a second
            const std::string q = query_status();
            udp.send(to, q.data(), q.size()), asked = since();
        }
        Address from;
        Bytes d;
        while (udp.recv(from, d)) {
            ServerInfo& s = found[lan ? from.text() : to.text()];
            read_answer(std::string(d.begin(), d.end()), s);
            if (!lan && !asked_players) {
                const std::string q = query_players();
                udp.send(to, q.data(), q.size()), asked_players = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (const auto& [at, s] : found) {
        std::printf("%s  %s  %s %s %s  %d/%d  port %d%s%s%s\n", at.c_str(), s.name.c_str(), s.mod.c_str(), s.map.c_str(), s.mode.c_str(), s.players, s.most, s.game_port,
                    s.password ? "  password" : "", s.punkbuster ? "  PunkBuster" : "", s.version.empty() ? "" : ("  " + s.version).c_str());
        for (const ServerPlayer& p : s.list) std::printf("    %-24s team %d  score %d  kills %d  deaths %d  ping %d\n", p.name.c_str(), p.team, p.score, p.kills, p.deaths, p.ping);
    }
    std::printf("%zu server%s answered\n", found.size(), found.size() == 1 ? "" : "s");
    return 0;
}
