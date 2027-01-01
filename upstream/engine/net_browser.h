// Asks servers what they are playing, for the menus' server lists: everyone on the local network with a broadcast
// (ports 22000 and 23000) or a list of addresses (their query ports). It never waits:
// start(), then poll() once a frame. Three questions a second apart, as the original repeats its own.
// Spec: docs/formats/network.md (the status question and its answer)
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "net.h"
#include "net_udp.h"

namespace obf::net {

class Browser {
public:
    struct Found {
        Address at;  // where the answer comes from: the server's query port
        ServerInfo info;
        int ping = -1;  // ms from the question to the first answer, as coarse as the caller's frames
        bool answered = false;
    };
    std::vector<Found> found;

    // now: the caller's clock, ms. False: no network or no socket.
    bool start(bool lan, const std::vector<Address>& list, uint32_t now) {
#ifdef __vita__
        if (!net_start()) return false;
#endif
        udp_ = std::make_unique<Udp>(0, lan);
        found.clear(), lan_ = lan, asks_ = 0, asked_ = now - 1000;
        if (!lan)
            for (const Address& a : list) {
                Found f;
                f.at = a;
                found.push_back(f);
            }
        return udp_->ok();
    }
    void poll(uint32_t now) {
        if (!udp_ || !udp_->ok()) return;
        if (asks_ < 3 && now - asked_ >= 1000) {
            const std::string q = query_status();
            if (lan_) {
                // 22000 is the port the notes have for the original's Local page; the 1.61 Linux server run without
                // a public address listens for broadcasts on its query port instead (seen 2027-01-01: bound to
                // 255.255.255.255:23000). Both are asked.
                for (const uint16_t port : {uint16_t(22000), uint16_t(23000)}) {
                    Address all;
                    all.ip = 0xFFFFFFFF, all.port = port;
                    udp_->send(all, q.data(), q.size());
                }
            } else
                for (const Found& f : found)
                    if (!f.answered) udp_->send(f.at, q.data(), q.size());
            asked_ = now, ++asks_;
        }
        Address from;
        Bytes d;
        while (udp_->recv(from, d)) {
            Found* f = nullptr;
            for (Found& k : found)
                if (k.at == from) f = &k;
            if (!f && lan_) {
                Found k;
                k.at = from;
                found.push_back(k), f = &found.back();
            }
            if (!f) continue;  // not one that was asked
            if (read_answer(std::string(d.begin(), d.end()), f->info) && !f->answered) f->answered = true, f->ping = static_cast<int>(now - asked_);
        }
    }
    bool busy(uint32_t now) const { return udp_ && udp_->ok() && (asks_ < 3 || now - asked_ < 1500); }

private:
    std::unique_ptr<Udp> udp_;
    bool lan_ = false;
    int asks_ = 0;
    uint32_t asked_ = 0;
};

}  // namespace obf::net
